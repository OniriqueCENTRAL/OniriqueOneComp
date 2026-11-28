#pragma once

#include <juce_audio_basics/juce_audio_basics.h>
#include <atomic>
#include "../Biquad.h"
#include "../Common.h"

namespace onecomp
{
/*  STYLE OPTICAL : le moteur de L2A, repris À L'IDENTIQUE (legacy/CompLA2A.h, figé pour les tests de nul), avec ses
    quatre modèles TUBE, GRAY, SILVER et L2 : cellule optique en contre-réaction (lumière L, attaque douce qui devient
    vive quand ça déborde, chute), mémoire M de la photorésistance (relâchement en deux temps), détecteur vocal,
    lampes qui chantent avec le niveau, transformateur, couleur de sortie.

    Ce que ONECOMP ajoute, sans rien changer au réglage d'origine :
    - ATTACK : multiplie les deux attaques de la cellule (le rapport douce / vive reste celui du modèle).
    - RELEASE : multiplie la chute de la lumière ET la mémoire (charge et vidage) : le relâchement en deux temps garde
      sa forme, plus vif ou plus long. Plus court que le modèle, la moyenne du détecteur raccourcit aussi. À 1 (position MODÈLE), ce sont exactement les temps du modèle.
    - RATIO continu : 0 = COMPRESS (k 2, ~3:1), 1 = LIMIT (k 9, ~10:1) ; entre les deux, la pente, le genou et la part
      de crête du détecteur glissent ensemble. L2 reste câblé en LIMIT, comme l'appareil.
    - PEAK REDUCTION au-delà de 100 (seuil plus bas que -45 dBFS) ; le THRESHOLD du module y est converti (-0,45 dB par cran).
    - LA CLÉ : un autre signal de détection (sidechain externe, EQ de détection) ; sans clé, le son comme avant.
      Le filtre du détecteur d'origine (passe-haut 70 Hz, plateau d'aigus du modèle) peut être coupé. */
class OptoEngine
{
public:
    // 0..3 : les modèles d'ONIRIQUE L2A (au bit près) ; 4..6 : les voicings OPTICAL de ONECOMP (même cellule)
    enum Model { tube = 0, gray, silver, early, smooth, vocal, vintage, numModels };

    struct Controls
    {
        float gainDb = 0.0f;
        float peak = 40.0f;          // 0..100 sur l'appareil ; jusqu'à 140 ici
        float ratio = 0.0f;          // 0 COMPRESS .. 1 LIMIT
        int model = tube;
        float attackScale = 1.0f, releaseScale = 1.0f;   // 1 = les temps du modèle
        bool styleDetector = true;
        float rangeDb = 60.0f;
        float holdSec = 0.0f;
    };

    void prepare (double sampleRate)
    {
        fs = sampleRate;
        gainS.reset (fs, 0.03);
        prS.reset (fs, 0.05);
        dc.setCoeffs (onirique::BiquadCoeffs::highpass (fs, 10.0, 0.707));
        scHp.setCoeffs (onirique::BiquadCoeffs::highpass (fs, 70.0, 0.5412));
        scHp2.setCoeffs (onirique::BiquadCoeffs::highpass (fs, 70.0, 1.3066));
        lvlC = coef (0.050);
        applyModel();
        reset();
    }

    void reset() noexcept
    {
        L = M = gr = lvl = ms = 0.0f; holdLeft = 0;
        dc.reset(); scHp.reset(); scHp2.reset(); scHf.reset(); outHf.reset();
        grMeter.store (0.0f, std::memory_order_relaxed);
    }

    void setControls (const Controls& c, bool snap) noexcept
    {
        const float g = onirique::dbToGain (c.gainDb), p = juce::jlimit (0.0f, 140.0f, c.peak);
        if (snap) { gainS.setCurrentAndTargetValue (g); prS.setCurrentAndTargetValue (p); }
        else      { gainS.setTargetValue (g); prS.setTargetValue (p); }
        ratio = juce::jlimit (0.0f, 1.0f, c.ratio);
        const int m = juce::jlimit (0, numModels - 1, c.model);
        const float as = juce::jlimit (0.05f, 20.0f, c.attackScale), rs = juce::jlimit (0.05f, 20.0f, c.releaseScale);
        if (m != model || as != atkScale || rs != relScale) { model = m; atkScale = as; relScale = rs; applyModel(); }
        styleDet = c.styleDetector;
        range = std::max (0.0f, c.rangeDb);
        holdN = (int) std::lround (std::max (0.0f, c.holdSec) * fs);
    }

    int getModel() const noexcept { return model; }
    bool limitIsForced() const noexcept { return model == early; }
    /** les temps réels du modèle choisi, avec ATTACK et RELEASE (pour l'affichage) */
    float attackMs() const noexcept  { return (float) (1000.0 * v.atkSlow * atkScale); }
    float releaseMs() const noexcept { return (float) (1000.0 * v.rel * relScale); }

