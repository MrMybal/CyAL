---
id: overview
title: CyAL en pratique
description: Choisissez un exemple, exécutez un processeur ou intégrez le moteur à un hôte audio.
section: Premiers pas
order: 1
previous:
next: setup
sourceRevision: 1
---

CyAL décrit comment un processeur audio transforme les échantillons et réagit aux événements. L’hôte fournit des blocs audio, des notes et des commandes. L’outil `cyalc` permet d’essayer le même programme dans un terminal et de lire les valeurs de chaque trame de sortie.

## Choisir une tâche {#start}

| Objectif | Point de départ | Résultat à observer |
| --- | --- | --- |
| Exécuter un premier effet | [Compiler les outils](doc:setup#native) et [lancer Trim](doc:trim#render) | Le gain change à la trame 2 |
| Relier deux effets | [Modifier un graphe](doc:graph#insert) | Deux gains de moitié donnent un quart du signal |
| Faire varier un réglage | [Automatiser un compresseur](doc:automation#ramps) | La sortie de contrôle suit la réduction du gain |
| Jouer d’un instrument | [Charger une banque de sons](doc:voices#sampler) | Chaque note choisit une zone selon sa touche et sa vélocité |
| Raccorder un clavier | [Router les événements](doc:controllers#split) | Le do central sépare la basse de la partie aiguë |
| Intégrer CyAL | [Traiter un bloc en C++](doc:host#block) | Un tampon préalloué reçoit le résultat |

## Choisir un moteur {#engines}

L’évaluateur exécute immédiatement le programme vérifié. Le JIT produit du code machine en mémoire. Pour un hôte Windows x64 distinct, [compilez un module](doc:modules#build). Un [éditeur en direct](doc:live#publish) peut démarrer sur l’évaluateur pendant que le compilateur travaille en arrière-plan.

Les exemples utilisent PowerShell à la racine du dépôt. La compilation complète permet de les réaliser tous. CyAL 0.8.0 fournit une bibliothèque et un outil en console. L’hôte assure l’interface graphique, l’accès aux appareils et le décodage MIDI.
