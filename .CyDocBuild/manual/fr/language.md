---
id: language
title: Écrire un effet
description: Déclarez un point d’entrée public, traitez une trame stéréo et conservez un état entre deux appels.
section: Écriture de programmes
order: 4
previous: trim
next: graph
sourceRevision: 1
---

## Créer un petit processeur {#sample}

Enregistrez ce texte en UTF-8 dans `build/Half.cyal`. Reprenez la [variable PowerShell du premier exercice](doc:trim#inspect).

```text
module demo.half;

pub effect Half {
    in audio<2> x;
    out audio<2> y;
    param float gain = 0.5 range(0.0, 2.0) id("gain");
    sample { y = x * gain; }
}
```

```powershell
& $cyalc check build/Half.cyal
& $cyalc render build/Half.cyal --entry Half --frames 2 --input "0.8,0.2"
```

Vous devez obtenir `0.4 0.1` sur les deux lignes. Un module donne un nom à un ensemble de déclarations. Le mot `pub` rend `Half` accessible comme point d’entrée. Le bloc `sample` s’exécute une fois par trame. Multiplier `audio<2>` par un nombre applique le gain aux deux canaux.

## Conserver une valeur entre deux trames {#state}

Pour retarder le résultat d’une trame, remplacez la ligne `sample` par cette déclaration et ce bloc.

```text
state audio<2> previous = 0.0;
sample {
    y = previous;
    previous = x * gain;
}
```

Relancez le même calcul. La trame 0 est silencieuse. La trame 1 contient l’entrée de la trame 0 multipliée par le gain. Chaque instance possède son propre `state`. Pour un historique plus long, suivez `examples/Echo.cyal` et dimensionnez un `delay` en fonction de `sampleRate`. Écrivez-y exactement une fois par trame sur chaque chemin d’exécution.

## Réutiliser un module {#imports}

`examples/Chorus.cyal` importe `swing` et `turned` depuis `studio.tools`, déclaré dans `examples/Studio.cyal`. Lancez `& $cyalc check examples/Chorus.cyal`. Le compilateur parcourt les fichiers `.cyal` voisins en cherchant le nom du module. Ajoutez `--library` pour chaque dossier supplémentaire. Évitez les dépendances circulaires et déclarez les éléments réutilisables avec `pub`.
