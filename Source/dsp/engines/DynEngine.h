#pragma once

#include <juce_audio_basics/juce_audio_basics.h>
#include <atomic>
#include <array>
#include "../Biquad.h"
#include "../Common.h"

namespace onecomp
{
/*  STYLES MODERN (numériques, sans appareil d'origine à imiter : chacun est défini par ce qu'il doit faire). Un même calculateur de gain (domaine logarithmique), avec des
    VOICINGS qui changent réellement le comportement : topologie (anticipation ou contre-réaction), détecteur (crête,
    RMS et sa fenêtre, filtrage), forme du genou, ballistique (lissage simple ou à deux pôles, relâchement linéaire en
    gain pour le pompage, relâchement de programme), ratio qui dépend du niveau (lampes à pente variable), compression
    ascendante, trois bandes (TTM), et couleur propre (harmoniques, transformateur, aigus).

    Réglages communs : THRESHOLD, RATIO, KNEE, ATTACK, RELEASE, AUTO RELEASE, RANGE, HOLD, INPUT, OUTPUT, KEY GAIN.
    La réduction (ou l'augmentation, en ascendant) est exposée par échantillon, en dB (positive = réduction). */
class DynEngine
{
public:
    enum Style
    {
        clean = 0, versatile, smooth, mastering, vocal, pumping, upward, ttm,
        numStyles
    };

    struct Controls
    {
        float thresholdDb = -18.0f, ratio = 4.0f, kneeDb = 6.0f;
        float attackSec = 0.010f, releaseSec = 0.150f;
        bool autoRelease = false;
        float rangeDb = 60.0f, holdSec = 0.0f;
        float inputDb = 0.0f, outputDb = 0.0f, keyGainDb = 0.0f;
    };

    struct Voicing
    {
        bool feedback;        // le détecteur voit la sortie (résolu sans délai)
        float peakShare;      // part de crête du détecteur (le reste : RMS)
        double rmsSec;        // fenêtre RMS
        double detHpHz;       // passe-haut du détecteur (0 : aucun)
        int smoothPoles;      // 1 : lissage simple ; 2 : deux pôles (modulation plus douce, moins de distorsion)
        bool linearRelease;   // relâchement en gain linéaire (le « souffle » du pompage)
        float progRelease;    // relâchement de programme 0..1 (plus long quand la compression dure)
        float variMu;         // ratio qui monte avec la réduction (dB pour atteindre le ratio réglé ; 0 : aucun)
        float punch;          // 0..1 : l'attaque laisse passer la toute première crête (transitoire)
        bool autoKneeRatio;   // VOCAL : genou et ratio suivent la distance au seuil
        float h2, h3, xfmr;   // couleur : harmoniques 2 et 3 (avec la réduction), transformateur
        float hfDb;           // aigus de sortie (plateau à 12 kHz)
    };

    static Voicing voicing (int s) noexcept
    {
        //                          fb     crête  rms     hp     pôles linRel prog  variMu punch auto   h2      h3      xfmr   aigus
        switch (s)
        {
            case clean:       return { false, 0.40f, 0.004, 0.0,   2, false, 0.6f, 0.0f,  0.0f, false, 0.0f,   0.0f,   0.0f,  0.0f };
            case versatile:   return { false, 0.50f, 0.006, 20.0,  1, false, 0.4f, 0.0f,  0.5f, false, 0.0f,   0.0f,   0.0f,  0.0f };
            case smooth:      return { false, 0.05f, 0.030, 20.0,  2, false, 0.8f, 0.0f,  0.0f, false, 0.0f,   0.0f,   0.0f,  0.0f };
            case mastering:   return { false, 0.70f, 0.003, 0.0,   2, false, 0.5f, 0.0f,  0.0f, false, 0.0f,   0.0f,   0.0f,  0.0f };
            case vocal:       return { false, 0.30f, 0.008, 90.0,  2, false, 0.6f, 0.0f,  0.2f, true,  0.0f,   0.0f,   0.0f,  0.0f };
            case pumping:     return { false, 0.60f, 0.004, 0.0,   1, true,  0.0f, 0.0f,  0.0f, false, 0.0f,   0.0f,   0.0f,  0.0f };
            case upward:      return { false, 0.10f, 0.020, 30.0,  2, false, 0.3f, 0.0f,  0.0f, false, 0.0f,   0.0f,   0.0f,  0.0f };
            default:          return { false, 0.20f, 0.012, 0.0,   2, false, 0.4f, 0.0f,  0.0f, false, 0.0f,   0.0f,   0.0f,  0.0f };   // ttm
        }
    }

