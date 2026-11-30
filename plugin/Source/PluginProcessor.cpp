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
} // namespace

InspectorProcessor::InspectorProcessor()
    : AudioProcessor (BusesProperties()
                          .withInput ("Input", juce::AudioChannelSet::stereo(), true)
                          .withOutput ("Output", juce::AudioChannelSet::stereo(), true))
{
    formats.addFormat (std::make_unique<juce::VST3PluginFormat>());
}

InspectorProcessor::~InspectorProcessor() = default;

void InspectorProcessor::prepareToPlay (double sampleRate, int samplesPerBlock)
{
    const juce::ScopedLock lock (pluginLock);
    currentRate = sampleRate;
    currentBlock = samplesPerBlock;

    if (plugin != nullptr)
    {
        plugin->setRateAndBufferSizeDetails (sampleRate, samplesPerBlock);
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

    if (plugin != nullptr)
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
    const auto tap = getTotalNumInputChannels() > 0 && getTotalNumOutputChannels() > 0;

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

juce::StringArray InspectorProcessor::findInstalledPlugins()
{
    juce::StringArray files;

    for (auto* format : formats.getFormats())
        files.addArray (format->searchPathsForPlugins (format->getDefaultLocationsToSearch(), true));

    files.sortNatural();
    return files;
}

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new InspectorProcessor();
}
