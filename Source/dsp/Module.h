#pragma once

#include <juce_audio_basics/juce_audio_basics.h>
#include <array>
#include <atomic>
#include <vector>
#include "Styles.h"
#include "character/Character.h"
#include "sidechain/DetectorEq.h"

namespace onecomp
{
/*  UN MODULE : un compresseur complet de la chaîne. Il a tout à lui : son style (et son moteur), ses temps, son
    CHARACTER, son sidechain (source, niveau, EQ de détection 6 bandes, AUDITION), son lien stéréo et son mode M/S,
    son lookahead, son AUTO THRESHOLD, son AUTO GAIN, son MIX. Rien n'est partagé avec les autres modules.

    Ordre du traitement :
      INPUT -> [CHARACTER PRE] -> (son retardé du lookahead) -> STYLE (piloté par la clé) -> [CHARACTER POST]
            -> AUTO GAIN, OUTPUT -> MIX avec le son d'entrée (retardé d'autant : en phase) -> sortie
      clé : INTERNE (le son après INPUT et CHARACTER PRE) / EXTERNE / MIDI / TEMPO -> SC LEVEL -> AUTO THRESHOLD
            -> EQ DE DÉTECTION -> (retard : lookahead max - lookahead) -> lien stéréo / M-S -> détecteur du style
    Le lookahead ne change jamais la latence : le son est toujours retardé du lookahead MAXIMUM (réglage global) ;
    c'est la clé qui est moins retardée. Tous les modules ont donc la même latence et restent en phase entre eux.

    Tout est alloué dans prepare() ; process() ne fait ni allocation ni verrou. */
struct ModuleSettings
{
    bool on = true;
    int style = 0;
    float thr = -20.0f, ratio = 4.0f, knee = 0.0f, range = 40.0f;
    float attackMs = 0.27f, releaseMs = 140.0f, holdMs = 0.0f, lookaheadMs = 0.0f;
    bool autoRelease = false, autoThreshold = false, autoGain = false;
    float inDb = 0.0f, outDb = 0.0f, mix = 1.0f;   // MIX 0..2 (200 %)
    int charMode = 0; float drive = 0.0f, harmonics = 1.0f; bool charPost = true;
    enum Source { internal = 0, external, midi, tempo };
    int scSource = internal; float scLevelDb = 0.0f; bool audition = false;
    float link = 1.0f;                               // 0..1
    enum StereoMode { lr = 0, midOnly, sideOnly, midToSide, sideToMid };
    int stereoMode = lr;
    bool styleDetector = true;
    float syncBeats = 1.0f;                          // TEMPO : la période (en noires), 1 = une noire
    float syncOffset = 1.0f;                         // 0,5 .. 2 (pointé, triolet…)
    float syncLength = 0.25f;                        // la part de la période où l'impulsion est active
    std::array<DetectorEq::Band, DetectorEq::kBands> bands {};
};

/** ce que l'hôte dit du temps, au début du bloc (au rythme suréchantillonné) */
struct TempoInfo { bool playing = false; double ppq = 0.0, ppqPerSample = 0.0; };

class Module
{
public:
    void prepare (double fsOs, int maxBlock, int lookaheadMaxSamples)
    {
        fs = fsOs; maxN = maxBlock; laMax = std::max (0, lookaheadMaxSamples);
        for (int k = 0; k < 3; ++k) { fet[k].prepare (fs); opto[k].prepare (fs); vca[k].prepare (fs); vmu[k].prepare (fs); dyn[k].prepare (fs); }
        character.prepare (fs);
        eq.prepare (fs);
        for (auto* b : { &key, &tmp, &dry, &keyOut }) b->setSize (2, maxN, false, true, false);
        grBuf.assign ((size_t) maxN, 0.0f); grBuf2.assign ((size_t) maxN, 0.0f);
        for (auto& v : keyMix) v.assign ((size_t) maxN, 0.0f);
        for (auto& v : msBuf) v.assign ((size_t) maxN, 0.0f);
        trigBuf.assign ((size_t) maxN, 0.0f);
        const int L = laMax + maxN + 1;
        for (int c = 0; c < 2; ++c) { audioLine[c].assign ((size_t) L, 0.0f); keyLine[c].assign ((size_t) L, 0.0f); dryLine[c].assign ((size_t) L, 0.0f); }
        linePos = 0;
        inS.reset (fs, 0.03); outS.reset (fs, 0.03); mixS.reset (fs, 0.03); scS.reset (fs, 0.03); autoS.reset (fs, 0.2);
        inS.setCurrentAndTargetValue (1.0f); outS.setCurrentAndTargetValue (1.0f); mixS.setCurrentAndTargetValue (1.0f); scS.setCurrentAndTargetValue (1.0f);
        autoS.setCurrentAndTargetValue (1.0f);
        keyLvl = -30.0; firstRun = true; fadeLeft = 0;
        fadeLen = std::max (1, (int) (0.02 * fs));
        meterGr.store (0.0f); meterIn.store (-120.0f); meterOut.store (-120.0f); meterKey.store (-120.0f);
    }