    void prepare (double sampleRate)
    {
        fs = sampleRate;
        inS.reset (fs, 0.03); outS.reset (fs, 0.03); keyS.reset (fs, 0.03); thrS.reset (fs, 0.03);
        dc.setCoeffs (onirique::BiquadCoeffs::highpass (fs, 10.0, 0.707));
        // TTM : trois bandes Linkwitz-Riley 24 dB/oct à 90 Hz et 2,5 kHz, phases alignées (passe-tout sur la bande basse)
        for (int b = 0; b < 2; ++b)
        {
            const double f = b == 0 ? 90.0 : 2500.0;
            for (int j = 0; j < 2; ++j) { lp[b][j].setCoeffs (onirique::BiquadCoeffs::lowpass (fs, f, 0.7071067811865476)); hp[b][j].setCoeffs (onirique::BiquadCoeffs::highpass (fs, f, 0.7071067811865476)); }
        }
        apLow.setCoeffs (onirique::BiquadCoeffs::allpass (fs, 2500.0, 0.7071067811865476));
        hf.setCoeffs (onirique::BiquadCoeffs::highShelf (fs, std::min (12000.0, 0.4 * fs), 0.7, 0.0));
        coef2 = coef (0.0008);
        coef3 = coef (0.050);
        lvlC = (float) coef (0.050);
        applyStyle();
        reset();
    }

    void reset() noexcept
    {
        for (auto& b : band) b = {};
        lvlOut = 0.0f; holdLeft = 0;
        dc.reset(); apLow.reset(); hf.reset();
        for (auto& r : lp) for (auto& q : r) q.reset();
        for (auto& r : hp) for (auto& q : r) q.reset();
        for (auto& d : detHp) d.reset();
        grMeter.store (0.0f, std::memory_order_relaxed);
    }

    void setStyle (int s) noexcept
    {
        s = juce::jlimit (0, numStyles - 1, s);
        if (s == style) return;
        style = s;
        applyStyle();
    }
    int getStyle() const noexcept { return style; }
    bool isUpward() const noexcept { return style == upward; }

    void setControls (const Controls& c, bool snap) noexcept
    {
        ctl = c;
        const float gi = onirique::dbToGain (c.inputDb), go = onirique::dbToGain (c.outputDb), gk = onirique::dbToGain (c.keyGainDb);
        if (snap) { inS.setCurrentAndTargetValue (gi); outS.setCurrentAndTargetValue (go); keyS.setCurrentAndTargetValue (gk); thrS.setCurrentAndTargetValue (c.thresholdDb); }
        else      { inS.setTargetValue (gi); outS.setTargetValue (go); keyS.setTargetValue (gk); thrS.setTargetValue (c.thresholdDb); }
        atkC = coef (std::max (2.0e-5, (double) c.attackSec));
        relC = coef (std::max (0.002, (double) c.releaseSec));
        relSlowC = coef (std::max (0.002, (double) c.releaseSec) * 4.0);
        holdN = (int) std::lround (std::max (0.0f, c.holdSec) * fs);
        relLin = (float) (1.0 / (std::max (0.002, (double) c.releaseSec) * fs));
    }

