// Banc de CARACTÉRISATION des styles de ONECOMP : chaque style fait-il vraiment ce qu'il annonce ?
// Pour chaque style : courbe statique (ratio réel, genou), temps d'attaque et de relâchement mesurés, distorsion
// (harmoniques 2 à 5), réponse en fréquence sans compression, passage des transitoires, et les comportements propres
// (attaque qui dépend du dépassement en VCA RMS, ratio qui monte avec le niveau en VARI-MU, ascendant, TTM, pompage).
//   StyleBench            tableau + vérifications
#include <juce_audio_basics/juce_audio_basics.h>
#include <cstdio>
#include <functional>
#include <memory>
#include "engines/FetEngine.h"
#include "engines/OptoEngine.h"
#include "engines/VcaEngine.h"
#include "engines/VariMuEngine.h"
#include "engines/DynEngine.h"

using namespace onecomp;
static int fails = 0;
static void check (bool ok, const char* what) { std::printf ("    %s  %s\n", ok ? "ok  " : "ÉCHEC", what); if (! ok) ++fails; }

constexpr double kFs = 96000.0;   // le rythme d'un DAW à 48 kHz en suréchantillonnage 2x (le défaut)
constexpr double kPi = 3.141592653589793;

// ---------------------------------------------------------------------------- une unité de compression à mesurer
struct Settings { float thr = -20, ratio = 4, knee = 0, atk = 0.010f, rel = 0.150f; bool autoRel = false; float range = 60; };
struct Unit
{
    std::string name;
    std::function<void (const Settings&)> set;
    std::function<void (float* const*, int, float*)> proc;
    std::function<void()> prep;
};

static Unit vca (int m, const char* name)
{
    auto e = std::make_shared<VcaEngine>();
    Unit u; u.name = name;
    u.prep = [e, m] { e->prepare (kFs); e->setModel (m); };
    u.set = [e] (const Settings& s) { VcaEngine::Controls c; c.thresholdDb = s.thr; c.ratio = s.ratio; c.kneeDb = s.knee; c.attackSec = s.atk; c.releaseSec = s.rel; c.autoRelease = s.autoRel; c.rangeDb = s.range; e->setControls (c, true); };
    u.proc = [e] (float* const* ch, int n, float* gr) { e->process (ch, nullptr, 2, n, gr); };
    return u;
}
static Unit vmu (int m, const char* name)
{
    auto e = std::make_shared<VariMuEngine>();
    Unit u; u.name = name;
    u.prep = [e, m] { e->prepare (kFs); e->setModel (m); };
    u.set = [e] (const Settings& s) { VariMuEngine::Controls c; c.thresholdDb = s.thr; c.ratio = s.ratio; c.attackSec = s.atk; c.releaseSec = s.rel; c.autoRelease = s.autoRel; c.rangeDb = s.range; e->setControls (c, true); };
    u.proc = [e] (float* const* ch, int n, float* gr) { e->process (ch, nullptr, 2, n, gr); };
    return u;
}
static Unit dyn (int st, const char* name)
{
    auto e = std::make_shared<DynEngine>();
    Unit u; u.name = name;
    u.prep = [e, st] { e->prepare (kFs); e->setStyle (st); };
    u.set = [e] (const Settings& s) { DynEngine::Controls c; c.thresholdDb = s.thr; c.ratio = s.ratio; c.kneeDb = s.knee; c.attackSec = s.atk; c.releaseSec = s.rel; c.autoRelease = s.autoRel; c.rangeDb = s.range; e->setControls (c, true); };
    u.proc = [e] (float* const* ch, int n, float* gr) { e->process (ch, nullptr, 2, n, gr); };
    return u;
}
static Unit fet (int ratioIdx, const char* name, int voicing = 0)
{
    auto e = std::make_shared<FetEngine>();
    Unit u; u.name = name;
    u.prep = [e] { e->prepare (kFs); };
    // F76 : seuil fixe par ratio ; THRESHOLD = gain de la clé
    u.set = [e, ratioIdx, voicing] (const Settings& s) { static constexpr float thr[] { -20, -18, -17, -16, -21 }; FetEngine::Controls c; c.ratio = ratioIdx; c.voicing = voicing; c.keyGainDb = thr[ratioIdx] - s.thr; c.attackSec = s.atk; c.releaseSec = s.rel; c.rangeDb = s.range; e->setControls (c, true); };
    u.proc = [e] (float* const* ch, int n, float* gr) { e->process (ch, nullptr, 2, n, gr); };
    return u;
}
static Unit opto (int model, const char* name)
{
    auto e = std::make_shared<OptoEngine>();
    Unit u; u.name = name;
    u.prep = [e] { e->prepare (kFs); };
    u.set = [e, model] (const Settings& s) { OptoEngine::Controls c; c.model = model; c.peak = -s.thr / 0.45f; c.ratio = s.ratio >= 10 ? 1.0f : 0.0f; c.rangeDb = s.range; e->setControls (c, true); };
    u.proc = [e] (float* const* ch, int n, float* gr) { e->process (ch, nullptr, 2, n, gr); };
    return u;
}