    int latencySamples() const noexcept { return laMax; }

    void setSettings (const ModuleSettings& s) noexcept { next = s; }
    const ModuleSettings& settings() const noexcept { return cur; }

    /** io : 2 canaux (le 2e = le 1er en mono) ; ext : la clé externe (2 canaux) ou nullptr ; trig : 1 si une note MIDI ou
        l'impulsion du tempo est active, par échantillon (ou nullptr) ; numCh 1 ou 2 */
    void process (float* const* io, const float* const* ext, const float* midiGate, const TempoInfo& tempo, int numCh, int n) noexcept
    {
        // au premier passage, tous les réglages sont posés d'emblée (pas de rampe depuis des valeurs d'usine)
        const bool snap = firstRun;
        if (snap)
        {
            inS.setCurrentAndTargetValue (onirique::dbToGain (next.inDb)); mixS.setCurrentAndTargetValue (next.mix);
            scS.setCurrentAndTargetValue (onirique::dbToGain (next.scLevelDb));
            outS.setCurrentAndTargetValue (onirique::dbToGain (next.outDb));
        }
        // le déclencheur : une note MIDI tenue, ou l'impulsion synchronisée au tempo
        const float* trig = nullptr;
        if (next.scSource == ModuleSettings::midi) trig = midiGate;
        else if (next.scSource == ModuleSettings::tempo)
        {
            float* t = trigBuf.data();
            const double period = std::max (1.0e-3, (double) next.syncBeats * juce::jlimit (0.5, 2.0, (double) next.syncOffset));
            for (int i = 0; i < n; ++i)
            {
                const double ph = std::fmod (tempo.ppq + tempo.ppqPerSample * i, period) / period;
                t[i] = tempo.playing && ph >= 0.0 && ph < (double) next.syncLength ? 1.0f : 0.0f;
            }
            trig = t;
        }
        apply (next, snap);
        const auto& s = cur;
        const float inT = onirique::dbToGain (s.inDb);
        inS.setTargetValue (inT); scS.setTargetValue (onirique::dbToGain (s.scLevelDb)); mixS.setTargetValue (s.mix);
        float peakIn = 0.0f, peakOut = 0.0f, peakKey = 0.0f;

        // 1. le son d'entrée gardé pour le MIX (avant INPUT : MIX 0 = le module ne fait rien), puis INPUT
        for (int c = 0; c < numCh; ++c) dry.copyFrom (c, 0, io[c], n);
        for (int i = 0; i < n; ++i)
        {
            const float g = inS.getNextValue();
            for (int c = 0; c < numCh; ++c) { io[c][i] *= g; peakIn = std::max (peakIn, std::abs (io[c][i])); }
        }

        // 2. CHARACTER PRE (le détecteur l'entend aussi)
        if (! s.charPost) character.process (io, numCh, n);

        // 3. la clé
        for (int c = 0; c < 2; ++c)
        {
            float* k = key.getWritePointer (c);
            const int src = std::min (c, numCh - 1);
            if (s.scSource == ModuleSettings::external && ext != nullptr) juce::FloatVectorOperations::copy (k, ext[c], n);
            else if ((s.scSource == ModuleSettings::midi || s.scSource == ModuleSettings::tempo) && trig != nullptr)
                for (int i = 0; i < n; ++i) k[i] = trig[i] > 0.5f ? 1.0f : 0.0f;   // le détecteur voit 0 dBFS tant que la note / l'impulsion dure
            else juce::FloatVectorOperations::copy (k, io[src], n);
        }
        for (int i = 0; i < n; ++i)
        {
            const float g = scS.getNextValue() * autoS.getNextValue();
            for (int c = 0; c < 2; ++c) key.getWritePointer (c)[i] *= g;
        }
        if (eq.anyActive()) { float* kp[2] { key.getWritePointer (0), key.getWritePointer (1) }; eq.process (kp, 2, n); }
        // AUTO THRESHOLD : le niveau moyen de la clé (sur ~3 s, seulement quand il y a du son) ramené à -18 dBFS
        // (la clé est remontée ou baissée pour se présenter au détecteur toujours au même niveau moyen ; le niveau est
        //  mesuré AVANT cette correction, pour ne pas se poursuivre lui-même)
        {
            double e = 0;
            for (int c = 0; c < 2; ++c)
            {
                auto* k = key.getReadPointer (c);
                for (int i = 0; i < n; ++i) { e += (double) k[i] * k[i]; peakKey = std::max (peakKey, std::abs (k[i])); }
            }
            const float ag = autoS.getCurrentValue();
            const double lvl = 10.0 * std::log10 (e / (2.0 * n) + 1e-20) + 3.0103 - 20.0 * std::log10 (std::max (1.0e-6f, ag));
            if (lvl > -60.0) keyLvl += (1.0 - std::exp (-(double) n / (3.0 * fs))) * (lvl - keyLvl);
            autoS.setTargetValue (onirique::dbToGain (s.autoThreshold ? juce::jlimit (-24.0f, 24.0f, -18.0f - (float) keyLvl) : 0.0f));
        }

        // 4. retards : le son (et son entrée pour le MIX) du lookahead maximal, la clé de (maximal - réglé)
        const int la = juce::jlimit (0, laMax, (int) std::lround (s.lookaheadMs * 0.001 * fs));
        const int L = (int) audioLine[0].size();
        for (int i = 0; i < n; ++i)
        {
            for (int c = 0; c < 2; ++c)
            {
                const int src = std::min (c, numCh - 1);
                audioLine[c][(size_t) linePos] = io[src][i];
                dryLine[c][(size_t) linePos] = dry.getSample (src, i);
                keyLine[c][(size_t) linePos] = key.getSample (c, i);
                const int rA = (linePos - laMax + L) % L, rK = (linePos - (laMax - la) + L) % L;
                if (c < numCh) io[c][i] = audioLine[c][(size_t) rA];
                dry.setSample (c, i, dryLine[c][(size_t) rA]);
                key.setSample (c, i, keyLine[c][(size_t) rK]);
            }
            linePos = (linePos + 1) % L;
        }
        keyOut.makeCopyOf (key, true);

        // 5. le style : stéréo lié, gauche / droite plus ou moins liés, ou milieu / côtés
        float grMax = 0.0f;
        runStyle (io, numCh, n, grMax);

        // 6. CHARACTER POST, AUTO GAIN, OUTPUT
        if (s.charPost) character.process (io, numCh, n);
        outS.setTargetValue (onirique::dbToGain (s.outDb + (s.autoGain ? autoGainDb (s) : 0.0f)));
        for (int i = 0; i < n; ++i)
        {
            const float g = outS.getNextValue(), m = mixS.getNextValue();
            for (int c = 0; c < numCh; ++c)
            {
                const float d = dry.getSample (c, i);
                const float w = io[c][i] * g;
                float y = m == 1.0f ? w : d + m * (w - d);                               // MIX 0..200 %, en phase
                if (s.audition) y = keyOut.getSample (c, i);                             // AUDITION : ce qu'entend le détecteur
                io[c][i] = y;
                peakOut = std::max (peakOut, std::abs (y));
            }
        }
        // mètres : le maximum depuis la dernière lecture de l'interface (rien ne se perd entre deux images)
        keepMax (meterGr, grMax);
        keepMax (meterIn, peakIn > 0 ? onirique::gainToDb (peakIn) : -120.0f);
        keepMax (meterOut, peakOut > 0 ? onirique::gainToDb (peakOut) : -120.0f);
        keepMax (meterKey, peakKey > 0 ? onirique::gainToDb (peakKey) : -120.0f);
        // la clé, pour l'analyseur du sidechain (un échantillon sur « tapStep », au rythme de l'hôte)
        {
            int w = tapWrite.load (std::memory_order_relaxed);
            for (int i = 0; i < n; ++i)
                if (++tapPhase >= tapStep)
                {
                    tapPhase = 0;
                    tap[(size_t) w] = 0.5f * (keyOut.getSample (0, i) + keyOut.getSample (1, i));
                    w = (w + 1) & (kTap - 1);
                }
            tapWrite.store (w, std::memory_order_release);
        }
    }

