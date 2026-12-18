// Mic Leveler - automatic gain control for spoken word
// Copyright (C) 2026 the Mic Leveler authors
// SPDX-License-Identifier: AGPL-3.0-only

#include "PluginEditor.h"

namespace
{
    namespace Palette
    {
        const juce::Colour background { 0xff15171c };
        const juce::Colour panel      { 0xff1f222a };
        const juce::Colour grid       { 0xff2e323c };
        const juce::Colour text       { 0xffdde1e8 };
        const juce::Colour dim        { 0xff8b919d };
        const juce::Colour input      { 0xff7d8590 };
        const juce::Colour output     { 0xff4fc3f7 };
        const juce::Colour gain       { 0xffffb74d };
        const juce::Colour speech     { 0xff66bb6a };
        const juce::Colour target     { 0xffe8e8e8 };
    }

    juce::String signedDb (float v)
    {
        if (std::abs (v) < 0.05f)
            v = 0.0f;

        return (v > 0.0f ? "+" : "") + juce::String (v, 1) + " dB";
    }

    juce::String lufsText (float v)
    {
        return v <= -99.0f ? juce::String ("-inf") : juce::String (v, 1) + " LUFS";
    }

    juce::Font uiFont (float height, bool bold = false)
    {
        return juce::Font (juce::FontOptions (height, bold ? juce::Font::bold : juce::Font::plain));
    }
}

//==============================================================================
HistoryGraph::HistoryGraph()
    : points ((size_t) kLength)
{
    setInterceptsMouseClicks (false, false);
}

void HistoryGraph::push (const Point& p)
{
    points[(size_t) writePos] = p;
    writePos = (writePos + 1) % kLength;
    repaint();
}