    /** les réglages d'origine de chaque style (ce que le module pose quand on choisit le style) */
    static Controls defaults (int s) noexcept
    {
        Controls c;
        switch (s)
        {
            case versatile: c.attackSec = 0.015f; c.releaseSec = 0.120f; c.ratio = 3.0f; c.kneeDb = 6.0f; break;
            case smooth:    c.attackSec = 0.030f; c.releaseSec = 0.300f; c.ratio = 2.0f; c.kneeDb = 18.0f; break;
            case mastering: c.attackSec = 0.010f; c.releaseSec = 0.200f; c.ratio = 1.5f; c.kneeDb = 12.0f; break;
            case vocal:     c.attackSec = 0.006f; c.releaseSec = 0.120f; c.ratio = 4.0f; c.kneeDb = 12.0f; break;
            case pumping:   c.attackSec = 0.002f; c.releaseSec = 0.250f; c.ratio = 10.0f; c.kneeDb = 0.0f; break;
            case upward:    c.attackSec = 0.020f; c.releaseSec = 0.200f; c.ratio = 2.0f; c.kneeDb = 6.0f; c.rangeDb = 12.0f; break;
            case ttm:       c.attackSec = 0.010f; c.releaseSec = 0.150f; c.ratio = 3.0f; c.kneeDb = 6.0f; c.rangeDb = 12.0f; break;
            default:        c.attackSec = 0.010f; c.releaseSec = 0.150f; c.ratio = 4.0f; c.kneeDb = 6.0f; break;   // clean
        }
        return c;
    }

    /** ch : le son ; key : la clé (nullptr = le son) ; grOut : réduction en dB par échantillon (négative = gain ajouté) */
    void process (float* const* ch, const float* const* key, int numCh, int n, float* grOut = nullptr, int keyCh = -1) noexcept
    {
        const int nk = key != nullptr && keyCh > 0 ? keyCh : numCh;
        float peakGr = 0.0f;
        const float ratio = std::max (1.0f, ctl.ratio), range = std::max (0.0f, ctl.rangeDb);
        for (int i = 0; i < n; ++i)
        {
            const float gi = inS.getNextValue(), go = outS.getNextValue(), gk = keyS.getNextValue(), thr = thrS.getNextValue();

            if (style == ttm) { processTtm (ch, key, numCh, nk, i, gi, go, gk, thr, ratio, range, grOut); continue; }

            const float gr = detectAndSmooth (band[0], key, ch, nk, i, gi, gk, thr, ratio, range, -1);
            peakGr = std::max (peakGr, std::abs (gr));
            if (grOut != nullptr) grOut[i] = gr;

            const float g = onirique::dbToGain (-gr) * gi;
            colour (ch, numCh, i, g, go, gr);
        }
        if (style != ttm) grMeter.store (peakGr, std::memory_order_relaxed);
    }

    float getGainReductionDb() const noexcept { return grMeter.load (std::memory_order_relaxed); }

    /** la courbe statique (sortie en fonction de l'entrée, dB) : pour l'écran */
    float staticOut (float inDb) const noexcept
    {
        const float r = std::max (1.0f, ctl.ratio);
        return inDb - staticGr (inDb - ctl.thresholdDb, r, ctl.kneeDb, std::max (0.0f, ctl.rangeDb));
    }

private:
    struct BandState { float ms = 0, gr = 0, gr2 = 0, y1 = 0, mem = 0, lin = 0, peakHold = 0, gStart = -1, tRel = 0; };

    double coef (double seconds) const noexcept { return 1.0 - std::exp (-1.0 / (seconds * fs)); }

    void applyStyle() noexcept
    {
        v = voicing (style);
        rmsC = (float) coef (v.rmsSec);
        memUp = (float) coef (0.6); memDown = (float) coef (2.0);
        punchC = (float) coef (0.0015);
        for (auto& d : detHp) d.setCoeffs (v.detHpHz > 0 ? onirique::BiquadCoeffs::highpass (fs, v.detHpHz, 0.7071067811865476) : onirique::BiquadCoeffs {});
        hf.setCoeffs (onirique::BiquadCoeffs::highShelf (fs, std::min (12000.0, 0.4 * fs), 0.7, v.hfDb));
    }

