#pragma once

#include <juce_audio_basics/juce_audio_basics.h>
#include <atomic>
#include "../Biquad.h"
#include "../Common.h"

namespace onecomp
{
using onirique::Biquad;
using onirique::BiquadCoeffs;
using onirique::dbToGain;
using onirique::gainToDb;

/*  STYLE FET : le moteur de F76, repris À L'IDENTIQUE (legacy/Comp1176.h, figé pour les tests de nul).
    Toute la mathématique est celle d'origine : contre-réaction résolue sans délai, seuil et genou qui suivent le ratio,
    ALL (sur-compression, crête seule), relâchement de programme et mémoire, consonnes ignorées, couleur BLACK / BLUE
    (harmoniques 2 et 3, classe A, fer dans le grave, médiums), coupe DC.

    Ce qui change, c'est l'accès :
    - ATTACK et RELEASE en SECONDES. F76 les donnait en crans 1..7 (800 µs -> 20 µs, 1,1 s -> 50 ms) ; ces valeurs
      tombent au même endroit (attackSeconds / releaseSeconds), et la plage peut aller au-delà de l'appareil.
    - LA CLÉ : le détecteur peut écouter un autre signal que le son (sidechain externe, EQ de détection). Sans clé, il
      écoute le son comme avant, exactement. KEY GAIN déplace le point où la compression commence sans pousser le son
      dans l'étage (c'est ce que fait un THRESHOLD) ; à 0 dB, rien ne change.
    - LE FILTRE DU DÉTECTEUR (passe-haut 90 Hz 24 dB/oct, -3 dB au-dessus de 4 kHz) peut être coupé quand l'utilisateur
      pose son propre EQ de détection. Il est actif par défaut.
    - La réduction de gain est exposée par échantillon (pour l'écran et le RANGE du module). */
class FetEngine
{
public:
    struct Controls
    {
        float inputDb = 0.0f, outputDb = 0.0f;
        float attackSec = attackSeconds (3.0f), releaseSec = releaseSeconds (5.0f);
        int ratio = 0;            // 0 4:1, 1 8:1, 2 12:1, 3 20:1, 4 ALL
        int revision = 0;         // 0 BLACK, 1 BLUE
        float keyGainDb = 0.0f;   // seuil : gain du signal de détection seul
        bool styleDetector = true;
    };

    static float attackSeconds (float knob) noexcept  { return 800.0e-6f * std::pow (20.0f / 800.0f, (knob - 1.0f) / 6.0f); }
    static float releaseSeconds (float knob) noexcept { return 1.1f * std::pow (0.05f / 1.1f, (knob - 1.0f) / 6.0f); }

    void prepare (double sampleRate)
    {
        fs = sampleRate;
        inS.reset (fs, 0.03);
        outS.reset (fs, 0.03);
        keyS.reset (fs, 0.03);
        dc.setCoeffs (BiquadCoeffs::highpass (fs, 10.0, 0.707));
        scHp.setCoeffs (BiquadCoeffs::highpass (fs, 90.0, 0.5412));
        scHp2.setCoeffs (BiquadCoeffs::highpass (fs, 90.0, 1.3066));
        scHf.setCoeffs (BiquadCoeffs::highShelf (fs, std::min (4000.0, 0.4 * fs), 0.7, -3.0));
        mids.setCoeffs (BiquadCoeffs::peaking (fs, std::min (1800.0, 0.4 * fs), 0.8, 1.2));
        slowC = coefFor (0.040);
        briefRel = coefFor (0.025);
        rmsC = coefFor (0.003);
        memUp = coefFor (0.8);
        memDown = coefFor (2.5);
        ironC = (float) (1.0 - std::exp (-6.283185307179586 * 120.0 / fs));
        reset();
        updateTimes();
    }

    void reset() noexcept
    {
        gr = mem = ms = grSlow = 0.0f;
        dc.reset(); scHp.reset(); scHp2.reset(); scHf.reset(); mids.reset();
        iron[0] = iron[1] = 0.0f;
        grMeter.store (0.0f, std::memory_order_relaxed);
    }

