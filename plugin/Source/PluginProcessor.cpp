#include "PluginProcessor.h"
#include "PluginEditor.h"

namespace
{
class LambdaThread final : public juce::Thread
{
public:
    explicit LambdaThread (std::function<void()> f) : Thread ("Inspector measuring"), function (std::move (f)) {}
    void run() override  { function(); }

private:
    std::function<void()> function;
};
} // namespace

InspectorProcessor::InspectorProcessor()
    : AudioProcessor (BusesProperties()
                          .withInput ("Input", juce::AudioChannelSet::stereo(), true)
                          .withOutput ("Output", juce::AudioChannelSet::stereo(), true))
{
    formats.addFormat (std::make_unique<juce::VST3PluginFormat>());
}

InspectorProcessor::~InspectorProcessor()
{
    stopTimer();
    cancelRequested = true;

    if (measureThread != nullptr)
        measureThread->stopThread (-1);
}

void InspectorProcessor::prepareToPlay (double sampleRate, int samplesPerBlock)
{
    const juce::ScopedLock lock (pluginLock);
    currentRate = sampleRate;
    currentBlock = samplesPerBlock;
    generator.prepare (sampleRate);

    // While measuring, the measuring has the plugins: they are prepared for these settings when the measuring ends.
    // Both chains are prepared, so switching the playing one is instant.
    if (! measuring)
        for (auto& chain : chains)
            chain.prepare (sampleRate, samplesPerBlock);

    prepared = true;
    updateLatency();
}

void InspectorProcessor::releaseResources()
{
    const juce::ScopedLock lock (pluginLock);
    prepared = false;

    if (! measuring)
        for (auto& chain : chains)
            chain.release();
}

// Mono or stereo, the same on both sides.
bool InspectorProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    const auto out = layouts.getMainOutputChannelSet();

    if (out != juce::AudioChannelSet::mono() && out != juce::AudioChannelSet::stereo())
        return false;

    return layouts.getMainInputChannelSet() == out;
}

void InspectorProcessor::processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midi)
{
    juce::ScopedNoDenormals noDenormals;
    const auto n = buffer.getNumSamples();
    const auto numIn = getTotalNumInputChannels();
    const auto tap = numIn > 0 && getTotalNumOutputChannels() > 0;

    // A chosen test signal replaces the input, in every input channel.
    if (numIn > 0 && generator.render (buffer.getWritePointer (0), n))
        for (int ch = 1; ch < numIn; ++ch)
            buffer.copyFrom (ch, 0, buffer, 0, 0, n);

    if (tap)
    {
        liveTap.setLatency (bypassed.load() ? 0 : getLatencySamples());
        liveTap.writeInput (buffer.getReadPointer (0), n);
    }

    runPlugin (buffer, midi);

    if (tap)
        liveTap.writeOutput (buffer.getReadPointer (0), n);
}

void InspectorProcessor::runPlugin (juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midi)
{
    const auto numIn = getTotalNumInputChannels();
    const auto numOut = getTotalNumOutputChannels();
    const auto n = buffer.getNumSamples();

    for (int ch = numIn; ch < numOut; ++ch)
        buffer.clear (ch, 0, n);

    const juce::ScopedLock lock (pluginLock);

    // While measuring, the plugins are busy: silence.
    if (measuring)
    {
        buffer.clear();
        return;
    }

    // No plugins, bypassed or not ready: the input is already in the buffer, so passing it through means leaving it.
    if (bypassed.load() || ! prepared || numIn == 0)
        return;

    chains[(size_t) playing.load()].process (buffer, midi, numOut);
}

juce::AudioProcessorEditor* InspectorProcessor::createEditor()
{
    return new InspectorEditor (*this);
}

//==============================================================================
// The state: both chains (each plugin's description, its own state, its bypass), which one plays, the comparing.
// Old projects (one plugin: <Plugin> right under <Inspector>) open into chain 1.
void InspectorProcessor::getStateInformation (juce::MemoryBlock& destData)
{
    juce::XmlElement xml ("Inspector");
    xml.setAttribute ("playing", playing.load());
    xml.setAttribute ("compare", compare == Compare::difference ? "difference" : "both");
    xml.setAttribute ("windowWidth", windowWidth);
    xml.setAttribute ("windowHeight", windowHeight);
    xml.setAttribute ("pageSize", pageSize);

    for (int c = 0; c < 2; ++c)
    {
        auto* chainXml = xml.createNewChildElement ("Chain");
        chainXml->setAttribute ("index", c);

        for (int i = 0; i < chains[(size_t) c].size(); ++i)
        {
            const auto& slot = chains[(size_t) c].slot (i);
            auto* pluginXml = chainXml->createNewChildElement ("Plugin");
            pluginXml->setAttribute ("bypassed", slot.bypassed);
            pluginXml->addChildElement (slot.description.createXml().release());

            juce::MemoryBlock pluginState;
            slot.plugin->getStateInformation (pluginState);
            pluginXml->createNewChildElement ("State")->addTextElement (pluginState.toBase64Encoding());
        }
    }

    copyXmlToBinary (xml, destData);
}