// ---------------------------------------------------------------------------- signaux et mesures
static juce::AudioBuffer<float> sine (double hz, float amp, int n)
{
    juce::AudioBuffer<float> b (2, n);
    for (int i = 0; i < n; ++i) { const float v = amp * (float) std::sin (2 * kPi * hz * i / kFs); b.setSample (0, i, v); b.setSample (1, i, v); }
    return b;
}
static double rmsDb (const juce::AudioBuffer<float>& b, int a, int z)
{
    double s = 0; for (int i = a; i < z; ++i) s += (double) b.getSample (0, i) * b.getSample (0, i);
    return 10 * std::log10 (s / (z - a) + 1e-30);
}
static double db (double g) { return 20 * std::log10 (std::max (1e-15, g)); }
static float dbToAmp (float d) { return std::pow (10.0f, d / 20.0f); }

struct Report { double ratioLow = 0, ratioHigh = 0, atk63 = 0, rel63 = 0, thd = 0, h2 = 0, h3 = 0, frLo = 0, frHi = 0, transient = 0, grSteady = 0; };

// sortie à l'équilibre pour un sinus 1 kHz (crête inDb)
static double steadyOut (Unit& u, const Settings& s, float inDb)
{
    u.prep(); u.set (s);
    auto b = sine (1000.0, dbToAmp (inDb), (int) (kFs * 1.6));
    float* p[2] { b.getWritePointer (0), b.getWritePointer (1) };
    u.proc (p, b.getNumSamples(), nullptr);
    return rmsDb (b, (int) (kFs * 1.2), (int) (kFs * 1.6)) + 3.0103;   // ramené à la crête d'un sinus
}

// un saut de niveau : temps (ms) pour atteindre 63 % de la réduction finale, puis pour en relâcher 63 %
static void stepTimes (Unit& u, const Settings& s, float lo, float hi, double& atk, double& rel, double& grFinal)
{
    u.prep(); u.set (s);
    const int n = (int) (kFs * 5.0), on = (int) (kFs * 1.0), off = (int) (kFs * 3.0);
    juce::AudioBuffer<float> b (2, n);
    for (int i = 0; i < n; ++i) { const float a = (i >= on && i < off) ? dbToAmp (hi) : dbToAmp (lo); const float v = a * (float) std::sin (2 * kPi * 1000 * i / kFs); b.setSample (0, i, v); b.setSample (1, i, v); }
    std::vector<float> gr ((size_t) n);
    float* p[2] { b.getWritePointer (0), b.getWritePointer (1) };
    u.proc (p, n, gr.data());
    // la réduction lissée sur une période (le détecteur crête ondule avec le sinus)
    auto avg = [&] (int i) { double a = 0; const int w = (int) (kFs / 1000); for (int j = std::max (0, i - w); j < i; ++j) a += gr[(size_t) j]; return a / w; };
    const double g0 = avg (on - 1), g1 = avg (off - 1);
    grFinal = g1 - g0;
    atk = rel = -1;
    for (int i = on; i < off; ++i) if (avg (i) - g0 >= 0.632 * grFinal) { atk = (i - on) / kFs * 1000; break; }
    const double gEnd = avg (n - 1);
    for (int i = off; i < n; ++i) if (avg (i) - gEnd <= 0.368 * (g1 - gEnd)) { rel = (i - off) / kFs * 1000; break; }
}