    void setControls (const Controls& c, bool snap) noexcept
    {
        const float gi = dbToGain (c.inputDb), go = dbToGain (c.outputDb), gk = dbToGain (c.keyGainDb);
        if (snap) { inS.setCurrentAndTargetValue (gi); outS.setCurrentAndTargetValue (go); keyS.setCurrentAndTargetValue (gk); }
        else      { inS.setTargetValue (gi); outS.setTargetValue (go); keyS.setTargetValue (gk); }
        const int r = juce::jlimit (0, 4, c.ratio);
        const float a = juce::jlimit (5.0e-6f, 0.5f, c.attackSec), rl = juce::jlimit (0.01f, 5.0f, c.releaseSec);
        if (a != atkSec || rl != relSec || r != ratio)
        {
            atkSec = a; relSec = rl; ratio = r;
            updateTimes();
        }
        const bool b = c.revision == 1;
        if (b && ! blue) mids.reset();
        blue = b;
        styleDet = c.styleDetector;
    }

    /** ch : le son (traité sur place) ; key : la clé de détection (nullptr = le son lui-même) ; grOut : la réduction
        (dB, positive) par échantillon, ou nullptr */
    void process (float* const* ch, const float* const* key, int numCh, int n, float* grOut = nullptr) noexcept
    {
        static constexpr float kSlope[] { 3.0f, 7.0f, 11.0f, 19.0f, 30.0f };
        static constexpr float kThr[]   { -20.0f, -18.0f, -17.0f, -16.0f, -21.0f };
        static constexpr float kKnee[]  { 8.0f, 6.0f, 5.0f, 4.0f, 3.0f };
        const float k = kSlope[ratio], thr = kThr[ratio], knee = kKnee[ratio];
        const bool all = (ratio == 4);
        const float h2 = blue ? (all ? 0.22f : 0.11f) : (all ? 0.16f : 0.07f);
        const float h3 = blue ? 0.04f : 0.0f, classA = blue ? 0.10f : 0.06f;
        const float rmsShare = all ? 0.0f : 0.4f;

        float peakGr = 0.0f;
        for (int i = 0; i < n; ++i)
        {
            const float gi = inS.getNextValue(), go = outS.getNextValue(), gk = keyS.getNextValue();

            float pk = 0.0f, p2 = 0.0f;
            for (int c = 0; c < numCh; ++c)
            {
                // sans clé ni seuil déplacé : exactement le calcul d'origine (ch[c][i] * gi)
                const float k0 = key != nullptr ? key[c][i] * gi * gk : (gk == 1.0f ? ch[c][i] * gi : ch[c][i] * gi * gk);
                const float s = styleDet ? scHf.process (scHp2.process (scHp.process (k0, c), c), c) : k0;
                pk = std::max (pk, std::abs (s));
                p2 = std::max (p2, s * s);
            }
            ms += rmsC * (p2 - ms);
            const float det = std::sqrt ((1.0f - rmsShare) * pk * pk + rmsShare * 2.0f * ms);
            const float lvl = det > 1.0e-6f ? gainToDb (det) : -120.0f;
            const float over = lvl - thr;

            const float outEst = over - gr;
            const float kk = k * juce::jlimit (0.0f, 1.0f, (outEst + 0.5f * knee) / knee);
            const float extra = all ? 1.1f * std::max (0.0f, over) : 0.0f;

            const float brief = gr > 0.5f ? juce::jlimit (0.0f, 1.0f, 2.0f * (gr - grSlow) / gr) : 0.0f;
            const float rn = relCoef();
            const float rel = rn + brief * (briefRel - rn);

            float next;
            if (over <= 0.0f && extra <= 0.0f)
                next = gr * (1.0f - rel);
            else
            {
                auto solve = [&] (float c) { return (gr * (1.0f - c) + c * (kk * over + extra)) / (1.0f + c * kk); };
                next = solve (atk);
                if (next < gr) next = solve (rel);
            }
            gr = juce::jlimit (0.0f, 40.0f, next);
            grSlow += slowC * (gr - grSlow);
            mem += (gr > mem ? memUp : memDown) * (gr - mem);
            peakGr = std::max (peakGr, gr);
            if (grOut != nullptr) grOut[i] = gr;

            const float g = (gr > 1.0e-6f ? dbToGain (-gr) : 1.0f) * gi;
            const float fet = h2 * std::min (1.0f, gr / 12.0f);
            const float ironDrive = blue ? 1.5f + 0.10f * gr : 1.2f + 0.08f * gr;
            const float odd = h3 * std::min (1.0f, gr / 12.0f);
            for (int c = 0; c < numCh; ++c)
            {
                float y = ch[c][i] * g;
                y += fet * y * y;
                y -= odd * y * y * y;
                y = y / (1.0f + classA * y * y);
                iron[c] += ironC * (y - iron[c]);
                y += std::tanh (ironDrive * iron[c]) / ironDrive - iron[c];
                y = dc.process (y, c);
                if (blue) y = mids.process (y, c);
                ch[c][i] = y * go;
            }
        }
        grMeter.store (peakGr, std::memory_order_relaxed);
    }

