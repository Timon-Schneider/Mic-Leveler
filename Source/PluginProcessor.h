// Mic Leveler - automatic gain control for spoken word
// Copyright (C) 2026 the Mic Leveler authors
// SPDX-License-Identifier: AGPL-3.0-only

#pragma once

#include <juce_audio_processors/juce_audio_processors.h>

#include <atomic>

#include "LevelerCore.h"

#ifndef JucePlugin_Name
 #define JucePlugin_Name "Mic Leveler" // when the sources are built outside the plugin target (tests)
#endif

#ifndef MIC_LEVELER_VERSION
 #define MIC_LEVELER_VERSION "dev"
#endif

namespace ParamIDs
{
    inline constexpr const char* target   = "target";
    inline constexpr const char* response = "response";
    inline constexpr const char* maxBoost = "maxBoost";
    inline constexpr const char* maxCut   = "maxCut";
    inline constexpr const char* gate     = "gate";
    inline constexpr const char* freeze   = "freeze";
}

class MicLevelerProcessor final : public juce::AudioProcessor
{
public:
    MicLevelerProcessor();

    void prepareToPlay (double sampleRate, int samplesPerBlock) override;
    void releaseResources() override {}
    bool isBusesLayoutSupported (const BusesLayout& layouts) const override;
    void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;
    using AudioProcessor::processBlock;

    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }

    const juce::String getName() const override { return JucePlugin_Name; }
    bool acceptsMidi() const override { return false; }
    bool producesMidi() const override { return false; }
    bool isMidiEffect() const override { return false; }
    double getTailLengthSeconds() const override { return 0.0; }

    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram (int) override {}
    const juce::String getProgramName (int) override { return {}; }
    void changeProgramName (int, const juce::String&) override {}

    void getStateInformation (juce::MemoryBlock& destData) override;
    void setStateInformation (const void* data, int sizeInBytes) override;

    // Forget the learned speaking level (e.g. at the start of a new session).
    void requestRelearn() noexcept { relearnRequested = true; }

    juce::AudioProcessorValueTreeState apvts;

    // Written by the audio thread, read by the editor.
    struct Meters
    {
        std::atomic<float> inputLufs { -120.0f };
        std::atomic<float> outputLufs { -120.0f };
        std::atomic<float> gainDb { 0.0f };
        std::atomic<float> speechLevelLufs { -120.0f };
        std::atomic<float> noiseFloorLufs { -120.0f };
        std::atomic<bool> speech { false };
        std::atomic<bool> learned { false };
    } meters;

private:
    static juce::AudioProcessorValueTreeState::ParameterLayout createParameterLayout();

    mlv::LevelerCore core;
    std::atomic<bool> relearnRequested { false };

    std::atomic<float>* targetParam = nullptr;
    std::atomic<float>* responseParam = nullptr;
    std::atomic<float>* maxBoostParam = nullptr;
    std::atomic<float>* maxCutParam = nullptr;
    std::atomic<float>* gateParam = nullptr;
    std::atomic<float>* freezeParam = nullptr;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MicLevelerProcessor)
};
