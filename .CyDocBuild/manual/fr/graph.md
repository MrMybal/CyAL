---
id: graph
title: Modifier un graphe audio
description: Suivez les deux canaux, insérez un nœud et vérifiez le gain obtenu.
section: Écriture de programmes
order: 5
parent: language
previous: language
next: automation
sourceRevision: 1
---

## Suivre une trame {#path}

Dans `examples/Trim.cyal`, le premier câble conduit les deux canaux de `source` à `level.x`. Le second relie `level.y` à `result`. Sélectionnez le nœud central pour accéder aux valeurs des échantillons. La vue texte énumère les connexions.

```graph
{
  "id": "trim-flow",
  "title": "Trim · trajet du signal stéréo",
  "nodes": [
    {
      "id": "source", "title": "Entrée · source", "x": 0, "y": 0,
      "description": "L’hôte fournit les canaux gauche et droit.",
      "outputs": [{"id":"source","label":"source","type":"audio"}]
    },
    {
      "id": "main-level", "title": "Level · main-level", "x": 300, "y": 0,
      "description": "Le réglage amount multiplie les deux échantillons de la trame.",
      "inputs": [{"id":"x","label":"x","type":"audio"}],
      "outputs": [{"id":"y","label":"y","type":"audio"}],
      "link": "doc:trim#render"
    },
    {
      "id": "result", "title": "Sortie · result", "x": 600, "y": 0,
      "description": "Le signal traité revient à l’hôte.",
      "inputs": [{"id":"result","label":"result","type":"audio"}]
    }
  ],
  "links": [
    {"from":["source","source"],"to":["main-level","x"]},
    {"from":["main-level","y"],"to":["result","result"]}
  ]
}
```

Le texte nomme le nœud `level`. Son identifiant stable est `main-level`. Utilisez cet identifiant pour les modifications et `amount` pour l’automation. Un câble doit relier deux ports de même nombre de canaux.

## Insérer un second gain {#insert}

Prévisualisez la modification dans la [même session PowerShell](doc:trim#inspect).

```powershell
& $cyalc edit examples/Trim.cyal Trim --insert Level second main-level/y result
```

Le programme affiché relie désormais `level.y` à `second.x`, puis `second.y` à `result`. Le fichier d’origine reste intact. Pour mesurer l’effet, appliquez la modification à une copie neuve.

```powershell
Copy-Item examples/Trim.cyal build/TwoGains.cyal
& $cyalc edit build/TwoGains.cyal Trim --insert Level second main-level/y result --write
& $cyalc render build/TwoGains.cyal --entry Trim --frames 1 --input "1,-0.5"
```

Vous devez lire `0: 0.25 -0.125`. Chaque gain vaut 0,5 au départ. Le signal est donc divisé deux fois par deux. Seul le gain d’origine reste accessible sous le nom `amount`.

## Pouvoir annuler une modification {#undo}

`cyalc edit` applique les opérations en groupe. Avec `--write`, il enregistre le résultat valide et conserve les positions des cartes dans un fichier `.layout` distinct. Dans un éditeur, utilisez `Document` pour annuler un groupe, conserver les commentaires et continuer à jouer le [dernier programme valide](doc:live#publish) pendant une correction.