// distorsion : sinus 1 kHz à thr + over, réduction établie, harmoniques par DFT sur 1 s exacte
static void distortion (Unit& u, Settings s, float over, Report& r)
{
    s.atk = std::max (s.atk, 0.005f); s.rel = std::max (s.rel, 0.3f);
    u.prep(); u.set (s);
    const int n = (int) (kFs * 3.0);
    auto b = sine (1000.0, dbToAmp (s.thr + over), n);
    float* p[2] { b.getWritePointer (0), b.getWritePointer (1) };
    u.proc (p, n, nullptr);
    const int a = (int) (kFs * 2.0), N = (int) kFs;
    double hs[6] {};
    for (int h = 1; h <= 5; ++h)
    {
        double re = 0, im = 0;
        for (int i = 0; i < N; ++i)
        {
            const double w = 0.5 - 0.5 * std::cos (2 * kPi * i / (N - 1));
            const double x = b.getSample (0, a + i) * w;
            re += x * std::cos (2 * kPi * 1000 * h * i / kFs); im += x * std::sin (2 * kPi * 1000 * h * i / kFs);
        }
        hs[h] = std::sqrt (re * re + im * im);
    }
    double sum = 0; for (int h = 2; h <= 5; ++h) sum += hs[h] * hs[h];
    r.thd = 100.0 * std::sqrt (sum) / hs[1];
    r.h2 = db (hs[2] / hs[1]); r.h3 = db (hs[3] / hs[1]);
}

static double gainAt (Unit& u, double hz)
{
    Settings s; s.thr = 0; s.ratio = 1.0001f;   // aucune action : le chemin du son seul (filtres, couleur à bas niveau)
    u.prep(); u.set (s);
    auto b = sine (hz, dbToAmp (-40), (int) (kFs * 1.0));
    float* p[2] { b.getWritePointer (0), b.getWritePointer (1) };
    u.proc (p, b.getNumSamples(), nullptr);
    return rmsDb (b, (int) (kFs * 0.5), (int) (kFs * 1.0)) - (-40 - 3.0103);
}

// transitoire : un coup sec (montée instantanée, décroissance 40 ms) sur un fond compressé ; crête de sortie du coup
// rapportée à ce qu'elle serait si la réduction établie s'appliquait dès le début (dB) : > 0 = le transitoire passe
static double transientPass (Unit& u, Settings s)
{
    u.prep(); u.set (s);
    const int n = (int) (kFs * 2.5), hit = (int) (kFs * 1.5);
    juce::AudioBuffer<float> b (2, n);
    for (int i = 0; i < n; ++i)
    {
        float v = dbToAmp (s.thr - 10) * (float) std::sin (2 * kPi * 220 * i / kFs);
        if (i >= hit) v += dbToAmp (s.thr + 18) * (float) std::exp (-(i - hit) / (0.04 * kFs)) * (float) std::sin (2 * kPi * 1000 * (i - hit) / kFs);
        b.setSample (0, i, v); b.setSample (1, i, v);
    }
    std::vector<float> gr ((size_t) n);
    float* p[2] { b.getWritePointer (0), b.getWritePointer (1) };
    u.proc (p, n, gr.data());
    float pkFirst = 0; for (int i = hit + (int) (kFs * 0.004); i < hit + (int) (kFs * 0.008); ++i) pkFirst = std::max (pkFirst, std::abs (b.getSample (0, i)));
    float grMax = 0; for (int i = hit; i < hit + (int) (kFs * 0.08); ++i) grMax = std::max (grMax, gr[(size_t) i]);
    const double inFirst = dbToAmp (s.thr + 18) * std::exp (-0.004 / 0.04);
    (void) grMax;
    return db (pkFirst / inFirst);   // atténuation du transitoire entre 4 et 8 ms : 0 dB = il passe intact
}

