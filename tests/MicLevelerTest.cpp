/*
    Mic Leveler test harness.

      MicLevelerTest selftest [plugin.vst3]
          Synthetic end-to-end test that needs no recordings. It generates
          speech-like audio and checks the leveler: different input levels,
          level changes, pauses, outbursts, a noisy room, sample rates, block
          sizes. Given the built VST3, it also hosts it like a DAW and checks it
          against the DSP core. CTest runs this.

      MicLevelerTest process <in.wav> <out.wav> <log.csv> [target response maxBoost maxCut gate blockSize]
          Runs the leveler over a recording and writes the result (32-bit float
          WAV) and a CSV log with one row per block. tests/run_tests.py uses it.

      MicLevelerTest screenshot <in.wav> <out.png>
          Plays a recording through the plugin with its window open (offscreen)
          and saves a picture of the window.

    Mic Leveler - automatic gain control for spoken word
    Copyright (C) 2026 the Mic Leveler authors
    SPDX-License-Identifier: AGPL-3.0-only
*/

#include <juce_audio_formats/juce_audio_formats.h>
#include <juce_audio_processors/juce_audio_processors.h>

#include <cstdint>
#include <iostream>
#include <vector>

#include "../Source/LevelerCore.h"
#include "../Source/PluginEditor.h"
#include "../Source/PluginProcessor.h"

namespace
{
using Signal = std::vector<float>;
using Channels = std::vector<Signal>;

constexpr double pi = 3.14159265358979323846;
constexpr double target = -20.0;

int failures = 0;
int checks = 0;

void check (bool ok, const juce::String& what)
{
    ++checks;
    std::cout << (ok ? "[PASS] " : "[FAIL] ") << what << std::endl;

    if (! ok)
        ++failures;
}

juce::String num (double v, int decimals = 1)
{
    return juce::String (v, decimals);
}

//==============================================================================
// Test signals. A tiny RNG of our own, so the signals are identical on every
// platform (the std:: distributions are not).
struct Rng
{
    uint64_t state;

    explicit Rng (uint64_t seed) : state (seed * 0x9E3779B97F4A7C15ull + 0x2545F4914F6CDD1Dull) {}

    double next() noexcept
    {
        state ^= state << 13;
        state ^= state >> 7;
        state ^= state << 17;
        return (double) (state >> 11) * (1.0 / 9007199254740992.0);
    }

    double range (double lo, double hi) noexcept { return lo + (hi - lo) * next(); }
};

struct Resonator
{
    double b0 = 0.0, a1 = 0.0, a2 = 0.0, z1 = 0.0, z2 = 0.0;

    void set (double fs, double freq, double bandwidth)
    {
        const double r = std::exp (-pi * bandwidth / fs);
        a1 = -2.0 * r * std::cos (2.0 * pi * freq / fs);
        a2 = r * r;
        b0 = 1.0 - r;
    }

