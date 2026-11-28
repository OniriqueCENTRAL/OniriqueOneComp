#pragma once

#include <juce_core/juce_core.h>
#include "engines/FetEngine.h"
#include "engines/OptoEngine.h"
#include "engines/VcaEngine.h"
#include "engines/VariMuEngine.h"
#include "engines/DynEngine.h"

namespace onecomp
{
/*  LE CATALOGUE DES STYLES : chaque style dit à quel moteur il appartient, avec quel voicing, et quels sont ses réglages
    d'origine (ce que le module pose quand on choisit le style). L'ordre est celui des paramètres sauvegardés : on ajoute
    toujours à la fin, on ne réordonne jamais (les projets gardent leur style). */
enum class Engine { fet, opto, vca, variMu, modern };

struct StyleInfo
{
    const char* name;
    const char* family;
    const char* blurb;           // une phrase pour le sélecteur
    Engine engine;
    int variant;                 // voicing / modèle / style dans le moteur
    int revision;                // F76 : 0 BLACK, 1 BLUE
    float thr, ratio, knee, attackMs, releaseMs;
    bool autoRelease;
    float range;
    bool usesKnee;               // le genou est réglable (sinon : celui du circuit)
};

inline const std::vector<StyleInfo>& styles()
{
    // temps F76 d'usine : crans 3 et 5
    static const float fetAtk = 1000.0f * FetEngine::attackSeconds (3.0f), fetRel = 1000.0f * FetEngine::releaseSeconds (5.0f);
    static const std::vector<StyleInfo> list {
        { "F76 BLACK",       "FET",     "Le F76 d'origine : le FET propre et serré, au bit près.",                           Engine::fet, 0, 0, -20, 4, 0, fetAtk, fetRel, false, 40, false },
        { "F76 BLUE",        "FET",     "Le F76 première génération : plus de grain, médiums en avant.",                      Engine::fet, 0, 1, -20, 4, 0, fetAtk, fetRel, false, 40, false },
        { "FET FAST",        "FET",     "Le FET nu : il attrape tout, tout de suite. Rapide et agressif.",                    Engine::fet, 1, 0, -20, 8, 0, 0.05f, 80.0f, false, 40, false },
        { "FET PUNCH",       "FET",     "Les pics tenus, les attaques gardées : du punch sans écraser.",                      Engine::fet, 2, 0, -20, 4, 0, fetAtk, fetRel, false, 40, false },
        { "FET ALL-IN",      "FET",     "Tous les boutons enfoncés, en plus coloré : énergie et grain.",                      Engine::fet, 3, 1, -21, 100, 0, fetAtk, fetRel, false, 40, false },
        { "L2A TUBE",        "OPTICAL", "Le L2A d'origine : la cellule optique et ses lampes, au bit près.",                  Engine::opto, OptoEngine::tube, 0, -18, 3, 0, 10.0f, 60.0f, false, 40, false },
        { "L2A GRAY",        "OPTICAL", "Le niveleur des années 60 : plus chaud, retour plus lent.",                          Engine::opto, OptoEngine::gray, 0, -18, 3, 0, 10.0f, 75.0f, false, 40, false },
        { "L2A SILVER",      "OPTICAL", "La cellule la plus rapide : saisit les transitoires, plus transparent.",             Engine::opto, OptoEngine::silver, 0, -18, 3, 0, 4.0f, 40.0f, false, 40, false },
        { "L2A L2",          "OPTICAL", "L'ancêtre : la plus lente, adoucie, en LIMIT. Voix legato, cordes.",                 Engine::opto, OptoEngine::early, 0, -18, 10, 0, 30.0f, 110.0f, false, 40, false },
        { "OPTICAL SMOOTH",  "OPTICAL", "Optique douce et progressive : la compression qu'on n'entend pas.",                  Engine::opto, OptoEngine::smooth, 0, -18, 3, 0, 20.0f, 120.0f, false, 40, false },
        { "OPTICAL VOCAL",   "OPTICAL", "Stabilise la voix phrase par phrase, attentif à la présence.",                       Engine::opto, OptoEngine::vocal, 0, -18, 3, 0, 8.0f, 50.0f, false, 40, false },
        { "OPTICAL VINTAGE", "OPTICAL", "Cellule ancienne, lampes chargées, aigu adouci : chaud et coloré.",                  Engine::opto, OptoEngine::vintage, 0, -18, 3, 0, 15.0f, 90.0f, false, 40, false },
        { "VCA CLEAN",       "VCA",     "RMS vrai : attaque selon le dépassement, relâchement à vitesse constante.",          Engine::vca, VcaEngine::rmsClean, 0, -20, 4, 0, 15.0f, 83.0f, false, 60, true },
        { "VCA PUNCH",       "VCA",     "Le même circuit, lent à la montée : les attaques claquent.",                         Engine::vca, VcaEngine::rmsPunch, 0, -20, 4, 0, 30.0f, 42.0f, false, 60, true },
        { "VCA BUS",         "VCA",     "Le compresseur de bus de console : cohésion, AUTO RELEASE à deux temps.",            Engine::vca, VcaEngine::busConsole, 0, -18, 4, 4, 10.0f, 300.0f, false, 60, true },
        { "VCA GLUE",        "VCA",     "Le bus en douceur : 2:1, attaque lente, relâchement automatique.",                   Engine::vca, VcaEngine::busGlue, 0, -18, 2, 10, 30.0f, 300.0f, true, 60, true },
        { "TUBE WARM",       "TUBE",    "Lampe simple : la compression monte en douceur, harmonique 2 chaude.",               Engine::variMu, VariMuEngine::warm, 0, -18, 3, 0, 20.0f, 400.0f, false, 60, false },
        { "VARI-MU",         "TUBE",    "Lampes à pente variable : le ratio monte avec le niveau. Bus et mastering.",         Engine::variMu, VariMuEngine::variMu, 0, -18, 4, 0, 25.0f, 600.0f, false, 60, false },
        { "TUBE VINTAGE",    "TUBE",    "Le grand limiteur à lampes : attaque éclair, fer et couleur.",                       Engine::variMu, VariMuEngine::vintage, 0, -18, 6, 0, 0.4f, 300.0f, false, 60, false },
        { "CLEAN",           "MODERN",  "Transparent et polyvalent, relâchement qui suit le programme.",                      Engine::modern, DynEngine::clean, 0, -18, 4, 6, 10.0f, 150.0f, false, 60, true },
        { "VERSATILE",       "MODERN",  "Punchy aux attaques longues, serré aux attaques courtes.",                           Engine::modern, DynEngine::versatile, 0, -18, 3, 6, 15.0f, 120.0f, false, 60, true },
        { "SMOOTH",          "MODERN",  "Doux et régulier : pour coller sans qu'on l'entende.",                               Engine::modern, DynEngine::smooth, 0, -18, 2, 18, 30.0f, 300.0f, false, 60, true },
        { "MASTERING",       "MODERN",  "Précis et transparent, sans distorsion.",                                            Engine::modern, DynEngine::mastering, 0, -12, 1.5f, 12, 10.0f, 200.0f, false, 60, true },
        { "VOCAL",           "MODERN",  "Genou et ratio automatiques : le seuil suffit.",                                     Engine::modern, DynEngine::vocal, 0, -20, 4, 12, 6.0f, 120.0f, false, 60, false },
        { "PUMPING",         "MODERN",  "Pompage profond et rythmique : le son s'enfonce puis revient.",                      Engine::modern, DynEngine::pumping, 0, -24, 10, 0, 2.0f, 250.0f, false, 60, true },
        { "UPWARD",          "MODERN",  "Compression ascendante : les détails faibles remontent.",                            Engine::modern, DynEngine::upward, 0, -30, 2, 6, 20.0f, 200.0f, false, 12, true },
        { "TTM",             "MODERN",  "Trois bandes, vers le haut et vers le bas : le son faible monte, le fort descend.",  Engine::modern, DynEngine::ttm, 0, -24, 3, 6, 10.0f, 150.0f, false, 12, true },
    };
    return list;
}

inline juce::StringArray styleNames()
{
    juce::StringArray a;
    for (auto& s : styles()) a.add (s.name);
    return a;
}

/** F76 : le ratio continu du module vers les boutons de l'appareil (4, 8, 12, 20, ALL au-delà de 50) */
inline int fetRatioIndex (float r) noexcept { return r < 6.0f ? 0 : (r < 10.0f ? 1 : (r < 16.0f ? 2 : (r < 50.0f ? 3 : 4))); }
inline float fetNativeThreshold (int idx) noexcept { static constexpr float t[] { -20.0f, -18.0f, -17.0f, -16.0f, -21.0f }; return t[juce::jlimit (0, 4, idx)]; }
} // namespace onecomp