    // genou doux (largeur W) : réduction statique pour un dépassement o (dB) ; en ascendant, gain ajouté (négatif)
    float staticGr (float o, float r, float W, float range) const noexcept
    {
        if (style == vocal || v.autoKneeRatio)
        {
            // VOCAL : genou large, et le ratio monte doucement avec le dépassement (1,5:1 près du seuil -> le ratio réglé)
            W = 12.0f;
            r = 1.0f + (r - 1.0f) * juce::jlimit (0.25f, 1.0f, (o + 6.0f) / 18.0f);
        }
        const float s = 1.0f - 1.0f / r;
        if (style == upward)
        {
            // ASCENDANT : sous le seuil, le son remonte (jusqu'à RANGE), au-dessus rien ; jamais dans le silence
            const float u = o < -0.5f * W ? -o : (o < 0.5f * W ? (0.5f * W - o) * (0.5f * W - o) / (2.0f * W) : 0.0f);
            const float silence = juce::jlimit (0.0f, 1.0f, (o + 50.0f) / 10.0f);
            return -std::min (range, s * u) * silence;
        }
        float gr;
        if (W <= 0.0f) gr = o > 0.0f ? s * o : 0.0f;
        else if (o <= -0.5f * W) gr = 0.0f;
        else if (o < 0.5f * W) gr = s * (o + 0.5f * W) * (o + 0.5f * W) / (2.0f * W);
        else gr = s * o;
        return std::min (gr, range);
    }

