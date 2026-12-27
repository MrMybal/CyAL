---
id: controllers
title: MIDI et transport
description: Partagez un clavier, réglez le volume d’une piste et suivez une horloge simulée.
section: Écriture de programmes
order: 8
parent: language
previous: voices
next: host
sourceRevision: 1
---

## Partager le clavier {#split}

`StudioKeys` émet des demandes pour l’hôte. Lancez cette commande dans la [session d’exemple](doc:trim#inspect). Les préfixes `keys/` et `surface/` désignent deux entrées MIDI distinctes.

```powershell
& $cyalc render examples/StudioKeys.cyal --entry StudioKeys --frames 6 --midi 1:keys/noteOn=48,0.75 --midi 3:surface/control=21,0.25
```

```text
1 bass.noteOn(60, 0.75, 1)
3 track/selected/volume.set(0.25)
3 surface.consume, event 1
```

La coupure se trouve par défaut à la touche 60. La basse reçoit la touche 48 transposée de 12 demi-tons vers le haut. Le contrôleur 21 demande une variation de volume et consomme l’événement d’origine. Essayez une touche au-dessus de 60 pour observer une action de la partie aiguë.

## Relâcher la bonne note {#release}

Dans l’hôte, utilisez `NoteRouter` pour mémoriser la sortie déclenchée par chaque entrée. Si la transposition change avant le relâchement, arrêtez la hauteur d’origine. `examples/SharedKeyboard.cpp` illustre cette règle avec deux claviers, une surface et une application simulés.

## Suivre le morceau {#transport}

Lancez `& $cyalc render examples/StudioKeys.cyal --entry Metronome --frames 24001 --tempo 120 --rate 48000`. La lecture commence à la trame 0 en 4/4. Le temps suivant tombe 24 000 trames plus tard. Le programme accentue le premier temps de la mesure.

Pour traiter des blocs, envoyez les changements de transport dans `BlockEvents::song`. À trame égale, le moteur applique dans l’ordre le transport, les réglages, les commandes, le MIDI et les modulations d’une seule note, puis calcule l’échantillon.
