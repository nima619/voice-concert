#include "PluginProcessor.h"

CrowdChoirProcessor::CrowdChoirProcessor()
    : AudioProcessor (BusesProperties()
                          .withInput  ("Input",  juce::AudioChannelSet::stereo(), true)
                          .withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
      apvts (*this, nullptr, "STATE", createLayout())
{
}

juce::AudioProcessorValueTreeState::ParameterLayout CrowdChoirProcessor::createLayout()
{
    using F = juce::AudioParameterFloat;
    using R = juce::NormalisableRange<float>;
    juce::AudioProcessorValueTreeState::ParameterLayout layout;

    layout.add (std::make_unique<juce::AudioParameterInt> (juce::ParameterID { "voices", 1 }, "Crowd Size", 4, 32, 20));
    layout.add (std::make_unique<F> (juce::ParameterID { "timing", 1 }, "Timing Spread (ms)", R (10.f, 90.f, 0.1f), 55.f));
    layout.add (std::make_unique<F> (juce::ParameterID { "drift",  1 }, "Pitch Drift (cents)", R (0.f, 40.f, 0.1f), 14.f));
    layout.add (std::make_unique<F> (juce::ParameterID { "warmth", 1 }, "Warmth (Hz)", R (2000.f, 14000.f, 1.f, 0.5f), 6500.f));
    layout.add (std::make_unique<F> (juce::ParameterID { "deess",  1 }, "De-Ess (S / SH)", R (0.f, 1.f, 0.01f), 0.85f));
    layout.add (std::make_unique<F> (juce::ParameterID { "width",  1 }, "Stereo Width", R (0.f, 1.f, 0.01f), 0.85f));
    layout.add (std::make_unique<F> (juce::ParameterID { "hallsize", 1 }, "Hall Size (sec)", R (0.6f, 6.f, 0.01f), 2.8f));
    layout.add (std::make_unique<F> (juce::ParameterID { "hallmix",  1 }, "Hall Amount", R (0.f, 1.f, 0.01f), 0.45f));
    layout.add (std::make_unique<F> (juce::ParameterID { "crowd", 1 }, "Crowd Level (dB)", R (-60.f, 6.f, 0.1f), -3.f));
    layout.add (std::make_unique<F> (juce::ParameterID { "dry",   1 }, "Dry Vocal Level (dB)", R (-60.f, 6.f, 0.1f), 0.f));
    return layout;
}

void CrowdChoirProcessor::prepareToPlay (double sampleRate, int)
{
    engine.prepare (sampleRate);
}

bool CrowdChoirProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    const auto out = layouts.getMainOutputChannelSet();
    const auto in  = layouts.getMainInputChannelSet();
    if (out != juce::AudioChannelSet::stereo())
        return false;
    return in == juce::AudioChannelSet::stereo() || in == juce::AudioChannelSet::mono();
}

void CrowdChoirProcessor::processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer&)
{
    juce::ScopedNoDenormals noDenormals;
    const int n = buffer.getNumSamples();
    if (buffer.getNumChannels() < 2 || n == 0)
        return;

    if (getTotalNumInputChannels() == 1)           // mono vocal track -> use it on both sides
        buffer.copyFrom (1, 0, buffer, 0, 0, n);

    auto get = [this] (const char* id) { return apvts.getRawParameterValue (id)->load(); };

    crowd::Params p;
    p.voices      = (int) std::lround (get ("voices"));
    p.timingMs    = get ("timing");
    p.driftCents  = get ("drift");
    p.warmthHz    = get ("warmth");
    p.deEss       = get ("deess");
    p.width       = get ("width");
    p.hallSeconds = get ("hallsize");
    p.hallMix     = get ("hallmix");
    p.crowdGain   = juce::Decibels::decibelsToGain (get ("crowd"), -59.f);
    p.dryGain     = juce::Decibels::decibelsToGain (get ("dry"),   -59.f);
    engine.setParams (p);

    float* l = buffer.getWritePointer (0);
    float* r = buffer.getWritePointer (1);
    engine.process (l, r, l, r, n);
}

juce::AudioProcessorEditor* CrowdChoirProcessor::createEditor()
{
    return new juce::GenericAudioProcessorEditor (*this);
}

void CrowdChoirProcessor::getStateInformation (juce::MemoryBlock& destData)
{
    if (auto xml = apvts.copyState().createXml())
        copyXmlToBinary (*xml, destData);
}

void CrowdChoirProcessor::setStateInformation (const void* data, int sizeInBytes)
{
    if (auto xml = getXmlFromBinary (data, sizeInBytes))
        if (xml->hasTagName (apvts.state.getType()))
            apvts.replaceState (juce::ValueTree::fromXml (*xml));
}

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new CrowdChoirProcessor();
}
