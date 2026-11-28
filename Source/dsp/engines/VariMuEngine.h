#pragma once

#include <juce_audio_basics/juce_audio_basics.h>
#include <atomic>
#include "../Biquad.h"
#include "../Common.h"

namespace onecomp
{
/*  STYLES TUBE / VARI-MU : le compresseur à lampes à pente variable (« variable-mu »), modèle original bâti sur le
    principe physique de ces appareils (Fairchild 660/670, Manley Variable Mu, Altec 436…), sans schéma constructeur.

    - L'ATTÉNUATEUR, c'est la lampe : une lampe à pente variable (« remote cutoff ») amplifie moins quand sa grille est
      polarisée plus négativement. Le gain suit une loi exponentielle de la tension de commande Vc, qui se creuse de
      plus en plus : gain (dB) = -8,686 · (Vc + b · Vc²). C'est elle qui fait le caractère : la compression commence
      doucement, puis le RATIO MONTE AVEC LE NIVEAU (d'environ 1,5:1 près du seuil jusqu'à une limitation franche).
    - CONTRE-RÉACTION : la chaîne latérale redresse la SORTIE de la lampe (crête, double alternance) ; au-dessus du
      seuil, elle charge un condensateur (Vc). ATTACK et RELEASE sont la charge et la décharge de ce condensateur.
      RATIO règle le gain de la chaîne latérale (combien Vc monte pour un dB de dépassement).
    - AUTO RELEASE : les constantes de temps « de programme » de l'appareil (positions 5 et 6 du Fairchild 670) :
      plusieurs condensateurs en parallèle, un rapide qui suit les transitoires, des lents (2 s, 10 s) qui ne se chargent
      que quand la compression dure ; le relâchement s'allonge tout seul sur une phrase ou un mix dense.
    - LA LAMPE COLORE AVEC LA RÉDUCTION : en se polarisant, elle quitte sa zone linéaire ; la distorsion croît avec la
      compression. Montage symétrique (push-pull) : surtout de l'harmonique 3, l'harmonique 2 s'annule en grande partie.
      Montage simple : l'harmonique 2 domine. Transformateurs d'entrée et de sortie : saturation du grave et léger
      arrondi de l'aigu.

    Les trois styles :
      TUBE WARM    : montage simple (harmonique 2 chaude), genou très doux, attaque 20 ms, relâchement 400 ms.
      VARI-MU      : montage symétrique, le plus propre et le plus « collant » (mastering, bus), attaque 25 ms,
                     relâchement 600 ms, transformateurs discrets.
      TUBE VINTAGE : le grand limiteur des années 50-60 : attaque très rapide (0,4 ms), contre-réaction plus forte,
                     transformateurs plus présents (grave qui sature, aigu adouci), plus d'harmoniques. */
class VariMuEngine
{
public:
    enum Model { warm = 0, variMu, vintage, numModels };

    struct Controls
    {
        float thresholdDb = -18.0f, ratio = 4.0f;
        float attackSec = 0.025f, releaseSec = 0.6f;
        bool autoRelease = false;
        float rangeDb = 60.0f, holdSec = 0.0f;
        float inputDb = 0.0f, outputDb = 0.0f, keyGainDb = 0.0f;
    };

    static Controls defaults (int m) noexcept
    {
        Controls c;
        switch (m)
        {
            case warm:    c.attackSec = 0.020f; c.releaseSec = 0.400f; c.ratio = 3.0f; break;
            case vintage: c.attackSec = 0.0004f; c.releaseSec = 0.300f; c.ratio = 6.0f; break;
            default:      c.attackSec = 0.025f; c.releaseSec = 0.600f; c.ratio = 4.0f; break;
        }
        return c;
    }

    struct Voicing { float curve, h2, h3, xfmrDrive, xfmrMix, hfDb; double hfHz; };
    static Voicing voicing (int m) noexcept
    {
        //                         courbe  h2      h3      fer    part fer aigus  fréq
        switch (m)
        {
            case warm:    return { 0.18f, 0.050f, 0.008f, 1.4f, 0.04f, -0.5f, 14000.0 };
            case vintage: return { 0.10f, 0.012f, 0.030f, 2.2f, 0.10f, -1.5f, 10000.0 };
            default:      return { 0.14f, 0.0012f, 0.022f, 1.2f, 0.03f, -0.3f, 16000.0 };
        }
    }

    void prepare (double sampleRate)
    {
        fs = sampleRate;
        inS.reset (fs, 0.03); outS.reset (fs, 0.03); keyS.reset (fs, 0.03); thrS.reset (fs, 0.03);
        dc.setCoeffs (onirique::BiquadCoeffs::highpass (fs, 8.0, 0.707));
        ironC = (float) (1.0 - std::exp (-6.283185307179586 * 90.0 / fs));
        applyModel();
        setControls (ctl, true);
        reset();
    }

    void reset() noexcept
    {
        vc = vSlow1 = vSlow2 = 0.0f; prevOut = 0.0f; holdLeft = 0; iron[0] = iron[1] = 0.0f;
        dc.reset(); hf.reset();
        grMeter.store (0.0f, std::memory_order_relaxed);
    }

    void setModel (int m) noexcept { m = juce::jlimit (0, numModels - 1, m); if (m != model) { model = m; applyModel(); } }
    int getModel() const noexcept { return model; }