void InspectorProcessor::setStateInformation (const void* data, int sizeInBytes)
{
    const auto xml = getXmlFromBinary (data, sizeInBytes);

    if (xml == nullptr || ! xml->hasTagName ("Inspector") || measuring)
        return;

    unloadPlugin();
    juce::StringArray errors;

    for (int c = 0; c < 2; ++c)
    {
        const juce::XmlElement* chainXml = nullptr;

        for (auto* child : xml->getChildWithTagNameIterator ("Chain"))
            if (child->getIntAttribute ("index", -1) == c)
                chainXml = child;

        if (chainXml == nullptr && c == 0)
            chainXml = xml.get();  // an old project: its one plugin

        if (chainXml == nullptr)
            continue;

        for (auto* pluginXml : chainXml->getChildWithTagNameIterator ("Plugin"))
        {
            juce::PluginDescription description;
            juce::MemoryBlock pluginState;
            const auto* descriptionXml = pluginXml->getFirstChildElement();

            if (descriptionXml == nullptr || ! description.loadFromXml (*descriptionXml))
                continue;

            if (const auto* stateXml = pluginXml->getChildByName ("State"))
                pluginState.fromBase64Encoding (stateXml->getAllSubText());

            // A plugin that is not on this PC any more is left out; the window says why.
            const auto error = loadInto (c, chains[(size_t) c].size(), false, description, &pluginState,
                                         pluginXml->getBoolAttribute ("bypassed"));

            if (error.isNotEmpty())
                errors.add (error);
        }
    }

    compare = xml->getStringAttribute ("compare") == "difference" ? Compare::difference : Compare::both;
    setPlaying (juce::jlimit (0, 1, xml->getIntAttribute ("playing")));
    windowWidth = xml->getIntAttribute ("windowWidth", windowWidth);  // used the next time the window opens
    windowHeight = xml->getIntAttribute ("windowHeight", windowHeight);
    pageSize = juce::jlimit (0, 2, xml->getIntAttribute ("pageSize", pageSize));
    loadError = errors.joinIntoString ("; ");

    if (auto* editor = dynamic_cast<InspectorEditor*> (getActiveEditor()))
        editor->pluginChanged();
}

//==============================================================================
juce::String InspectorProcessor::loadPlugin (const juce::File& file)
{
    return loadFile (0, 0, true, file);
}

juce::String InspectorProcessor::addPlugin (int chain, const juce::File& file)
{
    if (chain < 0 || chain > 1)
        return "There is no chain " + juce::String (chain + 1);

    return loadFile (chain, chains[(size_t) chain].size(), false, file);
}

juce::String InspectorProcessor::loadFile (int chain, int index, bool replace, const juce::File& file)
{
    juce::OwnedArray<juce::PluginDescription> types;

    for (auto* format : formats.getFormats())
        format->findAllTypesForFile (types, file.getFullPathName());

    if (types.isEmpty())
        return "No VST3 plugin found in " + file.getFullPathName();

    return loadInto (chain, index, replace, *types[0], nullptr, false);
}