void HistoryGraph::paint (juce::Graphics& g)
{
    using namespace juce;

    const auto bounds = getLocalBounds().toFloat();
    g.setColour (Palette::panel);
    g.fillRoundedRectangle (bounds, 8.0f);

    auto area = bounds.reduced (10.0f);
    auto labels = area.removeFromLeft (32.0f);
    area.removeFromLeft (4.0f);

    auto levelArea = area.removeFromTop (area.getHeight() * 0.64f);
    area.removeFromTop (12.0f);
    const auto gainArea = area;

    constexpr float minDb = -72.0f, maxDb = 0.0f, gainRange = 30.0f;

    auto yLevel = [&] (float db) { return jmap (jlimit (minDb, maxDb, db), minDb, maxDb, levelArea.getBottom(), levelArea.getY()); };
    auto yGain  = [&] (float db) { return jmap (jlimit (-gainRange, gainRange, db), -gainRange, gainRange, gainArea.getBottom(), gainArea.getY()); };
    auto xAt    = [&] (int i)    { return jmap ((float) i, 0.0f, (float) (kLength - 1), levelArea.getX(), levelArea.getRight()); };
    auto at     = [&] (int i) -> const Point& { return points[(size_t) ((writePos + i) % kLength)]; };

    // Shade the moments that were detected as speech.
    g.setColour (Palette::speech.withAlpha (0.12f));
    for (int i = 0; i < kLength;)
    {
        if (! at (i).speech) { ++i; continue; }

        const int start = i;
        while (i < kLength && at (i).speech)
            ++i;

        const float x0 = xAt (start), x1 = xAt (i - 1) + levelArea.getWidth() / (float) (kLength - 1);
        g.fillRect (Rectangle<float> (x0, levelArea.getY(), x1 - x0, levelArea.getHeight()));
    }

    // Grid and labels.
    g.setFont (uiFont (11.0f));
    for (float db = -60.0f; db <= 0.0f; db += 12.0f)
    {
        const float y = yLevel (db);
        g.setColour (Palette::grid);
        g.drawHorizontalLine ((int) y, levelArea.getX(), levelArea.getRight());
        g.setColour (Palette::dim);
        g.drawText (String ((int) db), Rectangle<float> (labels.getX(), y - 7.0f, labels.getWidth(), 14.0f), Justification::centredRight);
    }

    for (float db : { -24.0f, -12.0f, 0.0f, 12.0f, 24.0f })
    {
        const float y = yGain (db);
        const bool zeroLine = std::abs (db) < 0.01f;
        g.setColour (zeroLine ? Palette::dim.withAlpha (0.6f) : Palette::grid);
        g.drawHorizontalLine ((int) y, gainArea.getX(), gainArea.getRight());

        if (std::abs (std::abs (db) - 12.0f) > 0.01f)
        {
            g.setColour (Palette::dim);
            g.drawText ((db > 0.0f ? "+" : "") + String ((int) db), Rectangle<float> (labels.getX(), y - 7.0f, labels.getWidth(), 14.0f), Justification::centredRight);
        }
    }

    g.setColour (Palette::dim);
    g.drawText ("LOUDNESS (LUFS)", levelArea.withHeight (14.0f).translated (4.0f, 2.0f), Justification::topLeft);
    g.drawText ("GAIN (dB)", gainArea.withHeight (14.0f).translated (4.0f, 2.0f), Justification::topLeft);

    // Target line.
    {
        const float y = yLevel (targetLufs);
        const float dashes[] = { 6.0f, 4.0f };
        g.setColour (Palette::target.withAlpha (0.75f));
        g.drawDashedLine (Line<float> (levelArea.getX(), y, levelArea.getRight(), y), dashes, 2, 1.2f);
    }

    // Curves.
    auto makePath = [&] (auto valueOf, auto yOf, float skipBelow)
    {
        Path path;
        bool drawing = false;

        for (int i = 0; i < kLength; ++i)
        {
            const float v = valueOf (at (i));

            if (v < skipBelow)
            {
                drawing = false;
                continue;
            }

            const float x = xAt (i), y = yOf (v);

            if (drawing)
                path.lineTo (x, y);
            else
                path.startNewSubPath (x, y);

            drawing = true;
        }

        return path;
    };

    g.setColour (Palette::input);
    g.strokePath (makePath ([] (const Point& p) { return p.inputLufs; }, yLevel, -100.0f), PathStrokeType (1.3f));

    g.setColour (Palette::output);
    g.strokePath (makePath ([] (const Point& p) { return p.outputLufs; }, yLevel, -100.0f), PathStrokeType (2.0f));

    g.setColour (Palette::gain);
    g.strokePath (makePath ([] (const Point& p) { return p.gainDb; }, yGain, -1000.0f), PathStrokeType (2.0f));

    // Legend.
    struct Entry { const char* name; Colour colour; };
    const Entry entries[] = { { "Input", Palette::input }, { "Output", Palette::output }, { "Target", Palette::target },
                              { "Gain", Palette::gain }, { "Speech", Palette::speech } };

    float x = levelArea.getRight() - 5.0f * 62.0f;
    for (const auto& e : entries)
    {
        g.setColour (e.colour);
        g.fillRoundedRectangle (x, levelArea.getY() + 6.0f, 10.0f, 4.0f, 1.5f);
        g.setColour (Palette::dim);
        g.drawText (e.name, Rectangle<float> (x + 14.0f, levelArea.getY() + 1.0f, 48.0f, 14.0f), Justification::centredLeft);
        x += 62.0f;
    }
}

//==============================================================================
MicLevelerEditor::MicLevelerEditor (MicLevelerProcessor& p)
    : AudioProcessorEditor (p), levelerProcessor (p)
{
    using namespace juce;

    lookAndFeel.setColour (ResizableWindow::backgroundColourId, Palette::background);
    lookAndFeel.setColour (Slider::rotarySliderFillColourId, Palette::output);
    lookAndFeel.setColour (Slider::rotarySliderOutlineColourId, Palette::grid);
    lookAndFeel.setColour (Slider::thumbColourId, Palette::text);
    lookAndFeel.setColour (Slider::textBoxTextColourId, Palette::text);
    lookAndFeel.setColour (Slider::textBoxOutlineColourId, Colours::transparentBlack);
    lookAndFeel.setColour (Slider::textBoxBackgroundColourId, Palette::panel);
    lookAndFeel.setColour (Label::textColourId, Palette::text);
    lookAndFeel.setColour (TextButton::buttonColourId, Palette::panel);
    lookAndFeel.setColour (TextButton::textColourOffId, Palette::text);
    lookAndFeel.setColour (ToggleButton::textColourId, Palette::text);
    lookAndFeel.setColour (ToggleButton::tickColourId, Palette::gain);
    lookAndFeel.setColour (ToggleButton::tickDisabledColourId, Palette::dim);
    lookAndFeel.setColour (TooltipWindow::backgroundColourId, Palette::panel.brighter (0.2f));
    lookAndFeel.setColour (TooltipWindow::textColourId, Palette::text);
    setLookAndFeel (&lookAndFeel);

    setupKnob (target, ParamIDs::target, "Target",
               "The speaking level the leveler aims for. -20 LUFS leaves plenty of headroom for EQ and compression after it.");
    setupKnob (response, ParamIDs::response, "Response",
               "How quickly the gain follows changes in your speaking level, in seconds of speech. "
               "Lower rides your level more closely; higher is gentler and keeps more natural dynamics.");
    setupKnob (maxBoost, ParamIDs::maxBoost, "Max Boost", "The most the leveler will ever turn your mic up.");
    setupKnob (maxCut, ParamIDs::maxCut, "Max Cut", "The most the leveler will ever turn your mic down.");
    setupKnob (gate, ParamIDs::gate, "Speech Gate",
               "Anything quieter than this is never treated as speech, so the gain just holds. "
               "Raise it if background noise in a loud room gets mistaken for your voice.");

    freezeButton.setTooltip ("Lock the gain where it is now (it stops adapting).");
    addAndMakeVisible (freezeButton);
    freezeAttachment = std::make_unique<AudioProcessorValueTreeState::ButtonAttachment> (p.apvts, ParamIDs::freeze, freezeButton);

    relearnButton.setTooltip ("Forget your learned speaking level and measure it again from your next words. "
                              "Handy when you start a new session or changed the gain on your interface.");
    relearnButton.onClick = [this] { levelerProcessor.requestRelearn(); };
    addAndMakeVisible (relearnButton);

    addAndMakeVisible (graph);

    setSize (800, 520);
    startTimerHz (30);
}

