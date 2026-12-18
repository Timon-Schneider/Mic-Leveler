// Mic Leveler - speech-aware automatic gain control (AGC) core.
// Copyright (C) 2026 the Mic Leveler authors
// SPDX-License-Identifier: AGPL-3.0-only
//
// This file has no JUCE dependency so it can be unit-tested on its own.
//
// How it works (all in the side-chain; the audio itself only gets a smooth gain):
//   1. Loudness is measured like a loudness meter: ITU-R BS.1770 K-weighting,
//      400 ms "momentary" window, updated every 25 ms (one "hop").
//   2. Each hop is classified as speech or not. A hop counts as speech only if
//        - it is above the absolute gate (default -60 LUFS),
//        - it is at least 10 dB above the tracked background-noise floor, and
//        - it is no more than 20 dB below the recent loudest moments
//          (keeps breaths, lip noise and room tails out).
//   3. Only speech hops update the running estimate of your speaking level.
//      In pauses the estimate (and so the gain) simply holds: the leveler
//      never turns up room noise while you are silent.
//   4. Gain = target - speaking level, limited to the max boost / max cut range,
//      then smoothed and ramped sample by sample, so there are no clicks.
//
// The speaking-level estimate starts as a running mean of the first speech it
// hears (so it settles within a second or two), then becomes an exponential
// average (in dB) with the "Response" time constant.
//
// Robustness:
//   - Readings more than 8 dB away from your normal level are ignored at first,
//     so short outbursts (a laugh, a cough, bumping the mic) barely move the gain.
//   - If the level stays more than 8 dB off for 1.5 s of speech, it is a real
//     change (interface knob turned, you moved away from the mic), so the
//     estimate catches up quickly (1 s time constant) until it is within 3 dB.
//   - Averaging in dB reads a bit lower than a loudness meter, which averages
//     power. The difference depends on how dynamic your voice is, so the
//     spread of your levels is tracked and the estimate is corrected for it
//     (log-normal model: power mean = dB mean + 0.115 * variance). That way
//     "-20 LUFS target" means a loudness meter reads about -20 LUFS.

#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <vector>

namespace mlv
{

struct Biquad
{
    double b0 = 1.0, b1 = 0.0, b2 = 0.0, a1 = 0.0, a2 = 0.0;
    double z1 = 0.0, z2 = 0.0;

    inline double process (double x) noexcept
    {
        const double y = b0 * x + z1;
        z1 = b1 * x - a1 * y + z2;
        z2 = b2 * x - a2 * y;
        return y;
    }