juce::String InspectorProcessor::loadInto (int chain, int index, bool replace, const juce::PluginDescription& description,
                                           const juce::MemoryBlock* state, bool slotBypassed)
{
    if (measuring)
        return "Wait until the measuring is done (or cancel it)";

    // Inside itself it would only measure the plugins it holds (or nothing), with one more layer in the way.
    if (description.name == JucePlugin_Name && description.manufacturerName == JucePlugin_Manufacturer)
        return "Inspector can not load itself: choose the plugin you want to measure";

    if (chain < 0 || chain > 1)
        return "There is no chain " + juce::String (chain + 1);

    if (! (replace && index < chains[(size_t) chain].size()) && chains[(size_t) chain].full())
        return "Chain " + juce::String (chain + 1) + " is full: " + juce::String (PluginChain::maxPlugins) + " plugins at most";

    double rate;
    int block;
    bool isPrepared;

    {
        const juce::ScopedLock lock (pluginLock);
        rate = currentRate;
        block = currentBlock;
        isPrepared = prepared;
    }

    if (! formats.doesPluginStillExist (description))
        return description.name + " is not on this PC any more: " + description.fileOrIdentifier;

    juce::String error;
    auto newPlugin = formats.createPluginInstance (description, rate, block, error);

    if (newPlugin == nullptr)
        return "Could not load " + description.name + ": " + error;

    // Try to give it Inspector's channels; a plugin that does not take them keeps its own.
    newPlugin->setBusesLayout (getBusesLayout());

    if (state != nullptr && state->getSize() > 0)
        newPlugin->setStateInformation (state->getData(), (int) state->getSize());

    // (No setRateAndBufferSizeDetails first: see CLAUDE.md. prepareToPlay sets them itself.)
    if (isPrepared)
        newPlugin->prepareToPlay (rate, block);

    PluginChain::Slot slot;
    slot.plugin = std::move (newPlugin);
    slot.description = description;
    slot.bypassed = slotBypassed;
    std::unique_ptr<juce::AudioPluginInstance> old;  // deleted at the end, outside the lock and after its window

    changeChains ([&]
    {
        if (replace && index < chains[(size_t) chain].size())
            old = chains[(size_t) chain].remove (index);

        chains[(size_t) chain].insert (index, std::move (slot), block);
    });

    return {};
}

void InspectorProcessor::removePlugin (int chain, int index)
{
    if (measuring || chain < 0 || chain > 1)
        return;

    std::unique_ptr<juce::AudioPluginInstance> old;
    changeChains ([&] { old = chains[(size_t) chain].remove (index); });
}

void InspectorProcessor::unloadPlugin()
{
    if (measuring)
        return;

    std::vector<std::unique_ptr<juce::AudioPluginInstance>> old;

    changeChains ([&]
    {
        for (auto& c : chains)
            while (! c.empty())
                old.push_back (c.remove (c.size() - 1));
    });
}

void InspectorProcessor::setPluginBypassed (int chain, int index, bool slotBypassed)
{
    if (measuring || chain < 0 || chain > 1)
        return;

    {
        const juce::ScopedLock lock (pluginLock);
        chains[(size_t) chain].setBypassed (index, slotBypassed);
    }

    updateLatency();

    if (auto* editor = dynamic_cast<InspectorEditor*> (getActiveEditor()))
        editor->chainsChanged();
}

void InspectorProcessor::setPlaying (int chain)
{
    playing = juce::jlimit (0, 1, chain);
    updateLatency();

    if (auto* editor = dynamic_cast<InspectorEditor*> (getActiveEditor()))
        editor->chainsChanged();
}

void InspectorProcessor::changeChains (const std::function<void()>& change)
{
    loadError = {};

    // The plugins' windows must close before a plugin is deleted.
    auto* editor = dynamic_cast<InspectorEditor*> (getActiveEditor());

    if (editor != nullptr)
        editor->pluginChanging();

    {
        const juce::ScopedLock lock (pluginLock);
        change();
    }

    updateLatency();

    if (editor != nullptr)
        editor->pluginChanged();
}

void InspectorProcessor::updateLatency()
{
    setLatencySamples (chains[(size_t) playing.load()].latency());
    liveTap.setLatency (bypassed.load() ? 0 : getLatencySamples());
}

//==============================================================================
juce::String InspectorProcessor::startMeasuring (const measure::Settings& settings)
{
    if (chains[0].empty())
        return "Load a plugin first";

    if (measuring)
        return "Already measuring";

    if (measureThread != nullptr)
        measureThread->stopThread (-1);  // the last one, already finished

    cancelRequested = false;
    measureProgress = 0.0;
    beginMeasuring (settings);

    // The thread only plays the signals; timerCallback gives the plugins back on the message thread.
    measureThread = std::make_unique<LambdaThread> ([this, settings]
    {
        auto both = measureTargets (settings, [this] (double p)
        {
            measureProgress = p;
            return ! cancelRequested.load();
        });

        const juce::ScopedLock lock (resultsLock);
        finishedResults = std::move (both.first);
        finishedSecond = std::move (both.second);
    });

    measureThread->startThread();
    startTimerHz (20);
    return {};
}

