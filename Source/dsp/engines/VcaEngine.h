#pragma once

#include <juce_audio_basics/juce_audio_basics.h>
#include <atomic>
#include "../Biquad.h"
#include "../Common.h"

namespace onecomp
{
/*  STYLES VCA : deux comportements de compresseurs à VCA, modèles originaux (aucun schéma constructeur) bâtis sur les
    caractéristiques publiées de deux familles célèbres.

    VCA CLEAN / VCA PUNCH — le compresseur à VCA « RMS vrai » de type dbx 160 :
      - Détection RMS VRAIE : un intégrateur de puissance. C'est lui seul qui fait les temps, comme sur l'appareil :
        · à la montée, l'attaque dépend de l'ampleur du dépassement : 15 ms pour 10 dB, 6 ms pour 20 dB, 3 ms pour
          30 dB (63 % de la réduction) ; ATTACK = le temps pour 10 dB (15 ms d'origine) ;
        · à la descente, la puissance décroît en exponentielle, donc le niveau en dB descend en LIGNE DROITE : un
          relâchement à vitesse constante (120 dB/s d'origine). RELEASE = le temps pour 10 dB (83 ms = 120 dB/s).
        Un seul intégrateur d'environ 36 ms donne exactement les deux caractéristiques publiées de l'appareil.
      - Genou « OverEasy » réglable (KNEE), ratio jusqu'à l'infini.
      - VCA quasi transparent : un soupçon d'harmonique 2 quand la réduction est forte.
      PUNCH : la même mécanique, avec une intégration deux fois plus lente à la montée (les attaques passent avant que
      la moyenne ne monte), un relâchement deux fois plus vif (240 dB/s) et un peu plus de grain dans le VCA.

    VCA BUS / VCA GLUE — le compresseur de bus à VCA de console (type SSL G) :
      - Anticipation, détecteur crête lissé (redresseur rapide), ballistique « découplée » en domaine logarithmique :
        ATTACK et RELEASE sont de vrais temps (0,1 à 30 ms, 0,1 à 1,2 s sur l'appareil).
      - AUTO RELEASE : deux constantes de temps qui travaillent ensemble (un relâchement rapide pour les transitoires,
        un lent qui s'installe quand la compression dure) : le relâchement suit la musique.
      - Genou plus doux à faible ratio (2:1), plus franc à 4:1 et 10:1, comme l'appareil.
      - Couleur de console : un peu d'harmonique 3 du VCA avec la réduction, transformateur de sortie discret.
      GLUE : le même circuit avec un détecteur plus moyen (RMS 15 ms), AUTO RELEASE toujours en service et le genou le
      plus doux : la cohésion d'un bus sans que rien ne pompe. */
class VcaEngine
{
public:
    enum Model { rmsClean = 0, rmsPunch, busConsole, busGlue, numModels };

    struct Controls
    {
        float thresholdDb = -18.0f, ratio = 4.0f, kneeDb = 6.0f;
        float attackSec = 0.015f, releaseSec = 0.083f;
        bool autoRelease = false;
        float rangeDb = 60.0f, holdSec = 0.0f;
        float inputDb = 0.0f, outputDb = 0.0f, keyGainDb = 0.0f;
    };

    /** les réglages d'origine de chaque modèle (ce que le module pose quand on choisit le style) */
    static Controls defaults (int m) noexcept
    {
        Controls c;
        switch (m)
        {
            case rmsPunch:   c.attackSec = 0.030f; c.releaseSec = 0.042f; c.ratio = 4.0f; c.kneeDb = 0.0f; break;
            case busConsole: c.attackSec = 0.010f; c.releaseSec = 0.300f; c.ratio = 4.0f; c.kneeDb = 4.0f; break;
            case busGlue:    c.attackSec = 0.030f; c.releaseSec = 0.300f; c.ratio = 2.0f; c.kneeDb = 10.0f; c.autoRelease = true; break;
            default:         c.attackSec = 0.015f; c.releaseSec = 0.083f; c.ratio = 4.0f; c.kneeDb = 0.0f; break;
        }
        return c;
    }

