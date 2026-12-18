// Mic Leveler - automatic gain control for spoken word
// Copyright (C) 2026 the Mic Leveler authors
// SPDX-License-Identifier: AGPL-3.0-only

#pragma once

#include <juce_audio_processors/juce_audio_processors.h>

#include <vector>

#include "PluginProcessor.h"

// Scrolling ~10 s history: input / output loudness and the applied gain.
class HistoryGraph final : public juce::Component
{
public:
    struct Point
    {
        float inputLufs = -120.0f;
        float outputLufs = -120.0f;
        float gainDb = 0.0f;
        bool speech = false;
    };

    HistoryGraph();
    void push (const Point& p);
    void setTarget (float t) { targetLufs = t; }
    void paint (juce::Graphics& g) override;

private:
    static constexpr int kLength = 300; // 10 s at 30 Hz
    std::vector<Point> points;
    int writePos = 0;
    float targetLufs = -20.0f;
};

class MicLevelerEditor final : public juce::AudioProcessorEditor,
                               private juce::Timer
{
public:
    explicit MicLevelerEditor (MicLevelerProcessor&);
    ~MicLevelerEditor() override;

    void paint (juce::Graphics&) override;
    void resized() override;

private:
    struct Knob
    {
        juce::Slider slider;
        juce::Label label;
        std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment> attachment;
    };

    void setupKnob (Knob& knob, const char* paramID, const juce::String& name, const juce::String& tooltip);
    void timerCallback() override;

    MicLevelerProcessor& levelerProcessor;
    juce::LookAndFeel_V4 lookAndFeel;
    juce::TooltipWindow tooltipWindow { this, 600 };

    Knob target, response, maxBoost, maxCut, gate;
    juce::ToggleButton freezeButton { "Freeze gain" };
    juce::TextButton relearnButton { "Re-learn" };
    std::unique_ptr<juce::AudioProcessorValueTreeState::ButtonAttachment> freezeAttachment;

    HistoryGraph graph;

    juce::Rectangle<int> infoArea;
    float gainDb = 0.0f, inputLufs = -120.0f, outputLufs = -120.0f, speechLevelLufs = -120.0f, noiseFloorLufs = -120.0f;
    bool speech = false, learned = false, frozen = false;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MicLevelerEditor)
};
