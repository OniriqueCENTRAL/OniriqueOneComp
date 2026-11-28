# ONIRIQUE ONECOMP · Phase 1 : audit de F76 et L2A, architecture proposée

28/11/2026. Aucun moteur existant n'a été modifié. Sources auditées : `OniriqueF76` (2774743) et `OniriqueL2A` (a052aba).
Les deux dépôts partagent exactement les mêmes fichiers DSP (`Comp1176.h`, `CompLA2A.h`, `SoloEngine.h`, `Common.h`,
`Biquad.h` identiques à l'octet) ; seul `SOLO_LA2A` choisit l'appareil. `Comp1176.h` est aussi identique à celui de
VOCALBOX ; `CompLA2A.h` de VOCALBOX est l'ancienne version à un seul modèle (TUBE), que le modèle TUBE de L2A reproduit au bit près.

---

## 1. F76 : `onirique::FetCompressor` (Comp1176.h)

### Topologie
- **Contre-réaction** (le détecteur voit la sortie de l'atténuateur), résolue **sans délai** par une formule implicite :
  `gr' = (gr·(1−c) + c·(kk·over + extra)) / (1 + c·kk)`, avec `c` = coefficient d'attaque, ou de relâchement si `gr' < gr`.
  Stable même à 20 µs. En contre-réaction, une pente `k = ratio − 1` sur le niveau de sortie donne le ratio voulu.
- **Seuil fixe**, on « pousse » avec INPUT, comme sur l'appareil. Le seuil monte avec le ratio.

| RATIO | pente k | seuil | genou |
|---|---|---|---|
| 4 | 3 | −20 dB | 8 dB |
| 8 | 7 | −18 dB | 6 dB |
| 12 | 11 | −17 dB | 5 dB |
| 20 | 19 | −16 dB | 4 dB |
| ALL | 30 | −21 dB | 3 dB |

- **Genou doux** évalué sur la sortie estimée : `kk = k · clamp((over − gr + knee/2) / knee)`.
- **ALL** : sur-compression `extra = 1,1 · over` (la sortie plafonne puis redescend), attaque ×1,4 plus lente,
  relâchement ×0,7, détection crête seule, harmonique 2 plus forte.
- Réduction bornée à 40 dB.

### Temps
- ATTACK 1..7 (7 = rapide) : `800 µs · (20/800)^((knob−1)/6)`, de 800 µs à 20 µs.
- RELEASE 1..7 : `1,1 s · (0,05/1,1)^((knob−1)/6)`, de 1,1 s à 50 ms.
- **Relâchement de programme** : divisé par `(1 + 0,4·min(1, gr/20)) · (1 + 0,8·min(1, mem/8))`. Il est plus lent quand
  la réduction est profonde, et quand elle dure : une mémoire `mem` se charge en 0,8 s et se vide en 2,5 s.
  `1 − e^−x` approché par `x(1 − x/2)`, sans exponentielle par échantillon.
- **Consonnes ignorées** : `brief = clamp(2·(gr − grSlow)/gr)`, avec `grSlow` lissé sur 40 ms. Une réduction brève
  se relâche en 25 ms.

### Détecteur
- Passe-haut Butterworth 24 dB/oct à 90 Hz (deux biquads Q 0,5412 et 1,3066), puis plateau −3 dB au-dessus de 4 kHz.
- Mélange crête et RMS court (3 ms) : `det = √(0,6·pk² + 0,4·2·ms)`. En ALL, crête seule.
- Stéréo liée : un seul détecteur (max des canaux), même gain sur les deux.

### Couleur (après l'atténuateur)
| | BLACK | BLUE |
|---|---|---|
| Harmonique 2 du FET (∝ réduction, plein à 12 dB) | 0,07 (ALL 0,16) | 0,11 (ALL 0,22) |
| Harmonique 3 | 0 | 0,04 |
| Classe A `y/(1 + a·y²)` | 0,06 | 0,10 |
| Fer de sortie : passe-bas 120 Hz → tanh, drive | 1,2 + 0,08·gr | 1,5 + 0,10·gr |
| Médiums | aucun | +1,2 dB à 1,8 kHz, Q 0,8 |

- Coupe DC à 10 Hz derrière. INPUT et OUTPUT lissés sur 30 ms.

### Réglages
INPUT −12..+36 dB (0), OUTPUT −24..+24 (0), ATTACK 3, RELEASE 5, RATIO 4/8/12/20/ALL (4), REVISION BLACK/BLUE,
METER GR/+8/+4/OFF, OVERSAMPLING OFF/2x/4x/8x (2x), MIX 0..100 %, BYPASS. 9 presets d'usine.

## 2. L2A : `onirique::OptoCompressor` (CompLA2A.h)

### Topologie : la cellule optique
- **Lumière L**, en contre-réaction résolue de la même façon. L'attaque glisse d'une valeur douce à une valeur vive
  quand ça déborde fort : `atk = lent + (vif − lent)·clamp((outEst − 4)/10)`. La chute est rapide.
- **Mémoire M** de la photorésistance : charge lente, vidage lent. Réduction réelle = `max(L, memShare·M)`.
  Le relâchement se fait en deux temps : vif sur un mot isolé, long sur une phrase compressée en continu.
- COMPRESS : `k = 2` (~3:1), genou très doux. LIMIT : `k = 9` (~10:1), genou plus serré.
- PEAK REDUCTION 0..100 = gain du détecteur, donc seuil de 0 à −45 dBFS (`−0,45·peak`). À 0, rien ne compresse.

### Détecteur
- Passe-haut 24 dB/oct à 70 Hz, plateau d'aigus au-dessus de 3 kHz (sensibilité réglée par modèle).
- Mélange crête et moyenne sur 12 ms : `det = √(p·pk² + (1−p)·2·ms)`. La part de crête `p` dépend du modèle et du
  mode (en COMPRESS, surtout le corps de la voix ; en LIMIT, plus de crête). Stéréo liée.

### Couleur
- Lampes vivantes : `h2 = base + grow·min(1, 2·lvl)`, où `lvl` suit la crête de sortie sur 50 ms.
- Transformateur `y/(1 + x·y²)`, coupe DC à 10 Hz, plateau d'aigus de sortie (GRAY, L2).

### Les quatre modèles (table `voicing`)
| | attaque douce / vive | chute | mémoire charge / vidage | part mémoire | genou C/L | crête C/L | lampes base / grow | transfo | aigus détect. | sortie |
|---|---|---|---|---|---|---|---|---|---|---|
| TUBE | 10 / 4 ms | 60 ms | 1,5 / 3,5 s | 0,30 | 14 / 6 | 0,15 / 0,50 | 0,015 / 0,050 | 0,04 | +1,5 dB | — |
| GRAY | 10 / 4,5 ms | 75 ms | 1,4 / 4,5 s | 0,38 | 15 / 6 | 0,12 / 0,50 | 0,022 / 0,065 | 0,05 | +1,5 dB | −1,5 dB à 9 kHz |
| SILVER | 4 / 1,8 ms | 40 ms | 1,2 / 2,5 s | 0,22 | 12 / 5 | 0,30 / 0,60 | 0,008 / 0,030 | 0,02 | +1,5 dB | — |
| L2 | 30 / 14 ms | 110 ms | 2,0 / 6,0 s | 0,45 | 14 / 10 | 0,15 / 0,40 | 0,020 / 0,060 | 0,05 | +0,5 dB | −2,5 dB à 7 kHz, LIMIT forcé |

### Réglages
GAIN −12..+30 dB (0), PEAK REDUCTION 0..100 (40), MODE COMPRESS/LIMIT, MODEL TUBE/GRAY/SILVER/L2,
METER GAIN RED/+10/+4, OVERSAMPLING, MIX, BYPASS. 12 presets d'usine.

## 3. Ce qu'ils partagent : `solo::Engine` (SoloEngine.h)
- Le compresseur tourne **au rythme suréchantillonné** : OFF, 2x (défaut), 4x ou 8x. Filtres demi-bande FIR
  équiondulation (transition 0,05 au premier étage, 0,20 ensuite, −110 dB). Les temps sont recalculés pour ce rythme,
  mais les non-linéarités (harmoniques, classe A, fer) en dépendent : **le suréchantillonnage fait partie du son**.
- La latence non entière est complétée au rythme suréchantillonné pour tomber sur un nombre entier d'échantillons.
- MIX : le son direct passe par une ligne de retard de la même latence, en phase à toutes les valeurs.
  BYPASS : fondu de 20 ms vers ce son direct retardé, sans changer la latence.
- `copyStateFrom` : copie de tout l'état (sert déjà aux fondus de VOCALBOX).

## 4. Ce qui se réutilise tel quel, et ce qui demande une adaptation

| Élément | Décision |
|---|---|
| Mathématique F76 (contre-réaction, genou, ALL, temps, programme, consonnes, couleur BLACK/BLUE) | **Reprise à l'identique**, copiée dans `engines/legacy/` et figée pour les tests A/B |
| Mathématique L2A (cellule, mémoire, quatre modèles, lampes) | **Reprise à l'identique**, idem |
| Suréchantillonnage FIR, latence entière, MIX en phase, BYPASS en fondu | Repris tel quel |
| Détecteurs internes (passe-haut 90/70 Hz, plateaux d'aigus) | **Adaptation** : ils deviennent la chaîne latérale par défaut du style, désactivable quand l'utilisateur pose son propre EQ de détection |
| Contre-réaction | **Adaptation** (voir 5.3) : le détecteur voit le signal de clé passé par le même gain, ce qui garde le comportement en contre-réaction même avec un sidechain externe ou filtré |
| Saturations de VOCALBOX (SatTube, SatAnalog, SatStage x8) | Base du panneau Character |
| Multibande optique de VOCALBOX (Linkwitz-Riley, phases alignées) | Base du style TTM à trois bandes |

Les anciens moteurs ne sont jamais remplacés par une approximation. Chaque adaptation est vérifiée par un **test de
nul** : à réglages équivalents, le style F76 (ou L2A) de ONECOMP doit sortir le même son que le plugin d'origine.
Écart visé : moins de −100 dB, donc identique au bit près en pratique.

---

## 5. Architecture de ONECOMP

### 5.1 L'idée : l'ergonomie de Pro-C 3, l'identité ONIRIQUE
L'organisation et la logique de Pro-C 3 sont reprises : un grand écran central (niveaux qui défilent, réduction de
gain, courbe entrée/sortie avec seuil et genou), le sélecteur de STYLE, les commandes de dynamique autour, le panneau
CHARACTER, le panneau SIDECHAIN avec son EQ de détection à 6 bandes. Rien de son graphisme : la DA est celle de
VOCALBOX et des plugins Nuit (noir profond, gris chauds, crème, accents maîtrisés), avec la barre de presets ONIRIQUE.

Ce que ONECOMP ajoute à Pro-C 3 : **une chaîne de compresseurs**. Chaque module est un compresseur complet,
avec son style, ses temps, son Character, son sidechain et son EQ de détection.

### 5.2 Un module = cinq blocs
```
           ┌────────── CHAÎNE LATÉRALE (propre au module) ───────────┐
 source ─► │ INTERNE / EXTERNE / MIDI / TEMPO → NIVEAU → EQ 6 bandes │─► LIEN STÉRÉO / M-S ─► détecteur du style
           └──────────────────────────────────────────────────────────┘                          │ réduction (dB)
 entrée ─► INPUT ─► [CHARACTER PRE] ─► GAIN du style (atténuateur + couleur propre) ─► [CHARACTER POST] ─► RANGE / MIX / OUTPUT ─►
```
- Le **style** fournit le calculateur de gain (détecteur, genou, temps, contre-réaction ou non) et sa couleur propre
  (FET, lampes, fer). Le **Character** est indépendant du style.
- En PRE, la saturation passe aussi dans le détecteur (clé interne) ; en POST, elle vient après la dynamique.
- Le Sidechain EQ agit **uniquement** sur le chemin de détection, jamais sur le son.

### 5.3 L'interface commune des styles
```cpp
struct StyleEngine {                       // un moteur par famille, isolé dans son fichier
    virtual void prepare (double fsOs, int maxBlock) = 0;
    virtual void reset() = 0;
    virtual void setControls (const ModuleControls&) = 0;   // seuil, ratio, attaque, relâchement, genou… déjà convertis
    virtual void process (Audio& io, const Key& key, int n) = 0;   // io : le son ; key : la clé filtrée et liée
    virtual Capabilities caps() const = 0;  // commandes utiles à ce style (les autres sont masquées)
};
```
- **Styles en contre-réaction** (F76, L2A, Vari-Mu, Classic) : `key` passe par le même gain que le son, ce qui garde
  le comportement en contre-réaction avec n'importe quelle source. Clé interne non filtrée : exactement le
  comportement d'origine.
- **Styles en anticipation** (VCA, Clean, Mastering…) : `key` est mesurée directement. Le LOOKAHEAD retarde le son.
- Les styles d'une même famille partagent leur moteur et changent de **voicing** (une table de constantes, comme les
  quatre modèles du L2A), avec des comportements réellement différents.

### 5.4 Les styles

| Famille | Styles | Moteur |
|---|---|---|
| **FET** | **F76 BLACK**, **F76 BLUE** (le moteur d'origine), FET Fast, FET Punch, FET All-In | FetCompressor |
| **Optical** | **L2A TUBE**, **GRAY**, **SILVER**, **L2** (le moteur d'origine), Optical Smooth, Optical Vocal, Optical Vintage | OptoCompressor |
| **VCA** | VCA Clean, VCA Punch, VCA Bus, VCA Glue | nouveau moteur en anticipation, domaine log, crête/RMS, relâchement à deux branches |
| **Tube** | Vari-Mu, Tube Warm, Tube Vintage | nouveau moteur en contre-réaction, ratio qui dépend du niveau (comme les lampes à pente variable) |
| **Modern** | Clean, Versatile, Smooth, Mastering, Vocal (genou et ratio automatiques), Pumping, Upward, TTM (ascendant et descendant sur 3 bandes) | nouveau moteur en anticipation, détecteurs différents ; TTM sur le crossover Linkwitz-Riley de VOCALBOX |

#### Attaque et relâchement pour TOUS les styles, F76 et L2A compris
Chaque style a une vraie ATTACK et une vraie RELEASE, en millisecondes :
- **F76** : ses temps d'origine (20 µs à 800 µs, 50 ms à 1,1 s), affichés en temps et non plus en crans 1..7. Le
  relâchement de programme, la mémoire et les consonnes ignorées restent actifs, et AUTO RELEASE peut s'en tenir
  là. Pour aller plus loin que l'appareil, la plage s'élargit (attaque jusqu'à 30 ms, relâchement jusqu'à 3 s).
- **L2A et ses modèles** : ATTACK règle l'attaque de la cellule, le rapport douce/vive restant celui du modèle.
  RELEASE règle la chute, et la mémoire suit dans la même proportion. Au centre (position **MODÈLE**), on retrouve
  exactement les temps du modèle choisi : TUBE, GRAY, SILVER ou L2 sonnent au bit près comme dans L2A. Le seuil
  devient un vrai THRESHOLD (PEAK REDUCTION y correspond), et le RATIO devient continu entre COMPRESS et LIMIT.
  KNEE, RANGE, HOLD et lookahead s'ajoutent.

### 5.5 Commandes de dynamique (par module)
THRESHOLD, RATIO (jusqu'à ∞ ; ascendant dans Upward et TTM), KNEE 0 à 72 dB, RANGE, ATTACK, RELEASE, AUTO RELEASE,
HOLD 0 à 500 ms, LOOKAHEAD 0 à 20 ms, AUTO THRESHOLD (même compression quel que soit le niveau d'entrée), AUTO GAIN
(compensation lissée, jamais de saut), INPUT, OUTPUT, MIX 0 à 200 %. Une commande sans effet dans un style est masquée.
- **Latence constante** : la latence annoncée au DAW est celle du lookahead maximal plus le suréchantillonnage. Elle
  ne change pas quand on tourne LOOKAHEAD : le DAW ne doit pas recompenser en cours de lecture.

### 5.6 CHARACTER (par module, indépendant du style)
- OFF, TUBE, DIODE, BRIGHT, VINTAGE : des courbes et des spectres d'harmoniques différents (paires/impaires,
  asymétrie, pré/dé-accentuation pour BRIGHT, fer et sag pour VINTAGE). Sur le principe de SatStage de VOCALBOX.
- DRIVE progressif, sans écrêtage numérique ; quantité d'harmoniques ; compensation de gain ; mesure de saturation.
- PRE / POST ; lien inversé THRESHOLD ↔ DRIVE, désactivable.
- Suréchantillonné **seulement là** : c'est la partie non linéaire qui en a besoin.

### 5.7 SIDECHAIN (un par module, jamais partagé)
- Source : INTERNE, EXTERNE (bus d'entrée sidechain VST3/AU, stéréo), MIDI (note-on = 0 dBFS), TEMPO (impulsion
  synchronisée : division, décalage 50 à 200 %, longueur).
- Niveau de la clé, avec son mètre.
- EQ de détection à 6 bandes : LOW CUT, HIGH CUT (jusqu'à 96 dB/oct), BELL, LOW SHELF, HIGH SHELF, NOTCH, BAND PASS,
  ALL PASS, et BRICKWALL (IIR très raide). Fréquence, gain, Q, pente, ON/OFF, SOLO par bande ; STEREO, MID ou SIDE par
  bande. Courbe et spectre de la clé dans l'écran.
- AUDITION : on écoute exactement ce que le détecteur entend.
- LIEN STÉRÉO 0 à 100 %, puis MID, SIDE, M→S, S→M (déclenché par l'un, appliqué à l'autre). Calcul M/S exact
  (somme et différence), image stéréo conservée.

### 5.8 La chaîne
```
COMPRESSOR CHAIN   [ F76 ] → [ L2A ] → [ TUBE ] → [ CLEAN ] → [ + ]
```
- Jusqu'à **8 modules**. Ajouter, supprimer, dupliquer, renommer, déplacer (glisser), ON/OFF, BYPASS, SOLO,
  copier/coller les réglages d'un module à l'autre.
- **Série ou parallèle** : un module peut être « en parallèle avec le suivant ». Les branches parallèles sont mélangées
  avec un niveau par branche. Tous les modules ont la même latence, donc les branches sont toujours en phase.
- Le **MIX de chaque module** mélange son entrée directe, retardée de la même latence : en phase.
- **Paramètres DAW** : comme la chaîne modulaire de VOCALBOX, un jeu fixe de 8 emplacements avec tous leurs
  paramètres (automation et rappel de session fiables, sans paramètres qui apparaissent ou disparaissent). L'ordre et
  les styles sont stockés dans des paramètres non automatisables, donc les presets, A/B/C et le copier/coller les
  emportent.
- **Temps réel** : tout est alloué dans `prepare` pour 8 modules. Ajouter un module, changer de style ou d'ordre se
  fait par un fondu (le `copyStateFrom` des anciens moteurs sert déjà à ça). Pas de verrou ni d'allocation dans le
  traitement audio.

### 5.9 Suréchantillonnage
OFF, 2x, 4x, 8x, 16x, 32x, choisi pour le plugin. Il ne s'applique qu'aux parties qui en profitent : moteurs à couleur
non linéaire (F76, L2A, Tube, Vari-Mu) et Character. Les styles transparents (VCA Clean, Clean, Mastering) tournent au
rythme du DAW, retardés pour rester alignés. Défaut 2x, comme F76 et L2A : leurs styles y sonnent comme les originaux.

### 5.10 Écrans (trois niveaux)
1. **Vue principale** : la chaîne en haut ; au centre, le grand écran du module choisi (entrée en gris, sortie,
   réduction en rideau, courbe de compression avec seuil et genou à saisir) ; autour, STYLE, THRESHOLD, RATIO, ATTACK,
   RELEASE, KNEE, RANGE, MIX, OUTPUT ; CHARACTER et DRIVE ; un bouton SIDECHAIN ; mètres IN/OUT crête et RMS.
2. **Vue avancée** : toutes les commandes du style, HOLD, LOOKAHEAD, AUTO, routage PRE/POST, lien stéréo.
3. **Vue Sidechain** : la source, le niveau de la clé, l'EQ 6 bandes sur le spectre de la clé, AUDITION, le lien stéréo et le M/S.

Double-clic pour saisir une valeur, clic droit pour les options, reset, infobulles, menus aux couleurs du plugin.
Fenêtre redimensionnable sans déformation, en mode compact ou étendu.

### 5.11 Presets
Catégories VOCALS, RAP VOCALS, MELODIC VOCALS, AGGRESSIVE VOCALS, DRUMS, BASS, INSTRUMENTS, BUS, MASTERING, CREATIVE,
PARALLEL. Chaînes complètes : Modern Rap Vocal (F76 → L2A → Clean), Aggressive Vocal (F76 → FET Punch → Tube),
Smooth Vocal (Optical → Vari-Mu), Vocal Leveling (FET → Optical), Bus Glue (VCA Bus → Vintage), Mastering Clean
(Clean → Smooth). Les 9 presets de F76 et les 12 de L2A sont repris. Recherche, favoris, tags, presets
utilisateur, import/export, A/B/C, annuler/rétablir, copier/coller.

### 5.12 Code
```
Source/
  dsp/engines/legacy/   Comp1176.h, CompLA2A.h : copies figées des originaux, pour les tests de nul
  dsp/engines/          FetEngine, OptoEngine, VcaEngine, VariMuEngine, ModernEngine, TtmEngine (+ voicings)
  dsp/character/        Character (OFF, TUBE, DIODE, BRIGHT, VINTAGE), suréchantillonnage local
  dsp/sidechain/        Source (interne, externe, MIDI, tempo), DetectorEq (6 bandes), StereoLink (lien, M/S)
  dsp/Module.h          un compresseur complet ; dsp/Chain.h : ordre, série/parallèle, fondus, latence
  Params.h  Presets.h   8 emplacements, presets de chaînes
  ui/                   ChainStrip, StylePicker, LevelDisplay, CurveDisplay, CharacterPanel, SidechainView, mètres
Tests/                  nul F76 et L2A, transitoires, enveloppes, harmoniques, réponse en fréquence, bruit, stéréo,
                        latence, CPU, rappel de session
```

---

## 6. Ordre de travail
1. **Moteurs F76 et L2A dans l'interface commune**, avec ATTACK/RELEASE pour le L2A, puis tests de nul contre les
   originaux, pour chaque ratio, révision, modèle et suréchantillonnage. Rien d'autre ne commence avant que ce soit
   identique.
2. Un module complet : sidechain interne, EQ de détection, lien stéréo et M/S, Character, MIX, RANGE, HOLD,
   LOOKAHEAD, AUTO. Premier banc d'écoute.
3. Nouveaux styles (VCA, Tube et Vari-Mu, Modern, Upward, TTM), mesurés un par un.
4. Sidechain externe, MIDI et tempo.
5. La chaîne : 8 emplacements, série et parallèle, fondus.
6. L'interface (trois vues), les presets.
7. CPU, latence, validation VST3 et AU, FL Studio, projets rouverts. Publication.
8. Ensuite seulement : F76 et L2A retirés du site et de la CENTRAL (cachés, `published = 0`), comme SPACER et SESSION.