    void reset() noexcept { z1 = z2 = 0.0; }
};

// K-weighting filter pair from ITU-R BS.1770, computed for any sample rate
// (same formulas as libebur128).
inline void makeKWeighting (double sampleRate, Biquad& shelf, Biquad& highPass)
{
    constexpr double pi = 3.14159265358979323846;

    {
        const double f0 = 1681.974450955533;
        const double gainDb = 3.999843853973347;
        const double q = 0.7071752369554196;
        const double k = std::tan (pi * f0 / sampleRate);
        const double vh = std::pow (10.0, gainDb / 20.0);
        const double vb = std::pow (vh, 0.4996667741545416);
        const double a0 = 1.0 + k / q + k * k;

        shelf.b0 = (vh + vb * k / q + k * k) / a0;
        shelf.b1 = 2.0 * (k * k - vh) / a0;
        shelf.b2 = (vh - vb * k / q + k * k) / a0;
        shelf.a1 = 2.0 * (k * k - 1.0) / a0;
        shelf.a2 = (1.0 - k / q + k * k) / a0;
    }

    {
        const double f0 = 38.13547087602444;
        const double q = 0.5003270373238773;
        const double k = std::tan (pi * f0 / sampleRate);
        const double a0 = 1.0 + k / q + k * k;

        highPass.b0 = 1.0;
        highPass.b1 = -2.0;
        highPass.b2 = 1.0;
        highPass.a1 = 2.0 * (k * k - 1.0) / a0;
        highPass.a2 = (1.0 - k / q + k * k) / a0;
    }
}

struct LevelerParams
{
    float targetLufs = -20.0f;     // speaking level to aim for
    float responseSeconds = 3.0f;  // how quickly the gain follows (seconds of speech)
    float maxBoostDb = 24.0f;      // most it will ever turn you up
    float maxCutDb = 18.0f;        // most it will ever turn you down
    float gateLufs = -60.0f;       // anything quieter is never treated as speech
    bool freeze = false;           // hold the current gain
};

class LevelerCore
{
public:
    static constexpr int kMaxChannels = 8;
    static constexpr double kHopSeconds = 0.025;
    static constexpr int kWindowHops = 16; // 16 x 25 ms = 400 ms momentary window
    static constexpr double kNoiseMarginDb = 10.0;
    static constexpr double kNoiseFallSeconds = 0.1;
    static constexpr double kNoiseRiseDbPerSecond = 1.5;
    static constexpr double kPeakDecayDbPerSecond = 3.0;
    static constexpr double kRelativeGateDb = 20.0;
    static constexpr double kGainSmoothSeconds = 0.15;
    static constexpr double kWarmupMinSeconds = 0.25;
    static constexpr double kLearnSeconds = 0.5;      // speech needed before the gain moves
    static constexpr double kInitialFloorAboveGateDb = 10.0;
    static constexpr double kOutlierDb = 8.0;
    static constexpr double kShortSeconds = 1.0;
    static constexpr double kSustainSeconds = 1.5;
    static constexpr double kFastSeconds = 1.0;
    static constexpr double kFastExitDb = 3.0;
    static constexpr double kVarianceSeconds = 20.0;
    static constexpr double kMaxVariance = 25.0;      // caps the correction at ~2.9 dB
    static constexpr double kLogNormalFactor = 0.1151292546497023; // ln(10) / 20
    static constexpr double kFloorDb = -120.0;

    void prepare (double newSampleRate)
    {
        sampleRate = newSampleRate > 0.0 ? newSampleRate : 48000.0;
        hopLength = std::max (1, (int) std::lround (kHopSeconds * sampleRate));
        hopSeconds = hopLength / sampleRate;

        for (auto& f : filters)
            makeKWeighting (sampleRate, f.shelf, f.highPass);

        noiseFallCoeff = 1.0 - std::exp (-hopSeconds / kNoiseFallSeconds);
        gainSmoothCoeff = 1.0 - std::exp (-hopSeconds / kGainSmoothSeconds);
        shortCoeff = 1.0 - std::exp (-hopSeconds / kShortSeconds);

        reset();
    }

    // Forget everything, including the gain (used when playback is (re)started).
    void reset()
    {
        for (auto& f : filters)
        {
            f.shelf.reset();
            f.highPass.reset();
        }

        for (auto& ring : windowRing)
            ring.fill (0.0);

        hopSums.fill (0.0);
        ringPos = 0;
        ringFilled = 0;
        hopCount = 0;

        noiseFloorDb = kFloorDb;
        noiseFloorValid = false;
        peakDb = kFloorDb;
        momentaryDb = kFloorDb;

        smoothedGainDb = 0.0;
        gainLinear = 1.0;
        gainStep = 0.0;
        rampTarget = 1.0;

        speechActive = false;
        relearn();
    }

    // Forget the learned speaking level but keep the current gain until new
    // speech arrives (the "Re-learn" button).
    void relearn()
    {
        learned = false;
        speechSeconds = 0.0;
        speechMeanDb = kFloorDb;
        speechVariance = 0.0;
        shortDeviation = 0.0;
        sustainedSeconds = 0.0;
        fastMode = false;
    }

    void setParams (const LevelerParams& p) noexcept { params = p; }

