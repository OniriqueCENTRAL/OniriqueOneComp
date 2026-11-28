#pragma once

#include <juce_audio_basics/juce_audio_basics.h>
#include <atomic>
#include <cmath>
#include "../Biquad.h"
#include "../Common.h"

namespace onecomp
{
/*  CHARACTER : la couleur d'un module, indépendante du style de compression. Quatre circuits originaux, aux signatures
    harmoniques réellement différentes (mesurées par CharacterBench) :

      TUBE    : un étage triode à polarisation simple. La courbe est asymétrique (la grille conduit d'un côté) :
                l'HARMONIQUE 2 domine, l'écrêtage arrive tout en douceur. Chaleur, rondeur.
      DIODE   : une paire de diodes tête-bêche, légèrement dépareillées. L'écrêtage est plus franc et symétrique :
                l'HARMONIQUE 3 domine, avec une série d'impaires (5, 7) : un son plus dense, plus « serré ».
      BRIGHT  : seul l'aigu (au-dessus de ~2,5 kHz) traverse un étage doux, et ce qu'il y gagne est ajouté au son :
                la saturation porte sur le haut du spectre ; les harmoniques supérieures sortent, le grave reste net.
      VINTAGE : un transformateur et une bande : le fer sature d'abord le GRAVE (plus le son est bas, plus il colore),
                l'étage arrondit les crêtes avec un peu d'harmonique 2, un léger tassement des crêtes fortes, l'aigu adouci.

    DRIVE (0 à 100 %) : de 0 à +18 dB dans l'étage (un son à -12 dBFS y reste presque propre à 0 %), progressif, sans écrêtage numérique (toutes les courbes sont bornées
    en douceur). Compensation de gain : ce qui entre plus fort est rendu au même niveau (statique, puis suivi lent du
    niveau) : pousser DRIVE change la couleur, pas le volume.
    HARMONICS (0 à 100 %) : la part du son coloré (100 % = l'étage seul ; moins = mélange parallèle, en phase).
    OFF : le son passe sans aucun calcul.
    Le module le place AVANT (PRE : il colore aussi ce qu'entend le détecteur) ou APRÈS la compression (POST). */
class Character
{
public:
    enum Mode { off = 0, tube, diode, bright, vintage, numModes };

    void prepare (double sampleRate)
    {
        fs = sampleRate;
        driveS.reset (fs, 0.05); mixS.reset (fs, 0.05);
        driveS.setCurrentAndTargetValue (0.0f); mixS.setCurrentAndTargetValue (1.0f);
        emph.setCoeffs (onirique::BiquadCoeffs::highpass (fs, std::min (2500.0, 0.4 * fs), 0.707));
        deemph.setCoeffs (onirique::BiquadCoeffs::highShelf (fs, std::min (2500.0, 0.4 * fs), 0.6, -9.0));
        vintHf.setCoeffs (onirique::BiquadCoeffs::highShelf (fs, std::min (12000.0, 0.4 * fs), 0.6, -1.2));
        dc.setCoeffs (onirique::BiquadCoeffs::highpass (fs, 6.0, 0.707));
        lfA = (float) (1.0 - std::exp (-6.283185307179586 * 120.0 / fs));
        envA = (float) (1.0 - std::exp (-1.0 / (0.4 * fs)));
        sagA = (float) (1.0 - std::exp (-1.0 / (0.010 * fs)));
        reset();
    }

    void reset() noexcept
    {
        emph.reset(); deemph.reset(); vintHf.reset(); dc.reset();
        lf[0] = lf[1] = 0.0f; envIn = envOut = 1.0e-6f; sag = 0.0f; satE = sigE = 0.0;
        satMeter.store (-120.0f, std::memory_order_relaxed);
    }

    /** mode, DRIVE 0..1, HARMONICS 0..1 */
    void setParams (int m, float drive01, float harmonics01) noexcept
    {
        const int mm = juce::jlimit (0, numModes - 1, m);
        if (mm != mode) { mode = mm; reset(); }
        driveS.setTargetValue (juce::jlimit (0.0f, 1.0f, drive01));
        mixS.setTargetValue (juce::jlimit (0.0f, 1.0f, harmonics01));
    }
    int getMode() const noexcept { return mode; }