static Report measure (Unit& u, const Settings& s)
{
    Report r;
    const double o6 = steadyOut (u, s, s.thr + 6), o18 = steadyOut (u, s, s.thr + 18), o30 = steadyOut (u, s, s.thr + 30);
    r.ratioLow = 12.0 / std::max (0.01, o18 - o6);
    r.ratioHigh = 12.0 / std::max (0.01, o30 - o18);
    double g;
    stepTimes (u, s, s.thr - 10, s.thr + 10, r.atk63, r.rel63, g);
    r.grSteady = g;
    distortion (u, s, 10.0f, r);
    r.frLo = gainAt (u, 30.0); r.frHi = gainAt (u, 18000.0);
    r.transient = transientPass (u, s);
    return r;
}

static void row (const std::string& name, const Report& r)
{
    std::printf ("  %-16s ratio %5.2f / %5.2f   attaque %6.2f ms   relâch. %7.1f ms   THD %6.3f %% (H2 %6.1f  H3 %6.1f dB)   30 Hz %+5.2f  18 kHz %+5.2f dB   transitoire 4-8 ms %+5.1f dB\n",
                 name.c_str(), r.ratioLow, r.ratioHigh, r.atk63, r.rel63, r.thd, r.h2, r.h3, r.frLo, r.frHi, r.transient);
}