    float detectAndSmooth (BandState& st, const float* const* key, float* const* ch, int nk, int i, float gi, float gk, float thr,
                           float ratio, float range, int bandIdx) noexcept
    {
        // détecteur : la clé (ou le son), filtrée, crête et RMS mêlées
        float pk = 0.0f;
        for (int c = 0; c < nk; ++c)
        {
            float x = (key != nullptr ? key[c][i] : ch[c][i]) * gi * gk;
            if (bandIdx >= 0) x = bandKey[c][bandIdx];
            else if (v.detHpHz > 0) x = detHp[c].process (x, 0);
            pk = std::max (pk, std::abs (x));
        }
        st.ms += rmsC * (pk * pk - st.ms);
        // PUNCH : la crête « tenue » suit avec un peu de retard : la toute première crête d'un transitoire passe
        st.peakHold += punchC * (pk - st.peakHold);
        const float pkUsed = pk + v.punch * (std::min (pk, st.peakHold) - pk);
        const float det = std::sqrt (v.peakShare * pkUsed * pkUsed + (1.0f - v.peakShare) * 2.0f * st.ms);
        const float lvl = det > 1.0e-7f ? onirique::gainToDb (det) : -140.0f;
        const float o = lvl - thr;

        // ballistique : relâchement (de programme si AUTO RELEASE ou selon le voicing), HOLD
        float rc = relC;
        const float prog = ctl.autoRelease ? std::max (0.7f, v.progRelease) : v.progRelease;
        if (prog > 0.0f)
        {
            // la mémoire de la compression : une réduction qui dure se relâche plus lentement (jusqu'à x4)
            st.mem += (std::abs (st.gr) > st.mem ? memUp : memDown) * (std::abs (st.gr) - st.mem);
            const float w = prog * juce::jlimit (0.0f, 1.0f, st.mem / 8.0f);
            rc = relC + w * (relSlowC - relC);
        }

        if (v.feedback)
        {
            // contre-réaction résolue sans délai (comme F76 et L2A) : gr' = gr + c (k (o - gr') - gr) ;
            // VARI-MU : la pente monte avec la réduction (les lampes à pente variable)
            float s = 1.0f - 1.0f / ratio;
            if (v.variMu > 0.0f) s *= juce::jlimit (0.15f, 1.0f, (st.gr + 1.0f) / v.variMu);
            const float W = std::max (0.01f, ctl.kneeDb);
            const float kn = juce::jlimit (0.0f, 1.0f, (o - st.gr + 0.5f * W) / W);
            const float k = (s / std::max (0.02f, 1.0f - s)) * kn;
            const float oo = std::max (0.0f, o);
            auto solve = [&] (float c) { return (st.gr * (1.0f - c) + c * k * oo) / (1.0f + c * k); };
            float next = solve (atkC);
            if (next < st.gr)
            {
                if (holdN > 0 && holdLeft > 0) { --holdLeft; next = st.gr; }
                else next = solve (rc);
            }
            else holdLeft = holdN;
            st.gr = std::min (std::max (0.0f, next), range);
        }
        else
        {
            // détecteur découplé : y1 retient la réduction voulue (crêtes comprises) et ne la relâche qu'à la RELEASE ;
            // la réduction appliquée le suit à l'ATTACK. Ainsi ATTACK et RELEASE mesurés tombent sur les valeurs réglées,
            // même sur un signal qui ondule (un détecteur crête sur un sinus).
            const float target = staticGr (o, ratio, ctl.kneeDb, range);
            const bool rising = std::abs (target) >= std::abs (st.y1);
            if (rising) { st.y1 = target; holdLeft = holdN; st.gStart = -1.0f; }
            else if (holdN > 0 && holdLeft > 0) --holdLeft;
            else if (v.linearRelease)
            {
                // POMPAGE : la remontée suit une courbe qui ACCÉLÈRE (quadratique en dB) : le son reste enfoncé, puis
                // revient d'un coup à la fin de RELEASE. C'est le « souffle » rythmique du pompage (le contraire d'un
                // relâchement classique, rapide au début et qui traîne à la fin). Toute la réduction revient en RELEASE.
                if (st.gStart < 0.0f) { st.gStart = st.y1; st.tRel = 0.0f; }
                st.tRel += relLin;
                const float u = std::min (1.0f, st.tRel);
                st.y1 = std::max (target, st.gStart * (1.0f - u * u));
            }
            else st.y1 += rc * (target - st.y1);
            const bool up = std::abs (st.y1) > std::abs (st.gr);
            st.gr += (up ? atkC : 1.0f) * (st.y1 - st.gr);
        }

        // deux pôles : un second lissage court (modulation plus douce)
        if (v.smoothPoles >= 2) st.gr2 += (float) coef2 * (st.gr - st.gr2);
        else st.gr2 = st.gr;
        return st.gr2;
    }

    void colour (float* const* ch, int numCh, int i, float g, float go, float gr) noexcept
    {
        float mx = 0.0f;
        for (int c = 0; c < numCh; ++c) mx = std::max (mx, std::abs (ch[c][i] * g));
        lvlOut += lvlC * (mx - lvlOut);
        const float depth = std::min (1.0f, std::max (0.0f, gr) / 12.0f);
        const float h2 = v.h2 * (0.4f + 0.6f * std::max (depth, std::min (1.0f, lvlOut * 2.0f)));
        const float h3 = v.h3 * depth;
        const bool coloured = v.h2 > 0.0f || v.h3 > 0.0f || v.xfmr > 0.0f;
        for (int c = 0; c < numCh; ++c)
        {
            float y = ch[c][i] * g;
            if (coloured)
            {
                y += h2 * y * y;
                y -= h3 * y * y * y;
                y = y / (1.0f + v.xfmr * y * y);
                y = dc.process (y, c);
            }
            if (v.hfDb != 0.0f) y = hf.process (y, c);
            ch[c][i] = y * go;
        }
    }

