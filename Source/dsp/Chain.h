#pragma once

#include <juce_dsp/juce_dsp.h>
#include <array>
#include <atomic>
#include "Module.h"

namespace onecomp
{
/*  LA CHAÎNE : jusqu'à 8 modules, dans l'ordre choisi, en série ou en parallèle.
    - SUR-ÉCHANTILLONNAGE : OFF, 2x (défaut, comme F76 et L2A), 4x, 8x, 16x, 32x, pour toute la chaîne (les styles à
      couleur et le CHARACTER en profitent ; les mêmes filtres demi-bande que F76 et L2A). La clé externe passe par
      les mêmes filtres : elle reste alignée sur le son.
    - PARALLÈLE : un module marqué « parallèle » reçoit la même entrée que le précédent ; les branches d'un groupe sont
      additionnées, chacune à son niveau (BRANCH), puis divisées par leur nombre : le groupe sort au niveau d'une branche.
      Tous les modules ont la même latence : les branches sont toujours en phase.
    - LATENCE : celle du sur-échantillonnage + LOOKAHEAD MAX (réglage global, 0 par défaut) x le nombre d'étages en série
      de la chaîne (un groupe parallèle compte pour un). Tourner un LOOKAHEAD de module, allumer, éteindre ou bypasser un
      module ne la change pas ; seuls ajouter / retirer un module (avec LOOKAHEAD MAX > 0) ou changer LOOKAHEAD MAX la
      changent, et le processeur l'annonce alors au DAW.
    - SOLO de module : seul ce module traite, les autres laissent passer.
    - BYPASS global : fondu de 20 ms vers le son d'entrée retardé de la latence (rien ne saute dans le DAW). */
class Chain
{
public:
    static constexpr int kSlots = 8, kChunk = 512;

    void prepare (double sampleRate, int osOrder, float lookaheadMaxMs, int numChannels)
    {
        fs = sampleRate;
        nch = juce::jlimit (1, 2, numChannels);
        order = juce::jlimit (0, 5, osOrder);
        factor = 1 << order;
        auto makeOs = [this]
        {
            auto o = std::make_unique<juce::dsp::Oversampling<float>> ((size_t) 2);
            if (order == 0) o->addDummyOversamplingStage();
            for (int st = 0; st < order; ++st)
                o->addOversamplingStage (juce::dsp::Oversampling<float>::filterHalfBandFIREquiripple,
                                         st == 0 ? 0.05f : 0.20f, -110.0f, st == 0 ? 0.05f : 0.20f, -110.0f);
            o->setUsingIntegerLatency (false);
            o->initProcessing ((size_t) kChunk);
            return o;
        };
        os = makeOs(); osKey = makeOs();
        const int latOS = juce::roundToInt (os->getLatencyInSamples() * factor);
        pad = (factor - latOS % factor) % factor;
        osLatency = (latOS + pad) / factor;
        laHost = (int) std::lround (std::max (0.0f, lookaheadMaxMs) * 0.001 * fs);
        latency = osLatency + laHost;
        const int maxLatency = osLatency + laHost * kSlots;
        for (auto& d : padLine) d.assign ((size_t) std::max (1, pad), 0.0f);
        padPos = 0;
        const int nOs = kChunk * factor;
        for (auto& m : modules) { m.prepare (fs * factor, nOs, laHost * factor); m.setTapStep (factor); }
        for (int sl = 0; sl < kSlots; ++sl) { for (auto& l : bypassLine[(size_t) sl]) l.assign ((size_t) (laHost * factor + 1), 0.0f); bypassPos[(size_t) sl] = 0; }
        branchIn.setSize (2, nOs); branchSum.setSize (2, nOs); work.setSize (2, nOs);
        midiOs.assign ((size_t) nOs, 0.0f);
        dryIn.setSize (2, kChunk);
        for (auto& d : dryLine) d.assign ((size_t) (maxLatency + kChunk + 1), 0.0f);
        dryPos = 0;
        byS.reset (fs, 0.02); byS.setCurrentAndTargetValue (0.0f);
        inS.reset (fs, 0.03); outS.reset (fs, 0.03); inS.setCurrentAndTargetValue (1.0f); outS.setCurrentAndTargetValue (1.0f);
    }

    int getLatency() const noexcept { return latency; }

    int getFactor() const noexcept { return factor; }

