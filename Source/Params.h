#pragma once

#include <juce_audio_processors/juce_audio_processors.h>
#include "dsp/Styles.h"
#include "dsp/sidechain/DetectorEq.h"

//==============================================================================
//  Les réglages de ONECOMP : un jeu fixe de 8 EMPLACEMENTS (m1_… à m8_…), chacun avec tous les réglages d'un module,
//  plus les réglages globaux. Les paramètres ne changent jamais de nombre ni d'identifiant : l'automation et les projets
//  restent fiables. L'ordre de la chaîne, le nombre de modules et leurs noms sont dans l'état (propriétés), pas dans des
//  paramètres : un preset, A / B / C et le copier-coller les emportent.
//==============================================================================
namespace params
{
constexpr int kSlots = 8;
inline juce::String id (int slot, const char* name) { return "m" + juce::String (slot + 1) + "_" + name; }
inline juce::String band (int slot, int b, const char* name) { return "m" + juce::String (slot + 1) + "_b" + juce::String (b + 1) + "_" + name; }

// globaux
inline const juce::String oversampling = "oversampling", lookaheadMax = "lookaheadMax", inGain = "inGain", outGain = "outGain",
                          bypass = "bypass", solo = "solo", count = "count";

inline const juce::StringArray osNames { "OFF", "2x", "4x", "8x", "16x", "32x" };
inline const juce::StringArray laNames { "0 ms", "2 ms", "5 ms", "10 ms", "20 ms" };
inline float laMaxMs (int idx) { static constexpr float v[] { 0, 2, 5, 10, 20 }; return v[juce::jlimit (0, 4, idx)]; }
inline const juce::StringArray charNames { "OFF", "TUBE", "DIODE", "BRIGHT", "VINTAGE" };
inline const juce::StringArray sourceNames { "INTERNAL", "EXTERNAL", "MIDI", "TEMPO" };
inline const juce::StringArray stereoNames { "STEREO", "MID", "SIDE", "MID > SIDE", "SIDE > MID" };
inline const juce::StringArray syncNames { "1/1", "1/2", "1/4", "1/8", "1/16", "1/32" };
inline float syncBeats (int idx) { static constexpr float v[] { 4, 2, 1, 0.5f, 0.25f, 0.125f }; return v[juce::jlimit (0, 5, idx)]; }
inline const juce::StringArray bandTypeNames { "LOW CUT", "HIGH CUT", "BELL", "LOW SHELF", "HIGH SHELF", "NOTCH", "BAND PASS", "ALL PASS" };
inline const juce::StringArray slopeNames { "6", "12", "18", "24", "36", "48", "72", "96" };
inline int slopeDb (int idx) { static constexpr int v[] { 6, 12, 18, 24, 36, 48, 72, 96 }; return v[juce::jlimit (0, 7, idx)]; }
inline const juce::StringArray placeNames { "STEREO", "MID", "SIDE" };

inline juce::NormalisableRange<float> logRange (float lo, float hi, float centre)
{
    juce::NormalisableRange<float> r (lo, hi);
    r.setSkewForCentre (centre);
    return r;
}

inline juce::String msText (float v)
{
    if (v < 1.0f) return juce::String (v, 3) + " ms";   // près du minimum : toujours en ms (0.144 ms), jamais en µs
    if (v < 10.0f) return juce::String (v, 2) + " ms";
    if (v < 1000.0f) return juce::String (v, 1) + " ms";
    return juce::String (v / 1000.0f, 2) + " s";
}

inline juce::AudioProcessorValueTreeState::ParameterLayout layout()
{
    using namespace juce;
    using Attr = AudioParameterFloatAttributes;
    using CAttr = AudioParameterChoiceAttributes;
    using BAttr = AudioParameterBoolAttributes;
    std::vector<std::unique_ptr<RangedAudioParameter>> p;
    auto dbText = [] (float v, int) { v = std::round (v * 10.0f) / 10.0f + 0.0f; return String (v > 0.0f ? "+" : "") + String (v, 1) + " dB"; };
    auto pct = [] (float v, int) { return String (roundToInt (v)) + " %"; };
    auto ratioText = [] (float v, int) { return v >= 99.5f ? String ("oo : 1") : (v < 10.0f ? String (v, 1) : String (roundToInt (v))) + " : 1"; };
    auto hzText = [] (float v, int) { return v >= 1000.0f ? String (v / 1000.0f, 2) + " kHz" : String (roundToInt (v)) + " Hz"; };
    auto dbPlain = [] (float v, int) { return String (v, 1) + " dB"; };
    const auto& def = onecomp::styles()[19];   // CLEAN, le style du premier module d'un ONECOMP neuf

    for (int s = 0; s < kSlots; ++s)
    {
        const String n = " " + String (s + 1);
        p.push_back (std::make_unique<AudioParameterBool> (ParameterID { id (s, "on"), 1 }, "On" + n, true));
        p.push_back (std::make_unique<AudioParameterChoice> (ParameterID { id (s, "style"), 1 }, "Style" + n, onecomp::styleNames(), 19));
        p.push_back (std::make_unique<AudioParameterFloat> (ParameterID { id (s, "thr"), 1 }, "Threshold" + n, NormalisableRange<float> (-60.0f, 0.0f, 0.1f), def.thr,
                                                            Attr().withLabel ("dB").withStringFromValueFunction (dbText)));
        p.push_back (std::make_unique<AudioParameterFloat> (ParameterID { id (s, "ratio"), 1 }, "Ratio" + n, logRange (1.0f, 100.0f, 4.0f), def.ratio,
                                                            Attr().withStringFromValueFunction (ratioText)));
        p.push_back (std::make_unique<AudioParameterFloat> (ParameterID { id (s, "knee"), 1 }, "Knee" + n, NormalisableRange<float> (0.0f, 72.0f, 0.1f), def.knee,
                                                            Attr().withLabel ("dB").withStringFromValueFunction (dbPlain)));
        p.push_back (std::make_unique<AudioParameterFloat> (ParameterID { id (s, "range"), 1 }, "Range" + n, NormalisableRange<float> (0.0f, 60.0f, 0.1f), def.range,
                                                            Attr().withLabel ("dB").withStringFromValueFunction (dbPlain)));
        p.push_back (std::make_unique<AudioParameterFloat> (ParameterID { id (s, "attack"), 1 }, "Attack" + n, logRange (0.02f, 300.0f, 10.0f), def.attackMs,
                                                            Attr().withStringFromValueFunction ([] (float v, int) { return msText (v); })));
        p.push_back (std::make_unique<AudioParameterFloat> (ParameterID { id (s, "release"), 1 }, "Release" + n, logRange (5.0f, 5000.0f, 200.0f), def.releaseMs,
                                                            Attr().withStringFromValueFunction ([] (float v, int) { return msText (v); })));
        p.push_back (std::make_unique<AudioParameterBool> (ParameterID { id (s, "autoRel"), 1 }, "Auto Release" + n, false));
        p.push_back (std::make_unique<AudioParameterFloat> (ParameterID { id (s, "hold"), 1 }, "Hold" + n, logRange (0.0f, 500.0f, 50.0f), 0.0f,
                                                            Attr().withStringFromValueFunction ([] (float v, int) { return v < 0.05f ? String ("OFF") : msText (v); })));
        p.push_back (std::make_unique<AudioParameterFloat> (ParameterID { id (s, "lookahead"), 1 }, "Lookahead" + n, NormalisableRange<float> (0.0f, 20.0f, 0.01f), 0.0f,
                                                            Attr().withStringFromValueFunction ([] (float v, int) { return String (v, 1) + " ms"; })));
        p.push_back (std::make_unique<AudioParameterBool> (ParameterID { id (s, "autoThr"), 1 }, "Auto Threshold" + n, false));
        p.push_back (std::make_unique<AudioParameterBool> (ParameterID { id (s, "autoGain"), 1 }, "Auto Gain" + n, false));
        p.push_back (std::make_unique<AudioParameterFloat> (ParameterID { id (s, "in"), 1 }, "Input" + n, NormalisableRange<float> (-24.0f, 24.0f, 0.1f), 0.0f,
                                                            Attr().withLabel ("dB").withStringFromValueFunction (dbText)));
        p.push_back (std::make_unique<AudioParameterFloat> (ParameterID { id (s, "out"), 1 }, "Output" + n, NormalisableRange<float> (-24.0f, 24.0f, 0.1f), 0.0f,
                                                            Attr().withLabel ("dB").withStringFromValueFunction (dbText)));
        p.push_back (std::make_unique<AudioParameterFloat> (ParameterID { id (s, "mix"), 1 }, "Mix" + n, NormalisableRange<float> (0.0f, 200.0f, 0.1f), 100.0f,
                                                            Attr().withLabel ("%").withStringFromValueFunction (pct)));
        p.push_back (std::make_unique<AudioParameterChoice> (ParameterID { id (s, "char"), 1 }, "Character" + n, charNames, 0));
        p.push_back (std::make_unique<AudioParameterFloat> (ParameterID { id (s, "drive"), 1 }, "Drive" + n, NormalisableRange<float> (0.0f, 100.0f, 0.1f), 30.0f,
                                                            Attr().withLabel ("%").withStringFromValueFunction (pct)));
        p.push_back (std::make_unique<AudioParameterFloat> (ParameterID { id (s, "harm"), 1 }, "Harmonics" + n, NormalisableRange<float> (0.0f, 100.0f, 0.1f), 100.0f,
                                                            Attr().withLabel ("%").withStringFromValueFunction (pct)));
        p.push_back (std::make_unique<AudioParameterChoice> (ParameterID { id (s, "charPost"), 1 }, "Character Routing" + n, StringArray { "PRE", "POST" }, 1));
        p.push_back (std::make_unique<AudioParameterBool> (ParameterID { id (s, "link"), 1 }, "Threshold Drive Link" + n, false));
        p.push_back (std::make_unique<AudioParameterChoice> (ParameterID { id (s, "scSrc"), 1 }, "Sidechain Source" + n, sourceNames, 0));
        p.push_back (std::make_unique<AudioParameterFloat> (ParameterID { id (s, "scLevel"), 1 }, "Sidechain Level" + n, NormalisableRange<float> (-24.0f, 24.0f, 0.1f), 0.0f,
                                                            Attr().withLabel ("dB").withStringFromValueFunction (dbText)));
        p.push_back (std::make_unique<AudioParameterBool> (ParameterID { id (s, "audition"), 1 }, "Audition" + n, false, BAttr().withAutomatable (false)));
        p.push_back (std::make_unique<AudioParameterFloat> (ParameterID { id (s, "stLink"), 1 }, "Stereo Link" + n, NormalisableRange<float> (0.0f, 100.0f, 0.1f), 100.0f,
                                                            Attr().withLabel ("%").withStringFromValueFunction (pct)));
        p.push_back (std::make_unique<AudioParameterChoice> (ParameterID { id (s, "stMode"), 1 }, "Stereo Mode" + n, stereoNames, 0));
        p.push_back (std::make_unique<AudioParameterBool> (ParameterID { id (s, "styleDet"), 1 }, "Style Detector" + n, true));
        p.push_back (std::make_unique<AudioParameterChoice> (ParameterID { id (s, "sync"), 1 }, "Sync" + n, syncNames, 2));
        p.push_back (std::make_unique<AudioParameterFloat> (ParameterID { id (s, "syncOff"), 1 }, "Sync Offset" + n, NormalisableRange<float> (50.0f, 200.0f, 0.1f), 100.0f,
                                                            Attr().withLabel ("%").withStringFromValueFunction (pct)));
        p.push_back (std::make_unique<AudioParameterFloat> (ParameterID { id (s, "syncLen"), 1 }, "Sync Length" + n, NormalisableRange<float> (5.0f, 95.0f, 0.1f), 25.0f,
                                                            Attr().withLabel ("%").withStringFromValueFunction (pct)));
        p.push_back (std::make_unique<AudioParameterBool> (ParameterID { id (s, "parallel"), 1 }, "Parallel" + n, false, BAttr().withAutomatable (false)));
        p.push_back (std::make_unique<AudioParameterFloat> (ParameterID { id (s, "branch"), 1 }, "Branch Level" + n, NormalisableRange<float> (-24.0f, 12.0f, 0.1f), 0.0f,
                                                            Attr().withLabel ("dB").withStringFromValueFunction (dbText)));
        for (int b = 0; b < onecomp::DetectorEq::kBands; ++b)
        {
            const String bn = n + " Band " + String (b + 1);
            static constexpr float defHz[] { 80.0f, 250.0f, 800.0f, 2500.0f, 6000.0f, 12000.0f };
            static constexpr int defType[] { 0, 2, 2, 2, 2, 1 };
            p.push_back (std::make_unique<AudioParameterBool> (ParameterID { band (s, b, "on"), 1 }, "SC EQ On" + bn, false));
            p.push_back (std::make_unique<AudioParameterChoice> (ParameterID { band (s, b, "type"), 1 }, "SC EQ Type" + bn, bandTypeNames, defType[b]));
            p.push_back (std::make_unique<AudioParameterFloat> (ParameterID { band (s, b, "freq"), 1 }, "SC EQ Freq" + bn, logRange (20.0f, 20000.0f, 1000.0f), defHz[b],
                                                                Attr().withStringFromValueFunction (hzText)));
            p.push_back (std::make_unique<AudioParameterFloat> (ParameterID { band (s, b, "gain"), 1 }, "SC EQ Gain" + bn, NormalisableRange<float> (-30.0f, 30.0f, 0.1f), 0.0f,
                                                                Attr().withLabel ("dB").withStringFromValueFunction (dbText)));
            p.push_back (std::make_unique<AudioParameterFloat> (ParameterID { band (s, b, "q"), 1 }, "SC EQ Q" + bn, logRange (0.1f, 30.0f, 1.0f), 0.707f,
                                                                Attr().withStringFromValueFunction ([] (float v, int) { return String (v, 2); })));
            p.push_back (std::make_unique<AudioParameterChoice> (ParameterID { band (s, b, "slope"), 1 }, "SC EQ Slope" + bn, slopeNames, 3));
            p.push_back (std::make_unique<AudioParameterChoice> (ParameterID { band (s, b, "place"), 1 }, "SC EQ Placement" + bn, placeNames, 0));
            p.push_back (std::make_unique<AudioParameterBool> (ParameterID { band (s, b, "solo"), 1 }, "SC EQ Solo" + bn, false, BAttr().withAutomatable (false)));
        }
    }
    // globaux
    p.push_back (std::make_unique<AudioParameterChoice> (ParameterID { oversampling, 1 }, "Oversampling", osNames, 1, CAttr().withAutomatable (false)));
    p.push_back (std::make_unique<AudioParameterChoice> (ParameterID { lookaheadMax, 1 }, "Lookahead Max", laNames, 0, CAttr().withAutomatable (false)));
    p.push_back (std::make_unique<AudioParameterFloat> (ParameterID { inGain, 1 }, "Input", NormalisableRange<float> (-24.0f, 24.0f, 0.1f), 0.0f,
                                                        Attr().withLabel ("dB").withStringFromValueFunction (dbText)));
    p.push_back (std::make_unique<AudioParameterFloat> (ParameterID { outGain, 1 }, "Output", NormalisableRange<float> (-24.0f, 24.0f, 0.1f), 0.0f,
                                                        Attr().withLabel ("dB").withStringFromValueFunction (dbText)));
    p.push_back (std::make_unique<AudioParameterChoice> (ParameterID { solo, 1 }, "Solo Module", StringArray { "OFF", "1", "2", "3", "4", "5", "6", "7", "8" }, 0,
                                                         CAttr().withAutomatable (false)));
    // le nombre de modules de la chaîne (emplacements 1..count, dans l'ordre) : un preset emporte la chaîne entière
    p.push_back (std::make_unique<AudioParameterInt> (ParameterID { count, 1 }, "Modules", 1, kSlots, 1, AudioParameterIntAttributes().withAutomatable (false)));
    p.push_back (std::make_unique<AudioParameterBool> (ParameterID { bypass, 1 }, "Bypass", false));
    return { p.begin(), p.end() };
}

/** Les réglages de session (ce qu'on écoute, la latence) : un preset les laisse. */
inline juce::StringArray notStored()
{
    juce::StringArray a { bypass, oversampling, lookaheadMax, solo };
    for (int s = 0; s < kSlots; ++s)
    {
        a.add (id (s, "audition"));
        for (int b = 0; b < onecomp::DetectorEq::kBands; ++b) a.add (band (s, b, "solo"));
    }
    return a;
}
} // namespace params
