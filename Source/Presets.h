#pragma once

#include <juce_audio_processors/juce_audio_processors.h>
#include "Params.h"
#include "ui/OniriquePresets.h"

//==============================================================================
//  Les presets d'usine de ONECOMP : des CHAÎNES (un à quatre modules), rangées par usage. Chaque module part des réglages
//  d'origine de son style ; seul ce qui diffère est écrit. Les presets d'ONIRIQUE F76 et d'ONIRIQUE L2A sont repris à
//  l'identique (un module F76 ou L2A, mêmes réglages traduits) : ceux qui les utilisaient les retrouvent.
//==============================================================================
namespace onecomppresets
{
enum Tags { vocals = 1, rap = 2, melodic = 4, aggressive = 8, drums = 16, bass = 32, instruments = 64, bus = 128,
            mastering = 256, creative = 512, parallel = 1024 };

inline juce::StringArray tagNames()
{
    return { "Vocals", "Rap Vocals", "Melodic Vocals", "Aggressive Vocals", "Drums", "Bass", "Instruments", "Bus",
             "Mastering", "Creative", "Parallel Compression" };
}

inline int styleIndex (const char* name)
{
    const auto& s = onecomp::styles();
    for (size_t i = 0; i < s.size(); ++i) if (juce::String (s[i].name) == name) return (int) i;
    jassertfalse;
    return 19;
}

/** un module : son style et ce qui change par rapport aux réglages d'origine du style (noms courts des paramètres) */
struct M { const char* style; std::vector<std::pair<const char*, float>> v; };

inline onirique::PresetBank::Stock chain (const char* name, int tags, std::vector<M> mods)
{
    onirique::PresetBank::Stock st { name, tags, {} };
    st.values.push_back ({ params::count, (float) mods.size() });
    for (int s = 0; s < (int) mods.size(); ++s)
    {
        const int si = styleIndex (mods[(size_t) s].style);
        const auto& d = onecomp::styles()[(size_t) si];
        st.values.push_back ({ params::id (s, "style"), (float) si });
        st.values.push_back ({ params::id (s, "thr"), d.thr });
        st.values.push_back ({ params::id (s, "ratio"), d.ratio });
        st.values.push_back ({ params::id (s, "knee"), d.knee });
        st.values.push_back ({ params::id (s, "attack"), d.attackMs });
        st.values.push_back ({ params::id (s, "release"), d.releaseMs });
        st.values.push_back ({ params::id (s, "autoRel"), d.autoRelease ? 1.0f : 0.0f });
        st.values.push_back ({ params::id (s, "range"), d.range });
        for (auto& [k, v] : mods[(size_t) s].v)
        {
            const juce::String key = params::id (s, k);
            bool replaced = false;
            for (auto& e : st.values) if (e.first == key) { e.second = v; replaced = true; }
            if (! replaced) st.values.push_back ({ key, v });
        }
    }
    return st;
}

// F76 : les crans d'origine traduits en temps ; RATIO 4/8/12/20/ALL
inline float fetAtk (float knob) { return 1000.0f * onecomp::FetEngine::attackSeconds (knob); }
inline float fetRel (float knob) { return 1000.0f * onecomp::FetEngine::releaseSeconds (knob); }
inline float fetRatio (int idx) { static constexpr float r[] { 4, 8, 12, 20, 100 }; return r[idx]; }
inline float fetThr (int idx) { return onecomp::fetNativeThreshold (idx); }
// L2A : PEAK REDUCTION -> seuil ; LIMIT -> ratio 10
inline float l2aThr (float peak) { return -0.45f * peak; }

inline std::vector<onirique::PresetBank::Stock> stockPresets()
{
    using P = std::vector<std::pair<const char*, float>>;
    return {
        { "INIT", 0, {} },

        // ---------------------------------------------------------------- VOCALS
        chain ("Vocal Control", vocals, { M { "OPTICAL VOCAL", P { { "thr", -22 } } }, M { "CLEAN", P { { "thr", -14 }, { "ratio", 3 }, { "attack", 5 }, { "release", 80 } } } }),
        chain ("Vocal Leveling", vocals, { M { "FET FAST", P { { "thr", -14 }, { "ratio", 8 } } }, M { "OPTICAL VOCAL", P { { "thr", -24 } } } }),
        chain ("Natural Vocal", vocals, { M { "L2A TUBE", P { { "thr", -18 }, { "out", 2 } } } }),
        chain ("Podcast Voice", vocals, { M { "VOCAL", P { { "thr", -26 } } }, M { "MASTERING", P { { "thr", -10 }, { "ratio", 1.5f } } } }),
        chain ("Sibilance Tamer", vocals, { M { "OPTICAL VOCAL", P { { "thr", -20 } } },
                                            M { "CLEAN", P { { "thr", -34 }, { "ratio", 6 }, { "attack", 1 }, { "release", 40 }, { "range", 8 },
                                                             { "b1_on", 1 }, { "b1_type", 6 }, { "b1_freq", 7000 }, { "b1_q", 2.0f } } } }),

        // ---------------------------------------------------------------- RAP VOCALS
        chain ("Modern Rap Vocal", vocals | rap, { M { "F76 BLACK", P { { "thr", -26 }, { "attack", 0.2f } } }, M { "L2A TUBE", P { { "thr", -20 } } },
                                                   M { "CLEAN", P { { "thr", -10 }, { "ratio", 2 } } } }),
        chain ("Rap Upfront", vocals | rap, { M { "F76 BLUE", P { { "thr", -26 }, { "char", 1 }, { "drive", 35 } } }, M { "VCA CLEAN", P { { "thr", -14 } } } }),
        chain ("Trap Vocal Glue", vocals | rap, { M { "FET FAST", P { { "thr", -18 } } }, M { "VCA BUS", P { { "thr", -14 }, { "ratio", 2 }, { "autoRel", 1 } } } }),
        chain ("Drill Grit", vocals | rap | aggressive, { M { "F76 BLUE", P { { "thr", -30 }, { "ratio", 8 }, { "char", 2 }, { "drive", 40 } } } }),

        // ---------------------------------------------------------------- MELODIC VOCALS
        chain ("Smooth Vocal", vocals | melodic, { M { "OPTICAL SMOOTH", P { { "thr", -22 } } }, M { "VARI-MU", P { { "thr", -14 }, { "ratio", 2.5f } } } }),
        chain ("Melodic Air", vocals | melodic, { M { "L2A SILVER", P { { "thr", -18 }, { "char", 3 }, { "drive", 25 } } }, M { "CLEAN", P { { "thr", -10 }, { "ratio", 2 } } } }),
        chain ("Ballad Leveler", vocals | melodic, { M { "L2A GRAY", P { { "thr", -22 } } }, M { "OPTICAL SMOOTH", P { { "thr", -14 } } } }),
        chain ("R&B Silk", vocals | melodic, { M { "OPTICAL VOCAL", P { { "thr", -20 }, { "char", 1 }, { "drive", 20 } } } }),

        // ---------------------------------------------------------------- AGGRESSIVE VOCALS
        chain ("Aggressive Vocal", vocals | aggressive, { M { "F76 BLUE", P { { "thr", -26 }, { "ratio", 8 }, { "attack", 0.05f }, { "release", 60 } } },
                                                          M { "FET PUNCH", P { { "thr", -22 } } }, M { "TUBE WARM", P { { "thr", -16 }, { "ratio", 3 } } } }),
        chain ("Screamer", vocals | aggressive, { M { "FET ALL-IN", P { { "thr", -24 }, { "mix", 70 }, { "char", 2 }, { "drive", 40 } } } }),
        chain ("Rock Vocal Edge", vocals | aggressive, { M { "FET FAST", P { { "thr", -20 }, { "ratio", 8 } } }, M { "TUBE VINTAGE", P { { "thr", -12 } } } }),

        // ---------------------------------------------------------------- DRUMS
        chain ("Drum Bus Punch", drums | bus, { M { "VCA BUS", P { { "thr", -18 }, { "attack", 10 }, { "release", 100 } } } }),
        chain ("Snare Crack", drums, { M { "VCA PUNCH", P { { "thr", -22 } } } }),
        chain ("Kick Tight", drums, { M { "FET FAST", P { { "thr", -14 }, { "ratio", 4 }, { "attack", 0.5f }, { "release", 60 } } } }),
        chain ("Room Smash", drums | creative | parallel, { M { "FET ALL-IN", P { { "thr", -30 }, { "mix", 50 } } } }),
        chain ("Drum Glue Vintage", drums | bus, { M { "VCA BUS", P { { "thr", -16 } } }, M { "TUBE VINTAGE", P { { "thr", -10 }, { "ratio", 3 } } } }),

        // ---------------------------------------------------------------- BASS
        chain ("Bass Steady", bass, { M { "L2A SILVER", P { { "thr", -20 } } } }),
        chain ("Bass Grip", bass, { M { "FET PUNCH", P { { "thr", -18 }, { "char", 4 }, { "drive", 30 } } } }),
        chain ("Sub Control", bass, { M { "CLEAN", P { { "thr", -24 }, { "ratio", 3 }, { "b1_on", 1 }, { "b1_type", 1 }, { "b1_freq", 150 }, { "b1_slope", 3 } } } }),
        chain ("Kick Ducks Bass", bass | creative, { M { "CLEAN", P { { "thr", -26 }, { "ratio", 6 }, { "attack", 1 }, { "release", 120 }, { "scSrc", 1 } } } }),

        // ---------------------------------------------------------------- INSTRUMENTS
        chain ("Acoustic Guitar", instruments, { M { "OPTICAL SMOOTH", P { { "thr", -20 } } } }),
        chain ("Piano Natural", instruments, { M { "CLEAN", P { { "thr", -18 }, { "ratio", 2 }, { "knee", 12 } } } }),
        chain ("Synth Pad Glue", instruments, { M { "VCA GLUE", P { { "thr", -16 } } } }),
        chain ("Guitar Sustain", instruments, { M { "FET FAST", P { { "thr", -28 }, { "ratio", 8 }, { "release", 300 } } } }),

        // ---------------------------------------------------------------- BUS
        chain ("Bus Glue", bus, { M { "VCA BUS", P { { "thr", -16 }, { "ratio", 2 }, { "attack", 30 }, { "autoRel", 1 } } }, M { "TUBE VINTAGE", P { { "thr", -8 }, { "ratio", 2 } } } }),
        chain ("Mix Bus Gentle", bus, { M { "VCA GLUE", P { { "thr", -12 } } } }),
        chain ("Vari-Mu Mix", bus | mastering, { M { "VARI-MU", P { { "thr", -10 }, { "ratio", 2 } } } }),
        chain ("Vocal Bus", bus | vocals, { M { "OPTICAL VINTAGE", P { { "thr", -16 } } }, M { "VCA GLUE", P { { "thr", -10 } } } }),

        // ---------------------------------------------------------------- MASTERING
        chain ("Mastering Clean", mastering, { M { "CLEAN", P { { "thr", -8 }, { "ratio", 1.5f }, { "attack", 30 }, { "release", 300 }, { "knee", 12 } } },
                                               M { "SMOOTH", P { { "thr", -6 }, { "ratio", 1.3f } } } }),
        chain ("Mastering Glue", mastering, { M { "VARI-MU", P { { "thr", -8 }, { "ratio", 1.5f } } }, M { "MASTERING", P { { "thr", -6 }, { "ratio", 1.3f } } } }),
        chain ("Loud & Clean", mastering, { M { "MASTERING", P { { "thr", -10 }, { "ratio", 3 }, { "attack", 2 } } } }),
        chain ("Upward Detail", mastering | creative, { M { "UPWARD", P { { "thr", -36 }, { "ratio", 1.5f } } } }),

        // ---------------------------------------------------------------- CREATIVE
        chain ("Tempo Pump 1/4", creative, { M { "PUMPING", P { { "scSrc", 3 }, { "sync", 2 }, { "syncLen", 15 } } } }),
        chain ("Kick Pump", creative, { M { "PUMPING", P { { "scSrc", 1 }, { "thr", -30 } } } }),
        chain ("TTM Squash", creative, { M { "TTM", P { { "thr", -24 } } } }),
        chain ("Radio Crush", creative | aggressive, { M { "FET ALL-IN", P { { "thr", -28 }, { "char", 2 }, { "drive", 70 } } }, M { "CLEAN", P { { "thr", -10 } } } }),
        chain ("Lo-Fi Breath", creative, { M { "TUBE VINTAGE", P { { "thr", -24 }, { "char", 4 }, { "drive", 60 } } } }),

        // ---------------------------------------------------------------- PARALLEL
        chain ("NY Parallel", parallel | drums, { M { "VCA PUNCH", P { { "thr", -36 }, { "ratio", 10 }, { "mix", 50 } } } }),
        chain ("Parallel Opto Thickener", parallel | vocals, { M { "L2A GRAY", P { { "thr", -35 }, { "mix", 40 } } } }),
        chain ("Parallel FET + Opto", parallel | vocals, { M { "F76 BLUE", P { { "thr", -32 }, { "ratio", 100 } } },
                                                           M { "OPTICAL SMOOTH", P { { "thr", -18 }, { "parallel", 1 } } } }),

        // ---------------------------------------------------------------- F76 (les presets d'ONIRIQUE F76)
        chain ("F76 Vocal Control", vocals, { M { "F76 BLACK", P { { "in", 8 }, { "attack", fetAtk (4) }, { "release", fetRel (5) } } } }),
        chain ("F76 Rap Upfront", vocals | rap, { M { "F76 BLACK", P { { "in", 12 }, { "ratio", fetRatio (1) }, { "thr", fetThr (1) }, { "attack", fetAtk (6) }, { "release", fetRel (6) } } } }),
        chain ("F76 Blue Grit Vocal", vocals, { M { "F76 BLUE", P { { "in", 14 }, { "ratio", fetRatio (1) }, { "thr", fetThr (1) }, { "attack", fetAtk (5) }, { "release", fetRel (5) } } } }),
        chain ("F76 All Buttons Smash", drums, { M { "F76 BLACK", P { { "in", 18 }, { "ratio", fetRatio (4) }, { "thr", fetThr (4) }, { "attack", fetAtk (6) }, { "release", fetRel (6) }, { "out", -6 } } } }),
        chain ("F76 Parallel Drums", drums | parallel, { M { "F76 BLACK", P { { "in", 20 }, { "ratio", fetRatio (4) }, { "thr", fetThr (4) }, { "attack", fetAtk (7) }, { "release", fetRel (7) }, { "mix", 40 } } } }),
        chain ("F76 Snappy Snare", drums, { M { "F76 BLACK", P { { "in", 10 }, { "attack", fetAtk (2) }, { "release", fetRel (6) } } } }),
        chain ("F76 Bass Tight", bass, { M { "F76 BLACK", P { { "in", 10 }, { "ratio", fetRatio (1) }, { "thr", fetThr (1) }, { "attack", fetAtk (4) }, { "release", fetRel (4) } } } }),
        chain ("F76 Bus Glue", bus, { M { "F76 BLACK", P { { "in", 4 }, { "attack", fetAtk (2) }, { "release", fetRel (3) }, { "mix", 70 } } } }),

        // ---------------------------------------------------------------- L2A (les presets d'ONIRIQUE L2A)
        chain ("L2A Vocal Leveler", vocals, { M { "L2A TUBE", P { { "thr", l2aThr (45) }, { "out", 4 } } } }),
        chain ("L2A Gentle Vocal", vocals, { M { "L2A TUBE", P { { "thr", l2aThr (30) }, { "out", 2 } } } }),
        chain ("L2A Thick Vocal", vocals, { M { "L2A TUBE", P { { "thr", l2aThr (60) }, { "out", 7 } } } }),
        chain ("L2A Bass Smoother", bass, { M { "L2A TUBE", P { { "thr", l2aThr (50) }, { "out", 5 } } } }),
        chain ("L2A Acoustic Guitar", instruments, { M { "L2A TUBE", P { { "thr", l2aThr (35) }, { "out", 3 } } } }),
        chain ("L2A Limit Mode Vocal", vocals, { M { "L2A TUBE", P { { "thr", l2aThr (55) }, { "out", 6 }, { "ratio", 10 } } } }),
        chain ("L2A Parallel Opto", drums | bus | parallel, { M { "L2A TUBE", P { { "thr", l2aThr (70) }, { "out", 10 }, { "mix", 45 } } } }),
        chain ("L2A Bus Glue", bus, { M { "L2A TUBE", P { { "thr", l2aThr (20) }, { "out", 1 } } } }),
        chain ("L2A Gray Warm Vocal", vocals, { M { "L2A GRAY", P { { "thr", l2aThr (45) }, { "out", 4 } } } }),
        chain ("L2A Silver Punch", drums | instruments, { M { "L2A SILVER", P { { "thr", l2aThr (55) }, { "out", 6 } } } }),
        chain ("L2A L2 Legato", vocals | instruments, { M { "L2A L2", P { { "thr", l2aThr (50) }, { "out", 5 } } } }),
    };
}
} // namespace onecomppresets
