// Mic Leveler - automatic gain control for spoken word
// Copyright (C) 2026 the Mic Leveler authors
// SPDX-License-Identifier: AGPL-3.0-only

#include "PluginProcessor.h"
#include "PluginEditor.h"

namespace
{
    juce::String formatDb (float value, const char* unit)
    {
        return juce::String (value, 1) + " " + unit;
    }

    juce::String formatSignedDb (float value)
    {
        return (value > 0.0f ? "+" : "") + juce::String (value, 1) + " dB";
    }
}

MicLevelerProcessor::MicLevelerProcessor()
    : AudioProcessor (BusesProperties()
                          .withInput ("Input", juce::AudioChannelSet::stereo(), true)
                          .withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
      apvts (*this, nullptr, "MicLeveler", createParameterLayout())
{
    targetParam   = apvts.getRawParameterValue (ParamIDs::target);
    responseParam = apvts.getRawParameterValue (ParamIDs::response);
    maxBoostParam = apvts.getRawParameterValue (ParamIDs::maxBoost);
    maxCutParam   = apvts.getRawParameterValue (ParamIDs::maxCut);
    gateParam     = apvts.getRawParameterValue (ParamIDs::gate);
    freezeParam   = apvts.getRawParameterValue (ParamIDs::freeze);
}

juce::AudioProcessorValueTreeState::ParameterLayout MicLevelerProcessor::createParameterLayout()
{
    using namespace juce;

    AudioProcessorValueTreeState::ParameterLayout layout;

    layout.add (std::make_unique<AudioParameterFloat> (
        ParameterID { ParamIDs::target, 1 }, "Target Level",
        NormalisableRange<float> (-40.0f, -6.0f, 0.5f), -20.0f,
        AudioParameterFloatAttributes().withStringFromValueFunction ([] (float v, int) { return formatDb (v, "LUFS"); })));

    NormalisableRange<float> responseRange (0.5f, 30.0f, 0.1f);
    responseRange.setSkewForCentre (4.0f);

    layout.add (std::make_unique<AudioParameterFloat> (
        ParameterID { ParamIDs::response, 1 }, "Response",
        responseRange, 3.0f,
        AudioParameterFloatAttributes().withStringFromValueFunction ([] (float v, int) { return juce::String (v, 1) + " s"; })));

    layout.add (std::make_unique<AudioParameterFloat> (
        ParameterID { ParamIDs::maxBoost, 1 }, "Max Boost",
        NormalisableRange<float> (0.0f, 30.0f, 0.5f), 24.0f,
        AudioParameterFloatAttributes().withStringFromValueFunction ([] (float v, int) { return formatSignedDb (v); })));

    layout.add (std::make_unique<AudioParameterFloat> (
        ParameterID { ParamIDs::maxCut, 1 }, "Max Cut",
        NormalisableRange<float> (0.0f, 30.0f, 0.5f), 18.0f,
        AudioParameterFloatAttributes().withStringFromValueFunction ([] (float v, int) { return formatSignedDb (-v); })));

    layout.add (std::make_unique<AudioParameterFloat> (
        ParameterID { ParamIDs::gate, 1 }, "Speech Gate",
        NormalisableRange<float> (-80.0f, -30.0f, 0.5f), -60.0f,
        AudioParameterFloatAttributes().withStringFromValueFunction ([] (float v, int) { return formatDb (v, "LUFS"); })));

    layout.add (std::make_unique<AudioParameterBool> (
        ParameterID { ParamIDs::freeze, 1 }, "Freeze", false));

    return layout;
}

void MicLevelerProcessor::prepareToPlay (double sampleRate, int)
{
    core.prepare (sampleRate);
}

bool MicLevelerProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    const auto in = layouts.getMainInputChannelSet();
    const auto out = layouts.getMainOutputChannelSet();

    if (in != out)
        return false;

    return out == juce::AudioChannelSet::mono() || out == juce::AudioChannelSet::stereo();
}

void MicLevelerProcessor::processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer&)
{
    juce::ScopedNoDenormals noDenormals;

    const auto numIn = getTotalNumInputChannels();
    const auto numOut = getTotalNumOutputChannels();
    const auto numSamples = buffer.getNumSamples();

    for (auto ch = numIn; ch < numOut; ++ch)
        buffer.clear (ch, 0, numSamples);

    if (relearnRequested.exchange (false))
        core.relearn();

    mlv::LevelerParams p;
    p.targetLufs      = targetParam->load();
    p.responseSeconds = responseParam->load();
    p.maxBoostDb      = maxBoostParam->load();
    p.maxCutDb        = maxCutParam->load();
    p.gateLufs        = gateParam->load();
    p.freeze          = freezeParam->load() >= 0.5f;
    core.setParams (p);

    core.process (buffer.getArrayOfWritePointers(), juce::jmin (numIn, buffer.getNumChannels()), numSamples);

    const auto inLufs = (float) core.getMomentaryLufs();
    const auto gainDb = (float) core.getGainDb();

    meters.inputLufs = inLufs;
    meters.gainDb = gainDb;
    meters.outputLufs = inLufs > -119.0f ? inLufs + gainDb : -120.0f;
    meters.speechLevelLufs = (float) core.getSpeechLevelLufs();
    meters.noiseFloorLufs = (float) core.getNoiseFloorLufs();
    meters.speech = core.isSpeechActive();
    meters.learned = core.hasLearned();
}

juce::AudioProcessorEditor* MicLevelerProcessor::createEditor()
{
    return new MicLevelerEditor (*this);
}

void MicLevelerProcessor::getStateInformation (juce::MemoryBlock& destData)
{
    if (auto xml = apvts.copyState().createXml())
        copyXmlToBinary (*xml, destData);
}

void MicLevelerProcessor::setStateInformation (const void* data, int sizeInBytes)
{
    if (auto xml = getXmlFromBinary (data, sizeInBytes))
        if (xml->hasTagName (apvts.state.getType()))
            apvts.replaceState (juce::ValueTree::fromXml (*xml));
}

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new MicLevelerProcessor();
}