    /** l'interface lit et remet à zéro (le maximum depuis la dernière image) */
    static float take (std::atomic<float>& a, float rest) noexcept { return a.exchange (rest, std::memory_order_relaxed); }
    static constexpr int kTap = 8192;
    /** copie les `count` derniers échantillons de la clé (au rythme de l'hôte), du plus ancien au plus récent */
    void readTap (float* dest, int count) const noexcept
    {
        const int w = tapWrite.load (std::memory_order_acquire);
        for (int i = 0; i < count; ++i) dest[i] = tap[(size_t) ((w - count + i + kTap * 2) & (kTap - 1))];
    }
    void setTapStep (int step) noexcept { tapStep = std::max (1, step); }

    void reset() noexcept
    {
        for (int k = 0; k < 3; ++k) { fet[k].reset(); opto[k].reset(); vca[k].reset(); vmu[k].reset(); dyn[k].reset(); }
        character.reset(); eq.reset();
        for (int c = 0; c < 2; ++c) { std::fill (audioLine[c].begin(), audioLine[c].end(), 0.0f); std::fill (keyLine[c].begin(), keyLine[c].end(), 0.0f); std::fill (dryLine[c].begin(), dryLine[c].end(), 0.0f); }
    }

    // mètres (lus par l'interface : take ())
    std::atomic<float> meterGr { 0.0f }, meterIn { -120.0f }, meterOut { -120.0f }, meterKey { -120.0f };
    float saturationDb() const noexcept { return character.getSaturationDb(); }
    const DetectorEq& detectorEq() const noexcept { return eq; }
    /** la courbe statique du style choisi (sortie en fonction de l'entrée, dB) */
    float curveOut (float inDb) const noexcept
    {
        const auto& s = cur;
        const auto& st = styles()[(size_t) juce::jlimit (0, (int) styles().size() - 1, s.style)];
        if (st.engine == Engine::modern) return dyn[0].staticOut (inDb);
        const float r = std::max (1.0f, s.ratio), W = st.usesKnee ? s.knee : 6.0f, o = inDb - s.thr;
        const float sl = 1.0f - 1.0f / r;
        float gr = o <= -0.5f * W ? 0.0f : (o < 0.5f * W ? sl * (o + 0.5f * W) * (o + 0.5f * W) / (2.0f * std::max (0.01f, W)) : sl * o);
        return inDb - std::min (gr, s.range);
    }

private:
    static void keepMax (std::atomic<float>& a, float v) noexcept
    {
        float cur = a.load (std::memory_order_relaxed);
        while (v > cur && ! a.compare_exchange_weak (cur, v, std::memory_order_relaxed)) {}
    }
    std::array<float, kTap> tap {};
    std::atomic<int> tapWrite { 0 };
    int tapStep = 1, tapPhase = 0;

