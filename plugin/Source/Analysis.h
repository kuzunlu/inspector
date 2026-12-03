#pragma once

#include <vector>

// Measuring helpers, shared by the live view and (later) the offline measurements. No GUI here.
namespace analysis
{
struct Spectrum
{
    double binHz = 0.0;
    // Per bin: a sine that falls exactly on the bin reads its own amplitude (1 = a full-scale sine = 0 dBFS).
    std::vector<float> amplitude;
    // The window's equivalent noise bandwidth in bins: how many bins of power one sine spreads over (2.0 here).
    double noiseBandwidthBins = 1.0;
};

// Blackman-Harris window (leakage 92 dB down, so quiet harmonics next to a loud one show), then an FFT.
// n must be a power of two, at least 256.
Spectrum spectrum (const float* x, int n, double sampleRate);

// The amplitude of a sine at this frequency: the power of the bins around it added up, divided by the window's
// noise bandwidth. (The highest bin alone depends on where the sine falls between two bins: up to 0.8 dB off.)
double sineAmplitude (const Spectrum& s, double hz);

// A sine's harmonics in an output spectrum (all levels in dB against its fundamental). THD: H2 to H9 (those up to
// topHz). THD+N: everything but the fundamental (its 11 bins) from 20 Hz to topHz, so noise and aliasing too.
// Mirrored: harmonics above half the sample rate fold back down ("reflect off" it), landing between the harmonics
// when the plugin aliases; orders up to 60, those at least 6 bins from every harmonic, the loudest 12.
struct Harmonics
{
    double fundamental = 0.0;  // amplitude of the tone itself
    std::vector<int> orders;   // 2, 3, ... up to 9 and topHz
    std::vector<double> db;
    double thdPercent = 0.0, thdnPercent = 0.0;

    struct Mirrored
    {
        int order = 0;
        double hz = 0.0, db = 0.0;
    };

    std::vector<Mirrored> mirrored;  // loudest first
};

Harmonics harmonics (const Spectrum& s, double hz, double topHz);

double peak (const float* x, int n);
double rms (const float* x, int n);

// 20 log10, with a floor so silence gives a number and not -inf.
double toDb (double value);
} // namespace analysis