    // In-place processing. All channels get the same gain; loudness is taken
    // from the loudest channel, so a mono mic on one side of a stereo input
    // reads the same as a centred mono signal.
    void process (float* const* channels, int numChannels, int numSamples) noexcept
    {
        const int measured = std::min (numChannels, kMaxChannels);

        for (int i = 0; i < numSamples; ++i)
        {
            for (int c = 0; c < measured; ++c)
            {
                const double y = filters[(size_t) c].highPass.process (filters[(size_t) c].shelf.process ((double) channels[c][i]));
                hopSums[(size_t) c] += y * y;
            }

            gainLinear += gainStep;
            const auto g = (float) gainLinear;

            for (int c = 0; c < numChannels; ++c)
                channels[c][i] *= g;

            if (++hopCount >= hopLength)
                endOfHop (measured);
        }
    }

    double getMomentaryLufs() const noexcept   { return momentaryDb; }
    double getGainDb() const noexcept          { return 20.0 * std::log10 (std::max (gainLinear, 1.0e-9)); }
    double getSpeechLevelLufs() const noexcept { return hasLearned() ? speechLoudnessDb() : kFloorDb; }
    double getNoiseFloorLufs() const noexcept  { return noiseFloorDb; }
    bool isSpeechActive() const noexcept       { return speechActive; }
    bool hasLearned() const noexcept           { return learned && speechSeconds >= kLearnSeconds; }

private:
    struct ChannelFilter
    {
        Biquad shelf, highPass;
    };

    static double powerToLufs (double meanSquare) noexcept
    {
        return meanSquare > 1.0e-13 ? -0.691 + 10.0 * std::log10 (meanSquare) : kFloorDb;
    }

    void endOfHop (int measuredChannels) noexcept
    {
        // 1. Momentary loudness (400 ms) of the loudest channel.
        double loudestMeanSquare = 0.0;

        for (int c = 0; c < measuredChannels; ++c)
        {
            auto& ring = windowRing[(size_t) c];
            ring[(size_t) ringPos] = hopSums[(size_t) c];
            hopSums[(size_t) c] = 0.0;

            double sum = 0.0;
            for (double v : ring)
                sum += v;

            loudestMeanSquare = std::max (loudestMeanSquare, sum / (double) (hopLength * kWindowHops));
        }

        ringPos = (ringPos + 1) % kWindowHops;
        ringFilled = std::min (ringFilled + 1, kWindowHops);
        hopCount = 0;

        momentaryDb = powerToLufs (loudestMeanSquare);

        // 2. Background noise floor: falls quickly, rises slowly. It starts no
        //    higher than 10 dB above the speech gate, so talking right from the
        //    start is not mistaken for background noise.
        if (! noiseFloorValid)
        {
            if (ringFilled == kWindowHops)
            {
                noiseFloorDb = std::min (momentaryDb, (double) params.gateLufs + kInitialFloorAboveGateDb);
                noiseFloorValid = true;
            }
        }
        else if (momentaryDb < noiseFloorDb)
        {
            noiseFloorDb += (momentaryDb - noiseFloorDb) * noiseFallCoeff;
        }
        else
        {
            noiseFloorDb += std::min (momentaryDb - noiseFloorDb, kNoiseRiseDbPerSecond * hopSeconds);
        }

        // 3. Recent loudest moments (decaying peak hold).
        peakDb = std::max (momentaryDb, peakDb - kPeakDecayDbPerSecond * hopSeconds);

        // 4. Is this speech?
        speechActive = noiseFloorValid
                       && momentaryDb > (double) params.gateLufs
                       && momentaryDb > noiseFloorDb + kNoiseMarginDb
                       && momentaryDb > peakDb - kRelativeGateDb;

        // 5. Update the speaking-level estimate from speech only.
        if (speechActive && ! params.freeze)
            updateSpeechLevel();

        // 6. Gain needed to bring the speaking level to the target.
        double desiredGainDb = smoothedGainDb; // hold until we have learned something

        if (hasLearned() && ! params.freeze)
            desiredGainDb = std::clamp ((double) params.targetLufs - speechLoudnessDb(),
                                        -(double) params.maxCutDb, (double) params.maxBoostDb);

        smoothedGainDb += (desiredGainDb - smoothedGainDb) * gainSmoothCoeff;

        // 7. Ramp linearly to the new gain over the next hop.
        gainLinear = rampTarget; // land exactly on the previous target
        rampTarget = std::pow (10.0, smoothedGainDb / 20.0);
        gainStep = (rampTarget - gainLinear) / (double) hopLength;
    }