    // TTM : trois bandes, chacune comprimée vers le bas au-dessus du seuil et remontée en dessous
    void processTtm (float* const* ch, const float* const* key, int numCh, int nk, int i, float gi, float go, float gk, float thr,
                     float ratio, float range, float* grOut) noexcept
    {
        // découpage du son et de la clé (même filtres : la clé est la somme des canaux de détection)
        float bandsAudio[2][3] {};
        for (int c = 0; c < numCh; ++c)
        {
            const float x = ch[c][i] * gi;
            const float lo = lp[0][1].process (lp[0][0].process (x, c), c);
            const float rest = hp[0][1].process (hp[0][0].process (x, c), c);
            const float mid = lp[1][1].process (lp[1][0].process (rest, c), c);
            const float hi = hp[1][1].process (hp[1][0].process (rest, c), c);
            bandsAudio[c][0] = apLow.process (lo, c);   // la bande basse passe par le même déphasage que le reste à 2,5 kHz
            bandsAudio[c][1] = mid; bandsAudio[c][2] = hi;
        }
        for (int c = 0; c < nk && c < 2; ++c)
            for (int b = 0; b < 3; ++b) bandKey[c][b] = (key != nullptr ? 0.0f : bandsAudio[c][b] * gk);
        if (key != nullptr)
        {
            // une clé externe : son niveau large bande pilote les trois bandes
            for (int c = 0; c < nk && c < 2; ++c) for (int b = 0; b < 3; ++b) bandKey[c][b] = key[c][i] * gi * gk;
        }
        // seuils par bande : l'ascendant commence plus bas (12 dB sous le seuil) ; le grave un peu plus haut
        static constexpr float offs[3] { 3.0f, 0.0f, -2.0f };
        float out[2] {};
        float meanGr = 0.0f;
        for (int b = 0; b < 3; ++b)
        {
            auto& st = band[b];
            const float down = detectAndSmooth (st, nullptr, ch, std::min (nk, 2), i, 1.0f, 1.0f, thr + offs[b], ratio, 60.0f, b);
            // ascendant sous le seuil (12 dB plus bas), jusqu'à RANGE/2
            const float lvl = st.ms > 1.0e-12f ? 10.0f * std::log10 (2.0f * st.ms) : -140.0f;
            const float uo = (thr + offs[b] - 12.0f) - lvl;
            const float silence = juce::jlimit (0.0f, 1.0f, (lvl - (thr - 60.0f)) / 10.0f);
            const float upTarget = uo > 0.0f ? std::min (0.5f * range, (1.0f - 1.0f / ratio) * uo) * silence : 0.0f;
            st.lin += (float) (upTarget > st.lin ? coef3 : relC) * (upTarget - st.lin);
            const float g = onirique::dbToGain (st.lin - down);
            meanGr += (down - st.lin) / 3.0f;
            for (int c = 0; c < numCh; ++c) out[c] += bandsAudio[c][b] * g;
        }
        if (grOut != nullptr) grOut[i] = meanGr;
        grMeter.store (std::max (grMeter.load (std::memory_order_relaxed) * 0.9999f, std::abs (meanGr)), std::memory_order_relaxed);
        for (int c = 0; c < numCh; ++c) ch[c][i] = out[c] * go;
    }

    double fs = 48000.0;
    int style = clean;
    Voicing v = voicing (clean);
    Controls ctl;
    float rmsC = 0.01f, memUp = 0, memDown = 0, punchC = 0.01f, atkC = 0.01f, relC = 0.001f, relSlowC = 0.0005f;
    float lvlC = 0.0005f, lvlOut = 0.0f;
    double coef2 = 0.2, coef3 = 0.001;
    int holdN = 0, holdLeft = 0;
    float relLin = 1.0e-4f;
    std::array<BandState, 3> band {};
    float bandKey[2][3] {};
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Multiplicative> inS { 1.0f }, outS { 1.0f }, keyS { 1.0f };
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> thrS { -18.0f };
    onirique::Biquad dc, apLow, hf, detHp[2], lp[2][2], hp[2][2];
    std::atomic<float> grMeter { 0.0f };

};
} // namespace onecomp
