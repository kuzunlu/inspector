#pragma once

#include "Measure.h"

#include <juce_core/juce_core.h>

#include <vector>

// The model as a preset for custom-amp (the user's own amp plugin, a separate project), to A/B the model against the
// measured plugin: an eq block (the EQ before, fitted with custom-amp's filter bands: it runs before the clipping,
// where custom-amp allows no IR) -> a gain block (the curve) -> an ir block (the EQ after, as a minimum-phase impulse
// response in a WAV file next to the preset). auto_level is off, so the levels stay the measured plugin's.
namespace customamp
{
// One of custom-amp's filter bands. kind: highpass1, lowpass1, highpass, lowpass, lowshelf, highshelf or peak.
struct Band
{
    juce::String kind;
    double freq = 1000.0, q = 0.707, gainDb = 0.0;  // q: only highpass, lowpass and peak write it (shelves use 0.707)
};

// A band's gain at hz, dB. The analog filter that custom-amp's digital one copies: custom-amp runs it oversampled (8x
// at 48 kHz), where the two agree to within about 0.01 dB below 5 kHz.
double bandDb (const Band&, double hz);

struct Preset
{
    std::vector<Band> bands;
    double eqLevelDb = 0.0;
    double fitRmsDb = 0.0;       // the bands against the EQ before, fitFromHz to fitToHz

    double driveDb = 0.0;
    bool hard = false;           // curve "hard" (exactly a hard clip); otherwise "custom"
    double top = 1.0, bottom = 1.0, softness = 0.0;
    bool kneeCapped = false;     // custom-amp's curve can not bend harder than knee 8 (softness 0)

    std::vector<double> postDb;  // what the IR must do, on Results::responseHz, dB (with the drive taken back off)
};

// The EQ before, as bands: from 100 Hz to 3 kHz, where Measure's EQ split can be trusted (below, even the loudest
// sweep may not clip hard enough, and the split goes flat; above, aliasing).
inline constexpr double fitFromHz = 100.0, fitToHz = 3000.0;

Preset make (const measure::Results&);

// The EQ before as the preset plays it: the bands and the eq block's level, dB.
double preDb (const Preset&, double hz);

// Writes the preset and its IR into folder. Returns an error, or nothing.
juce::String save (const measure::Results&, const juce::File& folder);

inline const char* presetFileName = "custom-amp preset.json";
inline const char* irFileName = "custom-amp eq after.wav";
inline constexpr int irLength = 16384;  // samples, at the measuring rate; the last 2048 fade out
} // namespace customamp