    double process (double x) noexcept
    {
        const double y = b0 * x - a1 * z1 - a2 * z2;
        z2 = z1;
        z1 = y;
        return y;
    }
};

// Speech-like audio: phrases of syllables (a buzzing glottal source through
// three formant resonators, some unvoiced), each syllable at its own level
// (0 to -8 dB, phrases +-2 dB), with short gaps between syllables and longer
// pauses between phrases. The structure comes from one RNG whose use does not
// depend on the sample rate, so every rate gets the same "text".
Signal makeSpeech (double fs, double seconds, uint64_t seed)
{
    Rng rng (seed);
    Rng noiseRng (seed + 1000);
    const auto n = (size_t) std::lround (seconds * fs);
    Signal out (n, 0.0f);
    std::vector<double> syllable;
    double phase = 0.0;
    auto pos = (size_t) (0.3 * fs);

    while (pos < n)
    {
        const auto phraseEnd = std::min (n, pos + (size_t) (rng.range (1.2, 3.5) * fs));
        const double phraseF0 = rng.range (100.0, 170.0);
        const double phraseDb = rng.range (-2.0, 2.0);

        while (pos < phraseEnd)
        {
            const auto length = (size_t) (rng.range (0.10, 0.28) * fs);
            const bool unvoiced = rng.next() < 0.15;
            const double levelDb = phraseDb + rng.range (-8.0, 0.0) - (unvoiced ? 6.0 : 0.0);
            const double f0 = phraseF0 * rng.range (0.85, 1.2);
            const double attack = 0.02 * fs, release = 0.04 * fs;
            const double gap = rng.range (0.01, 0.07);

            Resonator f1, f2, f3;
            f1.set (fs, rng.range (300.0, 800.0), 90.0);
            f2.set (fs, rng.range (900.0, 2300.0), 120.0);
            f3.set (fs, rng.range (2400.0, 3200.0), 180.0);

            syllable.assign (length, 0.0);
            double sumSquares = 0.0;

            for (size_t i = 0; i < length; ++i)
            {
                double source;

                if (unvoiced)
                {
                    source = noiseRng.range (-0.5, 0.5);
                }
                else
                {
                    phase += f0 / fs;
                    if (phase >= 1.0)
                        phase -= 1.0;
                    source = 2.0 * phase - 1.0;
                }

                const double env = std::min (1.0, (double) i / attack) * std::min (1.0, (double) (length - i) / release);
                syllable[i] = env * (f1.process (source) + 0.6 * f2.process (source) + 0.3 * f3.process (source));
                sumSquares += syllable[i] * syllable[i];
            }

            const double gain = 0.1 * std::pow (10.0, levelDb / 20.0) / std::sqrt (std::max (sumSquares / (double) length, 1.0e-20));

            for (size_t i = 0; i < length && pos + i < n; ++i)
                out[pos + i] += (float) (gain * syllable[i]);

            pos += length + (size_t) (gap * fs);
        }

        pos += (size_t) ((rng.next() < 0.2 ? rng.range (0.8, 1.6) : rng.range (0.25, 0.6)) * fs);
    }

    return out;
}

std::vector<double> kWeighted (const float* x, size_t n, double fs)
{
    mlv::Biquad shelf, highPass;
    mlv::makeKWeighting (fs, shelf, highPass);
    std::vector<double> y (n);

    for (size_t i = 0; i < n; ++i)
        y[i] = highPass.process (shelf.process ((double) x[i]));

    return y;
}

double toLufs (double meanSquare)
{
    return -0.691 + 10.0 * std::log10 (std::max (meanSquare, 1.0e-20));
}

// ITU-R BS.1770 gated integrated loudness of a mono signal.
double integratedLufs (const float* x, size_t n, double fs)
{
    const auto block = (size_t) (0.4 * fs), step = (size_t) (0.1 * fs);
    if (n < block)
        return -120.0;

    const auto y = kWeighted (x, n, fs);
    std::vector<double> cumulative (n + 1, 0.0);
    for (size_t i = 0; i < n; ++i)
        cumulative[i + 1] = cumulative[i] + y[i] * y[i];

    std::vector<double> blocks;
    for (size_t s = 0; s + block <= n; s += step)
        blocks.push_back ((cumulative[s + block] - cumulative[s]) / (double) block);

    auto gatedMean = [&] (double gate)
    {
        double sum = 0.0;
        int count = 0;
        for (double ms : blocks)
            if (toLufs (ms) > -70.0 && toLufs (ms) > gate)
            {
                sum += ms;
                ++count;
            }
        return count > 0 ? sum / count : 0.0;
    };

    const double ungated = gatedMean (-70.0);
    if (ungated <= 0.0)
        return -120.0;

    return toLufs (gatedMean (toLufs (ungated) - 10.0));
}

double integratedLufs (const Signal& x, double fs, double from = 0.0, double to = 1.0e9)
{
    const auto a = std::min (x.size(), (size_t) (from * fs));
    const auto b = std::min (x.size(), (size_t) (to * fs));
    return integratedLufs (x.data() + a, b - a, fs);
}

Signal scaledTo (Signal x, double fs, double lufs)
{
    const auto g = (float) std::pow (10.0, (lufs - integratedLufs (x, fs)) / 20.0);
    for (auto& v : x)
        v *= g;
    return x;
}

// Pink-ish room noise at a given (ungated) loudness.
Signal noise (size_t n, double fs, double lufs, uint64_t seed)
{
    Rng rng (seed);
    Signal x (n);
    double b0 = 0.0, b1 = 0.0, b2 = 0.0;

    for (auto& v : x)
    {
        const double white = rng.range (-1.0, 1.0);
        b0 = 0.99765 * b0 + white * 0.0990460;
        b1 = 0.96300 * b1 + white * 0.2965164;
        b2 = 0.57000 * b2 + white * 1.0526913;
        v = (float) (b0 + b1 + b2 + white * 0.1848);
    }

    const auto y = kWeighted (x.data(), n, fs);
    double ms = 0.0;
    for (double v : y)
        ms += v * v;
    ms /= (double) n;

    const auto g = (float) std::pow (10.0, (lufs - toLufs (ms)) / 20.0);
    for (auto& v : x)
        v *= g;
    return x;
}

Signal silence (double seconds, double fs)
{
    return Signal ((size_t) (seconds * fs), 0.0f);
}

Signal concat (std::initializer_list<Signal> parts)
{
    Signal out;
    for (const auto& p : parts)
        out.insert (out.end(), p.begin(), p.end());
    return out;
}

void addInto (Signal& dest, const Signal& src)
{
    for (size_t i = 0; i < std::min (dest.size(), src.size()); ++i)
        dest[i] += src[i];
}

//==============================================================================
// Running the DSP core with a log of what it did after every block.
struct Run
{
    Channels audio;
    double fs = 48000.0;
    std::vector<double> time, gainDb, momentary;
    std::vector<char> speech;

