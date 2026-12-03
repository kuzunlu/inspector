#include "Report.h"

#include "CustomAmp.h"
#include "ResultsView.h"

#include <juce_graphics/juce_graphics.h>

namespace report
{
namespace
{
juce::String number (double value)
{
    return juce::String (value, 6);
}

// Draws one graph at 900 x 450 and saves it as a PNG.
bool savePicture (const juce::File& file, const std::function<void (Plot&)>& fill)
{
    Plot plot;
    plot.setSize (900, 450);
    fill (plot);
    const auto image = plot.createComponentSnapshot (plot.getLocalBounds(), false, 1.0f);

    file.deleteFile();
    juce::FileOutputStream stream (file);
    return stream.openedOk() && juce::PNGImageFormat().writeImageToStream (image, stream);
}
} // namespace

juce::File defaultParent()
{
    return juce::File::getSpecialLocation (juce::File::userDocumentsDirectory).getChildFile ("Inspector reports");
}

juce::File newFolder (const measure::Results& results)
{
    const auto name = juce::File::createLegalFileName (results.pluginName + " " + results.when.formatted ("%Y-%m-%d %H-%M-%S"));
    return defaultParent().getNonexistentChildFile (name, {}, false);
}

juce::String save (const measure::Results& r, const juce::File& folder)
{
    if (r.error.isNotEmpty() || r.cancelled)
        return "Nothing to save: the last measuring did not finish";

    if (! folder.createDirectory())
        return "Can not make the folder " + folder.getFullPathName();

    juce::String text;
    text << "Inspector " << INSPECTOR_VERSION << " report, " << r.when.toString (true, true) << "\n"
         << "For your own learning only: do not publish measured models of paid plugins.\n\n"
         << r.summary();

    juce::String response ("hz,db\n");

    for (size_t i = 0; i < r.responseHz.size(); ++i)
        response << number (r.responseHz[i]) << "," << number (r.responseDb[i]) << "\n";

    juce::String noise ("hz,sweep_db");

    for (const auto& n : r.noiseResponses)
        noise << ",noise_db_at_" << juce::roundToInt (n.levelDb) << "_dbfs,coherence_at_" << juce::roundToInt (n.levelDb) << "_dbfs";

    noise << "\n";

    for (size_t i = 0; i < r.responseHz.size(); ++i)
    {
        noise << number (r.responseHz[i]) << "," << number (r.responseDb[i]);

        for (const auto& n : r.noiseResponses)
            noise << "," << number (n.db[i]) << "," << number (n.coherence[i]);

        noise << "\n";
    }

    juce::String phase ("hz,phase_deg,group_delay_ms\n");

    for (size_t i = 0; i < r.responseHz.size() && i < r.phaseDeg.size(); ++i)
        phase << number (r.responseHz[i]) << "," << number (r.phaseDeg[i]) << "," << number (r.groupDelayMs[i]) << "\n";

    juce::String stereo ("hz,left_db,right_db,mid_db,side_db\n");

    for (size_t i = 0; i < r.responseHz.size() && i < r.rightDb.size(); ++i)
        stereo << number (r.responseHz[i]) << "," << number (r.responseDb[i]) << "," << number (r.rightDb[i]) << ","
               << number (r.midDb[i]) << "," << number (r.sideDb[i]) << "\n";

    juce::String cpu ("block_size,median_us,worst_us,median_percent,worst_percent\n");

    for (const auto& c : r.performance)
        cpu << c.blockSize << "," << number (c.medianUs) << "," << number (c.worstUs) << "," << number (c.percent) << ","
            << number (c.worstPercent) << "\n";

    juce::String impulse ("ms,value\n");

    for (size_t i = 0; i < r.impulseMs.size(); ++i)
        impulse << number (r.impulseMs[i]) << "," << number (r.impulse[i]) << "\n";

    juce::String byLevel ("hz");

    for (const auto& level : r.levelResponses)
        byLevel << ",db_at_" << juce::roundToInt (level.levelDb) << "_dbfs";

    byLevel << ",eq_before_db,eq_after_db\n";  // the EQ split: a guess, empty when it can not be told

    for (size_t i = 0; i < r.responseHz.size(); ++i)
    {
        byLevel << number (r.responseHz[i]);

        for (const auto& level : r.levelResponses)
            byLevel << "," << number (level.db[i]);

        if (r.hasEqBeforeClipping())
            byLevel << "," << number (r.preEqDb[i]) << "," << number (r.postEqDb[i]) << "\n";
        else
            byLevel << ",,\n";
    }

    juce::String levels ("hz,in_dbfs,out_dbfs,gain_db,thd_percent,even_odd_db,h2_db,h3_db,h4_db,h5_db,h6_db,h7_db,h8_db,h9_db\n");

    for (const auto& sweep : r.levelSweeps)
    {
        for (const auto& p : sweep.points)
        {
            levels << number (sweep.hz) << "," << number (p.inDb) << "," << number (p.outDb) << "," << number (p.gainDb) << ","
                   << number (p.thdPercent) << "," << number (p.evenOddDb);

            for (size_t k = 0; k < 8; ++k)
                levels << "," << (k < p.harmonicsDb.size() ? number (p.harmonicsDb[k]) : juce::String());  // empty: above 20 kHz

            levels << "\n";
        }
    }

    const auto trackCsv = [] (const juce::String& header, const measure::Results::Track& t)
    {
        auto text = header + "\n";

        for (size_t i = 0; i < t.seconds.size(); ++i)
            text << number (t.seconds[i]) << "," << number (t.db[i]) << "\n";

        return text;
    };

    juce::String byFrequency ("sweep_dbfs,harmonic,input_hz,db_against_fundamental\n");

    for (const auto& h : r.harmonicResponses)
        for (size_t o = 0; o < h.orders.size(); ++o)
        {
            const auto& line = h.orders[o];

            for (size_t i = 0; i < line.hz.size(); ++i)
                byFrequency << number (h.levelDb) << "," << (int) o + 2 << "," << number (line.hz[i]) << "," << number (line.db[i]) << "\n";
        }

    juce::String thdByFrequency ("sweep_dbfs,input_hz,thd_percent\n");

    for (const auto& h : r.harmonicResponses)
        for (size_t i = 0; i < h.thd.hz.size(); ++i)
            thdByFrequency << number (h.levelDb) << "," << number (h.thd.hz[i]) << "," << number (100.0 * std::pow (10.0, h.thd.db[i] / 20.0)) << "\n";

    juce::String intermod ("level_dbfs,imd_percent,f2_minus_f1_db,2f1_minus_f2_db,2f2_minus_f1_db\n");

    for (const auto& im : r.intermod)
        intermod << number (im.levelDb) << "," << number (im.imdPercent) << "," << number (im.differenceDb) << ","
                 << number (im.lowDb) << "," << number (im.highDb) << "\n";

    juce::String smpte ("level_dbfs,imd_percent\n");

    for (const auto& m : r.smpte)
        smpte << number (m.levelDb) << "," << number (m.imdPercent) << "\n";

    juce::String aliasing ("in_hz,not_harmonics_db\n");

    for (size_t i = 0; i < r.aliasingSweep.inHz.size(); ++i)
        aliasing << number (r.aliasingSweep.inHz[i]) << "," << number (r.aliasingSweep.notHarmonicsDb[i]) << "\n";

    juce::String gate ("in_dbfs,gain_db\n");

    for (size_t i = 0; i < r.gateLevelsDb.size(); ++i)
        gate << number (r.gateLevelsDb[i]) << "," << number (r.gateGainDb[i]) << "\n";

    juce::String curve ("in,out\n");

    for (size_t i = 0; i < r.curveIn.size(); ++i)
        curve << number (r.curveIn[i]) << "," << number (r.curveOut[i]) << "\n";

    // The model: its EQs and its response at each sweep level; its gain and THD on the level sweeps; its curve.
    const auto& m = r.model;
    juce::String modelCsv ("hz,eq_before_db,eq_after_db");

    for (const auto& level : r.levelResponses)
        modelCsv << ",model_db_at_" << juce::roundToInt (level.levelDb) << "_dbfs";

    modelCsv << "\n";

    for (size_t i = 0; i < m.preDb.size() && i < m.postDb.size(); ++i)
    {
        modelCsv << number (r.responseHz[i]) << "," << number (m.preDb[i]) << "," << number (m.postDb[i]);

        for (const auto& db : m.levelResponsesDb)
            modelCsv << "," << number (db[i]);

        modelCsv << "\n";
    }

    juce::String modelLevels ("hz,in_dbfs,model_gain_db,model_thd_percent\n");

    for (size_t i = 0; i < r.levelSweeps.size() && i < m.levelSweeps.size(); ++i)
        for (size_t k = 0; k < r.levelSweeps[i].points.size() && k < m.levelSweeps[i].gainDb.size(); ++k)
            modelLevels << number (r.levelSweeps[i].hz) << "," << number (r.levelSweeps[i].points[k].inDb) << ","
                        << number (m.levelSweeps[i].gainDb[k]) << "," << number (m.levelSweeps[i].thdPercent[k]) << "\n";

    juce::String modelCurve ("in,out\n");

    for (int i = 0; i <= 400; ++i)
    {
        const auto x = 4.0 * m.curve.clip * (i / 200.0 - 1.0);
        modelCurve << number (x) << "," << number (m.curve (x)) << "\n";
    }

    auto ok = folder.getChildFile ("report.txt").replaceWithText (text)
           && folder.getChildFile ("response.csv").replaceWithText (response)
           && folder.getChildFile ("response by level.csv").replaceWithText (byLevel)
           && folder.getChildFile ("phase.csv").replaceWithText (phase)
           && folder.getChildFile ("noise response.csv").replaceWithText (noise)
           && folder.getChildFile ("impulse.csv").replaceWithText (impulse)
           && folder.getChildFile ("stereo.csv").replaceWithText (stereo)
           && folder.getChildFile ("cpu.csv").replaceWithText (cpu)
           && folder.getChildFile ("levels.csv").replaceWithText (levels)
           && folder.getChildFile ("curve.csv").replaceWithText (curve)
           && folder.getChildFile ("steps.csv").replaceWithText (trackCsv ("seconds,gain_db", r.steps))
           && folder.getChildFile ("after loud.csv").replaceWithText (trackCsv ("seconds_after_loud,change_db", r.afterLoud))
           && folder.getChildFile ("gate.csv").replaceWithText (gate)
           && folder.getChildFile ("harmonics by frequency.csv").replaceWithText (byFrequency)
           && folder.getChildFile ("thd by frequency.csv").replaceWithText (thdByFrequency)
           && folder.getChildFile ("intermod.csv").replaceWithText (intermod)
           && folder.getChildFile ("aliasing sweep.csv").replaceWithText (aliasing)
           && folder.getChildFile ("smpte imd.csv").replaceWithText (smpte)
           && folder.getChildFile ("model.csv").replaceWithText (modelCsv)
           && folder.getChildFile ("model levels.csv").replaceWithText (modelLevels)
           && folder.getChildFile ("model curve.csv").replaceWithText (modelCurve);

    ok = ok && savePicture (folder.getChildFile ("response.png"), [&r] (Plot& p) { plots::response (p, r); })
            && savePicture (folder.getChildFile ("response by level.png"), [&r] (Plot& p) { plots::levels (p, r); })
            && savePicture (folder.getChildFile ("phase.png"), [&r] (Plot& p) { plots::phase (p, r); })
            && savePicture (folder.getChildFile ("noise response 0 dBFS.png"), [&r] (Plot& p) { plots::noiseResponse (p, r, 1); })
            && savePicture (folder.getChildFile ("coherence.png"), [&r] (Plot& p) { plots::coherence (p, r); })
            && savePicture (folder.getChildFile ("group delay.png"), [&r] (Plot& p) { plots::groupDelay (p, r); })
            && savePicture (folder.getChildFile ("impulse.png"), [&r] (Plot& p) { plots::impulse (p, r); })
            && savePicture (folder.getChildFile ("stereo left right.png"), [&r] (Plot& p) { plots::stereo (p, r, false); })
            && savePicture (folder.getChildFile ("stereo mid side.png"), [&r] (Plot& p) { plots::stereo (p, r, true); })
            && savePicture (folder.getChildFile ("cpu.png"), [&r] (Plot& p) { plots::cpu (p, r); })
            && savePicture (folder.getChildFile ("eq split.png"), [&r] (Plot& p) { plots::eqSplit (p, r); })
            && savePicture (folder.getChildFile ("gain.png"), [&r] (Plot& p) { plots::gain (p, r); })
            && savePicture (folder.getChildFile ("thd.png"), [&r] (Plot& p) { plots::thd (p, r); })
            && savePicture (folder.getChildFile ("curve.png"), [&r] (Plot& p) { plots::curve (p, r); })
            && savePicture (folder.getChildFile ("steps.png"), [&r] (Plot& p) { plots::steps (p, r); })
            && savePicture (folder.getChildFile ("after loud.png"), [&r] (Plot& p) { plots::afterLoud (p, r); })
            && savePicture (folder.getChildFile ("gate.png"), [&r] (Plot& p) { plots::gate (p, r); })
            && savePicture (folder.getChildFile ("h2 to h7 by frequency.png"), [&r] (Plot& p) { plots::harmonicsByFrequency (p, r, 0.0); })
            && savePicture (folder.getChildFile ("thd by frequency.png"), [&r] (Plot& p) { plots::thdByFrequency (p, r, 0.0); })
            && savePicture (folder.getChildFile ("two tones 0 dBFS.png"), [&r] (Plot& p) { plots::spectrum (p, r, 2); })
            && savePicture (folder.getChildFile ("aliasing.png"), [&r] (Plot& p) { plots::spectrum (p, r, 3); })
            && savePicture (folder.getChildFile ("smpte imd 0 dBFS.png"), [&r] (Plot& p) { plots::spectrum (p, r, 9); })
            && savePicture (folder.getChildFile ("aliasing map.png"), [&r] (Plot& p) { plots::aliasingMap (p, r); })
            && savePicture (folder.getChildFile ("aliasing by frequency.png"), [&r] (Plot& p) { plots::aliasingByFrequency (p, r); })
            && savePicture (folder.getChildFile ("noise.png"), [&r] (Plot& p) { plots::spectrum (p, r, 4); })
            && savePicture (folder.getChildFile ("model curve.png"), [&r] (Plot& p) { plots::modelCurve (p, r); })
            && savePicture (folder.getChildFile ("model response.png"), [&r] (Plot& p) { plots::modelResponse (p, r); })
            && savePicture (folder.getChildFile ("model gain.png"), [&r] (Plot& p) { plots::modelGain (p, r); })
            && savePicture (folder.getChildFile ("model thd.png"), [&r] (Plot& p) { plots::modelThd (p, r); });

    for (const auto& sweep : r.levelSweeps)
        ok = ok && savePicture (folder.getChildFile ("harmonics " + juce::String (juce::roundToInt (sweep.hz)) + " Hz 0 dBFS.png"),
                                [&r, &sweep] (Plot& p) { plots::harmonics (p, r, sweep.hz, 0.0); });

    if (! ok)
        return "Could not write every file in " + folder.getFullPathName();

    // The model as a custom-amp preset, to A/B it against the plugin.
    return customamp::save (r, folder);
}
} // namespace report
