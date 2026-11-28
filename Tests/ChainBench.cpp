// Banc de la CHAÎNE et du MODULE de ONECOMP :
//  1. NUL au niveau du plugin : un module F76 (ou L2A) seul, réglages d'usine, contre le traitement complet d'ONIRIQUE
//     F76 / L2A (même suréchantillonnage, même compresseur, même retard) : OFF, 2x, 4x, 8x.
//  2. Le module : MIX 0 = le son exact retardé ; LOOKAHEAD sans changer la latence ; parallèle en phase ; M/S exact ;
//     lien stéréo ; clé externe ; AUDITION ; changement de style sans clic ; BYPASS ; 16x et 32x ; valeurs invalides ; CPU.
#include <juce_dsp/juce_dsp.h>
#include <cstdio>
#include <chrono>
#include "legacy/Comp1176.h"
#include "legacy/CompLA2A.h"
#include "Chain.h"

using namespace onecomp;
static int fails = 0;
static void check (bool ok, const char* what) { std::printf ("  %s  %s\n", ok ? "ok  " : "ÉCHEC", what); if (! ok) ++fails; }
constexpr double kPi = 3.141592653589793;

// le traitement d'ONIRIQUE F76 / L2A (SoloEngine.h, recopié tel quel autour du compresseur d'origine)
template <typename Comp>
struct LegacyPipe
{
    Comp comp;
    std::unique_ptr<juce::dsp::Oversampling<float>> os;
    int factor = 1, pad = 0, latency = 0, padPos = 0;
    std::array<std::vector<float>, 2> padLine;
    void prepare (double fs, int order)
    {
        factor = 1 << order;
        os = std::make_unique<juce::dsp::Oversampling<float>> ((size_t) 2);
        if (order == 0) os->addDummyOversamplingStage();
        for (int st = 0; st < order; ++st)
            os->addOversamplingStage (juce::dsp::Oversampling<float>::filterHalfBandFIREquiripple, st == 0 ? 0.05f : 0.20f, -110.0f, st == 0 ? 0.05f : 0.20f, -110.0f);
        os->setUsingIntegerLatency (false);
        os->initProcessing (512);
        const int latOS = juce::roundToInt (os->getLatencyInSamples() * factor);
        pad = (factor - latOS % factor) % factor;
        latency = (latOS + pad) / factor;
        for (auto& d : padLine) d.assign ((size_t) std::max (1, pad), 0.0f);
        comp.prepare (fs * factor);
    }
    void process (juce::AudioBuffer<float>& b)
    {
        for (int start = 0; start < b.getNumSamples(); start += 512)
        {
            const int n = std::min (512, b.getNumSamples() - start);
            float* data[2] { b.getWritePointer (0, start), b.getWritePointer (1, start) };
            juce::dsp::AudioBlock<float> block (data, 2, (size_t) n);
            auto up = os->processSamplesUp (block);
            const int nUp = (int) up.getNumSamples();
            float* u[2] { up.getChannelPointer (0), up.getChannelPointer (1) };
            comp.process (u, 2, nUp);
            if (pad > 0)
                for (int i = 0; i < nUp; ++i)
                {
                    for (int c = 0; c < 2; ++c) { auto& line = padLine[(size_t) c]; const float x = u[c][i]; u[c][i] = line[(size_t) padPos]; line[(size_t) padPos] = x; }
                    padPos = (padPos + 1) % pad;
                }
            os->processSamplesDown (block);
        }
    }
};