    struct Routing
    {
        std::array<int, kSlots> order { 0, 1, 2, 3, 4, 5, 6, 7 };    // ordre de traitement (indices d'emplacements)
        int count = kSlots;                                         // les modules présents dans la chaîne (order[0..count-1])
        std::array<bool, kSlots> parallel {};                       // en parallèle avec le module précédent (dans l'ordre)
        std::array<float, kSlots> branchDb {};
        int solo = -1;                                              // un emplacement en SOLO, ou -1
        float inDb = 0.0f, outDb = 0.0f;
        bool bypass = false;
    };

    /** la latence pour une chaîne donnée (étages en série x LOOKAHEAD MAX + suréchantillonnage) */
    int latencyFor (const Routing& r) const noexcept;

    Module& module (int i) noexcept { return modules[(size_t) i]; }

    /** main : le son (sur place) ; side : la clé externe (2 canaux) ou nullptr ; midiGate : 1 pendant une note MIDI
        (au rythme de l'hôte) ; tempo : position au début du bloc */
    void process (juce::AudioBuffer<float>& main, const juce::AudioBuffer<float>* side, const float* midiGate, TempoInfo tempo, const Routing& r)
    {
        const int total = main.getNumSamples(), ch = std::min (nch, main.getNumChannels());
        latency = latencyFor (r);
        byS.setTargetValue (r.bypass ? 1.0f : 0.0f);
        inS.setTargetValue (onirique::dbToGain (r.inDb)); outS.setTargetValue (onirique::dbToGain (r.outDb));
        for (int start = 0; start < total; start += kChunk)
        {
            const int n = std::min (kChunk, total - start);
            float* data[2] { main.getWritePointer (0, start), ch > 1 ? main.getWritePointer (1, start) : main.getWritePointer (0, start) };
            for (int c = 0; c < ch; ++c) dryIn.copyFrom (c, 0, data[c], n);
            for (int i = 0; i < n; ++i) { const float g = inS.getNextValue(); for (int c = 0; c < ch; ++c) data[c][i] *= g; }

            // le son et la clé au rythme suréchantillonné
            juce::dsp::AudioBlock<float> block (data, (size_t) ch, (size_t) n);
            auto up = os->processSamplesUp (block);
            const int nUp = (int) up.getNumSamples();
            float* upData[2] { up.getChannelPointer (0), ch > 1 ? up.getChannelPointer (1) : up.getChannelPointer (0) };
            const float* keyUp[2] { nullptr, nullptr };
            if (side != nullptr && side->getNumChannels() > 0)
            {
                const float* sp[2] { side->getReadPointer (0, start), side->getReadPointer (std::min (1, side->getNumChannels() - 1), start) };
                // copie : l'hôte peut partager le tampon de la clé
                work.copyFrom (0, 0, sp[0], n); work.copyFrom (1, 0, sp[1], n);
                float* wp[2] { work.getWritePointer (0), work.getWritePointer (1) };
                juce::dsp::AudioBlock<float> wb (wp, 2, (size_t) n);
                auto kup = osKey->processSamplesUp (wb);
                keyUp[0] = kup.getChannelPointer (0); keyUp[1] = kup.getChannelPointer (1);
            }
            for (int i = 0; i < nUp; ++i) midiOs[(size_t) i] = midiGate != nullptr ? midiGate[start + i / factor] : 0.0f;
            // le tempo : ppqPerSample est donné au rythme de l'hôte ; les modules avancent au rythme suréchantillonné
            TempoInfo t = tempo;
            t.ppq = tempo.ppq + tempo.ppqPerSample * start;
            t.ppqPerSample = tempo.ppqPerSample / factor;

            runChain (upData, keyUp, ch, nUp, t, r);

            // latence non entière complétée (au rythme suréchantillonné)
            if (pad > 0)
                for (int i = 0; i < nUp; ++i)
                {
                    for (int c = 0; c < ch; ++c)
                    {
                        auto& line = padLine[(size_t) c];
                        const float x = upData[c][i];
                        upData[c][i] = line[(size_t) padPos];
                        line[(size_t) padPos] = x;
                    }
                    padPos = (padPos + 1) % pad;
                }
            os->processSamplesDown (block);

            // OUTPUT global, BYPASS en fondu vers l'entrée retardée
            const int L = (int) dryLine[0].size();
            for (int i = 0; i < n; ++i)
            {
                const float go = outS.getNextValue(), by = byS.getNextValue();
                for (int c = 0; c < ch; ++c)
                {
                    auto& line = dryLine[(size_t) c];
                    line[(size_t) dryPos] = dryIn.getSample (c, i);
                    const float d = line[(size_t) ((dryPos - latency + L) % L)];
                    const float y = data[c][i] * go;
                    data[c][i] = by >= 1.0f ? d : (by <= 0.0f ? y : y + by * (d - y));
                }
                dryPos = (dryPos + 1) % L;
            }
        }
    }

private:
    void runChain (float* const* io, const float* const* key, int ch, int n, const TempoInfo& t, const Routing& r)
    {
        const float* gate = midiOs.data();
        int i = 0;
        const int cnt = juce::jlimit (0, kSlots, r.count);
        while (i < cnt)
        {
            // un groupe : le module i et ceux qui le suivent en parallèle
            int j = i + 1;
            while (j < cnt && r.parallel[(size_t) r.order[(size_t) j]]) ++j;
            const int count = j - i;
            auto active = [&] (int slot) { auto& m = modules[(size_t) slot]; return m.settings().on && (r.solo < 0 || r.solo == slot); };
            // les modules éteints suivent quand même leurs réglages (pour repartir proprement)
            if (count == 1)
            {
                const int slot = r.order[(size_t) i];
                if (active (slot)) modules[(size_t) slot].process (io, key[0] != nullptr ? key : nullptr, gate, t, ch, n);
                else passThrough (slot, io, ch, n);
            }
            else
            {
                for (int c = 0; c < ch; ++c) { branchIn.copyFrom (c, 0, io[c], n); branchSum.clear (c, 0, n); }
                float wsum = 0.0f;
                for (int b = i; b < j; ++b)
                {
                    const int slot = r.order[(size_t) b];
                    for (int c = 0; c < ch; ++c) work.copyFrom (c, 0, branchIn.getReadPointer (c), n);
                    float* wp[2] { work.getWritePointer (0), work.getWritePointer (ch > 1 ? 1 : 0) };
                    if (active (slot)) modules[(size_t) slot].process (wp, key[0] != nullptr ? key : nullptr, gate, t, ch, n);
                    else passThrough (slot, wp, ch, n);
                    const float w = onirique::dbToGain (r.branchDb[(size_t) slot]);
                    for (int c = 0; c < ch; ++c) branchSum.addFrom (c, 0, work.getReadPointer (c), n, w);
                    wsum += 1.0f;
                }
                for (int c = 0; c < ch; ++c) { juce::FloatVectorOperations::copy (io[c], branchSum.getReadPointer (c), n); juce::FloatVectorOperations::multiply (io[c], 1.0f / std::max (1.0f, wsum), n); }
            }
            i = j;
        }
    }

