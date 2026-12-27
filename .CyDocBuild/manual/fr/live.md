---
id: live
title: Modifier pendant la lecture
description: Gardez le dernier programme valide en lecture pendant qu’un processus séparé prépare son remplaçant.
section: Intégration dans un hôte
order: 10
parent: host
previous: host
next: modules
sourceRevision: 1
---

## Observer une modification en direct {#demo}

Avec la compilation Windows complète et les tests activés, lancez l’hôte simulé.

```powershell
./build/windows-x64/tests/Release/CyALLiveEdit.exe ./build/windows-x64/Release/cyalc.exe ./build/live-cache
```

Il règle le gain à 0,25, saisit une expression incomplète, corrige la valeur à 0,75 puis revient à 0,25. Tant que le texte est invalide, le gain précédent reste appliqué au signal simulé. Relancez l’exemple pour observer le cache des modules.

## Publier une révision {#publish}

1. Sur le thread de contrôle, modifiez un `Document`. Lisez les diagnostics et publiez uniquement si `isValid()` est vrai et que le programme a changé. Un commentaire ou un déplacement de carte peut conserver le même programme.
2. Appelez `Player::publish` avec le programme et la révision. En cas d’acceptation, passez les mêmes valeurs et un identifiant de document à `Builder::request`. La lecture peut déjà utiliser l’évaluateur.
3. Interrogez `Builder::next` sur le thread de contrôle. Publiez l’exécutable reçu avec sa révision d’origine. Si la compilation échoue, poursuivez la lecture sur l’évaluateur.
4. Appelez régulièrement `collect()` sur le thread de contrôle. Le thread audio appelle `process` sur des blocs préalloués. Arrêtez l’audio avant de détruire le lecteur.

## Maîtriser la transition {#state}

Changer de moteur pour le même programme préserve le signal. Un programme différent reprend les états compatibles par chemin et format avec un fondu de 20 ms par défaut. Les longs retards peuvent d’abord demander plusieurs blocs de remplissage. Si la disposition des ports audio change, créez un nouveau lecteur et refaites ses connexions. Vérifiez le `PublishStatus` renvoyé avant de poursuivre.

Pour aligner la transition sur un temps, utilisez `Start::nextMark` et marquez une trame. `goBack()` revient au programme précédent ou annule une révision en attente. Le cache contient du code exécutable. Choisissez un dossier sous le contrôle de l’utilisateur de l’hôte.