    void prepare (double sampleRate)
    {
        fs = sampleRate;
        inS.reset (fs, 0.03); outS.reset (fs, 0.03); keyS.reset (fs, 0.03); thrS.reset (fs, 0.03);
        dc.setCoeffs (onirique::BiquadCoeffs::highpass (fs, 8.0, 0.707));
        xfmrC = (float) (1.0 - std::exp (-6.283185307179586 * 100.0 / fs));
        setControls (ctl, true);
        reset();
    }

    void reset() noexcept
    {
        p = 0.0; grDb = 0.0f; y1 = yFast = ySlow = 0.0f; holdLeft = 0; lf[0] = lf[1] = 0.0f; ms = 0.0f;
        dc.reset();
        grMeter.store (0.0f, std::memory_order_relaxed);
    }

    void setModel (int m) noexcept { model = juce::jlimit (0, numModels - 1, m); setControls (ctl, false); }
    int getModel() const noexcept { return model; }

    void setControls (const Controls& c, bool snap) noexcept
    {
        ctl = c;
        const float gi = onirique::dbToGain (c.inputDb), go = onirique::dbToGain (c.outputDb), gk = onirique::dbToGain (c.keyGainDb);
        if (snap) { inS.setCurrentAndTargetValue (gi); outS.setCurrentAndTargetValue (go); keyS.setCurrentAndTargetValue (gk); thrS.setCurrentAndTargetValue (c.thresholdDb); }
        else      { inS.setTargetValue (gi); outS.setTargetValue (go); keyS.setTargetValue (gk); thrS.setTargetValue (c.thresholdDb); }
        const double atk = std::max (1.0e-4, (double) c.attackSec), rel = std::max (0.005, (double) c.releaseSec);
        if (model == rmsClean || model == rmsPunch)
        {
            // intégrateur de puissance : 63 % d'un dépassement de 10 dB en 0,455 tau ; descente de 4,343/tau dB par seconde
            rmsA = coef (atk / 0.455);
            // la vitesse annoncée est celle du GAIN (120 dB/s) : le détecteur descend plus vite d'un facteur 1 / (1 - 1/ratio)
            const double s = 1.0 - 1.0 / std::max (1.01, (double) c.ratio);
            rmsRelA = coef (4.343 * rel * s / 10.0);
        }
        else
        {
            atkA = coef (atk);
            relA = coef (rel);
            relFastA = coef (std::min (rel, 0.1));              // AUTO : la constante rapide (0,1 s au plus)
            relSlowA = coef (std::max (rel, 1.2));              //        et la lente (1,2 s au moins)
            chargeA = coef (0.4);                               //        qui se charge en 0,4 s
            rmsA = coef (0.015);                                // GLUE : moyenne 15 ms
        }
        holdN = (int) std::lround (std::max (0.0f, c.holdSec) * fs);
    }

