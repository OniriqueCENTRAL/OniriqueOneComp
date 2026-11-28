# ONIRIQUE ONECOMP

![ONIRIQUE ONECOMP](docs/interface.png)

Le compresseur d'ONIRIQUE : 27 styles (FET, OPTICAL, VCA, TUBE, MODERN) dans un seul plugin, jusqu'à 8 compresseurs
en série ou en parallèle, un sidechain complet par module (source interne, externe, MIDI ou tempo, EQ de détection à
6 bandes, écoute, stéréo / mid / side), une couleur CHARACTER et une interface façon Pro-C dans la DA ONIRIQUE.

Les moteurs de F76 et L2A y sont repris à l'identique (Source/dsp/legacy, figés) : `NullBench` vérifie le nul contre
eux à chaque compilation.

- Moteurs : Source/dsp/engines (FET, OPTO, VCA, VARI-MU, DYN pour les styles MODERN), Source/dsp/Styles.h
- Module, chaîne, oversampling : Source/dsp/Module.h, Source/dsp/Chain.h
- Bancs : Tests/ (NullBench, StyleBench, CharacterBench, ChainBench) ; mesures dans docs/MESURES-*.txt
- Audit et architecture : docs/PHASE1-AUDIT-ARCHITECTURE.md

Chaque envoi sur `main` compile Mac (VST3 + AU, universel) et Windows (VST3), passe les bancs, puis publie la version
dans ONIRIQUE CENTRAL (slug `onirique-onecomp`).
