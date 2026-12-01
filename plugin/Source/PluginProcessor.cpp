#include "PluginProcessor.h"
#include "PluginEditor.h"

namespace
{
// The buffer the plugin works in: one channel for each of its inputs or outputs, whichever is more.
juce::AudioBuffer<float> makePluginBuffer (const juce::AudioPluginInstance* p, int block)
{
    if (p == nullptr)
        return {};

    return juce::AudioBuffer<float> (std::max ({ p->getTotalNumInputChannels(), p->getTotalNumOutputChannels(), 1 }),
                                     block);
}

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

    // While measuring, the measuring has the plugin: it is prepared for these settings when the measuring ends.
    // (No setRateAndBufferSizeDetails first: a JUCE-hosted VST3 that is already active would then see "nothing
    // changed" and keep its old buffers, too small for bigger blocks. Its prepareToPlay sets them itself.)
    if (plugin != nullptr && ! measuring)
    {
        plugin->prepareToPlay (sampleRate, samplesPerBlock);
        setLatencySamples (plugin->getLatencySamples());
        liveTap.setLatency (plugin->getLatencySamples());
    }

    pluginBuffer = makePluginBuffer (plugin.get(), samplesPerBlock);
    prepared = true;
}

void InspectorProcessor::releaseResources()
{
    const juce::ScopedLock lock (pluginLock);
    prepared = false;

    if (plugin != nullptr && ! measuring)
        plugin->releaseResources();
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
        liveTap.writeInput (buffer.getReadPointer (0), n);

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

    // While measuring, the plugin is busy: silence.
    if (measuring)
    {
        buffer.clear();
        return;
    }

    // No plugin: the input is already in the buffer, so passing it through means leaving it there.
    if (plugin == nullptr || ! prepared || n > pluginBuffer.getNumSamples() || numIn == 0)
        return;

    // The plugin may have other channel counts than Inspector (a mono guitar into a stereo plugin): a plugin input
    // with no input of ours gets our first one, and an output of ours with no plugin output gets its first one.
    const auto pluginIn = plugin->getTotalNumInputChannels();
    const auto pluginOut = plugin->getTotalNumOutputChannels();
    juce::AudioBuffer<float> work (pluginBuffer.getArrayOfWritePointers(), pluginBuffer.getNumChannels(), n);

    for (int ch = 0; ch < work.getNumChannels(); ++ch)
    {
        if (ch < pluginIn)
            work.copyFrom (ch, 0, buffer, std::min (ch, numIn - 1), 0, n);
        else
            work.clear (ch, 0, n);
    }

    plugin->processBlock (work, midi);

    for (int ch = 0; ch < numOut; ++ch)
    {
        if (pluginOut > 0)
            buffer.copyFrom (ch, 0, work, std::min (ch, pluginOut - 1), 0, n);
        else
            buffer.clear (ch, 0, n);
    }
}

juce::AudioProcessorEditor* InspectorProcessor::createEditor()
{
    return new InspectorEditor (*this);
}

void InspectorProcessor::getStateInformation (juce::MemoryBlock& destData)
{
    juce::XmlElement xml ("Inspector");

    if (plugin != nullptr)
    {
        auto* pluginXml = xml.createNewChildElement ("Plugin");
        pluginXml->addChildElement (pluginDescription.createXml().release());

        juce::MemoryBlock pluginState;
        plugin->getStateInformation (pluginState);
        pluginXml->createNewChildElement ("State")->addTextElement (pluginState.toBase64Encoding());
    }

    copyXmlToBinary (xml, destData);
}

void InspectorProcessor::setStateInformation (const void* data, int sizeInBytes)
{
    const auto xml = getXmlFromBinary (data, sizeInBytes);

    if (xml == nullptr || ! xml->hasTagName ("Inspector"))
        return;

    const auto* pluginXml = xml->getChildByName ("Plugin");

    if (pluginXml == nullptr)
    {
        unloadPlugin();
        return;
    }

    juce::PluginDescription description;
    juce::MemoryBlock pluginState;
    const auto* descriptionXml = pluginXml->getFirstChildElement();

    if (descriptionXml == nullptr || ! description.loadFromXml (*descriptionXml))
        return;

    if (const auto* stateXml = pluginXml->getChildByName ("State"))
        pluginState.fromBase64Encoding (stateXml->getAllSubText());

    // A plugin that is not on this PC any more leaves Inspector empty; the window says why.
    const auto error = loadPlugin (description, &pluginState);

    if (error.isNotEmpty())
    {
        unloadPlugin();
        loadError = error;
    }
}

