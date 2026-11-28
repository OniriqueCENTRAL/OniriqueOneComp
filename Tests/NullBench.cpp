// Banc de NUL de ONECOMP : les styles F76 et L2A doivent sortir le même son que les plugins d'origine.
// Les originaux (Source/dsp/legacy, figés) et les nouveaux moteurs reçoivent le même signal, avec les mêmes réglages,
// y compris des réglages qui changent en cours de route. Chaque rythme (44,1 / 48 kHz, puis 2x, 4x et 8x suréchantillonné)
// est essayé. Puis les ajouts de ONECOMP (ATTACK et RELEASE du L2A, ratio continu, clé, seuil) sont vérifiés.
//   NullBench [voix.wav]
#include <juce_audio_basics/juce_audio_basics.h>
#include <juce_audio_formats/juce_audio_formats.h>
#include <cstdio>
#include "legacy/Comp1176.h"
#include "legacy/CompLA2A.h"
#include "engines/FetEngine.h"
#include "engines/OptoEngine.h"

namespace
{
int fails = 0;
void check (bool ok, const char* what) { std::printf ("  %s  %s\n", ok ? "ok  " : "ÉCHEC", what); if (! ok) ++fails; }

juce::AudioBuffer<float> synth (double fs, int n)
{
    // une « voix » : fondamentale, formants, syllabes, consonnes (rafales de bruit), silences, et une crête forte
    juce::AudioBuffer<float> b (2, n);
    juce::Random r (11);
    for (int i = 0; i < n; ++i)
    {
        const double t = i / fs;
        const double syl = std::fmod (t, 0.42);
        const float env = syl < 0.30 ? (float) std::sin (juce::MathConstants<double>::pi * syl / 0.30) : 0.0f;
        const float burst = (syl > 0.30 && syl < 0.33) ? 0.4f * (r.nextFloat() * 2 - 1) : 0.0f;
        const float loud = (t > 1.5 && t < 1.8) ? 3.0f : 1.0f;
        float s = loud * env * (0.45f * (float) std::sin (2 * juce::MathConstants<double>::pi * 180 * t)
                              + 0.20f * (float) std::sin (2 * juce::MathConstants<double>::pi * 720 * t)
                              + 0.08f * (float) std::sin (2 * juce::MathConstants<double>::pi * 2900 * t)) + burst;
        b.setSample (0, i, s);
        b.setSample (1, i, 0.8f * s + 0.05f * (float) std::sin (2 * juce::MathConstants<double>::pi * 90 * t));
    }
    return b;
}

double maxDiff (const juce::AudioBuffer<float>& a, const juce::AudioBuffer<float>& b)
{
    double m = 0;
    for (int c = 0; c < a.getNumChannels(); ++c)
        for (int i = 0; i < a.getNumSamples(); ++i) m = std::max (m, (double) std::abs (a.getSample (c, i) - b.getSample (c, i)));
    return m;
}
double peakOf (const juce::AudioBuffer<float>& a) { return a.getMagnitude (0, a.getNumSamples()); }

// traite par blocs de 256, en appelant change(bloc) avant chaque bloc (réglages qui bougent)
template <typename Proc>
void blocks (juce::AudioBuffer<float>& b, Proc&& proc)
{
    for (int s = 0, k = 0; s < b.getNumSamples(); s += 256, ++k)
    {
        const int n = std::min (256, b.getNumSamples() - s);
        float* p[2] { b.getWritePointer (0, s), b.getWritePointer (1, s) };
        proc (p, n, k);
    }
}
} // namespace