    void process (float* const* ch, int numCh, int n) noexcept
    {
        if (mode == off) { driveS.skip (n); mixS.skip (n); return; }
        for (int i = 0; i < n; ++i)
        {
            const float d01 = driveS.getNextValue(), mx = mixS.getNextValue();
            const float dg = onirique::dbToGain (18.0f * d01);           // gain dans l'étage
            float pin = 0.0f;
            for (int c = 0; c < numCh; ++c) pin += ch[c][i] * ch[c][i];
            for (int c = 0; c < numCh; ++c)
            {
                const float x = ch[c][i];
                float y = shape (x, dg, c);
                y = dc.process (y, c);
                const float diff = y - x;
                satE += (double) diff * diff; sigE += (double) x * x;
                ch[c][i] = x + mx * diff;
            }
            // compensation dynamique lente : la sortie colorée garde le niveau d'entrée (à ±0,5 dB sur une phrase)
            float pout = 0.0f;
            for (int c = 0; c < numCh; ++c) pout += ch[c][i] * ch[c][i];
            envIn += envA * (pin - envIn); envOut += envA * (pout - envOut);
            const float comp = envOut > 1.0e-10f && envIn > 1.0e-10f ? juce::jlimit (0.25f, 4.0f, std::sqrt (envIn / envOut)) : 1.0f;
            for (int c = 0; c < numCh; ++c) ch[c][i] *= comp;
        }
        // quantité de saturation : énergie de ce que l'étage ajoute, rapportée au signal (dB)
        if (sigE > 1.0e-12) satMeter.store ((float) (10.0 * std::log10 (satE / sigE + 1.0e-12)), std::memory_order_relaxed);
        satE *= 0.5; sigE *= 0.5;
    }

    /** ce que l'étage ajoute (dB sous le signal) : pour l'indicateur de saturation */
    float getSaturationDb() const noexcept { return satMeter.load (std::memory_order_relaxed); }

private:
    // chaque courbe : entrée x, gain dans l'étage g ; sortie au même niveau pour un petit signal (pente 1 à l'origine)
    float shape (float x, float g, int c) noexcept
    {
        switch (mode)
        {
            case tube:
            {
                // triode : le courant de plaque suit la loi de Child (tension ^ 1,5) : une courbure PAIRE dès les petits
                // niveaux (l'harmonique 2 domine) ; vers le bas, la coupure de la lampe arrive en douceur (softplus) ;
                // vers le haut, la grille conduit et arrondit les crêtes. Pente 1 à l'origine.
                const float u = 0.5f * g * x;
                const float t0 = 1.0f + 0.6f * u;
                const float t = t0 > 4.0f ? t0 : std::log1p (std::exp (8.0f * t0)) / 8.0f;   // coupure douce
                const float t1 = std::log1p (std::exp (8.0f)) / 8.0f;                      // t au repos (u = 0)
                float y = (t * std::sqrt (t) - t1 * std::sqrt (t1)) / (0.9f * std::sqrt (t1));
                if (y > 0.0f) y = std::tanh (0.6f * y) / 0.6f;                              // la grille conduit
                return y / (0.5f * g);
            }
            case diode:
            {
                // diodes tête-bêche : coude plus franc qu'une tanh (courbe « p-norme », p = 2,5), symétrique, donc des
                // harmoniques impaires nombreuses ; les deux diodes un peu dépareillées (6 %) : une pointe de paire
                const float u = 0.5f * g * x;
                const float a = u >= 0.0f ? 1.0f : 1.06f;
                const float v = u * a;
                const float y = v / std::pow (1.0f + std::pow (std::abs (v), 2.5f), 0.4f);
                return y / (a * 0.5f * g);
            }
            case bright:
            {
                // accentuation de l'aigu -> étage doux -> désaccentuation : la saturation porte sur le haut du spectre
                // seul l'aigu (au-dessus de ~2,5 kHz, isolé par un passe-haut) passe dans l'étage ; ce qu'il y gagne
                // (ses harmoniques, toutes au-dessus de 5 kHz) est ajouté au son : de l'éclat, un grave intact
                const float hpx = emph.process (x, c);
                const float k = g;
                return x + (std::tanh (k * hpx) / k - hpx);
            }
            case vintage:
            {
                // fer : le grave (sous ~120 Hz) sature d'abord ; étage arrondi (un peu d'harmonique 2) ; tassement lent
                lf[c] += lfA * (x - lf[c]);
                const float lfDrive = 2.5f * g;
                float y = x + (std::tanh (lfDrive * lf[c]) / lfDrive - lf[c]);
                const float u = 0.3f * g * y;
                const float lvl = std::abs (u);
                sag += sagA * (lvl - sag);
                const float squash = 1.0f / (1.0f + 0.08f * std::max (0.0f, sag - 0.5f));
                constexpr float b = 0.12f;
                const float tb = std::tanh (b), sl = 1.0f - tb * tb;
                y = (std::tanh (u * squash + b) - tb) / (sl * 0.3f * g);
                return vintHf.process (y, c);
            }
            default: return x;
        }
    }

    double fs = 48000.0;
    int mode = off;
    juce::SmoothedValue<float> driveS, mixS;
    onirique::Biquad emph, deemph, vintHf, dc;
    float lf[2] {}, lfA = 0.01f, envA = 1.0e-4f, sagA = 0.001f, envIn = 1.0e-6f, envOut = 1.0e-6f, sag = 0.0f;
    double satE = 0, sigE = 0;
    std::atomic<float> satMeter { -120.0f };
};
} // namespace onecomp
