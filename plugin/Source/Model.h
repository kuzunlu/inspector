#pragma once

#include <functional>
#include <vector>

namespace measure
{
struct Results;
}

// The model: EQ before -> a clipping curve with no memory -> EQ after (a "Wiener-Hammerstein" model; the simplest
// that explains a drive pedal or a preamp). Fitted to the measurements, then compared with them.
namespace model
{
// The clipping curve. Slope 1 at 0 (the EQs hold all the gain); it bends toward +clip x sqrt (asymmetry) above and
// -clip / sqrt (asymmetry) below. How sharp the bend is: x / (1 + |x|^knee)^(1 / knee) for x in clip levels. A knee of
// about 2.7 is tanh; 30 or more is nearly a hard clip.
struct Curve
{
    double clip = 1.0;       // as the peak of a 1 kHz input sine (the EQ before is 0 dB at 1 kHz)
    double asymmetry = 1.0;  // positive clip level against the negative one
    double knee = 2.7;

    double operator() (double x) const;
};

struct Fit
{
    bool found = false;           // false: nothing to fit (no responses or level sweeps)
    std::vector<double> preDb;    // the EQ before (0 dB at 1 kHz), on Results::responseHz
    std::vector<double> postDb;   // the EQ after: the small-signal response without the EQ before
    Curve curve;
    bool clips = false;           // the curve bends by 0.5 dB or more within the measured levels

    // The model where it was measured: the response at each sweep level (as Results::levelResponses), and the
    // fundamental's gain and the THD at each point of each level sweep (as Results::levelSweeps).
    std::vector<std::vector<double>> levelResponsesDb;

    struct Sweep
    {
        std::vector<double> gainDb, thdPercent;
    };

    std::vector<Sweep> levelSweeps;

    // How far off it is (model minus measured). The responses were not used for the fit: they are the real test.
    double responseRmsDb = 0.0, responseWorstDb = 0.0, responseWorstHz = 0.0, responseWorstLevelDb = 0.0;
    double gainRmsDb = 0.0, gainWorstDb = 0.0, gainWorstHz = 0.0, gainWorstInDb = 0.0;
    double thdWorstDb = 0.0, thdWorstHz = 0.0, thdWorstInDb = 0.0;  // where one of them is 0.1% or more
};

// The responses are compared from 30 Hz to here: above it, a loud sweep through a plugin without oversampling
// aliases, and the EQ split is not known.
inline constexpr double errorTopHz = 5000.0;

Fit fit (const measure::Results&);

// What the knee means, in words.
const char* kneeText (double knee);

// The curve's gain for the fundamental of a sine of peak u (its "describing function"), dB.
double fundamentalDb (const Curve&, double u);

// The downhill simplex search (Nelder and Mead) for the numbers that make `cost` smallest, from `start`, with a
// first step of `step` in each number. It stops when its corners cost the same to within 1e-6.
std::vector<double> nelderMead (const std::vector<double>& start, const std::vector<double>& step,
                                const std::function<double (const std::vector<double>&)>& cost, int iterations);
} // namespace model
