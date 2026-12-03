#include "Chain.h"

namespace
{
juce::AudioBuffer<float> workFor (const juce::AudioPluginInstance& p, int block)
{
    return juce::AudioBuffer<float> (std::max ({ p.getTotalNumInputChannels(), p.getTotalNumOutputChannels(), 1 }), block);
}
} // namespace

juce::AudioPluginInstance* PluginChain::plugin (int index) const
{
    return index >= 0 && index < size() ? slots[(size_t) index].plugin.get() : nullptr;
}

bool PluginChain::insert (int index, Slot slot, int block)
{
    if (full() || slot.plugin == nullptr)
        return false;

    slot.work = workFor (*slot.plugin, block);
    slots.insert (slots.begin() + juce::jlimit (0, size(), index), std::move (slot));
    return true;
}

std::unique_ptr<juce::AudioPluginInstance> PluginChain::remove (int index)
{
    if (index < 0 || index >= size())
        return {};

    auto plugin = std::move (slots[(size_t) index].plugin);
    slots.erase (slots.begin() + index);
    return plugin;
}

void PluginChain::setBypassed (int index, bool bypassed)
{
    if (index >= 0 && index < size())
        slots[(size_t) index].bypassed = bypassed;
}

void PluginChain::prepare (double rate, int block)
{
    // (No setRateAndBufferSizeDetails first: see CLAUDE.md. prepareToPlay sets them itself.)
    for (auto& s : slots)
    {
        s.plugin->prepareToPlay (rate, block);
        s.work = workFor (*s.plugin, block);
    }
}

void PluginChain::release()
{
    for (auto& s : slots)
        s.plugin->releaseResources();
}

void PluginChain::reset()
{
    for (auto& s : slots)
        s.plugin->reset();
}

void PluginChain::setNonRealtime (bool nonRealtime)
{
    for (auto& s : slots)
        s.plugin->setNonRealtime (nonRealtime);
}

int PluginChain::latency() const
{
    auto total = 0;

    for (const auto& s : slots)
        if (! s.bypassed)
            total += s.plugin->getLatencySamples();

    return total;
}

void PluginChain::process (juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midi, int channels)
{
    const auto n = buffer.getNumSamples();
    channels = std::min (channels, buffer.getNumChannels());

    if (channels <= 0)
        return;

    for (auto& s : slots)
    {
        if (s.bypassed || n > s.work.getNumSamples())
            continue;

        const auto pluginIn = s.plugin->getTotalNumInputChannels();
        const auto pluginOut = s.plugin->getTotalNumOutputChannels();
        juce::AudioBuffer<float> work (s.work.getArrayOfWritePointers(), s.work.getNumChannels(), n);

        for (int ch = 0; ch < work.getNumChannels(); ++ch)
        {
            if (ch < pluginIn)
                work.copyFrom (ch, 0, buffer, std::min (ch, channels - 1), 0, n);
            else
                work.clear (ch, 0, n);
        }

        s.plugin->processBlock (work, midi);

        for (int ch = 0; ch < channels; ++ch)
        {
            if (pluginOut > 0)
                buffer.copyFrom (ch, 0, work, std::min (ch, pluginOut - 1), 0, n);
            else
                buffer.clear (ch, 0, n);
        }
    }
}

juce::String PluginChain::names() const
{
    juce::StringArray list;

    for (const auto& s : slots)
        list.add (s.plugin->getName());

    return list.joinIntoString (" > ");
}

//==============================================================================
ChainProcessor::ChainProcessor (PluginChain& firstChain, PluginChain* secondChain, juce::String nameToUse)
    : AudioProcessor (BusesProperties()
                          .withInput ("Input", juce::AudioChannelSet::stereo(), true)
                          .withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
      first (firstChain), second (secondChain), name (std::move (nameToUse))
{
}

void ChainProcessor::prepareToPlay (double sampleRate, int samplesPerBlock)
{
    first.prepare (sampleRate, samplesPerBlock);
    auto latency = first.latency();

    if (second != nullptr)
    {
        second->prepare (sampleRate, samplesPerBlock);
        latency = std::max (first.latency(), second->latency());
        other.setSize (2, samplesPerBlock);
        firstDelay.prepare (2, latency - first.latency());
        secondDelay.prepare (2, latency - second->latency());
    }

    setLatencySamples (latency);
}

void ChainProcessor::releaseResources()
{
    first.release();

    if (second != nullptr)
        second->release();
}

void ChainProcessor::reset()
{
    first.reset();
    firstDelay.clear();

    if (second != nullptr)
    {
        second->reset();
        secondDelay.clear();
    }
}

void ChainProcessor::setNonRealtime (bool isNonRealtime) noexcept
{
    AudioProcessor::setNonRealtime (isNonRealtime);
    first.setNonRealtime (isNonRealtime);

    if (second != nullptr)
        second->setNonRealtime (isNonRealtime);
}

void ChainProcessor::processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midi)
{
    const auto n = buffer.getNumSamples();
    const auto channels = std::min (2, buffer.getNumChannels());

    if (second == nullptr)
    {
        first.process (buffer, midi, channels);
        return;
    }

    if (n > other.getNumSamples())
        return;

    juce::AudioBuffer<float> copy (other.getArrayOfWritePointers(), 2, n);

    for (int ch = 0; ch < 2; ++ch)
        copy.copyFrom (ch, 0, buffer, std::min (ch, channels - 1), 0, n);

    first.process (buffer, midi, channels);
    second->process (copy, midi, 2);
    firstDelay.process (buffer, channels, n);
    secondDelay.process (copy, 2, n);

    for (int ch = 0; ch < channels; ++ch)
        buffer.addFrom (ch, 0, copy, ch, 0, n, -1.0f);
}

void ChainProcessor::Delay::prepare (int channels, int delaySamples)
{
    samples = std::max (0, delaySamples);
    ring.setSize (channels, std::max (1, samples));
    clear();
}

void ChainProcessor::Delay::process (juce::AudioBuffer<float>& buffer, int channels, int n)
{
    if (samples == 0)
        return;

    for (int i = 0; i < n; ++i)
    {
        for (int ch = 0; ch < channels; ++ch)
        {
            const auto x = buffer.getSample (ch, i);
            buffer.setSample (ch, i, ring.getSample (ch, position));
            ring.setSample (ch, position, x);
        }

        position = (position + 1) % samples;
    }
}

void ChainProcessor::Delay::clear()
{
    ring.clear();
    position = 0;
}