MicLevelerEditor::~MicLevelerEditor()
{
    stopTimer();
    setLookAndFeel (nullptr);
}

void MicLevelerEditor::setupKnob (Knob& knob, const char* paramID, const juce::String& name, const juce::String& tooltip)
{
    using namespace juce;

    knob.slider.setSliderStyle (Slider::RotaryHorizontalVerticalDrag);
    knob.slider.setTextBoxStyle (Slider::TextBoxBelow, false, 100, 22);
    knob.slider.setTooltip (tooltip);
    addAndMakeVisible (knob.slider);

    knob.label.setText (name, dontSendNotification);
    knob.label.setJustificationType (Justification::centred);
    knob.label.setFont (uiFont (13.0f, true));
    knob.label.setTooltip (tooltip);
    addAndMakeVisible (knob.label);

    knob.attachment = std::make_unique<AudioProcessorValueTreeState::SliderAttachment> (levelerProcessor.apvts, paramID, knob.slider);
}

void MicLevelerEditor::timerCallback()
{
    auto& m = levelerProcessor.meters;

    inputLufs       = m.inputLufs.load();
    outputLufs      = m.outputLufs.load();
    gainDb          = m.gainDb.load();
    speechLevelLufs = m.speechLevelLufs.load();
    noiseFloorLufs  = m.noiseFloorLufs.load();
    speech          = m.speech.load();
    learned         = m.learned.load();
    frozen          = levelerProcessor.apvts.getRawParameterValue (ParamIDs::freeze)->load() >= 0.5f;

    graph.setTarget (levelerProcessor.apvts.getRawParameterValue (ParamIDs::target)->load());
    graph.push ({ inputLufs, outputLufs, gainDb, speech });

    repaint (infoArea);
    repaint (getLocalBounds().withHeight (60));
}