juce::String InspectorProcessor::loadPlugin (const juce::File& file)
{
    juce::OwnedArray<juce::PluginDescription> types;

    for (auto* format : formats.getFormats())
        format->findAllTypesForFile (types, file.getFullPathName());

    if (types.isEmpty())
        return "No VST3 plugin found in " + file.getFullPathName();

    return loadPlugin (*types[0], nullptr);
}

juce::String InspectorProcessor::loadPlugin (const juce::PluginDescription& description, const juce::MemoryBlock* state)
{
    if (measuring)
        return "Wait until the measuring is done (or cancel it)";

    // Inside itself it would only measure the plugin it holds (or nothing), with one more layer in the way.
    if (description.name == JucePlugin_Name && description.manufacturerName == JucePlugin_Manufacturer)
        return "Inspector can not load itself: choose the plugin you want to measure";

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

    if (isPrepared)
    {
        newPlugin->setRateAndBufferSizeDetails (rate, block);
        newPlugin->prepareToPlay (rate, block);
    }

    auto newBuffer = makePluginBuffer (newPlugin.get(), block);
    pluginDescription = description;
    swapPlugin (std::move (newPlugin), std::move (newBuffer));
    return {};
}

void InspectorProcessor::unloadPlugin()
{
    if (measuring)
        return;

    pluginDescription = {};
    swapPlugin (nullptr, {});
}

void InspectorProcessor::swapPlugin (std::unique_ptr<juce::AudioPluginInstance> newPlugin,
                                     juce::AudioBuffer<float> newBuffer)
{
    loadError = {};

    // The old plugin's window must close before the old plugin is deleted.
    auto* editor = dynamic_cast<InspectorEditor*> (getActiveEditor());

    if (editor != nullptr)
        editor->pluginChanging();

    {
        const juce::ScopedLock lock (pluginLock);
        std::swap (plugin, newPlugin);
        std::swap (pluginBuffer, newBuffer);
    }

    newPlugin.reset();  // the old one, deleted outside the lock
    setLatencySamples (plugin != nullptr ? plugin->getLatencySamples() : 0);
    liveTap.setLatency (getLatencySamples());

    if (editor != nullptr)
        editor->pluginChanged();
}

juce::String InspectorProcessor::startMeasuring (const measure::Settings& settings)
{
    if (plugin == nullptr)
        return "Load a plugin first";

    if (measuring)
        return "Already measuring";

    if (measureThread != nullptr)
        measureThread->stopThread (-1);  // the last one, already finished

    cancelRequested = false;
    measureProgress = 0.0;
    beginMeasuring (settings);

    // The thread only plays the signals; timerCallback gives the plugin back on the message thread.
    measureThread = std::make_unique<LambdaThread> ([this, settings]
    {
        auto r = measure::run (*plugin, settings, [this] (double p)
        {
            measureProgress = p;
            return ! cancelRequested.load();
        });

        const juce::ScopedLock lock (resultsLock);
        finishedResults = std::make_shared<const measure::Results> (std::move (r));
    });

    measureThread->startThread();
    startTimerHz (20);
    return {};
}

void InspectorProcessor::timerCallback()
{
    std::shared_ptr<const measure::Results> finished;

    {
        const juce::ScopedLock lock (resultsLock);
        std::swap (finished, finishedResults);
    }

    if (finished != nullptr)
    {
        stopTimer();
        endMeasuring (std::move (finished));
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
    if (plugin == nullptr)
    {
        measure::Results r;
        r.error = "No plugin loaded";
        return r;
    }

    beginMeasuring (settings);
    auto r = measure::run (*plugin, settings, progress);
    endMeasuring (std::make_shared<const measure::Results> (r));
    return r;
}

void InspectorProcessor::beginMeasuring (const measure::Settings& settings)
{
    measuring = true;

    // From now on the audio thread leaves the plugin alone. Taking the lock once waits for a block still running.
    {
        const juce::ScopedLock lock (pluginLock);
    }

    // Prepared from fresh, in offline mode (like a DAW's offline render), at the measuring's rate and block size.
    plugin->releaseResources();
    plugin->setNonRealtime (true);
    plugin->prepareToPlay (settings.sampleRate, settings.blockSize);
}

void InspectorProcessor::endMeasuring (std::shared_ptr<const measure::Results> finished)
{
    plugin->releaseResources();
    plugin->setNonRealtime (false);

    {
        const juce::ScopedLock lock (pluginLock);

        if (prepared)
            plugin->prepareToPlay (currentRate, currentBlock);

        setLatencySamples (plugin->getLatencySamples());
        liveTap.setLatency (plugin->getLatencySamples());
    }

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