    float getGainReductionDb() const noexcept { return grMeter.load (std::memory_order_relaxed); }

    void copyStateFrom (const FetEngine& o) noexcept
    {
        fs = o.fs; atkSec = o.atkSec; relSec = o.relSec; ratio = o.ratio; styleDet = o.styleDet;
        atk = o.atk; relBase = o.relBase; invRel = o.invRel; gr = o.gr; mem = o.mem; ms = o.ms; grSlow = o.grSlow;
        rmsC = o.rmsC; memUp = o.memUp; memDown = o.memDown; ironC = o.ironC; slowC = o.slowC; briefRel = o.briefRel;
        iron[0] = o.iron[0]; iron[1] = o.iron[1];
        inS = o.inS; outS = o.outS; keyS = o.keyS; dc = o.dc; scHp = o.scHp; scHp2 = o.scHp2; scHf = o.scHf; mids = o.mids; blue = o.blue;
    }

private:
    float coefFor (double seconds) const noexcept { return (float) (1.0 - std::exp (-1.0 / (seconds * fs))); }

    void updateTimes() noexcept
    {
        const bool all = (ratio == 4);
        atk = coefFor (atkSec * (all ? 1.4f : 1.0f));
        relBase = (float) (relSec * (all ? 0.7f : 1.0f));
        invRel = (float) (1.0 / (relBase * fs));
    }

    // relâchement de programme (d'origine) ; l'approximation x(1 - x/2) reste exacte à 1e-7 jusqu'à x ~ 5e-4, soit un
    // relâchement de 35 ms au rythme de base ; en dessous (plage étendue), on prend l'exponentielle exacte
    float relCoef() const noexcept
    {
        const float x = invRel / ((1.0f + 0.4f * std::min (1.0f, gr / 20.0f)) * (1.0f + 0.8f * std::min (1.0f, mem / 8.0f)));
        return x < 1.0e-3f ? x * (1.0f - 0.5f * x) : 1.0f - std::exp (-x);
    }

    double fs = 44100.0;
    float atkSec = attackSeconds (3.0f), relSec = releaseSeconds (5.0f);   // valeurs d'usine de F76 (crans 3 et 5)
    int ratio = 0;
    bool blue = false, styleDet = true;
    float atk = 0.5f, relBase = 0.2f, invRel = 1.0e-4f, gr = 0.0f, mem = 0.0f, ms = 0.0f, grSlow = 0.0f;
    float rmsC = 0.0f, memUp = 0.0f, memDown = 0.0f, ironC = 0.0f, slowC = 0.0f, briefRel = 0.0f, iron[2] {};
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Multiplicative> inS { 1.0f }, outS { 1.0f }, keyS { 1.0f };
    Biquad dc, scHp, scHp2, scHf, mids;
    std::atomic<float> grMeter { 0.0f };
};
} // namespace onecomp