std::pair<std::shared_ptr<const measure::Results>, std::shared_ptr<const measure::Results>>
InspectorProcessor::measureTargets (const measure::Settings& settings, const std::function<bool (double)>& progress)
{
    // With two to measure, each gets half of the progress bar.
    const auto parts = measuredSecond != nullptr ? 2.0 : 1.0;
    auto first = std::make_shared<const measure::Results> (
        measure::run (*measuredFirst, settings, [&progress, parts] (double p) { return progress == nullptr || progress (p / parts); }));
    std::shared_ptr<const measure::Results> second;

    if (measuredSecond != nullptr && ! first->cancelled)
        second = std::make_shared<const measure::Results> (
            measure::run (*measuredSecond, settings, [&progress] (double p) { return progress == nullptr || progress (0.5 + p / 2.0); }));

    return { first, second };
}

void InspectorProcessor::timerCallback()
{
    std::shared_ptr<const measure::Results> finished, second;

    {
        const juce::ScopedLock lock (resultsLock);
        std::swap (finished, finishedResults);
        std::swap (second, finishedSecond);
    }

    if (finished != nullptr)
    {
        stopTimer();
        endMeasuring (std::move (finished), std::move (second));
    }
}

std::shared_ptr<const measure::Results> InspectorProcessor::getResults() const
{
    const juce::ScopedLock lock (resultsLock);
    return results;
}

measure::Results InspectorProcessor::measureNow (const measure::Settings& settings,
                                                 const std::function<bool (double)>& progress)
{
    if (chains[0].empty())
    {
        measure::Results r;
        r.error = "No plugin loaded";
        return r;
    }

    beginMeasuring (settings);
    auto both = measureTargets (settings, progress);
    auto r = *both.first;
    endMeasuring (std::move (both.first), std::move (both.second));
    return r;
}

void InspectorProcessor::beginMeasuring (const measure::Settings& settings)
{
    measuring = true;

    // From now on the audio thread leaves the plugins alone. Taking the lock once waits for a block still running.
    {
        const juce::ScopedLock lock (pluginLock);
    }

    // What to measure: chain 1; with plugins in chain 2 also chain 2 (its results become B), or the difference 1 - 2.
    const auto two = ! chains[1].empty();
    const auto difference = two && compare == Compare::difference;
    const auto firstName = difference ? "1 - 2: (" + chains[0].names() + ") - (" + chains[1].names() + ")"
                         : two        ? "Chain 1: " + chains[0].names()
                                      : chains[0].names();
    measuredFirst = std::make_unique<ChainProcessor> (chains[0], difference ? &chains[1] : nullptr, firstName);
    measuredSecond = two && ! difference ? std::make_unique<ChainProcessor> (chains[1], nullptr, "Chain 2: " + chains[1].names())
                                         : nullptr;

    // Prepared from fresh at the measuring's rate and block size; in offline mode (like a DAW's offline render) unless
    // a real-time speed was chosen.
    for (auto& chain : chains)
        chain.release();

    for (auto* m : { measuredFirst.get(), measuredSecond.get() })
    {
        if (m == nullptr)
            continue;

        m->setNonRealtime (settings.speed <= 0.0);
        m->prepareToPlay (settings.sampleRate, settings.blockSize);
    }
}

void InspectorProcessor::endMeasuring (std::shared_ptr<const measure::Results> finished,
                                       std::shared_ptr<const measure::Results> second)
{
    for (auto& chain : chains)
    {
        chain.release();
        chain.setNonRealtime (false);
    }

    {
        const juce::ScopedLock lock (pluginLock);

        if (prepared)
            for (auto& chain : chains)
                chain.prepare (currentRate, currentBlock);

        updateLatency();
    }

    measuredFirst.reset();
    measuredSecond.reset();

    if (second != nullptr && ! second->cancelled && second->error.isEmpty())
        held = std::move (second);  // chain 2, drawn as B in every graph

    {
        const juce::ScopedLock lock (resultsLock);
        results = std::move (finished);
    }

    measuring = false;
}

juce::StringArray InspectorProcessor::findInstalledPlugins()
{
    juce::StringArray files;

    for (auto* format : formats.getFormats())
        files.addArray (format->searchPathsForPlugins (format->getDefaultLocationsToSearch(), true));

    files.sortNatural();
    return withoutInspector (files);
}

juce::StringArray InspectorProcessor::withoutInspector (juce::StringArray files)
{
    for (int i = files.size(); --i >= 0;)
        if (juce::File (files[i]).getFileNameWithoutExtension() == JucePlugin_Name)
            files.remove (i);

    return files;
}

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new InspectorProcessor();
}