    template <typename Fn>
    void each (double from, double to, Fn&& fn) const
    {
        for (size_t i = 0; i < time.size(); ++i)
            if (time[i] >= from && time[i] < to)
                fn (i);
    }

    double gainSwing (double from, double to) const
    {
        double lo = 1.0e9, hi = -1.0e9;
        each (from, to, [&] (size_t i) { lo = std::min (lo, gainDb[i]); hi = std::max (hi, gainDb[i]); });
        return hi - lo;
    }

    double minGain (double from, double to) const
    {
        double lo = 1.0e9;
        each (from, to, [&] (size_t i) { lo = std::min (lo, gainDb[i]); });
        return lo;
    }

    double maxGain (double from, double to) const
    {
        double hi = -1.0e9;
        each (from, to, [&] (size_t i) { hi = std::max (hi, gainDb[i]); });
        return hi;
    }

    double meanGain (double from, double to) const
    {
        double sum = 0.0;
        int count = 0;
        each (from, to, [&] (size_t i) { sum += gainDb[i]; ++count; });
        return count > 0 ? sum / count : 0.0;
    }

    int speechCount (double from, double to) const
    {
        int count = 0;
        each (from, to, [&] (size_t i) { count += speech[i] ? 1 : 0; });
        return count;
    }

    double outputLufs (double from, double to = 1.0e9) const
    {
        return integratedLufs (audio[0], fs, from, to);
    }
};

Run run (Channels audio, double fs, const mlv::LevelerParams& params = {}, int blockSize = 480)
{
    mlv::LevelerCore core;
    core.prepare (fs);
    core.setParams (params);

    Run r;
    r.fs = fs;
    const size_t n = audio[0].size();
    std::vector<float*> ptrs (audio.size());

    for (size_t start = 0; start < n; start += (size_t) blockSize)
    {
        const int len = (int) std::min ((size_t) blockSize, n - start);

        for (size_t c = 0; c < audio.size(); ++c)
            ptrs[c] = audio[c].data() + start;

        core.process (ptrs.data(), (int) audio.size(), len);

        r.time.push_back ((double) (start + (size_t) len) / fs);
        r.gainDb.push_back (core.getGainDb());
        r.momentary.push_back (core.getMomentaryLufs());
        r.speech.push_back (core.isSpeechActive() ? 1 : 0);
    }

    r.audio = std::move (audio);
    return r;
}

Run runMono (Signal x, double fs, const mlv::LevelerParams& params = {}, int blockSize = 480)
{
    return run (Channels { std::move (x) }, fs, params, blockSize);
}

//==============================================================================
void dspTests()
{
    constexpr double fs = 48000.0;
    const auto speechA = makeSpeech (fs, 30.0, 1);
    const auto speechB = makeSpeech (fs, 30.0, 2);

    // Loudness meter calibration: a 997 Hz sine at -20 dBFS peak reads -23.01 LUFS (BS.1770).
    {
        Signal tone ((size_t) (10.0 * fs));
        for (size_t i = 0; i < tone.size(); ++i)
            tone[i] = (float) (0.1 * std::sin (2.0 * pi * 997.0 * (double) i / fs));

        const auto r = runMono (tone, fs);
        const double reference = integratedLufs (tone, fs);
        check (std::abs (r.momentary.back() + 23.01) < 0.05 && std::abs (reference + 23.01) < 0.05,
               "loudness meter: 997 Hz sine at -20 dBFS reads " + num (r.momentary.back(), 2) + " LUFS (expected -23.01)");
    }

    // Different interface gain on different days: always the same output.
    for (double level : { -40.0, -30.0, -20.0, -12.0 })
    {
        auto x = scaledTo (speechA, fs, level);
        addInto (x, noise (x.size(), fs, level - 45.0, 7));
        const auto r = runMono (std::move (x), fs);
        const double out = r.outputLufs (5.0);
        check (std::abs (out - target) < 1.0,
               "speech at " + num (level, 0) + " LUFS comes out at " + num (out) + " LUFS (target -20)");
    }

    // One session: quiet start, a pause, then the interface gain turned up 20 dB.
    {
        auto x = concat ({ scaledTo (speechA, fs, -34.0), silence (4.0, fs), scaledTo (speechB, fs, -14.0) });
        addInto (x, noise (x.size(), fs, -70.0, 11));
        const auto r = runMono (std::move (x), fs);

        const double quiet = r.outputLufs (5.0, 30.0);
        const double hot = r.outputLufs (42.0, 64.0);
        check (std::abs (quiet - target) < 1.0, "quiet start (-34 LUFS) comes out at " + num (quiet) + " LUFS");
        check (std::abs (hot - target) < 1.0, "after the interface gain went up 20 dB: " + num (hot) + " LUFS");

        const double swing = r.gainSwing (30.5, 34.0);
        check (swing < 0.5, "gain holds during a 4 s pause (moved " + num (swing, 2) + " dB)");
        check (r.speechCount (30.5, 34.0) == 0, "the pause is not mistaken for speech");

        // How long until the output is back near the target after the jump?
        double caught = 1.0e9;
        for (size_t i = 0; i < r.time.size() && caught > 1.0e8; ++i)
        {
            if (r.time[i] < 34.0 || ! r.speech[i])
                continue;

            double sum = 0.0;
            int count = 0;
            r.each (r.time[i] - 1.0, r.time[i] + 1.0e-9, [&] (size_t k)
            {
                if (r.speech[k]) { sum += r.momentary[k] + r.gainDb[k]; ++count; }
            });

            if (count >= 50 && std::abs (sum / count - target) < 3.0) // at least 0.5 s of speech
                caught = r.time[i] - 34.0;
        }
        check (caught < 6.0, "back within 3 dB of the target " + num (caught) + " s after the +20 dB jump");
    }

    // The speaker slowly gets 10 dB quieter over 30 s.
    {
        auto x = scaledTo (speechB, fs, -14.0);
        for (size_t i = 0; i < x.size(); ++i)
            x[i] *= (float) std::pow (10.0, -10.0 * (double) i / (double) x.size() / 20.0);
        addInto (x, noise (x.size(), fs, -70.0, 13));
        const auto r = runMono (std::move (x), fs);
        const double out = r.outputLufs (5.0);
        check (std::abs (out - target) < 2.0, "speaker fading by 10 dB is followed: " + num (out) + " LUFS");
    }

    // A 1.5 s shout 12 dB louder than normal speech barely moves the gain.
    {
        auto x = scaledTo (concat ({ speechA, speechB }), fs, -26.0);
        for (auto i = (size_t) (20.0 * fs); i < (size_t) (21.5 * fs); ++i)
            x[i] *= (float) std::pow (10.0, 12.0 / 20.0);
        addInto (x, noise (x.size(), fs, -70.0, 17));
        const auto r = runMono (std::move (x), fs);
        const double dip = r.meanGain (18.0, 20.0) - r.minGain (21.5, 30.0);
        check (dip < 2.0, "a 12 dB louder shout lowers the gain by only " + num (dip) + " dB");
    }

    // Noisy room: noise only 22 dB below the voice.
    {
        auto x = concat ({ scaledTo (speechA, fs, -30.0), silence (5.0, fs), scaledTo (speechB, fs, -30.0) });
        addInto (x, noise (x.size(), fs, -52.0, 19));
        const auto r = runMono (std::move (x), fs);
        const double swing = r.gainSwing (30.5, 35.0);
        const double out = r.outputLufs (40.0);
        check (swing < 0.5, "noisy room: gain holds in the pause (moved " + num (swing, 2) + " dB)");
        check (std::abs (out - target) < 1.5, "noisy room: speech comes out at " + num (out) + " LUFS");
    }

    // Max Boost is a hard limit.
    {
        mlv::LevelerParams p;
        p.maxBoostDb = 12.0f;
        const auto r = runMono (scaledTo (speechA, fs, -45.0), fs, p);
        const double highest = r.maxGain (0.0, 1.0e9);
        check (highest <= 12.01, "Max Boost +12 dB: gain never above " + num (highest, 2) + " dB");
    }

    // Freeze keeps the gain where it is (0 dB from the start here).
    {
        mlv::LevelerParams p;
        p.freeze = true;
        const auto x = scaledTo (speechA, fs, -35.0);
        const auto r = runMono (x, fs, p);
        check (r.audio[0] == x, "Freeze: the gain does not move");
    }

    // A mic on one side of a stereo input behaves like mono.
    {
        auto mono = scaledTo (speechA, fs, -30.0);
        addInto (mono, noise (mono.size(), fs, -70.0, 23));
        const auto a = runMono (mono, fs);
        const auto b = run (Channels { mono, Signal (mono.size(), 0.0f) }, fs);
        double diff = 0.0;
        for (size_t i = 0; i < a.gainDb.size(); ++i)
            diff = std::max (diff, std::abs (a.gainDb[i] - b.gainDb[i]));
        check (diff < 0.01, "mono on one stereo channel: same gain as mono (max difference " + num (diff, 4) + " dB)");
    }

    // The same at 44.1 and 96 kHz.
    {
        const double at48 = runMono (scaledTo (speechA, fs, -32.0), fs).outputLufs (5.0);

        for (double rate : { 44100.0, 96000.0 })
        {
            const auto r = runMono (scaledTo (makeSpeech (rate, 30.0, 1), rate, -32.0), rate);
            const double out = r.outputLufs (5.0);
            check (std::abs (out - at48) < 0.5, num (rate / 1000.0, 1) + " kHz: " + num (out, 2) + " LUFS (48 kHz: " + num (at48, 2) + ")");
        }
    }

    // The host's block size does not matter.
    {
        const auto x = scaledTo (speechA, fs, -30.0);
        const auto a = runMono (x, fs, {}, 1);
        const auto b = runMono (x, fs, {}, 4096);
        check (a.audio[0] == b.audio[0], "block size 1 and 4096 give identical output");
    }

    // Digital silence stays silent.
    {
        const auto r = runMono (silence (5.0, fs), fs);
        bool silent = true;
        for (float v : r.audio[0])
            silent = silent && v == 0.0f;
        check (silent && std::isfinite (r.gainDb.back()), "silence in, silence out");
    }
}

//==============================================================================
juce::AudioProcessorParameter* findParam (juce::AudioProcessor& p, const juce::String& name)
{
    for (auto* param : p.getParameters())
        if (param->getName (64) == name)
            return param;
    return nullptr;
}

void hostTests (const juce::File& pluginFile)
{
    constexpr double fs = 48000.0;
    constexpr int blockSize = 512;

    juce::AudioPluginFormatManager formats;
    formats.addFormat (std::make_unique<juce::VST3PluginFormat>());

    juce::OwnedArray<juce::PluginDescription> types;
    formats.getFormat (0)->findAllTypesForFile (types, pluginFile.getFullPathName());
    check (types.size() == 1, "VST3 scanned: " + (types.isEmpty() ? juce::String ("nothing found in " + pluginFile.getFullPathName())
                                                                   : types[0]->name + " by " + types[0]->manufacturerName
                                                                         + ", " + types[0]->category + ", version " + types[0]->version));
    if (types.isEmpty())
        return;

    juce::String error;
    auto plugin = formats.createPluginInstance (*types[0], fs, blockSize, error);
    check (plugin != nullptr, "VST3 loads" + (error.isNotEmpty() ? " (" + error + ")" : juce::String()));
    if (plugin == nullptr)
        return;

    juce::StringArray names;
    for (auto* p : plugin->getParameters())
        names.add (p->getName (64) + " = " + p->getCurrentValueAsText());

    bool allThere = true;
    for (auto* name : { "Target Level", "Response", "Max Boost", "Max Cut", "Speech Gate", "Freeze" })
        allThere = allThere && findParam (*plugin, name) != nullptr;
    check (allThere, "parameters: " + names.joinIntoString (", "));

    auto layout = plugin->getBusesLayout();
    layout.inputBuses.getReference (0) = juce::AudioChannelSet::mono();
    layout.outputBuses.getReference (0) = juce::AudioChannelSet::mono();
    check (plugin->checkBusesLayoutSupported (layout), "mono in/out supported");
    layout.inputBuses.getReference (0) = juce::AudioChannelSet::stereo();
    layout.outputBuses.getReference (0) = juce::AudioChannelSet::stereo();
    check (plugin->setBusesLayout (layout), "stereo in/out supported");
    check (plugin->getLatencySamples() == 0, "zero latency");

    // The same audio through the VST3 and through the DSP core directly.
    auto mono = scaledTo (makeSpeech (fs, 20.0, 5), fs, -32.0);
    addInto (mono, noise (mono.size(), fs, -72.0, 29));
    const int length = (int) mono.size();

    juce::AudioBuffer<float> viaPlugin (2, length);
    viaPlugin.copyFrom (0, 0, mono.data(), length);
    viaPlugin.copyFrom (1, 0, mono.data(), length);

    plugin->prepareToPlay (fs, blockSize);
    juce::MidiBuffer midi;
    for (int start = 0; start < length; start += blockSize)
    {
        juce::AudioBuffer<float> block (viaPlugin.getArrayOfWritePointers(), 2, start, juce::jmin (blockSize, length - start));
        plugin->processBlock (block, midi);
    }
    plugin->releaseResources();

    const auto direct = run (Channels { mono, mono }, fs, {}, blockSize);

    float maxDiff = 0.0f;
    for (int ch = 0; ch < 2; ++ch)
        for (int i = 0; i < length; ++i)
            maxDiff = juce::jmax (maxDiff, std::abs (viaPlugin.getSample (ch, i) - direct.audio[(size_t) ch][(size_t) i]));

    const Signal outLeft (viaPlugin.getReadPointer (0), viaPlugin.getReadPointer (0) + length);
    const double out = integratedLufs (outLeft, fs, 5.0);
    check (maxDiff < 1.0e-4f, "VST3 output matches the DSP core (max difference " + juce::String (maxDiff, 7) + ")");
    check (std::abs (out - target) < 1.0, "VST3 levels -32 LUFS speech to " + num (out) + " LUFS");

    // Saved state comes back in a fresh instance.
    if (auto* param = findParam (*plugin, "Target Level"))
    {
        param->setValueNotifyingHost (param->getValueForText ("-16"));
        juce::MemoryBlock state;
        plugin->getStateInformation (state);

        auto second = formats.createPluginInstance (*types[0], fs, blockSize, error);
        if (second != nullptr)
            second->setStateInformation (state.getData(), (int) state.getSize());

        auto* restored = second != nullptr ? findParam (*second, "Target Level") : nullptr;
        check (restored != nullptr && restored->getCurrentValueAsText() == param->getCurrentValueAsText(),
               "state restored: Target Level = " + (restored != nullptr ? restored->getCurrentValueAsText() : juce::String ("?")));
    }

    check (plugin->hasEditor(), "has a plugin window");
}

void editorTest()
{
    MicLevelerProcessor processor;
    processor.prepareToPlay (48000.0, 512);
    std::unique_ptr<juce::AudioProcessorEditor> editor (processor.createEditor());
    const auto image = editor->createComponentSnapshot (editor->getLocalBounds(), true, 1.0f);
    check (image.isValid() && image.getWidth() > 400, "plugin window opens and draws (" + juce::String (image.getWidth()) + " x " + juce::String (image.getHeight()) + ")");
}

int selftest (const juce::File& pluginFile)
{
    dspTests();
    editorTest();

    if (pluginFile != juce::File())
        hostTests (pluginFile);
    else
        std::cout << "(no plugin given, hosting tests skipped)" << std::endl;

    std::cout << std::endl << (checks - failures) << "/" << checks << " checks passed" << std::endl;
    return failures == 0 ? 0 : 1;
}

//==============================================================================
juce::File fileArg (const juce::String& path)
{
    return juce::File::getCurrentWorkingDirectory().getChildFile (path);
}

std::unique_ptr<juce::AudioFormatReader> openWav (const juce::File& file)
{
    juce::AudioFormatManager formats;
    formats.registerBasicFormats();
    return std::unique_ptr<juce::AudioFormatReader> (formats.createReaderFor (file));
}

int process (const juce::StringArray& args)
{
    if (args.size() < 4)
        return 2;

    auto reader = openWav (fileArg (args[1]));
    if (reader == nullptr)
    {
        std::cerr << "could not read " << args[1] << std::endl;
        return 1;
    }

    const double fs = reader->sampleRate;
    const int channels = (int) reader->numChannels;
    const int length = (int) reader->lengthInSamples;
    juce::AudioBuffer<float> audio (channels, length);
    reader->read (&audio, 0, length, 0, true, true);

    mlv::LevelerParams p;
    if (args.size() > 4) p.targetLufs      = args[4].getFloatValue();
    if (args.size() > 5) p.responseSeconds = args[5].getFloatValue();
    if (args.size() > 6) p.maxBoostDb      = args[6].getFloatValue();
    if (args.size() > 7) p.maxCutDb        = args[7].getFloatValue();
    if (args.size() > 8) p.gateLufs        = args[8].getFloatValue();
    const int blockSize = args.size() > 9 ? juce::jmax (1, args[9].getIntValue()) : 480;

    mlv::LevelerCore core;
    core.prepare (fs);
    core.setParams (p);

    juce::String log ("time,momentary,gain_db,speech_level,noise_floor,speech,learned\n");
    for (int start = 0; start < length; start += blockSize)
    {
        const int n = juce::jmin (blockSize, length - start);
        juce::AudioBuffer<float> block (audio.getArrayOfWritePointers(), channels, start, n);
        core.process (block.getArrayOfWritePointers(), channels, n);

        log << juce::String ((double) (start + n) / fs, 6) << ',' << core.getMomentaryLufs() << ',' << core.getGainDb() << ','
            << core.getSpeechLevelLufs() << ',' << core.getNoiseFloorLufs() << ',' << (core.isSpeechActive() ? 1 : 0) << ','
            << (core.hasLearned() ? 1 : 0) << '\n';
    }

    const auto outFile = fileArg (args[2]);
    outFile.deleteFile();
    std::unique_ptr<juce::OutputStream> stream = std::make_unique<juce::FileOutputStream> (outFile);
    juce::WavAudioFormat wav;
    auto writer = wav.createWriterFor (stream, juce::AudioFormatWriterOptions{}
                                                   .withSampleRate (fs)
                                                   .withNumChannels (channels)
                                                   .withBitsPerSample (32)
                                                   .withSampleFormat (juce::AudioFormatWriterOptions::SampleFormat::floatingPoint));
    if (writer == nullptr || ! writer->writeFromAudioSampleBuffer (audio, 0, length))
    {
        std::cerr << "could not write " << args[2] << std::endl;
        return 1;
    }
    writer.reset();

    if (! fileArg (args[3]).replaceWithText (log))
    {
        std::cerr << "could not write " << args[3] << std::endl;
        return 1;
    }

    return 0;
}

int screenshot (const juce::StringArray& args)
{
    if (args.size() < 3)
        return 2;

    auto reader = openWav (fileArg (args[1]));
    if (reader == nullptr)
    {
        std::cerr << "could not read " << args[1] << std::endl;
        return 1;
    }

    const double fs = reader->sampleRate;
    const int length = (int) reader->lengthInSamples;
    juce::AudioBuffer<float> source (2, length);
    reader->read (&source, 0, length, 0, true, true);
    if (reader->numChannels == 1)
        source.copyFrom (1, 0, source, 0, 0, length);

    MicLevelerProcessor processor;
    const int chunk = (int) (fs / 30.0); // one frame of the window's 30 Hz display
    processor.prepareToPlay (fs, chunk);
    std::unique_ptr<juce::AudioProcessorEditor> editor (processor.createEditor());

    juce::MidiBuffer midi;
    const int liveFrom = juce::jmax (0, length - (int) (11.0 * fs));

    for (int start = 0; start < length; start += chunk)
    {
        const int n = juce::jmin (chunk, length - start);
        juce::AudioBuffer<float> block (2, n);
        for (int ch = 0; ch < 2; ++ch)
            block.copyFrom (ch, 0, source, ch, start, n);
        processor.processBlock (block, midi);

        if (start >= liveFrom) // let the window's timer see the last ~11 s
            juce::MessageManager::getInstance()->runDispatchLoopUntil (33);
    }

    const auto image = editor->createComponentSnapshot (editor->getLocalBounds(), true, 1.0f);
    const auto pngFile = fileArg (args[2]);
    pngFile.deleteFile();
    juce::FileOutputStream out (pngFile);
    juce::PNGImageFormat png;

    if (! out.openedOk() || ! png.writeImageToStream (image, out))
    {
        std::cerr << "could not write " << args[2] << std::endl;
        return 1;
    }

    return 0;
}
} // namespace

int main (int argc, char* argv[])
{
    juce::ScopedJuceInitialiser_GUI juceInit;
    juce::FloatVectorOperations::disableDenormalisedNumberSupport();

    juce::StringArray args;
    for (int i = 1; i < argc; ++i)
        args.add (juce::String::fromUTF8 (argv[i]));

    const auto command = args.isEmpty() ? juce::String() : args[0];

    if (command == "selftest")
        return selftest (args.size() > 1 ? fileArg (args[1]) : juce::File());

    if (command == "process")
    {
        const int result = process (args);
        if (result != 2)
            return result;
    }

    if (command == "screenshot")
    {
        const int result = screenshot (args);
        if (result != 2)
            return result;
    }

    std::cerr << "usage:\n"
                 "  MicLevelerTest selftest [plugin.vst3]\n"
                 "  MicLevelerTest process <in.wav> <out.wav> <log.csv> [target response maxBoost maxCut gate blockSize]\n"
                 "  MicLevelerTest screenshot <in.wav> <out.png>\n";
    return 2;
}