void MicLevelerEditor::paint (juce::Graphics& g)
{
    using namespace juce;

    g.fillAll (Palette::background);

    // Footer: version and licence (the AGPL asks interactive programs to show this).
    g.setColour (Palette::dim.withAlpha (0.8f));
    g.setFont (uiFont (11.0f));
    g.drawText ("Mic Leveler " MIC_LEVELER_VERSION "  |  Free software under the GNU AGPL v3  |  Comes with no warranty",
                getLocalBounds().reduced (14, 6).removeFromBottom (14), Justification::centred);

    // Header.
    auto header = getLocalBounds().reduced (14).removeFromTop (46);

    g.setColour (Palette::text);
    g.setFont (uiFont (22.0f, true));
    g.drawText ("MIC LEVELER", header.removeFromLeft (180), Justification::centredLeft);

    g.setColour (Palette::dim);
    g.setFont (uiFont (13.0f));
    g.drawText ("automatic speech level rider", header.removeFromLeft (220), Justification::centredLeft);

    {
        String status;
        Colour colour;

        if (frozen)            { status = "FROZEN - gain locked";   colour = Palette::output; }
        else if (! learned)    { status = "Waiting for speech...";  colour = Palette::dim; }
        else if (speech)       { status = "Leveling";               colour = Palette::speech; }
        else                   { status = "Holding (no speech)";    colour = Palette::gain; }

        auto pill = header.removeFromRight (200).withSizeKeepingCentre (200, 28).toFloat();
        g.setColour (colour.withAlpha (0.15f));
        g.fillRoundedRectangle (pill, 14.0f);
        g.setColour (colour);
        g.drawRoundedRectangle (pill.reduced (0.5f), 14.0f, 1.0f);
        g.setFont (uiFont (13.0f, true));
        g.drawText (status, pill, Justification::centred);
    }

    // Info panel.
    auto panel = infoArea.toFloat();
    g.setColour (Palette::panel);
    g.fillRoundedRectangle (panel, 8.0f);

    auto area = infoArea.reduced (14);

    g.setColour (Palette::dim);
    g.setFont (uiFont (12.0f, true));
    g.drawText ("GAIN APPLIED", area.removeFromTop (16), Justification::centredLeft);

    g.setColour (Palette::gain);
    g.setFont (uiFont (36.0f, true));
    g.drawText (signedDb (gainDb), area.removeFromTop (44), Justification::centredLeft);

    // Gain bar, centred on 0 dB, +/-30 dB.
    {
        auto bar = area.removeFromTop (8).toFloat();
        g.setColour (Palette::grid);
        g.fillRoundedRectangle (bar, 3.0f);

        const float centre = bar.getCentreX();
        const float x = jmap (jlimit (-30.0f, 30.0f, gainDb), -30.0f, 30.0f, bar.getX(), bar.getRight());
        g.setColour (Palette::gain);
        g.fillRoundedRectangle (Rectangle<float> (jmin (centre, x), bar.getY(), std::abs (x - centre), bar.getHeight()), 3.0f);
        g.setColour (Palette::dim);
        g.fillRect (Rectangle<float> (centre - 0.5f, bar.getY() - 2.0f, 1.0f, bar.getHeight() + 4.0f));
    }

    area.removeFromTop (18);

    auto row = [&] (const String& name, const String& value, Colour valueColour)
    {
        auto r = area.removeFromTop (24);
        g.setFont (uiFont (13.0f));
        g.setColour (Palette::dim);
        g.drawText (name, r, Justification::centredLeft);
        g.setColour (valueColour);
        g.drawText (value, r, Justification::centredRight);
    };

    row ("Input now",        lufsText (inputLufs), Palette::input.brighter (0.4f));
    row ("Output now",       lufsText (outputLufs), Palette::output);
    row ("Your speech level", learned ? lufsText (speechLevelLufs) : String ("learning..."), Palette::text);
    row ("Background noise", lufsText (noiseFloorLufs), Palette::text);

    area.removeFromTop (10);

    // Speech indicator.
    {
        auto r = area.removeFromTop (22);
        auto led = r.removeFromLeft (22).toFloat().withSizeKeepingCentre (12.0f, 12.0f);

        g.setColour (speech ? Palette::speech : Palette::grid);
        g.fillEllipse (led);
        g.setColour (Palette::speech.withAlpha (0.6f));
        g.drawEllipse (led, 1.0f);

        g.setFont (uiFont (13.0f));
        g.setColour (speech ? Palette::speech : Palette::dim);
        g.drawText (speech ? "Speech detected" : "No speech - gain holds", r, Justification::centredLeft);
    }
}

void MicLevelerEditor::resized()
{
    auto area = getLocalBounds().reduced (14);
    area.removeFromTop (50);
    area.removeFromBottom (20); // footer

    auto bottom = area.removeFromBottom (150);
    area.removeFromBottom (12);

    infoArea = area.removeFromRight (230);
    area.removeFromRight (12);
    graph.setBounds (area);

    auto buttons = bottom.removeFromRight (140).withSizeKeepingCentre (128, 84);
    relearnButton.setBounds (buttons.removeFromTop (34));
    buttons.removeFromTop (14);
    freezeButton.setBounds (buttons.removeFromTop (34));

    const int knobWidth = bottom.getWidth() / 5;

    for (auto* knob : { &target, &response, &maxBoost, &maxCut, &gate })
    {
        auto column = bottom.removeFromLeft (knobWidth);
        knob->label.setBounds (column.removeFromTop (20));
        knob->slider.setBounds (column.reduced (6, 0));
    }
}
