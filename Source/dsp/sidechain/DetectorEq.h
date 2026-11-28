#pragma once

#include <array>
#include <complex>
#include <cmath>
#include "../Biquad.h"

namespace onecomp
{
/*  L'EQ DE DÉTECTION d'un module : jusqu'à 6 bandes, sur le SEUL chemin du détecteur (jamais sur le son).
    Types : LOW CUT, HIGH CUT (Butterworth de 12 à 96 dB/oct ; 96 = BRICKWALL), BELL, LOW SHELF, HIGH SHELF, NOTCH,
    BAND PASS, ALL PASS. Chaque bande : fréquence, gain, Q, pente, ON/OFF, SOLO, et sa place : STEREO (gauche et droite),
    MID ou SIDE (la bande ne filtre que le milieu, ou que les côtés ; le reste passe tel quel).
    SOLO : la clé n'est plus que la zone de cette bande (passe-bande à sa fréquence et sa largeur) : on entend, avec
    AUDITION, exactement ce qui déclenche la compression dans cette zone. */
class DetectorEq
{
public:
    static constexpr int kBands = 6, kMaxSections = 8;
    enum Type { lowCut = 0, highCut, bell, lowShelf, highShelf, notch, bandPass, allPass, numTypes };
    enum Place { stereo = 0, mid, side };

    struct Band { bool on = false; int type = bell; float hz = 1000.0f, gainDb = 0.0f, q = 0.707f; int slope = 24; int place = stereo; bool solo = false; };

    void prepare (double sampleRate) { fs = sampleRate; for (auto& b : st) b.dirty = true; reset(); }
    void reset() noexcept { for (auto& b : st) for (auto& s : b.sec) s.reset(); soloBp.reset(); }

    void setBand (int i, const Band& b) noexcept
    {
        auto& s = st[(size_t) i];
        if (b.on != s.cfg.on || b.type != s.cfg.type || b.hz != s.cfg.hz || b.gainDb != s.cfg.gainDb || b.q != s.cfg.q
            || b.slope != s.cfg.slope || b.place != s.cfg.place || b.solo != s.cfg.solo)
        {
            const bool reshape = b.type != s.cfg.type || b.slope != s.cfg.slope || b.place != s.cfg.place;
            s.cfg = b; s.dirty = true;
            if (reshape) for (auto& q : s.sec) q.reset();
        }
    }
    const Band& band (int i) const noexcept { return st[(size_t) i].cfg; }

    /** calcule les filtres des bandes modifiées (l'interface l'appelle avant responseDb) */
    void updateDesign() noexcept { for (int i = 0; i < kBands; ++i) if (st[(size_t) i].dirty) design (i); }

    bool anyActive() const noexcept { for (auto& b : st) if (b.cfg.on) return true; return false; }

    /** filtre la clé (2 canaux, sur place) */
    void process (float* const* key, int numCh, int n) noexcept
    {
        int soloIdx = -1;
        for (int i = 0; i < kBands; ++i) { if (st[(size_t) i].dirty) design (i); if (st[(size_t) i].cfg.on && st[(size_t) i].cfg.solo) soloIdx = i; }
        for (int i = 0; i < kBands; ++i)
        {
            auto& b = st[(size_t) i];
            if (! b.cfg.on || b.nSec == 0) continue;
            const bool ms = numCh == 2 && b.cfg.place != stereo;
            for (int k = 0; k < n; ++k)
            {
                if (ms)
                {
                    const float l = key[0][k], r = key[1][k];
                    float m = 0.5f * (l + r), s = 0.5f * (l - r);
                    float& t = b.cfg.place == mid ? m : s;
                    for (int j = 0; j < b.nSec; ++j) t = b.sec[(size_t) j].process (t, 0);
                    key[0][k] = m + s; key[1][k] = m - s;
                }
                else
                    for (int c = 0; c < numCh; ++c)
                    {
                        float x = key[c][k];
                        for (int j = 0; j < b.nSec; ++j) x = b.sec[(size_t) j].process (x, c);
                        key[c][k] = x;
                    }
            }
        }
        if (soloIdx >= 0)
        {
            const auto& c = st[(size_t) soloIdx].cfg;
            if (soloHz != c.hz || soloQ != c.q) { soloHz = c.hz; soloQ = c.q; soloBp.setCoeffs (onirique::BiquadCoeffs::bandpass (fs, c.hz, std::max (0.3f, c.q))); }
            for (int ch = 0; ch < numCh; ++ch) for (int k = 0; k < n; ++k) key[ch][k] = soloBp.process (key[ch][k], ch);
        }
    }