    void process (float* const* ch, const float* const* key, int numCh, int n, float* grOut = nullptr, int keyCh = -1) noexcept
    {
        const float r = model == early ? 1.0f : ratio;
        // aux deux bouts, exactement les valeurs d'origine (COMPRESS : k 2 ; LIMIT : k 9)
        const float k = r <= 0.0f ? 2.0f : (r >= 1.0f ? 9.0f : 2.0f + 7.0f * r);
        const float knee = r <= 0.0f ? v.kneeComp : (r >= 1.0f ? v.kneeLimit : v.kneeComp + r * (v.kneeLimit - v.kneeComp));
        const float peakShare = r <= 0.0f ? v.peakComp : (r >= 1.0f ? v.peakLimit : v.peakComp + r * (v.peakLimit - v.peakComp));
        float peakGr = 0.0f;

        for (int i = 0; i < n; ++i)
        {
            const float go = gainS.getNextValue();
            const float pr = prS.getNextValue();

            float pk = 0.0f;
            for (int c = 0, nk = key != nullptr && keyCh > 0 ? keyCh : numCh; c < nk; ++c)
            {
                const float k0 = key != nullptr ? key[c][i] : ch[c][i];
                pk = std::max (pk, std::abs (styleDet ? scHf.process (scHp2.process (scHp.process (k0, c), c), c) : k0));
            }
            ms += msC * (pk * pk - ms);
            const float det = std::sqrt (peakShare * pk * pk + (1.0f - peakShare) * 2.0f * ms);
            const float over = (det > 1.0e-6f ? onirique::gainToDb (det) : -120.0f) - (0.0f - 0.45f * pr);

            const float outEst = over - gr;
            const float kk = k * juce::jlimit (0.0f, 1.0f, (outEst + 0.5f * knee) / knee);

            float next;
            if (over <= 0.0f || pr < 0.01f)
                next = L * (1.0f - lRel);
            else
            {
                const float atk = lAtkSlow + (lAtkFast - lAtkSlow) * juce::jlimit (0.0f, 1.0f, (outEst - 4.0f) / 10.0f);
                auto solve = [&] (float c) { return (L * (1.0f - c) + c * kk * over) / (1.0f + c * kk); };
                next = solve (atk);
                if (next < L) next = solve (lRel);
            }
            if (holdN > 0) { if (next >= L) holdLeft = holdN; else if (holdLeft > 0) { --holdLeft; next = L; } }
            L = juce::jlimit (0.0f, 40.0f, next);
            M += (L > M ? mUp : mDown) * (L - M);
            gr = std::max (L, v.memShare * M);
            const float ga = std::min (gr, range);
            peakGr = std::max (peakGr, ga);
            if (grOut != nullptr) grOut[i] = ga;

            const float g = ga > 1.0e-6f ? onirique::dbToGain (-ga) : 1.0f;
            float mx = 0.0f;
            for (int c = 0; c < numCh; ++c) mx = std::max (mx, std::abs (ch[c][i] * g));
            lvl += lvlC * (mx - lvl);
            const float h2 = v.h2Base + v.h2Grow * std::min (1.0f, lvl * 2.0f);
            for (int c = 0; c < numCh; ++c)
            {
                float y = ch[c][i] * g;
                y += h2 * y * y;
                y = y / (1.0f + v.xfmr * y * y);
                y = dc.process (y, c);
                if (colour) y = outHf.process (y, c);
                ch[c][i] = y * go;
            }
        }
        grMeter.store (peakGr, std::memory_order_relaxed);
    }

    float getGainReductionDb() const noexcept { return grMeter.load (std::memory_order_relaxed); }

    void copyStateFrom (const OptoEngine& o) noexcept
    {
        fs = o.fs; range = o.range; holdN = o.holdN; holdLeft = o.holdLeft; ratio = o.ratio; model = o.model; v = o.v; colour = o.colour; outHf = o.outHf; atkScale = o.atkScale; relScale = o.relScale;
        styleDet = o.styleDet;
        lAtkSlow = o.lAtkSlow; lAtkFast = o.lAtkFast; lRel = o.lRel; mUp = o.mUp; mDown = o.mDown; lvlC = o.lvlC; msC = o.msC;
        L = o.L; M = o.M; gr = o.gr; lvl = o.lvl; ms = o.ms;
        gainS = o.gainS; prS = o.prS; dc = o.dc; scHp = o.scHp; scHp2 = o.scHp2; scHf = o.scHf;
    }

private:
    float coef (double seconds) const noexcept { return (float) (1.0 - std::exp (-1.0 / (seconds * fs))); }