int main (int argc, char** argv)
{
    std::vector<std::pair<juce::String, juce::AudioBuffer<float>>> sources;
    sources.push_back ({ "synthèse", synth (48000.0, 48000 * 3) });
    if (argc > 1)
    {
        juce::AudioFormatManager fm; fm.registerBasicFormats();
        if (std::unique_ptr<juce::AudioFormatReader> rd { fm.createReaderFor (juce::File (juce::String::fromUTF8 (argv[1]))) })
        {
            juce::AudioBuffer<float> v (2, (int) std::min<juce::int64> (rd->lengthInSamples, (juce::int64) rd->sampleRate * 12));
            rd->read (&v, 0, v.getNumSamples(), 0, true, true);
            v.applyGain (0.7f / std::max (1.0e-6f, v.getMagnitude (0, v.getNumSamples())));
            sources.push_back ({ "vraie voix", v });
        }
    }
    const double rates[] { 44100.0, 48000.0, 96000.0, 192000.0, 384000.0 };

    // ---------------------------------------------------------------- 1. F76
    std::printf ("1. F76 : le style FET contre ONIRIQUE F76 (5 ratios x 2 versions x 5 rythmes, réglages qui bougent)\n");
    {
        double worst = 0; int runs = 0;
        for (auto& [name, src] : sources)
            for (double fs : rates)
                for (int ratio = 0; ratio < 5; ++ratio)
                    for (int rev = 0; rev < 2; ++rev)
                        for (float inDb : { 0.0f, 10.0f, 24.0f })
                        {
                            onirique::FetCompressor a; onecomp::FetEngine b;
                            a.prepare (fs); b.prepare (fs);
                            auto x = src, y = src;
                            auto setBoth = [&] (float in, float out, float atk, float rel, bool snap)
                            {
                                a.setRevision (rev);
                                a.setParams (in, out, atk, rel, ratio, snap);
                                onecomp::FetEngine::Controls c;
                                c.inputDb = in; c.outputDb = out; c.ratio = ratio; c.revision = rev;
                                c.attackSec = onecomp::FetEngine::attackSeconds (atk); c.releaseSec = onecomp::FetEngine::releaseSeconds (rel);
                                b.setControls (c, snap);
                            };
                            setBoth (inDb, -3.0f, 3.0f, 5.0f, true);
                            blocks (x, [&] (float** p, int n, int k)
                            {
                                if (k == 60) { a.setRevision (rev); a.setParams (inDb + 6.0f, -6.0f, 6.5f, 2.0f, ratio, false); }
                                if (k == 200) { a.setRevision (rev); a.setParams (inDb - 4.0f, 0.0f, 1.0f, 7.0f, ratio, false); }
                                a.process (p, 2, n);
                            });
                            blocks (y, [&] (float** p, int n, int k)
                            {
                                if (k == 60) setBoth (inDb + 6.0f, -6.0f, 6.5f, 2.0f, false);
                                if (k == 200) setBoth (inDb - 4.0f, 0.0f, 1.0f, 7.0f, false);
                                b.process (p, nullptr, 2, n);
                            });
                            worst = std::max (worst, maxDiff (x, y) / std::max (1.0e-9, peakOf (x)));
                            ++runs;
                        }
        char t[200]; std::snprintf (t, sizeof t, "%d passages : écart max %.1f dB sous la crête (%s)", runs, 20 * std::log10 (worst + 1e-30), worst == 0 ? "identique au bit près" : "");
        check (worst < 1.0e-5, t);
    }

    // ---------------------------------------------------------------- 2. L2A
    std::printf ("2. L2A : le style OPTICAL contre ONIRIQUE L2A (4 modèles x COMPRESS/LIMIT x 5 rythmes, réglages qui bougent)\n");
    {
        double worst = 0; int runs = 0;
        for (auto& [name, src] : sources)
            for (double fs : rates)
                for (int model = 0; model < 4; ++model)
                    for (int lim = 0; lim < 2; ++lim)
                        for (float peak : { 25.0f, 50.0f, 85.0f })
                        {
                            onirique::OptoCompressor a; onecomp::OptoEngine b;
                            a.prepare (fs); b.prepare (fs);
                            auto x = src, y = src;
                            auto setB = [&] (float g, float pr, bool snap)
                            {
                                onecomp::OptoEngine::Controls c;
                                c.gainDb = g; c.peak = pr; c.ratio = lim ? 1.0f : 0.0f; c.model = model;
                                b.setControls (c, snap);
                            };
                            a.setModel (model); a.setParams (2.0f, peak, lim == 1, true);
                            setB (2.0f, peak, true);
                            blocks (x, [&] (float** p, int n, int k)
                            {
                                if (k == 80) a.setParams (6.0f, std::min (100.0f, peak + 20.0f), lim == 1, false);
                                if (k == 220) a.setParams (-2.0f, peak - 15.0f, lim == 1, false);
                                a.process (p, 2, n);
                            });
                            blocks (y, [&] (float** p, int n, int k)
                            {
                                if (k == 80) setB (6.0f, std::min (100.0f, peak + 20.0f), false);
                                if (k == 220) setB (-2.0f, peak - 15.0f, false);
                                b.process (p, nullptr, 2, n);
                            });
                            worst = std::max (worst, maxDiff (x, y) / std::max (1.0e-9, peakOf (x)));
                            ++runs;
                        }
        char t[200]; std::snprintf (t, sizeof t, "%d passages : écart max %.1f dB sous la crête (%s)", runs, 20 * std::log10 (worst + 1e-30), worst == 0 ? "identique au bit près" : "");
        check (worst < 1.0e-5, t);
    }
    // changer de modèle en cours de route (le L2A d'origine garde l'état de la cellule)
    {
        onirique::OptoCompressor a; onecomp::OptoEngine b;
        a.prepare (96000.0); b.prepare (96000.0);
        auto x = sources[0].second, y = x;
        onecomp::OptoEngine::Controls c; c.peak = 60;
        a.setParams (0, 60, false, true); b.setControls (c, true);
        blocks (x, [&] (float** p, int n, int k) { if (k % 100 == 50) a.setModel ((k / 100) % 4); a.process (p, 2, n); });
        blocks (y, [&] (float** p, int n, int k) { if (k % 100 == 50) { c.model = (k / 100) % 4; b.setControls (c, false); } b.process (p, nullptr, 2, n); });
        check (maxDiff (x, y) == 0.0, "changement de modèle en cours de lecture : identique");
    }

    // ---------------------------------------------------------------- 3. ce que ONECOMP ajoute au L2A
    std::printf ("3. L2A : ATTACK, RELEASE et RATIO réglables\n");
    {
        const double fs = 96000.0;
        // un saut de niveau : temps pour atteindre 63 % de la réduction finale, et pour en relâcher 63 %
        auto stepTimes = [&] (float atkScale, float relScale, float ratio, int model, double& tAtk, double& tRel, double& grMax)
        {
            onecomp::OptoEngine e; e.prepare (fs);
            onecomp::OptoEngine::Controls c; c.peak = 70; c.attackScale = atkScale; c.releaseScale = relScale; c.ratio = ratio; c.model = model;
            e.setControls (c, true);
            const int n = (int) (fs * 4);
            juce::AudioBuffer<float> b (2, n);
            for (int i = 0; i < n; ++i) { const float s = (i > fs * 0.5 && i < fs * 2.0 ? 0.5f : 0.02f) * (float) std::sin (2 * juce::MathConstants<double>::pi * 700 * i / fs); b.setSample (0, i, s); b.setSample (1, i, s); }
            std::vector<float> gr ((size_t) n);
            float* p[2] { b.getWritePointer (0), b.getWritePointer (1) };
            e.process (p, nullptr, 2, n, gr.data());
            const int on = (int) (fs * 0.5), off = (int) (fs * 2.0);
            grMax = gr[(size_t) off - 1];
            tAtk = tRel = -1;
            for (int i = on; i < off; ++i) if (gr[(size_t) i] >= 0.63 * grMax) { tAtk = (i - on) / fs * 1000; break; }
            for (int i = off; i < n; ++i) if (gr[(size_t) i] <= 0.37 * grMax) { tRel = (i - off) / fs * 1000; break; }
        };
        for (int model : { 0, 2 })
        {
            double a1, r1, g1, a4, r4, g4, a25, r25, g25;
            stepTimes (1.0f, 1.0f, 0.0f, model, a1, r1, g1);
            stepTimes (4.0f, 4.0f, 0.0f, model, a4, r4, g4);
            stepTimes (0.25f, 0.25f, 0.0f, model, a25, r25, g25);
            std::printf ("  %s : attaque %.1f / %.1f / %.1f ms, relâchement %.0f / %.0f / %.0f ms (ATTACK et RELEASE x0,25 / x1 / x4)\n",
                         model == 0 ? "TUBE" : "SILVER", a25, a1, a4, r25, r1, r4);
            check (a25 < a1 * 0.6 && a4 > a1 * 1.8, "ATTACK change vraiment le temps d'attaque");
            check (r25 < r1 * 0.6 && r4 > r1 * 1.8, "RELEASE change vraiment le relâchement (lumière et mémoire)");
        }
        double a, r, gC, gM, gL;
        stepTimes (1, 1, 0.0f, 0, a, r, gC); stepTimes (1, 1, 0.5f, 0, a, r, gM); stepTimes (1, 1, 1.0f, 0, a, r, gL);
        char t[160]; std::snprintf (t, sizeof t, "RATIO continu : réduction %.1f (COMPRESS) < %.1f (milieu) < %.1f dB (LIMIT)", gC, gM, gL);
        check (gC < gM && gM < gL, t);
    }

    // ---------------------------------------------------------------- 4. la clé et le seuil
    std::printf ("4. Clé de détection et seuil\n");
    {
        const double fs = 96000.0;
        auto x = synth (48000.0, 48000 * 2);
        // une clé égale au son : même résultat que sans clé
        for (int which = 0; which < 2; ++which)
        {
            auto a = x, b = x, key = x;
            const float* kp[2] { key.getReadPointer (0), key.getReadPointer (1) };
            if (which == 0)
            {
                onecomp::FetEngine e1, e2; e1.prepare (fs); e2.prepare (fs);
                onecomp::FetEngine::Controls c; c.inputDb = 12; e1.setControls (c, true); e2.setControls (c, true);
                float* pa[2] { a.getWritePointer (0), a.getWritePointer (1) }; float* pb[2] { b.getWritePointer (0), b.getWritePointer (1) };
                e1.process (pa, nullptr, 2, a.getNumSamples()); e2.process (pb, kp, 2, b.getNumSamples());
            }
            else
            {
                onecomp::OptoEngine e1, e2; e1.prepare (fs); e2.prepare (fs);
                onecomp::OptoEngine::Controls c; c.peak = 60; e1.setControls (c, true); e2.setControls (c, true);
                float* pa[2] { a.getWritePointer (0), a.getWritePointer (1) }; float* pb[2] { b.getWritePointer (0), b.getWritePointer (1) };
                e1.process (pa, nullptr, 2, a.getNumSamples()); e2.process (pb, kp, 2, b.getNumSamples());
            }
            check (maxDiff (a, b) == 0.0, which == 0 ? "FET : une clé égale au son = sans clé" : "OPTICAL : une clé égale au son = sans clé");
        }
        // une clé silencieuse : rien ne compresse ; une clé forte : ça compresse alors que le son est doux
        {
            onecomp::FetEngine e; e.prepare (fs);
            onecomp::FetEngine::Controls c; c.inputDb = 0; e.setControls (c, true);
            juce::AudioBuffer<float> s (2, 48000), k (2, 48000);
            for (int i = 0; i < 48000; ++i) { const float v = 0.05f * (float) std::sin (0.03 * i); s.setSample (0, i, v); s.setSample (1, i, v); const float w = 0.9f * (float) std::sin (0.01 * i); k.setSample (0, i, w); k.setSample (1, i, w); }
            const float* kp[2] { k.getReadPointer (0), k.getReadPointer (1) };
            float* sp[2] { s.getWritePointer (0), s.getWritePointer (1) };
            std::vector<float> gr (48000);
            e.process (sp, kp, 2, 48000, gr.data());
            char t[120]; std::snprintf (t, sizeof t, "FET : une clé externe forte fait compresser un son doux (%.1f dB)", gr[47999]);
            check (gr[47999] > 6.0f, t);
        }
        // le seuil (KEY GAIN) : +10 dB sur la clé = la compression commence 10 dB plus bas, le son n'est pas poussé
        {
            auto grAt = [&] (float keyDb, float inLevel)
            {
                onecomp::FetEngine e; e.prepare (fs);
                onecomp::FetEngine::Controls c; c.keyGainDb = keyDb; e.setControls (c, true);
                juce::AudioBuffer<float> s (2, 96000);
                for (int i = 0; i < 96000; ++i) { const float v = inLevel * (float) std::sin (2 * juce::MathConstants<double>::pi * 1000 * i / fs); s.setSample (0, i, v); s.setSample (1, i, v); }
                float* sp[2] { s.getWritePointer (0), s.getWritePointer (1) };
                std::vector<float> gr (96000);
                e.process (sp, nullptr, 2, 96000, gr.data());
                return gr[95999];
            };
            const float a = grAt (10.0f, 0.1f), b = grAt (0.0f, 0.1f * 3.1623f);
            char t[160]; std::snprintf (t, sizeof t, "FET : seuil -10 dB = même réduction qu'un son 10 dB plus fort (%.2f / %.2f dB)", a, b);
            check (std::abs (a - b) < 0.05f, t);
        }
    }

    std::printf (fails == 0 ? "\nTOUT EST BON\n" : "\n%d ÉCHEC(S)\n", fails);
    return fails == 0 ? 0 : 1;
}