    void setControls (const Controls& c, bool snap) noexcept
    {
        ctl = c;
        const float gi = onirique::dbToGain (c.inputDb), go = onirique::dbToGain (c.outputDb), gk = onirique::dbToGain (c.keyGainDb);
        const float thLin = onirique::dbToGain (c.thresholdDb);
        if (snap) { inS.setCurrentAndTargetValue (gi); outS.setCurrentAndTargetValue (go); keyS.setCurrentAndTargetValue (gk); thrS.setCurrentAndTargetValue (thLin); }
        else      { inS.setTargetValue (gi); outS.setTargetValue (go); keyS.setTargetValue (gk); thrS.setTargetValue (thLin); }
        // la contre-réaction accélère la charge (le gain de boucle) : le condensateur est deux fois plus lent que l'ATTACK
        // affichée, pour que l'attaque MESURÉE (63 %) tombe sur la valeur réglée
        atkA = (float) coef (std::max (5.0e-5, 2.0 * (double) c.attackSec));
        relA = (float) coef (std::max (0.02, (double) c.releaseSec));
        slow1A = (float) coef (2.0); slow2A = (float) coef (10.0);
        chg1A = (float) coef (0.3); chg2A = (float) coef (1.5);
        // RATIO -> gain de la chaîne latérale : combien la commande monte par unité de dépassement (relatif au seuil)
        scGain = 0.55f * std::max (0.0f, std::max (1.0f, c.ratio) - 1.0f);
        holdN = (int) std::lround (std::max (0.0f, c.holdSec) * fs);
    }

    void process (float* const* ch, const float* const* key, int numCh, int n, float* grOut = nullptr, int keyCh = -1) noexcept
    {
        const int nk = key != nullptr && keyCh > 0 ? keyCh : numCh;
        const float range = std::max (0.0f, ctl.rangeDb);
        const bool autoRel = ctl.autoRelease;
        float peakGr = 0.0f;
        for (int i = 0; i < n; ++i)
        {
            const float gi = inS.getNextValue(), go = outS.getNextValue(), gk = keyS.getNextValue(), th = thrS.getNextValue();
            // gain de la lampe pour la commande actuelle
            const float grNow = std::min (range, 8.686f * (vc + v.curve * vc * vc));
            const float g = onirique::dbToGain (-grNow);
            // chaîne latérale : la sortie (contre-réaction), ou la clé passée par le même gain (sidechain externe)
            float rect = 0.0f;
            for (int c = 0; c < nk; ++c)
                rect = std::max (rect, std::abs ((key != nullptr ? key[c][i] : ch[c][i]) * gi * gk * g));
            // au-dessus du seuil, le redresseur charge le condensateur (en proportion du dépassement relatif)
            const float drive = rect > th ? scGain * (rect / th - 1.0f) : 0.0f;
            const float want = std::min (drive, 6.0f);
            if (want > vc) { vc += atkA * (want - vc); holdLeft = holdN; }
            else if (holdLeft > 0) --holdLeft;
            else if (autoRel)
            {
                // constantes de programme : les condensateurs lents se chargent quand la compression dure, et retiennent
                vSlow1 += (vc > vSlow1 ? chg1A : slow1A) * (vc - vSlow1);
                vSlow2 += (vc > vSlow2 ? chg2A : slow2A) * (vc - vSlow2);
                const float floorV = std::max (0.6f * vSlow1, 0.4f * vSlow2);
                vc = std::max (std::max (want, floorV), vc - relA * vc);
            }
            else vc = std::max (want, vc - relA * vc);   // le condensateur se décharge dans sa résistance

            peakGr = std::max (peakGr, grNow);
            if (grOut != nullptr) grOut[i] = grNow;

            // la lampe : distorsion qui croît avec la polarisation (la réduction), puis les transformateurs
            const float bias = std::min (1.0f, grNow / 14.0f);
            const float h2 = v.h2 * (0.15f + 0.85f * bias), h3 = v.h3 * (0.2f + 0.8f * bias);
            const float drv = v.xfmrDrive * (1.0f + 0.04f * grNow);
            for (int c = 0; c < numCh; ++c)
            {
                float y = ch[c][i] * gi * g;
                y += h2 * y * y;
                y -= h3 * y * y * y;
                y = dc.process (y, c);
                iron[c] += ironC * (y - iron[c]);
                y += v.xfmrMix * (std::tanh (drv * iron[c]) / drv - iron[c]) * 10.0f;
                if (v.hfDb != 0.0f) y = hf.process (y, c);
                ch[c][i] = y * go;
            }
        }
        grMeter.store (peakGr, std::memory_order_relaxed);
    }

    float getGainReductionDb() const noexcept { return grMeter.load (std::memory_order_relaxed); }

private:
    double coef (double seconds) const noexcept { return 1.0 - std::exp (-1.0 / (seconds * fs)); }
    void applyModel() noexcept
    {
        v = voicing (model);
        hf.setCoeffs (onirique::BiquadCoeffs::highShelf (fs, std::min (v.hfHz, 0.4 * fs), 0.6, v.hfDb));
    }

    double fs = 48000.0;
    int model = variMu;
    Voicing v = voicing (variMu);
    Controls ctl;
    float vc = 0, vSlow1 = 0, vSlow2 = 0, prevOut = 0, atkA = 0.01f, relA = 0.001f, slow1A = 0, slow2A = 0, chg1A = 0, chg2A = 0;
    float scGain = 1.0f, ironC = 0.01f, iron[2] {};
    int holdN = 0, holdLeft = 0;
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Multiplicative> inS { 1.0f }, outS { 1.0f }, keyS { 1.0f }, thrS { 0.125f };
    onirique::Biquad dc, hf;
    std::atomic<float> grMeter { 0.0f };
};
} // namespace onecomp
