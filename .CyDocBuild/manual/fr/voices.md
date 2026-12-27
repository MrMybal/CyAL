---
id: voices
title: Voix et échantillons
description: Superposez deux notes, comparez le legato à la polyphonie et chargez un instrument SFZ.
section: Écriture de programmes
order: 7
parent: language
previous: automation
next: controllers
sourceRevision: 1
---

## Déclencher deux notes {#synth}

Utilisez la [compilation complète](doc:setup#native) avec la [variable de l’outil](doc:trim#inspect). La note 60 démarre à la trame 0, puis la note 67 la rejoint. L’arrêt à la trame 100 vise seulement la seconde note.

```powershell
& $cyalc render examples/Synth.cyal --entry Synth --frames 128 --midi 0:noteOn=60,1 --midi 1:noteOn=67,1 --midi 100:noteStop=67
```

Dans `examples/Synth.cyal`, le point d’entrée `Synth` attribue jusqu’à 16 voix simultanées à `Tone`. Essayez ensuite `--entry Lead`. Avec une seule voix en mode `legato`, la hauteur glisse vers celle de la nouvelle touche sans relancer l’enveloppe. Chaque voix peut lire ses propres valeurs de `note.pitch`, `note.pressure` et `note.pan`.

Le relâchement amorce la fin du son. Appelez `note.end()` lorsque la voix a fini de jouer. L’hôte reçoit `CYAL_NOTE_ENDED` quand la dernière voix de cette note se tait. Attribuez des identifiants distincts aux frappes superposées d’une même touche pour pouvoir les cibler séparément.

## Fournir une banque de sons {#sampler}

Gardez `Bell.sfz` et les cinq fichiers WAV ensemble. L’exemple choisit ses zones selon la touche et la vélocité. `sounds` est l’identifiant publié de la ressource.

```powershell
& $cyalc render examples/Sampler.cyal --frames 64 --midi 0:noteOn=64,0.9 --resource sounds=examples/sounds/Bell.sfz
```

Remplacez `64,0.9` par `48,0.3` pour choisir une zone plus grave et plus douce. L’outil signale les opérations SFZ non prises en charge. Il charge les fichiers avant le traitement. Dans un hôte, construisez une ressource immuable avec `Resource::multisample` hors du thread audio, puis transmettez-la avec `give`. Une note tenue peut finir sur l’ancien contenu pendant qu’une nouvelle note utilise son remplaçant.

Avec l’API C, conservez l’ancienne mémoire jusqu’à ce que `takeBack` renvoie `CYAL_OK`. Si le résultat est `CYAL_NOT_YET`, réessayez après un autre bloc. Réutiliser la mémoire plus tôt risque d’interrompre une voix active.