    float autoGainDb (const ModuleSettings& s) const noexcept
    {
        const auto& st = styles()[(size_t) s.style];
        if (st.engine == Engine::modern && (st.variant == DynEngine::upward || st.variant == DynEngine::ttm)) return 0.0f;
        // la moitié de la réduction statique d'un signal au niveau 0 dBFS : le niveau perçu reste à peu près le même
        return juce::jlimit (0.0f, 24.0f, 0.5f * std::max (0.0f, -s.thr) * (1.0f - 1.0f / std::max (1.0f, s.ratio)));
    }

    void apply (const ModuleSettings& s, bool snap) noexcept
    {
        const bool styleChanged = ! firstRun && s.style != cur.style;
        const auto& oldSt = styles()[(size_t) juce::jlimit (0, (int) styles().size() - 1, cur.style)];
        const auto& st = styles()[(size_t) juce::jlimit (0, (int) styles().size() - 1, s.style)];
        if (styleChanged && st.engine != oldSt.engine) { fadeLeft = fadeLen; fadeFromEngine = oldSt.engine; }
        else if (styleChanged) fadeLeft = 0;
        cur = s;
        if (firstRun) { firstRun = false; }
        // le character et l'EQ de détection
        character.setParams (s.charMode, s.drive, s.harmonics);
        for (int b = 0; b < DetectorEq::kBands; ++b) eq.setBand (b, s.bands[(size_t) b]);
        // les commandes du moteur choisi
        const bool det = s.styleDetector && s.scSource != ModuleSettings::midi && s.scSource != ModuleSettings::tempo;
        switch (st.engine)
        {
            case Engine::fet:
            {
                FetEngine::Controls c;
                c.ratio = fetRatioIndex (s.ratio); c.revision = st.revision; c.voicing = st.variant;
                c.keyGainDb = fetNativeThreshold (st.variant == 3 ? 4 : c.ratio) - s.thr;
                c.attackSec = s.attackMs * 0.001f; c.releaseSec = s.releaseMs * 0.001f;
                c.styleDetector = det; c.rangeDb = s.range; c.holdSec = s.holdMs * 0.001f;
                for (auto& e : fet) e.setControls (c, snap);
                break;
            }
            case Engine::opto:
            {
                OptoEngine::Controls c;
                c.model = st.variant; c.peak = -s.thr / 0.45f;
                c.ratio = juce::jlimit (0.0f, 1.0f, (s.ratio - 3.0f) / 7.0f);
                c.attackScale = s.attackMs / std::max (0.01f, st.attackMs);
                c.releaseScale = s.releaseMs / std::max (0.01f, st.releaseMs);
                c.styleDetector = det; c.rangeDb = s.range; c.holdSec = s.holdMs * 0.001f;
                for (auto& e : opto) e.setControls (c, snap);
                break;
            }
            case Engine::vca:
            {
                VcaEngine::Controls c;
                c.thresholdDb = s.thr; c.ratio = s.ratio; c.kneeDb = s.knee; c.attackSec = s.attackMs * 0.001f; c.releaseSec = s.releaseMs * 0.001f;
                c.autoRelease = s.autoRelease; c.rangeDb = s.range; c.holdSec = s.holdMs * 0.001f;
                for (auto& e : vca) { if (e.getModel() != st.variant) e.setModel (st.variant); e.setControls (c, snap); }
                break;
            }
            case Engine::variMu:
            {
                VariMuEngine::Controls c;
                c.thresholdDb = s.thr; c.ratio = s.ratio; c.attackSec = s.attackMs * 0.001f; c.releaseSec = s.releaseMs * 0.001f;
                c.autoRelease = s.autoRelease; c.rangeDb = s.range; c.holdSec = s.holdMs * 0.001f;
                for (auto& e : vmu) { e.setModel (st.variant); e.setControls (c, snap); }
                break;
            }
            case Engine::modern:
            {
                DynEngine::Controls c;
                c.thresholdDb = s.thr; c.ratio = s.ratio; c.kneeDb = s.knee; c.attackSec = s.attackMs * 0.001f; c.releaseSec = s.releaseMs * 0.001f;
                c.autoRelease = s.autoRelease; c.rangeDb = s.range; c.holdSec = s.holdMs * 0.001f;
                for (auto& e : dyn) { e.setStyle (st.variant); e.setControls (c, snap); }
                break;
            }
        }
    }