static juce::AudioBuffer<float> voice (double fs, double secs)
{
    const int n = (int) (fs * secs);
    juce::AudioBuffer<float> b (2, n); juce::Random r (5);
    for (int i = 0; i < n; ++i)
    {
        const double t = i / fs, syl = std::fmod (t, 0.37);
        const float env = syl < 0.28 ? (float) std::sin (kPi * syl / 0.28) : 0.0f;
        const float s = env * (0.5f * (float) std::sin (2 * kPi * 190 * t) + 0.2f * (float) std::sin (2 * kPi * 760 * t) + 0.05f * (r.nextFloat() - 0.5f));
        b.setSample (0, i, s); b.setSample (1, i, 0.85f * s + 0.03f * (float) std::sin (2 * kPi * 330 * t));
    }
    return b;
}
static double maxDiff (const juce::AudioBuffer<float>& a, const juce::AudioBuffer<float>& b, int from = 0)
{
    double m = 0;
    for (int c = 0; c < 2; ++c) for (int i = from; i < a.getNumSamples(); ++i) m = std::max (m, (double) std::abs (a.getSample (c, i) - b.getSample (c, i)));
    return m;
}
static ModuleSettings fromStyle (int style)
{
    ModuleSettings s; const auto& st = styles()[(size_t) style];
    s.style = style; s.thr = st.thr; s.ratio = st.ratio; s.knee = st.knee; s.attackMs = st.attackMs; s.releaseMs = st.releaseMs;
    s.autoRelease = st.autoRelease; s.range = st.range;
    return s;
}
static void runChain (Chain& ch, juce::AudioBuffer<float>& b, const Chain::Routing& r, const juce::AudioBuffer<float>* side = nullptr)
{
    for (int s = 0; s < b.getNumSamples(); s += 480)
    {
        const int n = std::min (480, b.getNumSamples() - s);
        juce::AudioBuffer<float> v (b.getArrayOfWritePointers(), 2, s, n);
        std::unique_ptr<juce::AudioBuffer<float>> sv;
        if (side != nullptr) sv = std::make_unique<juce::AudioBuffer<float>> (const_cast<float* const*> (side->getArrayOfReadPointers()), 2, s, n);
        ch.process (v, sv.get(), nullptr, TempoInfo {}, r);
    }
}