    /** la courbe (dB) à f Hz, pour l'écran (la place MID / SIDE n'est pas distinguée ici) */
    float responseDb (double f) const noexcept
    {
        std::complex<double> h (1.0, 0.0);
        for (auto& b : st)
            if (b.cfg.on) for (int j = 0; j < b.nSec; ++j) h *= b.coef[(size_t) j].response (fs, f);
        return (float) (20.0 * std::log10 (std::max (1.0e-9, std::abs (h))));
    }
    float bandResponseDb (int i, double f) const noexcept
    {
        std::complex<double> h (1.0, 0.0);
        const auto& b = st[(size_t) i];
        for (int j = 0; j < b.nSec; ++j) h *= b.coef[(size_t) j].response (fs, f);
        return (float) (20.0 * std::log10 (std::max (1.0e-9, std::abs (h))));
    }

private:
    struct State
    {
        Band cfg; bool dirty = true; int nSec = 0;
        std::array<onirique::Biquad, kMaxSections> sec;
        std::array<onirique::BiquadCoeffs, kMaxSections> coef;
    };

    static onirique::BiquadCoeffs lowpass1 (double fs, double f) noexcept
    {
        const double K = std::tan (3.141592653589793 * onirique::BiquadCoeffs::clampFreq (fs, f) / fs);
        return onirique::BiquadCoeffs::make (K, K, 0.0, 1.0 + K, K - 1.0, 0.0);
    }
    static onirique::BiquadCoeffs notchC (double fs, double f, double q) noexcept
    {
        const double w0 = 6.283185307179586 * onirique::BiquadCoeffs::clampFreq (fs, f) / fs;
        const double cw = std::cos (w0), alpha = std::sin (w0) / (2.0 * q);
        return onirique::BiquadCoeffs::make (1.0, -2.0 * cw, 1.0, 1.0 + alpha, -2.0 * cw, 1.0 - alpha);
    }

    void design (int i) noexcept
    {
        auto& s = st[(size_t) i];
        s.dirty = false;
        const auto& c = s.cfg;
        const double f = c.hz, q = std::max (0.1f, c.q);
        int n = 0;
        auto add = [&] (const onirique::BiquadCoeffs& k) { if (n < kMaxSections) { s.coef[(size_t) n] = k; s.sec[(size_t) n].setCoeffs (k); ++n; } };
        switch (c.type)
        {
            case lowCut: case highCut:
            {
                // Butterworth d'ordre N = pente / 6 : N/2 sections du 2e ordre (Q des pôles), + une du 1er ordre si N impair
                const int order = std::max (1, std::min (16, c.slope / 6));
                for (int k = 0; k < order / 2; ++k)
                {
                    const double qk = 1.0 / (2.0 * std::cos (3.141592653589793 * (2.0 * k + 1.0) / (2.0 * order)));
                    add (c.type == lowCut ? onirique::BiquadCoeffs::highpass (fs, f, qk) : onirique::BiquadCoeffs::lowpass (fs, f, qk));
                }
                if (order % 2 == 1) add (c.type == lowCut ? onirique::BiquadCoeffs::highpass1 (fs, f) : lowpass1 (fs, f));
                break;
            }
            case bell:      add (onirique::BiquadCoeffs::peaking (fs, f, q, c.gainDb)); break;
            case lowShelf:  add (onirique::BiquadCoeffs::lowShelf (fs, f, q, c.gainDb)); break;
            case highShelf: add (onirique::BiquadCoeffs::highShelf (fs, f, q, c.gainDb)); break;
            case notch:     add (notchC (fs, f, q)); break;
            case bandPass:  add (onirique::BiquadCoeffs::bandpass (fs, f, q)); break;
            case allPass:   add (onirique::BiquadCoeffs::allpass (fs, f, q)); break;
            default: break;
        }
        s.nSec = n;
    }

    double fs = 48000.0;
    std::array<State, kBands> st;
    onirique::Biquad soloBp;
    float soloHz = -1.0f, soloQ = -1.0f;
};
} // namespace onecomp