int main()
{
    std::printf ("ONECOMP : caractérisation des styles à %.0f kHz (48 kHz en 2x). Réglage commun : seuil -20 dBFS, ratio 4, attaque 10 ms, relâchement 150 ms.\n", kFs / 1000);
    std::printf ("  ratio = pente mesurée entre +6 et +18 dB / +18 et +30 dB au-dessus du seuil ; attaque et relâchement : 63 %% de la réduction (saut de 20 dB)\n\n");

    Settings base;

    // ------------------------------------------------------------ VCA
    std::printf ("VCA\n");
    {
        auto u = vca (VcaEngine::rmsClean, "VCA CLEAN");
        Settings s = base; s.atk = 0.015f; s.rel = 0.083f;
        const auto r = measure (u, s); row (u.name, r);
        check (std::abs (r.ratioLow - 4) < 0.25 && std::abs (r.ratioHigh - 4) < 0.25, "ratio réel = ratio réglé (4:1, genou dur)");
        // attaque qui dépend du dépassement : 10, 20, 30 dB au-dessus du seuil (depuis le seuil)
        double a10, a20, a30, rr, g;
        stepTimes (u, s, s.thr, s.thr + 10, a10, rr, g); stepTimes (u, s, s.thr, s.thr + 20, a20, rr, g); stepTimes (u, s, s.thr, s.thr + 30, a30, rr, g);
        std::printf ("    attaque selon le dépassement (63 %%) : +10 dB %.1f ms, +20 dB %.1f ms, +30 dB %.1f ms\n", a10, a20, a30);
        check (a10 > a20 && a20 > a30, "plus le dépassement est grand, plus l'attaque est rapide (RMS vrai)");
        // relâchement à vitesse constante : 10 dB relâchés en ~RELEASE, 20 dB en ~2 x RELEASE
        double at, r10, r20;
        stepTimes (u, s, s.thr - 30, s.thr + 13.3f, at, r10, g);   // ~10 dB de réduction
        std::printf ("    relâchement : %.1f dB de réduction relâchés à 63 %% en %.1f ms (vitesse réglée : %.0f dB/s)\n", g, r10, 10.0 / s.rel);
        const double rate = 0.632 * g / (r10 / 1000);
        check (std::abs (rate - 10.0 / s.rel) / (10.0 / s.rel) < 0.2, "relâchement à vitesse constante (dB/s) conforme");
        check (r.thd < 0.1, "VCA quasi transparent (THD < 0,1 %)");
        auto p = vca (VcaEngine::rmsPunch, "VCA PUNCH");
        Settings sp = base; sp.atk = 0.030f; sp.rel = 0.042f;
        const auto rp = measure (p, sp); row (p.name, rp);
        check (rp.transient > r.transient + 1.0, "PUNCH laisse passer davantage la 1re crête que CLEAN");
        auto bu = vca (VcaEngine::busConsole, "VCA BUS");
        const auto rb = measure (bu, base); row (bu.name, rb);
        check (std::abs (rb.atk63 - 10) < 4, "BUS : l'attaque mesurée suit l'ATTACK réglée (10 ms)");
        check (std::abs (rb.rel63 - 150) < 60, "BUS : le relâchement mesuré suit la RELEASE réglée (150 ms)");
        check (std::abs (rb.ratioHigh - 4) < 0.4, "BUS : ratio 4:1 tenu loin du seuil");
        Settings sa = base; sa.autoRel = true;
        double a1, rShort, rLong, g1;
        // AUTO : après un coup bref, relâchement rapide ; après une compression longue, plus lent
        {
            auto ub = vca (VcaEngine::busConsole, "x");
            ub.prep(); ub.set (sa);
            const int n = (int) (kFs * 6);
            auto mk = [&] (double dur, double& relMs)
            {
                ub.prep(); ub.set (sa);
                juce::AudioBuffer<float> b (2, n); std::vector<float> gr ((size_t) n);
                const int on = (int) kFs, off = on + (int) (dur * kFs);
                for (int i = 0; i < n; ++i) { const float a = (i >= on && i < off) ? dbToAmp (sa.thr + 12) : dbToAmp (sa.thr - 20); const float v = a * (float) std::sin (2 * kPi * 1000 * i / kFs); b.setSample (0, i, v); b.setSample (1, i, v); }
                float* p2[2] { b.getWritePointer (0), b.getWritePointer (1) };
                ub.proc (p2, n, gr.data());
                const float g0 = gr[(size_t) off - 1];
                relMs = -1; for (int i = off; i < n; ++i) if (gr[(size_t) i] <= 0.368f * g0) { relMs = (i - off) / kFs * 1000; break; }
            };
            mk (0.05, rShort); mk (2.5, rLong);
        }
        std::printf ("    AUTO RELEASE : après 50 ms de compression %.0f ms, après 2,5 s %.0f ms\n", rShort, rLong);
        check (rLong > rShort * 2.0, "AUTO RELEASE : plus lent quand la compression a duré (deux constantes)");
        (void) a1; (void) g1;
        auto gl = vca (VcaEngine::busGlue, "VCA GLUE");
        Settings sg = base; sg.ratio = 2; sg.knee = 10; sg.atk = 0.03f; sg.rel = 0.3f;
        row (gl.name, measure (gl, sg));
    }

    // ------------------------------------------------------------ VARI-MU
    std::printf ("\nTUBE / VARI-MU\n");
    for (int m = 0; m < 3; ++m)
    {
        const char* nm[] { "TUBE WARM", "VARI-MU", "TUBE VINTAGE" };
        auto u = vmu (m, nm[m]);
        Settings s = base; const auto d = VariMuEngine::defaults (m); s.ratio = d.ratio; s.atk = d.attackSec; s.rel = d.releaseSec;
        const auto r = measure (u, s); row (u.name, r);
        check (r.ratioHigh > r.ratioLow * 1.3, "le ratio MONTE avec le niveau (lampe à pente variable)");
        Report light, heavy; Settings s2 = s;
        distortion (u, s2, 3.0f, light); distortion (u, s2, 18.0f, heavy);
        std::printf ("    THD : légère compression %.3f %%, forte %.3f %%  (H2 %.1f / H3 %.1f dB)\n", light.thd, heavy.thd, heavy.h2, heavy.h3);
        check (heavy.thd > light.thd * 1.5, "la distorsion croît avec la compression");
        if (m == 0) check (heavy.h2 > heavy.h3, "montage simple : l'harmonique 2 domine");
        if (m == 1) check (heavy.h3 > heavy.h2, "montage symétrique : l'harmonique 3 domine (la 2 s'annule)");
    }

    // ------------------------------------------------------------ MODERN
    std::printf ("\nMODERN\n");
    const char* names[] { "CLEAN", "VERSATILE", "SMOOTH", "MASTERING", "VOCAL", "PUMPING", "UPWARD", "TTM" };
    for (int st = 0; st < DynEngine::numStyles; ++st)
    {
        auto u = dyn (st, names[st]);
        Settings s = base; s.knee = 0;
        if (st == DynEngine::upward || st == DynEngine::ttm) s.range = DynEngine::defaults (st).rangeDb;
        const auto r = measure (u, s); row (u.name, r);
        if (st == DynEngine::upward)
        {
            // ASCENDANT : un son 12 dB sous le seuil remonte de (1 - 1/ratio) x 12 dB (borné par RANGE), au-dessus rien,
            // le silence ne remonte pas
            Settings su = s; su.ratio = 2; su.range = 12;
            const double q = steadyOut (u, su, su.thr - 12), l = steadyOut (u, su, su.thr + 10), z = steadyOut (u, su, -100);
            std::printf ("    ascendant : -12 dB sous le seuil -> %+.1f dB ; +10 dB au-dessus -> %+.1f dB ; silence -> %+.1f dB\n", q - (su.thr - 12), l - (su.thr + 10), z + 100);
            check (std::abs ((q - (su.thr - 12)) - 6.0) < 1.0, "le son faible remonte de (1 - 1/ratio) x l'écart");
            check (std::abs (l - (su.thr + 10)) < 0.3, "le son fort n'est pas touché");
            check (z + 100 < 1.0, "le silence ne remonte pas");
        }
        if (st == DynEngine::ttm)
        {
            Settings su = s; su.ratio = 3; su.range = 12;
            const double q = steadyOut (u, su, su.thr - 30), l = steadyOut (u, su, su.thr + 15);
            std::printf ("    TTM : -30 dB sous le seuil -> %+.1f dB ; +15 dB au-dessus -> %+.1f dB\n", q - (su.thr - 30), l - (su.thr + 15));
            check (q - (su.thr - 30) > 3.0, "TTM : le son faible remonte");
            check (l - (su.thr + 15) < -5.0, "TTM : le son fort descend");
            check (std::abs (r.frLo) < 0.1 && std::abs (r.frHi) < 0.1, "TTM : les trois bandes se recombinent à plat");
        }
        if (st == DynEngine::pumping)
        {
            // la remontée du gain : lente au début puis rapide (rampe linéaire en gain, concave en dB)
            Settings sp2 = s; sp2.ratio = 10; sp2.rel = 0.3f;
            u.prep(); u.set (sp2);
            const int n = (int) (kFs * 3), off = (int) (kFs * 1.5);
            juce::AudioBuffer<float> b (2, n); std::vector<float> gr ((size_t) n);
            for (int i = 0; i < n; ++i) { const float a = i < off ? dbToAmp (sp2.thr + 15) : dbToAmp (sp2.thr - 30); const float x = a * (float) std::sin (2 * kPi * 1000 * i / kFs); b.setSample (0, i, x); b.setSample (1, i, x); }
            float* pp[2] { b.getWritePointer (0), b.getWritePointer (1) };
            u.proc (pp, n, gr.data());
            const float g0 = gr[(size_t) off - 1], gHalf = gr[(size_t) (off + kFs * 0.15)], gEnd = gr[(size_t) (off + kFs * 0.32)];
            std::printf ("    pompage : réduction %.1f dB, à mi-relâchement encore %.1f dB, fin %.1f dB\n", g0, gHalf, gEnd);
            check (gHalf > 0.6f * g0, "pompage : la remontée est lente au début, puis se précipite");
            check (gEnd < 0.5f, "pompage : tout est relâché en RELEASE");
        }
        if (st == DynEngine::clean || st == DynEngine::mastering)
        {
            check (std::abs (r.ratioHigh - 4) < 0.3, "ratio réel = ratio réglé");
            check (r.thd < 0.05, "transparent : THD < 0,05 % à 10 dB au-dessus du seuil");
            check (std::abs (r.frLo) < 0.05 && std::abs (r.frHi) < 0.05, "réponse en fréquence plate sans compression");
        }
    }

    // ------------------------------------------------------------ FET et OPTICAL (mesurés, pour la documentation)
    std::printf ("\nFET (F76) et OPTICAL (L2A)\n");
    {
        const char* fn[] { "F76 4:1", "F76 8:1", "F76 12:1", "F76 20:1", "F76 ALL" };
        for (int k = 0; k < 5; ++k) { auto u = fet (k, fn[k]); Settings s = base; s.atk = FetEngine::attackSeconds (3); s.rel = FetEngine::releaseSeconds (5); row (u.name, measure (u, s)); }
        Settings sf = base; sf.atk = FetEngine::attackSeconds (3); sf.rel = FetEngine::releaseSeconds (5);
        auto f0 = fet (0, "F76 4:1"); const auto r0 = measure (f0, sf);
        auto f1 = fet (0, "FET FAST", 1); const auto r1 = measure (f1, sf); row (f1.name, r1);
        check (r1.transient < r0.transient - 0.5, "FAST attrape le transitoire plus fort que F76");
        check (std::abs (r1.rel63 - sf.rel * 1000) < 0.35 * sf.rel * 1000, "FAST relâche au temps réglé (sans relâchement de programme)");
        auto f2 = fet (0, "FET PUNCH", 2); const auto r2 = measure (f2, sf); row (f2.name, r2);
        check (r2.transient > r0.transient + 3.0, "PUNCH laisse passer le transitoire nettement plus que F76");
        auto f3 = fet (0, "FET ALL-IN", 3); const auto r3 = measure (f3, sf); row (f3.name, r3);
        auto fa = fet (4, "F76 ALL"); const auto ra = measure (fa, sf);
        check (r3.thd > ra.thd * 1.2, "ALL-IN plus coloré que F76 en ALL");

        const char* on[] { "L2A TUBE", "L2A GRAY", "L2A SILVER", "L2A L2", "OPTICAL SMOOTH", "OPTICAL VOCAL", "OPTICAL VINTAGE" };
        Report ro[7];
        for (int m = 0; m < 7; ++m) { auto u = opto (m, on[m]); Settings s = base; s.ratio = 3; ro[m] = measure (u, s); row (u.name, ro[m]); }
        check (ro[4].atk63 > ro[0].atk63 * 1.3, "SMOOTH : attaque plus lente que TUBE");
        check (ro[4].ratioLow < ro[0].ratioLow, "SMOOTH : genou plus large (compression plus progressive près du seuil)");
        check (ro[6].thd > ro[0].thd * 1.5 && ro[6].frHi < -1.0, "VINTAGE : plus d'harmoniques, aigu adouci");
        // VOCAL : la présence (3 kHz) déclenche plus que le corps (300 Hz), davantage qu'en TUBE
        auto grFor = [&] (int model, double hz)
        {
            auto u = opto (model, "x"); Settings s = base; s.ratio = 3; u.prep(); u.set (s);
            auto b = sine (hz, dbToAmp (s.thr + 8), (int) (kFs * 1.5)); std::vector<float> gr ((size_t) b.getNumSamples());
            float* p[2] { b.getWritePointer (0), b.getWritePointer (1) }; u.proc (p, b.getNumSamples(), gr.data());
            return gr.back();
        };
        const float dV = grFor (5, 3000) - grFor (5, 300), dT = grFor (0, 3000) - grFor (0, 300);
        std::printf ("    présence : 3 kHz moins 300 Hz : VOCAL %+.1f dB de réduction, TUBE %+.1f dB\n", dV, dT);
        check (dV > dT + 0.8f, "VOCAL : le détecteur réagit davantage à la présence");
    }

    std::printf (fails == 0 ? "\nTOUT EST BON\n" : "\n%d ÉCHEC(S)\n", fails);
    return fails == 0 ? 0 : 1;
}