    void updateSpeechLevel() noexcept
    {
        if (! learned)
        {
            speechMeanDb = momentaryDb;
            speechVariance = 0.0;
            shortDeviation = 0.0;
            learned = true;
            speechSeconds = hopSeconds;
            return;
        }

        const double response = std::max ((double) params.responseSeconds, kWarmupMinSeconds);
        const bool warmingUp = speechSeconds < response;
        const double deviation = momentaryDb - speechMeanDb;

        // Has the level moved far away and stayed there (a real change)?
        shortDeviation += (deviation - shortDeviation) * shortCoeff;

        if (fastMode)
        {
            if (std::abs (shortDeviation) < kFastExitDb)
                fastMode = false;
        }
        else
        {
            sustainedSeconds = std::abs (shortDeviation) > kOutlierDb ? sustainedSeconds + hopSeconds : 0.0;

            if (sustainedSeconds >= kSustainSeconds)
            {
                fastMode = true;
                sustainedSeconds = 0.0;
            }
        }

        speechSeconds += hopSeconds;

        // Short outbursts are ignored (unless still learning or catching up).
        if (! fastMode && ! warmingUp && std::abs (deviation) > kOutlierDb)
            return;

        // Spread of your speaking level (for the loudness correction).
        if (! fastMode)
        {
            const double d = std::clamp (deviation, -kOutlierDb, kOutlierDb);
            const double tauVar = std::clamp (speechSeconds, kWarmupMinSeconds, kVarianceSeconds);
            speechVariance += (d * d - speechVariance) * (1.0 - std::exp (-hopSeconds / tauVar));
        }

        // Mean speaking level in dB.
        double tau = std::clamp (speechSeconds, kWarmupMinSeconds, response);

        if (fastMode)
            tau = std::min (tau, kFastSeconds);

        speechMeanDb += deviation * (1.0 - std::exp (-hopSeconds / tau));
    }

    // Speaking level as a loudness meter would read it.
    double speechLoudnessDb() const noexcept
    {
        return speechMeanDb + kLogNormalFactor * std::min (speechVariance, kMaxVariance);
    }

    LevelerParams params;

    double sampleRate = 48000.0;
    int hopLength = 1200;
    double hopSeconds = 0.025;
    double noiseFallCoeff = 0.0;
    double gainSmoothCoeff = 0.0;
    double shortCoeff = 0.0;

    std::array<ChannelFilter, kMaxChannels> filters;
    std::array<std::array<double, kWindowHops>, kMaxChannels> windowRing {};
    std::array<double, kMaxChannels> hopSums {};
    int ringPos = 0;
    int ringFilled = 0;
    int hopCount = 0;

    double momentaryDb = kFloorDb;
    double noiseFloorDb = kFloorDb;
    bool noiseFloorValid = false;
    double peakDb = kFloorDb;

    bool speechActive = false;
    bool learned = false;
    double speechSeconds = 0.0;
    double speechMeanDb = kFloorDb;
    double speechVariance = 0.0;
    double shortDeviation = 0.0;
    double sustainedSeconds = 0.0;
    bool fastMode = false;

    double smoothedGainDb = 0.0;
    double gainLinear = 1.0;
    double gainStep = 0.0;
    double rampTarget = 1.0;
};

} // namespace mlv
