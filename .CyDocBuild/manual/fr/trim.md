---
id: trim
title: Calculer un gain stéréo
description: Inspectez Trim, changez un réglage sur une trame précise et lisez les échantillons.
section: Premiers pas
order: 3
parent: overview
previous: setup
next: language
sourceRevision: 1
---

## Repérer le point d’entrée et le réglage {#inspect}

Après avoir [compilé CyAL](doc:setup#native), exécutez ces commandes à la racine du dépôt. Gardez cette session PowerShell pour les exercices suivants. La variable `$cyalc` contient le chemin de l’exécutable.

```powershell
$cyalc = "./build/windows-x64/Release/cyalc.exe"
& $cyalc check examples/Trim.cyal
& $cyalc inspect examples/Trim.cyal --format json
```

`check` indique les erreurs du texte. Dans le JSON de `inspect`, repérez le point d’entrée public `Trim`. Il relie une entrée stéréo à un nœud `Level` et expose son gain sous le nom `amount`. L’hôte envoie cet identifiant même si le libellé affiché change.

## Lire quatre trames {#render}

Envoyez une valeur constante de 1 à gauche et de −0,5 à droite. Demandez un gain de 1 à la trame 2.

```powershell
& $cyalc render examples/Trim.cyal --entry Trim --frames 4 --input "1,-0.5" --event 2:amount=1
```

```text
0: 0.5 -0.25
1: 0.5 -0.25
2: 1 -0.5
3: 1 -0.5
```

Chaque ligne commence par le numéro de trame, suivi des deux échantillons de sortie. La numérotation commence à zéro. Le réglage initial divise les deux canaux par deux pendant exactement deux trames. L’événement s’applique avant le calcul de la troisième trame.

## Modifier l’expérience {#repeat}

Remplacez `2:amount=1` par `2:amount=0`. Les deux canaux deviennent silencieux à la trame 2. Ajoutez `--block 2` pour placer le même événement au début du bloc suivant. Les valeurs doivent rester identiques. Avec la compilation complète, ajoutez `--engine jit` pour comparer le résultat natif.

Ensuite, [suivez le signal dans le graphe](doc:graph#path).