    // un module éteint laisse passer le son, retardé de la même latence (le lookahead maximal) : la chaîne reste en phase
    void passThrough (int slot, float* const* io, int ch, int n)
    {
        auto& line = bypassLine[(size_t) slot];
        const int laOs = laHost * factor;
        if (laOs == 0) return;
        const int L = laOs + 1;   // (alloué dans prepare)
        int& p = bypassPos[(size_t) slot];
        for (int i = 0; i < n; ++i)
        {
            for (int c = 0; c < ch; ++c)
            {
                const float x = io[c][i];
                io[c][i] = line[(size_t) c][(size_t) ((p + 1) % L)];
                line[(size_t) c][(size_t) p] = x;
            }
            p = (p + 1) % L;
        }
    }

public:
    static int stages (const Routing& r) noexcept
    {
        int st = 0; const int cnt = juce::jlimit (0, kSlots, r.count);
        for (int i = 0; i < cnt; ++i) if (i == 0 || ! r.parallel[(size_t) r.order[(size_t) i]]) ++st;
        return st;
    }
private:
    double fs = 48000.0;
    int nch = 2, order = 1, factor = 2, pad = 0, osLatency = 0, laHost = 0, latency = 0, padPos = 0, dryPos = 0;
    std::unique_ptr<juce::dsp::Oversampling<float>> os, osKey;
    std::array<Module, kSlots> modules;
    juce::AudioBuffer<float> branchIn, branchSum, work, dryIn;
    std::vector<float> midiOs;
    std::array<std::vector<float>, 2> padLine, dryLine;
    std::array<std::array<std::vector<float>, 2>, kSlots> bypassLine;
    std::array<int, kSlots> bypassPos {};
    juce::SmoothedValue<float> byS { 0.0f }, inS { 1.0f }, outS { 1.0f };
};
inline int Chain::latencyFor (const Routing& r) const noexcept { return osLatency + laHost * stages (r); }
} // namespace onecomp
