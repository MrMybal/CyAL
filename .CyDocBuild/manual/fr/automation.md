---
id: automation
title: Rampes et modulation
description: Pilotez un compresseur depuis l’hôte et interprétez sa sortie de contrôle.
section: Écriture de programmes
order: 6
parent: language
previous: graph
next: voices
sourceRevision: 1
---

## Régler la base et la modulation {#ramps}

Dans [l’outil en ligne de commande](doc:trim#inspect), choisissez une attaque immédiate et faites varier le seuil sur quatre trames. À la trame 4, lancez une seconde rampe qui retranche 0,5 à la quantité de compression.

```powershell
& $cyalc render examples/Compressor.cyal --frames 9 --unconnected side --event 0:attack=0.0 --event 0:threshold=0.5,4 --modulation 4:amount=-0.5,4
```

| Trame | Gauche | Droite | Réduction |
| --- | --- | --- | --- |
| 0 | 0,4375 | 0,4375 | 0,5625 |
| 4 | 0,625 | 0,625 | 0,375 |
| 8 | 0,875 | 0,875 | 0,125 |

Avec une entrée de 1 par défaut, chaque sortie audio additionnée à la réduction donne 1. La dernière colonne représente un signal de contrôle. Enregistrez la valeur de base dans un préréglage. La modulation s’y ajoute séparément et le résultat reste dans la plage déclarée.

## Choisir l’entrée du détecteur {#side}

Avec `--unconnected side`, le compresseur écoute son entrée principale. Retirez cette option et passez `--input "1,1,0,0"`. La première paire transporte le son, la seconde alimente une entrée latérale branchée mais silencieuse. Le gain reste alors à 1. L’hôte distingue ces états grâce à `CYAL_UNCONNECTED` et `CYAL_SILENT`.

## Décrire les réglages {#metadata}

Utilisez `unit`, `group`, `range` et `scale` pour décrire un réglage à l’hôte. Une plage logarithmique positive convient à une fréquence. `smooth` indique une durée en secondes. Un coefficient `derived` suit les variations de ses entrées, y compris pendant une rampe. Consultez `examples/StereoFilter.cyal` pour la mémoire du filtre propre à chaque canal.
