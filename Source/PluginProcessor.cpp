#include "PluginProcessor.h"
#include "PluginEditor.h"

RefMatchProcessor::RefMatchProcessor()
    : AudioProcessor (BusesProperties()
                          .withInput  ("Input",  juce::AudioChannelSet::stereo(), true)
                          .withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
      apvts (*this, nullptr, "RefMatchState", createLayout())
{
    avgParam = apvts.getRawParameterValue ("avg");
}

juce::AudioProcessorValueTreeState::ParameterLayout RefMatchProcessor::createLayout()
{
    using namespace juce;
    std::vector<std::unique_ptr<RangedAudioParameter>> p;
    p.push_back (std::make_unique<AudioParameterChoice> (ParameterID { "avg", 1 }, "Averaging",
                 StringArray { "Whole song", "Last 30 s", "Last 10 s", "Last 3 s" }, 1));
    p.push_back (std::make_unique<AudioParameterChoice> (ParameterID { "anchor", 1 }, "Level match",
                 StringArray { "Loudness (LUFS)", "RMS", "Mids (315 Hz - 3 kHz)" }, 0));
    p.push_back (std::make_unique<AudioParameterFloat> (ParameterID { "tol", 1 }, "Tolerance",
                 NormalisableRange<float> (0.5f, 6.0f, 0.1f), 1.5f));
    return { p.begin(), p.end() };
}

double RefMatchProcessor::averageSecondsForChoice (int index)
{
    static const double s[] = { 0.0, 30.0, 10.0, 3.0 };
    return s[juce::jlimit (0, 3, index)];
}

void RefMatchProcessor::prepareToPlay (double sampleRate, int)
{
    live.setAverageSeconds (averageSecondsForChoice ((int) avgParam->load()));
    live.prepare (sampleRate);
}

bool RefMatchProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    const auto& out = layouts.getMainOutputChannelSet();
    return (out == juce::AudioChannelSet::mono() || out == juce::AudioChannelSet::stereo())
           && out == layouts.getMainInputChannelSet();
}

void RefMatchProcessor::processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer&)
{
    juce::ScopedNoDenormals noDenormals;
    const int numIn = getTotalNumInputChannels();
    for (int ch = numIn; ch < getTotalNumOutputChannels(); ++ch)
        buffer.clear (ch, 0, buffer.getNumSamples());

    live.setAverageSeconds (averageSecondsForChoice ((int) avgParam->load()));
    if (numIn > 0)
        live.pushBlock (buffer.getArrayOfReadPointers(), std::min (numIn, 2), buffer.getNumSamples());
    // audio passes through untouched
}

juce::AudioProcessorEditor* RefMatchProcessor::createEditor() { return new RefMatchEditor (*this); }

void RefMatchProcessor::getStateInformation (juce::MemoryBlock& dest)
{
    auto state = apvts.copyState();
    state.removeChild (state.getChildWithName ("REFERENCES"), nullptr);
    state.appendChild (library.toValueTree(), nullptr);
    if (auto xml = state.createXml()) copyXmlToBinary (*xml, dest);
}

void RefMatchProcessor::setStateInformation (const void* data, int size)
{
    if (auto xml = getXmlFromBinary (data, size))
    {
        auto tree = juce::ValueTree::fromXml (*xml);
        if (! tree.isValid()) return;
        auto refs = tree.getChildWithName ("REFERENCES");
        if (refs.isValid())
        {
            library.fromValueTree (refs);
            tree.removeChild (refs, nullptr);
        }
        apvts.replaceState (tree);
    }
}

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter() { return new RefMatchProcessor(); }