    void process (float* const* ch, const float* const* key, int numCh, int n, float* grOut = nullptr, int keyCh = -1) noexcept
    {
        const int nk = key != nullptr && keyCh > 0 ? keyCh : numCh;
        const float ratio = std::max (1.0f, ctl.ratio), range = std::max (0.0f, ctl.rangeDb);
        const bool rms = model == rmsClean || model == rmsPunch;
        const bool autoRel = ctl.autoRelease || model == busGlue;
        // genou : celui réglé ; en BUS, il s'adoucit à faible ratio comme sur l'appareil
        const float knee = model == busConsole ? std::max (ctl.kneeDb, 10.0f / ratio) : ctl.kneeDb;
        // couleur du VCA
        const float h2 = model == rmsPunch ? 0.006f : (model == rmsClean ? 0.0015f : 0.0f);
        const float h3 = model == busConsole ? 0.004f : (model == busGlue ? 0.003f : 0.0f);
        const float xf = (model == busConsole || model == busGlue) ? 0.35f : 0.0f;
        float peakGr = 0.0f;

        for (int i = 0; i < n; ++i)
        {
            const float gi = inS.getNextValue(), go = outS.getNextValue(), gk = keyS.getNextValue(), thr = thrS.getNextValue();
            float pw = 0.0f, pk = 0.0f;
            for (int c = 0; c < nk; ++c)
            {
                const float x = (key != nullptr ? key[c][i] : ch[c][i]) * gi * gk;
                pw += x * x; pk = std::max (pk, std::abs (x));
            }
            pw /= (float) nk;

            float target, lvl;
            if (rms)
            {
                // RMS vrai : la puissance moyennée (attaque) ; le niveau ramené à la crête d'un sinus (+3 dB)
                // la puissance monte à l'ATTACK, redescend à la RELEASE (droite en dB : vitesse constante)
                if ((double) pw > p) { p += rmsA * ((double) pw - p); holdLeft = holdN; }
                else if (holdLeft > 0) --holdLeft;
                else p += rmsRelA * ((double) pw - p);
                lvl = p > 1.0e-14 ? (float) (10.0 * std::log10 (2.0 * p)) : -140.0f;
                grDb = staticGr (lvl - thr, ratio, knee, range);
            }
            else
            {
                // BUS : crête (ou moyenne 15 ms en GLUE), puis ballistique découplée en domaine logarithmique
                float det = pk;
                if (model == busGlue) { ms += (float) rmsA * (pw - ms); det = std::sqrt (2.0f * ms); }
                lvl = det > 1.0e-7f ? onirique::gainToDb (det) : -140.0f;
                target = staticGr (lvl - thr, ratio, knee, range);
                // détecteur découplé (redresseur + condensateur) : il retient les crêtes et ne relâche qu'à la RELEASE ;
                // la réduction le suit à l'ATTACK. AUTO : deux condensateurs, un rapide (0,1 s) chargé tout de suite, un
                // lent (1,2 s) qui ne se charge qu'en ~0,4 s : un coup bref se relâche vite, une compression qui dure
                // se relâche lentement.
                if (target >= y1) { y1 = target; holdLeft = holdN; }
                else if (holdLeft > 0) --holdLeft;
                else y1 -= (float) (autoRel ? relFastA : relA) * (y1 - target);
                float y = y1;
                if (autoRel)
                {
                    ySlow += (float) (target > ySlow ? chargeA : relSlowA) * (target - ySlow);
                    y = std::max (y1, ySlow);
                }
                grDb += (float) (y > grDb ? atkA : 1.0) * (y - grDb);
            }
            const float ga = std::min (grDb, range);
            peakGr = std::max (peakGr, ga);
            if (grOut != nullptr) grOut[i] = ga;

            const float g = onirique::dbToGain (-ga) * gi;
            const float depth = std::min (1.0f, ga / 15.0f);
            for (int c = 0; c < numCh; ++c)
            {
                float y = ch[c][i] * g;
                if (h2 > 0.0f || h3 > 0.0f)
                {
                    y += h2 * depth * y * y;
                    y -= h3 * depth * y * y * y;
                    y = dc.process (y, c);
                }
                if (xf > 0.0f)
                {
                    // transformateur de sortie : seul l'extrême grave sature, très légèrement
                    lf[c] += xfmrC * (y - lf[c]);
                    y += 0.02f * (std::tanh (xf * lf[c]) / xf - lf[c]);
                }
                ch[c][i] = y * go;
            }
        }
        grMeter.store (peakGr, std::memory_order_relaxed);
    }

    float getGainReductionDb() const noexcept { return grMeter.load (std::memory_order_relaxed); }

    float staticGr (float o, float r, float W, float range) const noexcept
    {
        const float s = 1.0f - 1.0f / r;
        float gr;
        if (W <= 0.0f) gr = o > 0.0f ? s * o : 0.0f;
        else if (o <= -0.5f * W) gr = 0.0f;
        else if (o < 0.5f * W) gr = s * (o + 0.5f * W) * (o + 0.5f * W) / (2.0f * W);
        else gr = s * o;
        return std::min (gr, range);
    }

private:
    double coef (double seconds) const noexcept { return 1.0 - std::exp (-1.0 / (seconds * fs)); }

    double fs = 48000.0;
    int model = rmsClean;
    Controls ctl;
    double p = 0.0, rmsRelA = 0.001, chargeA = 0.0001, rmsA = 0.001, atkA = 0.01, relA = 0.001, relFastA = 0.001, relSlowA = 0.0001;
    float y1 = 0.0f, grDb = 0.0f, yFast = 0.0f, ySlow = 0.0f, ms = 0.0f, xfmrC = 0.01f, lf[2] {};
    int holdN = 0, holdLeft = 0;
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Multiplicative> inS { 1.0f }, outS { 1.0f }, keyS { 1.0f };
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> thrS { -18.0f };
    onirique::Biquad dc;
    std::atomic<float> grMeter { 0.0f };
};
} // namespace onecomp