    // le moteur d'un style, appelé sur une instance (0 : stéréo ; 1, 2 : mono gauche / droite, ou milieu / côtés)
    void runEngine (Engine e, int inst, float* const* ch, const float* const* k, int numCh, int keyCh, int n, float* gr) noexcept
    {
        switch (e)
        {
            case Engine::fet:    fet[inst].process (ch, k, numCh, n, gr, keyCh); break;
            case Engine::opto:   opto[inst].process (ch, k, numCh, n, gr, keyCh); break;
            case Engine::vca:    vca[inst].process (ch, k, numCh, n, gr, keyCh); break;
            case Engine::variMu: vmu[inst].process (ch, k, numCh, n, gr, keyCh); break;
            case Engine::modern: dyn[inst].process (ch, k, numCh, n, gr, keyCh); break;
        }
    }

    void runStyle (float* const* io, int numCh, int n, float& grMax) noexcept
    {
        const auto& s = cur;
        const auto& st = styles()[(size_t) s.style];
        // pendant un fondu, l'ancien moteur traite une copie
        if (fadeLeft > 0)
        {
            for (int c = 0; c < numCh; ++c) tmp.copyFrom (c, 0, io[c], n);
            float* tp[2] { tmp.getWritePointer (0), tmp.getWritePointer (1) };
            const float* kp[2] { key.getReadPointer (0), key.getReadPointer (1) };
            runEngine (fadeFromEngine, 0, tp, kp, numCh, 2, n, grBuf2.data());
        }
        const float* kp[2] { key.getReadPointer (0), key.getReadPointer (1) };
        if (numCh == 1)
        {
            runEngine (st.engine, 0, io, kp, 1, 1, n, grBuf.data());
        }
        else if (s.stereoMode == ModuleSettings::lr)
        {
            if (s.link >= 0.999f) runEngine (st.engine, 0, io, kp, 2, 2, n, grBuf.data());
            else
            {
                // gauche et droite chacun leur moteur ; le lien mêle la clé de l'autre côté (100 % = même détection)
                float* kl = keyMix[0].data(); float* kr = keyMix[1].data();
                const float l = juce::jlimit (0.0f, 1.0f, s.link);
                for (int i = 0; i < n; ++i) { kl[i] = l * kp[1][i]; kr[i] = l * kp[0][i]; }
                const float* kL[2] { kp[0], kl }; const float* kR[2] { kp[1], kr };
                float* L[1] { io[0] }; float* R[1] { io[1] };
                runEngine (st.engine, 1, L, kL, 1, 2, n, grBuf.data());
                runEngine (st.engine, 2, R, kR, 1, 2, n, grBuf2.data());
                for (int i = 0; i < n; ++i) grBuf[(size_t) i] = std::max (grBuf[(size_t) i], grBuf2[(size_t) i]);
            }
        }
        else
        {
            // milieu / côtés : on traite l'un, piloté par l'un ou l'autre ; le reste passe tel quel (somme exacte)
            float* m = msBuf[0].data(); float* sd = msBuf[1].data(); float* km = keyMix[0].data(); float* ks = keyMix[1].data();
            for (int i = 0; i < n; ++i)
            {
                m[i] = 0.5f * (io[0][i] + io[1][i]); sd[i] = 0.5f * (io[0][i] - io[1][i]);
                km[i] = 0.5f * (kp[0][i] + kp[1][i]); ks[i] = 0.5f * (kp[0][i] - kp[1][i]);
            }
            const bool procMid = s.stereoMode == ModuleSettings::midOnly || s.stereoMode == ModuleSettings::sideToMid;
            const bool keyMid = s.stereoMode == ModuleSettings::midOnly || s.stereoMode == ModuleSettings::midToSide;
            float* target[1] { procMid ? m : sd };
            const float* k1[1] { keyMid ? km : ks };
            runEngine (st.engine, 1, target, k1, 1, 1, n, grBuf.data());
            for (int i = 0; i < n; ++i) { io[0][i] = m[i] + sd[i]; io[1][i] = m[i] - sd[i]; }
        }
        // fondu de changement de moteur (20 ms, en S) : de la sortie de l'ancien moteur à celle du nouveau
        if (fadeLeft > 0)
            for (int i = 0; i < n && fadeLeft > 0; ++i, --fadeLeft)
            {
                const float t = onirique::sCurve (1.0f - (float) fadeLeft / (float) fadeLen);
                for (int c = 0; c < numCh; ++c) io[c][i] = tmp.getSample (c, i) + t * (io[c][i] - tmp.getSample (c, i));
            }
        for (int i = 0; i < n; ++i) grMax = std::max (grMax, std::abs (grBuf[(size_t) i]));
    }

    double fs = 96000.0;
    int maxN = 512, laMax = 0, linePos = 0, fadeLeft = 0, fadeLen = 1;
    Engine fadeFromEngine = Engine::fet;
    bool firstRun = true;
    ModuleSettings cur, next;
    FetEngine fet[3]; OptoEngine opto[3]; VcaEngine vca[3]; VariMuEngine vmu[3]; DynEngine dyn[3];
    Character character;
    DetectorEq eq;
    juce::AudioBuffer<float> key, tmp, dry, keyOut;
    std::vector<float> grBuf, grBuf2, keyMix[2], msBuf[2], trigBuf;
    std::vector<float> audioLine[2], keyLine[2], dryLine[2];
    juce::SmoothedValue<float> inS { 1.0f }, outS { 1.0f }, mixS { 1.0f }, scS { 1.0f };
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Multiplicative> autoS { 1.0f };
    double keyLvl = -30.0;
};
} // namespace onecomp