int main()
{
    const double fs = 48000.0;
    const auto src = voice (fs, 4.0);

    std::printf ("1. NUL au niveau du plugin (module seul, réglages d'usine)\n");
    for (int order = 0; order <= 3; ++order)
    {
        // F76 : INPUT +12 dB pour comprimer (le module : INPUT du module ; F76 : INPUT de l'appareil)
        {
            LegacyPipe<onirique::FetCompressor> lp; lp.prepare (fs, order);
            lp.comp.setParams (12.0f, 0.0f, 3.0f, 5.0f, 0, true);
            auto a = src; lp.process (a);
            Chain ch; ch.prepare (fs, order, 0.0f, 2);
            auto s = fromStyle (0);
            // l'INPUT du F76 pousse dans l'étage : c'est le gain de l'appareil (engine), pas un gain avant le module
            ch.module (0).setSettings (s);
            Chain::Routing r; r.order = { 0, 1, 2, 3, 4, 5, 6, 7 };
            for (int k = 1; k < 8; ++k) { auto o = fromStyle (0); o.on = false; ch.module (k).setSettings (o); }
            // INPUT +12 dB : dans ONECOMP, c'est l'INPUT du module (avant le style), le seuil restant celui d'usine
            s.inDb = 12.0f; ch.module (0).setSettings (s);
            auto b = src; runChain (ch, b, r);
            const double d = maxDiff (a, b, (int) (0.2 * fs)) / a.getMagnitude (0, a.getNumSamples());
            char t[160]; std::snprintf (t, sizeof t, "F76 x%d : écart %.1f dB sous la crête (latence %d = %d)", 1 << order, 20 * std::log10 (d + 1e-30), ch.getLatency(), lp.latency);
            check (d < 1.0e-4 && ch.getLatency() == lp.latency, t);
        }
        {
            LegacyPipe<onirique::OptoCompressor> lp; lp.prepare (fs, order);
            lp.comp.setParams (0.0f, 55.0f, false, true);
            auto a = src; lp.process (a);
            Chain ch; ch.prepare (fs, order, 0.0f, 2);
            auto s = fromStyle (5); s.thr = -0.45f * 55.0f;
            ch.module (0).setSettings (s);
            for (int k = 1; k < 8; ++k) { auto o = fromStyle (5); o.on = false; ch.module (k).setSettings (o); }
            Chain::Routing r;
            auto b = src; runChain (ch, b, r);
            const double d = maxDiff (a, b, (int) (0.2 * fs)) / a.getMagnitude (0, a.getNumSamples());
            char t[160]; std::snprintf (t, sizeof t, "L2A x%d : écart %.1f dB sous la crête", 1 << order, 20 * std::log10 (d + 1e-30));
            check (d < 1.0e-4, t);
        }
    }

    std::printf ("2. Le module et la chaîne\n");
    auto offAll = [] (Chain& ch, int from) { for (int k = from; k < 8; ++k) { auto o = fromStyle (19); o.on = false; ch.module (k).setSettings (o); } };
    // MIX 0 : le son exact, retardé de la latence
    {
        Chain ch; ch.prepare (fs, 0, 5.0f, 2);   // sans suréchantillonnage : l'alignement doit être exact au bit près
        auto s = fromStyle (12); s.mix = 0.0f; s.inDb = 6.0f; s.charMode = 1; s.drive = 0.8f;
        ch.module (0).setSettings (s); offAll (ch, 1);
        auto b = src; runChain (ch, b, {});
        const int L = ch.latencyFor ({});
        juce::AudioBuffer<float> ref (2, src.getNumSamples()); ref.clear();
        for (int c = 0; c < 2; ++c) ref.copyFrom (c, L, src, c, 0, src.getNumSamples() - L);
        const double d = maxDiff (ref, b, 4000);
        char t[160]; std::snprintf (t, sizeof t, "MIX 0 (avec INPUT +6 et CHARACTER) : le son d'entrée, en phase (écart %.1f dB)", 20 * std::log10 (d + 1e-30));
        check (d == 0.0, t);
    }
    // LOOKAHEAD : la latence ne bouge pas, la compression arrive avant la crête
    {
        Chain a; a.prepare (fs, 1, 10.0f, 2);
        const int L0 = a.getLatency();
        auto s = fromStyle (19); s.lookaheadMs = 0.0f; a.module (0).setSettings (s); offAll (a, 1);
        auto x = src; runChain (a, x, {});
        Chain b; b.prepare (fs, 1, 10.0f, 2);
        s.lookaheadMs = 10.0f; b.module (0).setSettings (s); offAll (b, 1);
        auto y = src; runChain (b, y, {});
        check (a.latencyFor ({}) == b.latencyFor ({}), "LOOKAHEAD d'un module : la latence ne bouge pas");
        Chain::Routing one; one.count = 1; Chain::Routing par; par.count = 3; par.parallel[1] = par.parallel[2] = true;
        char tl[160]; std::snprintf (tl, sizeof tl, "latence : 1 module %d, 3 en parallèle %d, 8 en série %d échantillons (LOOKAHEAD MAX 10 ms)", a.latencyFor (one), a.latencyFor (par), a.latencyFor ({}));
        check (a.latencyFor (one) == a.latencyFor (par) && a.latencyFor ({}) > a.latencyFor (one), tl);
        (void) L0;
        check (y.getMagnitude (0, y.getNumSamples()) < x.getMagnitude (0, x.getNumSamples()), "LOOKAHEAD : les crêtes sont mieux tenues (la clé arrive avant le son)");
    }
    // PARALLÈLE : deux branches identiques à MIX 0 = le son d'entrée (en phase) ; un module éteint = en phase aussi
    {
        Chain ch; ch.prepare (fs, 0, 5.0f, 2);
        auto s1 = fromStyle (0); s1.mix = 0.0f; auto s2 = fromStyle (14); s2.mix = 0.0f; s2.lookaheadMs = 3.0f;
        ch.module (0).setSettings (s1); ch.module (1).setSettings (s2); offAll (ch, 2);
        auto s3 = fromStyle (20); s3.on = false; ch.module (2).setSettings (s3);
        Chain::Routing r; r.parallel[1] = true;
        auto b = src; runChain (ch, b, r);
        const int L = ch.latencyFor (r);
        juce::AudioBuffer<float> ref (2, src.getNumSamples()); ref.clear();
        for (int c = 0; c < 2; ++c) ref.copyFrom (c, L, src, c, 0, src.getNumSamples() - L);
        const double d = maxDiff (ref, b, 4000);
        char t[160]; std::snprintf (t, sizeof t, "PARALLÈLE : deux branches (dont une avec lookahead) + un module éteint restent en phase (écart %.1f dB)", 20 * std::log10 (d + 1e-30));
        check (d < 1.0e-6, t);
    }
    // M/S : MID seul ne touche pas les côtés ; SIDE seul ne touche pas le milieu
    for (int mode : { ModuleSettings::midOnly, ModuleSettings::sideOnly })
    {
        Chain ch; ch.prepare (fs, 0, 0.0f, 2);
        auto s = fromStyle (19); s.stereoMode = mode; s.thr = -40; s.ratio = 8; ch.module (0).setSettings (s); offAll (ch, 1);
        auto b = src; runChain (ch, b, {});
        double dm = 0, ds = 0, chg = 0;
        for (int i = 0; i < src.getNumSamples(); ++i)
        {
            const float mi = 0.5f * (src.getSample (0, i) + src.getSample (1, i)), si = 0.5f * (src.getSample (0, i) - src.getSample (1, i));
            const float mo = 0.5f * (b.getSample (0, i) + b.getSample (1, i)), so = 0.5f * (b.getSample (0, i) - b.getSample (1, i));
            if (mode == ModuleSettings::midOnly) { ds = std::max (ds, (double) std::abs (so - si)); chg = std::max (chg, (double) std::abs (mo - mi)); }
            else { dm = std::max (dm, (double) std::abs (mo - mi)); chg = std::max (chg, (double) std::abs (so - si)); }
        }
        check ((mode == ModuleSettings::midOnly ? ds : dm) < 1.0e-6 && chg > 1.0e-3, mode == ModuleSettings::midOnly ? "MID : les côtés passent intacts, le milieu est compressé" : "SIDE : le milieu passe intact, les côtés sont compressés");
    }
    // LIEN 0 % : un canal fort ne fait pas baisser l'autre
    {
        auto x = src; for (int i = 0; i < x.getNumSamples(); ++i) x.setSample (1, i, 0.01f * (float) std::sin (2 * kPi * 500 * i / fs));
        for (float link : { 1.0f, 0.0f })
        {
            Chain ch; ch.prepare (fs, 0, 0.0f, 2);
            auto s = fromStyle (19); s.thr = -30; s.ratio = 10; s.link = link; ch.module (0).setSettings (s); offAll (ch, 1);
            auto b = x; runChain (ch, b, {});
            double e0 = 0, e1 = 0; for (int i = 4000; i < x.getNumSamples(); ++i) { e0 += (double) b.getSample (1, i) * b.getSample (1, i); e1 += (double) x.getSample (1, i - 0) * x.getSample (1, i - 0); }
            const double dB = 10 * std::log10 (e0 / e1);
            char t[160]; std::snprintf (t, sizeof t, "LIEN %3.0f %% : le canal faible change de %+.1f dB", link * 100, dB);
            check (link > 0.5f ? dB < -3.0 : std::abs (dB) < 0.3, t);
        }
    }
    // CLÉ EXTERNE : un son doux compressé par une clé forte ; AUDITION : on entend la clé filtrée
    {
        juce::AudioBuffer<float> soft (2, (int) fs * 2), keyB (2, (int) fs * 2);
        for (int i = 0; i < soft.getNumSamples(); ++i) { const float v = 0.05f * (float) std::sin (2 * kPi * 300 * i / fs), k = 0.8f * (float) std::sin (2 * kPi * 80 * i / fs); for (int c = 0; c < 2; ++c) { soft.setSample (c, i, v); keyB.setSample (c, i, k); } }
        Chain ch; ch.prepare (fs, 1, 0.0f, 2);
        auto s = fromStyle (19); s.scSource = ModuleSettings::external; s.thr = -20; s.ratio = 8; ch.module (0).setSettings (s); offAll (ch, 1);
        auto b = soft; runChain (ch, b, {}, &keyB);
        const float g = b.getMagnitude (0, (int) fs, (int) fs) / soft.getMagnitude (0, (int) fs, (int) fs);
        char t[120]; std::snprintf (t, sizeof t, "CLÉ EXTERNE : le son doux baisse de %.1f dB sous la clé forte", 20 * std::log10 (g));
        check (g < 0.3f, t);
        // AUDITION avec un LOW CUT 24 dB/oct à 500 Hz sur la clé : la clé à 80 Hz disparaît presque
        Chain ch2; ch2.prepare (fs, 1, 0.0f, 2);
        s.audition = true; s.bands[0].on = true; s.bands[0].type = DetectorEq::lowCut; s.bands[0].hz = 500; s.bands[0].slope = 24;
        ch2.module (0).setSettings (s); offAll (ch2, 1);
        auto c = soft; runChain (ch2, c, {}, &keyB);
        const float ga = c.getMagnitude (0, (int) fs, (int) fs) / 0.8f;
        std::snprintf (t, sizeof t, "AUDITION : on entend la clé filtrée (80 Hz sous un LOW CUT 500 Hz : %.1f dB)", 20 * std::log10 (ga));
        check (ga < 0.05f, t);
    }
    // CHANGEMENT DE STYLE en cours de lecture : pas de clic (fondu de 20 ms)
    {
        Chain ch; ch.prepare (fs, 1, 0.0f, 2);
        auto s = fromStyle (0); s.inDb = 6; ch.module (0).setSettings (s); offAll (ch, 1);
        auto b = src;
        float maxJump = 0.0f, prev = 0.0f;
        for (int st = 0, k = 0; st < b.getNumSamples(); st += 480, ++k)
        {
            if (k % 25 == 12) { auto t = fromStyle ((k / 25 * 7) % (int) styles().size()); t.inDb = 6; ch.module (0).setSettings (t); }
            juce::AudioBuffer<float> v (b.getArrayOfWritePointers(), 2, st, std::min (480, b.getNumSamples() - st));
            ch.process (v, nullptr, nullptr, {}, {});
        }
        for (int i = 1; i < b.getNumSamples(); ++i) { maxJump = std::max (maxJump, std::abs (b.getSample (0, i) - prev)); prev = b.getSample (0, i); }
        float srcJump = 0.0f; for (int i = 1; i < src.getNumSamples(); ++i) srcJump = std::max (srcJump, std::abs (src.getSample (0, i) - src.getSample (0, i - 1)));
        char t[140]; std::snprintf (t, sizeof t, "changements de style en lecture : saut max %.3f (le signal lui-même : %.3f x gain)", maxJump, srcJump);
        check (maxJump < srcJump * 3.0f, t);
    }
    // BYPASS : l'entrée exacte, retardée
    {
        Chain ch; ch.prepare (fs, 1, 0.0f, 2);
        ch.module (0).setSettings (fromStyle (24)); offAll (ch, 1);
        Chain::Routing r; r.bypass = true;
        auto b = src;
        for (int s = 0; s < b.getNumSamples(); s += 480) { juce::AudioBuffer<float> v (b.getArrayOfWritePointers(), 2, s, std::min (480, b.getNumSamples() - s)); ch.process (v, nullptr, nullptr, {}, r); }
        const int L = ch.latencyFor (r); double d = 0;
        for (int c = 0; c < 2; ++c) for (int i = L + 2000; i < b.getNumSamples(); ++i) d = std::max (d, (double) std::abs (b.getSample (c, i) - src.getSample (c, i - L)));
        check (d == 0.0, "BYPASS : l'entrée exacte, retardée de la latence");
    }
    // 16x, 32x, toutes les fréquences, blocs variés, valeurs extrêmes : rien d'invalide
    {
        bool okv = true; float worst = 0;
        for (double f : { 44100.0, 48000.0, 96000.0 })
            for (int order : { 4, 5 })
            {
                Chain ch; ch.prepare (f, order, 20.0f, 2);
                for (int k = 0; k < 8; ++k)
                {
                    auto s = fromStyle ((k * 4 + order) % (int) styles().size());
                    s.inDb = k == 0 ? 24.0f : 0.0f; s.charMode = 1 + k % 4; s.drive = 1; s.lookaheadMs = 20; s.mix = k == 7 ? 2.0f : 1.0f; s.holdMs = 100;
                    ch.module (k).setSettings (s);
                }
                Chain::Routing r; r.parallel[3] = r.parallel[5] = true;
                auto b = voice (f, 1.0); b.applyGain (4.0f);
                runChain (ch, b, r);
                for (int c = 0; c < 2; ++c) for (int i = 0; i < b.getNumSamples(); ++i) { const float v = b.getSample (c, i); if (! std::isfinite (v)) okv = false; worst = std::max (worst, std::abs (v)); }
            }
        char t[140]; std::snprintf (t, sizeof t, "16x / 32x, 8 modules poussés à fond, 44,1 à 96 kHz : aucune valeur invalide (crête %.1f)", worst);
        check (okv && worst < 100.0f, t);
    }
    // CPU : 8 modules (un de chaque famille, CHARACTER compris) en 2x, stéréo 48 kHz
    {
        Chain ch; ch.prepare (fs, 1, 5.0f, 2);
        const int pick[8] { 0, 5, 12, 14, 17, 19, 22, 26 };
        for (int k = 0; k < 8; ++k) { auto s = fromStyle (pick[k]); s.charMode = 1 + k % 4; s.drive = 0.5f; s.bands[0].on = true; s.bands[0].type = DetectorEq::lowCut; s.bands[0].hz = 100; ch.module (k).setSettings (s); }
        auto b = voice (fs, 10.0);
        const auto t0 = std::chrono::steady_clock::now();
        runChain (ch, b, {});
        const double sec = std::chrono::duration<double> (std::chrono::steady_clock::now() - t0).count();
        std::printf ("  charge : 8 modules, 2x, stéréo 48 kHz : %.1f %% d'un cœur (un module : ~%.1f %%)\n", sec / 10.0 * 100, sec / 10.0 * 100 / 8);
        check (sec / 10.0 < 0.5, "la chaîne complète tient en temps réel avec une large marge");
    }

    std::printf (fails == 0 ? "\nTOUT EST BON\n" : "\n%d ÉCHEC(S)\n", fails);
    return fails == 0 ? 0 : 1;
}
