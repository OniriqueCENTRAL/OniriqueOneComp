// Banc du CHARACTER : chaque circuit a-t-il sa vraie signature ? Harmoniques 2 à 7, distorsion selon DRIVE,
// compensation de niveau, et les comportements propres (BRIGHT : l'aigu sature plus que le grave ; VINTAGE : le grave
// sature plus que l'aigu ; DIODE : impaires ; TUBE : paire). OFF = le son exact.
#include <juce_audio_basics/juce_audio_basics.h>
#include <cstdio>
#include "character/Character.h"

using namespace onecomp;
static int fails = 0;
static void check (bool ok, const char* what) { std::printf ("    %s  %s\n", ok ? "ok  " : "ÉCHEC", what); if (! ok) ++fails; }
constexpr double kFs = 96000.0, kPi = 3.141592653589793;

struct H { double h[8] {}; double thd = 0; double levelDb = 0; float peak = 0; };

static H analyse (int mode, float drive, double hz, float ampDb, float mix = 1.0f)
{
    Character ch; ch.prepare (kFs); ch.setParams (mode, drive, mix);
    // les lissages partent de 0 : on les amène à la valeur avant de mesurer
    const int n = (int) (kFs * 3);
    juce::AudioBuffer<float> b (2, n);
    const float a = std::pow (10.0f, ampDb / 20.0f);
    for (int i = 0; i < n; ++i) { const float v = a * (float) std::sin (2 * kPi * hz * i / kFs); b.setSample (0, i, v); b.setSample (1, i, v); }
    float* p[2] { b.getWritePointer (0), b.getWritePointer (1) };
    for (int s = 0; s < n; s += 512) { float* q[2] { p[0] + s, p[1] + s }; ch.process (q, 2, std::min (512, n - s)); }
    H r;
    const int st = (int) (kFs * 2), N = (int) kFs;
    for (int k = 1; k <= 7; ++k)
    {
        double re = 0, im = 0;
        for (int i = 0; i < N; ++i)
        {
            const double w = 0.5 - 0.5 * std::cos (2 * kPi * i / (N - 1)), x = b.getSample (0, st + i) * w;
            re += x * std::cos (2 * kPi * hz * k * i / kFs); im += x * std::sin (2 * kPi * hz * k * i / kFs);
        }
        r.h[k] = std::sqrt (re * re + im * im);
    }
    double s2 = 0; for (int k = 2; k <= 7; ++k) s2 += r.h[k] * r.h[k];
    r.thd = 100 * std::sqrt (s2) / r.h[1];
    double e = 0; for (int i = st; i < st + N; ++i) { e += (double) b.getSample (0, i) * b.getSample (0, i); r.peak = std::max (r.peak, std::abs (b.getSample (0, i))); }
    r.levelDb = 10 * std::log10 (e / N) - (20 * std::log10 (a) - 3.0103);
    return r;
}
static double rel (const H& r, int k) { return 20 * std::log10 (r.h[k] / r.h[1] + 1e-15); }

int main()
{
    const char* names[] { "OFF", "TUBE", "DIODE", "BRIGHT", "VINTAGE" };
    std::printf ("CHARACTER : sinus 1 kHz à -12 dBFS, 96 kHz. Harmoniques en dB sous la fondamentale.\n");
    for (int m = 1; m < Character::numModes; ++m)
    {
        std::printf ("  %s\n", names[m]);
        double lastThd = 0; bool mono = true; double maxLvl = 0;
        for (float d : { 0.25f, 0.5f, 0.75f, 1.0f })
        {
            const auto r = analyse (m, d, 1000, -12);
            std::printf ("    DRIVE %3.0f %%  THD %6.2f %%   H2 %6.1f  H3 %6.1f  H4 %6.1f  H5 %6.1f  H7 %6.1f   niveau %+5.2f dB\n",
                         d * 100, r.thd, rel (r, 2), rel (r, 3), rel (r, 4), rel (r, 5), rel (r, 7), r.levelDb);
            if (r.thd < lastThd) mono = false;
            lastThd = r.thd; maxLvl = std::max (maxLvl, std::abs (r.levelDb));
        }
        check (mono, "la distorsion monte avec DRIVE");
        check (maxLvl < 1.0, "le niveau reste le même quand on pousse DRIVE (±1 dB)");
        const auto r = analyse (m, 0.6f, 1000, -12);
        if (m == Character::tube) check (rel (r, 2) > rel (r, 3) + 6, "TUBE : l'harmonique 2 domine");
        if (m == Character::diode) check (rel (r, 3) > rel (r, 2) + 6 && rel (r, 5) > -80, "DIODE : les impaires dominent (3, 5…)");
        if (m == Character::bright)
        {
            const auto lo = analyse (m, 0.6f, 200, -12), hi = analyse (m, 0.6f, 3000, -12);
            std::printf ("    THD à 200 Hz %.2f %%, à 3 kHz %.2f %%\n", lo.thd, hi.thd);
            check (hi.thd > 3 * lo.thd, "BRIGHT : l'aigu sature bien plus que le grave");
        }
        if (m == Character::vintage)
        {
            const auto lo = analyse (m, 0.6f, 60, -12), hi = analyse (m, 0.6f, 1000, -12);
            std::printf ("    THD à 60 Hz %.2f %%, à 1 kHz %.2f %%\n", lo.thd, hi.thd);
            check (lo.thd > 1.5 * hi.thd, "VINTAGE : le grave sature plus que le médium (le fer)");
        }
        const auto loud = analyse (m, 1.0f, 1000, 0);
        check (loud.peak < 2.0f, "jamais d'emballement : à 0 dBFS et DRIVE 100 %, la crête reste bornée");
    }
    // OFF : le son exact
    {
        Character ch; ch.prepare (kFs); ch.setParams (Character::off, 1.0f, 1.0f);
        juce::AudioBuffer<float> b (2, 4096); juce::Random r (3);
        for (int i = 0; i < 4096; ++i) { b.setSample (0, i, r.nextFloat() - 0.5f); b.setSample (1, i, r.nextFloat() - 0.5f); }
        auto c = b; float* p[2] { c.getWritePointer (0), c.getWritePointer (1) }; ch.process (p, 2, 4096);
        double e = 0; for (int k = 0; k < 2; ++k) for (int i = 0; i < 4096; ++i) e = std::max (e, (double) std::abs (b.getSample (k, i) - c.getSample (k, i)));
        check (e == 0.0, "OFF : le son passe intact, au bit près");
    }
    // HARMONICS 50 % : moitié moins de distorsion (le mélange parallèle reste en phase)
    {
        const auto full = analyse (Character::tube, 0.7f, 1000, -12, 1.0f), half = analyse (Character::tube, 0.7f, 1000, -12, 0.5f);
        std::printf ("  HARMONICS 100 %% : THD %.2f %% ; 50 %% : %.2f %%\n", full.thd, half.thd);
        check (std::abs (half.thd / full.thd - 0.5) < 0.1, "HARMONICS dose la couleur (mélange en phase)");
    }
    std::printf (fails == 0 ? "\nTOUT EST BON\n" : "\n%d ÉCHEC(S)\n", fails);
    return fails == 0 ? 0 : 1;
}