    struct Voicing
    {
        double atkSlow, atkFast, rel, memUp, memDown;
        float memShare;
        float kneeComp, kneeLimit, peakComp, peakLimit;
        float h2Base, h2Grow, xfmr;
        float scEmphDb;
        double outHz; float outDb;
    };
    // la table d'origine, inchangée (legacy/CompLA2A.h)
    static Voicing voicing (int m) noexcept
    {
        switch (m)
        {
            case gray:   return { 0.010, 0.0045, 0.075, 1.4, 4.5,  0.38f, 15.0f, 6.0f, 0.12f, 0.50f, 0.022f, 0.065f, 0.05f, 1.5f,  9000.0, -1.5f };
            case silver: return { 0.004, 0.0018, 0.040, 1.2, 2.5,  0.22f, 12.0f, 5.0f, 0.30f, 0.60f, 0.008f, 0.030f, 0.02f, 1.5f,  9000.0,  0.0f };
            case early:  return { 0.030, 0.0140, 0.110, 2.0, 6.0,  0.45f, 14.0f, 10.0f, 0.15f, 0.40f, 0.020f, 0.060f, 0.05f, 0.5f, 7000.0, -2.5f };
            // OPTICAL SMOOTH : cellule plus lente et genou plus large : la compression s'installe sans qu'on l'entende
            case smooth: return { 0.020, 0.0080, 0.120, 2.5, 6.0,  0.40f, 20.0f, 9.0f, 0.08f, 0.40f, 0.010f, 0.030f, 0.03f, 0.0f,  9000.0,  0.0f };
            // OPTICAL VOCAL : détecteur plus sensible à la présence (+4,5 dB au-dessus de 3 kHz), cellule plus vive,
            // mémoire courte : la voix est stabilisée phrase par phrase sans traîner
            case vocal:  return { 0.008, 0.0030, 0.050, 1.2, 3.0,  0.25f, 12.0f, 6.0f, 0.20f, 0.50f, 0.012f, 0.040f, 0.035f, 4.5f, 9000.0,  0.0f };
            // OPTICAL VINTAGE : cellule ancienne (lente, longue mémoire), lampes et transformateur plus chargés, aigu adouci
            case vintage:return { 0.015, 0.0060, 0.090, 1.8, 5.5,  0.42f, 15.0f, 8.0f, 0.12f, 0.45f, 0.030f, 0.085f, 0.07f, 1.0f,  8000.0, -2.0f };
            default:     return { 0.010, 0.0040, 0.060, 1.5, 3.5,  0.30f, 14.0f, 6.0f, 0.15f, 0.50f, 0.015f, 0.050f, 0.04f, 1.5f,  9000.0,  0.0f };
        }
    }
    void applyModel() noexcept
    {
        v = voicing (model);
        // à 1, exactement coef (temps du modèle) comme l'original
        lAtkSlow = coef (atkScale == 1.0f ? v.atkSlow : v.atkSlow * atkScale);
        lAtkFast = coef (atkScale == 1.0f ? v.atkFast : v.atkFast * atkScale);
        lRel = coef (relScale == 1.0f ? v.rel : v.rel * relScale);
        mUp = coef (relScale == 1.0f ? v.memUp : v.memUp * relScale);
        mDown = coef (relScale == 1.0f ? v.memDown : v.memDown * relScale);
        // la moyenne du détecteur (12 ms) freine aussi la retombée : quand RELEASE raccourcit, elle raccourcit avec
        // (jamais sous 1,5 ms) ; à 1 et au-dessus, celle d'origine
        msC = coef (relScale >= 1.0f ? 0.012 : std::max (0.0015, 0.012 * relScale));
        scHf.setCoeffs (onirique::BiquadCoeffs::highShelf (fs, std::min (3000.0, 0.4 * fs), 0.7, v.scEmphDb));
        colour = std::abs (v.outDb) > 0.01f;
        if (colour) outHf.setCoeffs (onirique::BiquadCoeffs::highShelf (fs, std::min (v.outHz, 0.4 * fs), 0.6, v.outDb));
    }

    double fs = 44100.0;
    int model = tube;
    Voicing v = voicing (tube);
    bool colour = false, styleDet = true;
    float range = 60.0f;
    int holdN = 0, holdLeft = 0;
    float ratio = 0.0f, atkScale = 1.0f, relScale = 1.0f;
    float lAtkSlow = 0, lAtkFast = 0, lRel = 0, mUp = 0, mDown = 0, lvlC = 0, msC = 0;
    float L = 0, M = 0, gr = 0, lvl = 0, ms = 0;
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Multiplicative> gainS { 1.0f };
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> prS;
    onirique::Biquad dc, scHp, scHp2, scHf, outHf;
    std::atomic<float> grMeter { 0.0f };
};
} // namespace onecomp
