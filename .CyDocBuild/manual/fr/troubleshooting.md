---
id: troubleshooting
title: Lire les diagnostics
description: Repérez un port fautif, corrigez un import ou identifiez la cause d’un silence ou d’un bloc refusé.
section: Référence
order: 12
previous: modules
next:
sourceRevision: 1
---

## Trouver la déclaration en cause {#diagnostics}

Lancez `& $cyalc check examples/Trim.cyal --format json` dans [l’outil](doc:trim#inspect) en remplaçant le chemin par celui de votre fichier. Le code de sortie 0 indique une réussite, 1 des erreurs dans le texte et 2 une commande incorrecte ou un fichier illisible. `describe` énumère les mots, fonctions, types et codes de diagnostic du compilateur utilisé.

Lisez le nom du fichier et la position avant de modifier le texte. `line`, `column` et `length` comptent des caractères. `begin` et `end` sont des décalages en octets à partir de zéro. Lisez les notes associées, appliquez ensemble toutes les parties d’une seule correction proposée, puis vérifiez de nouveau.

| Code | Point à vérifier | Correction |
| --- | --- | --- |
| CY0305 | Nom ou module inconnu | Vérifiez la déclaration du module et ajoutez le [dossier de bibliothèque](doc:language#imports) |
| CY0402 | Nombre de canaux différent | Faites correspondre les ports ou convertissez explicitement le signal |
| CY0501 | Boucle sans retard | Gardez la boucle dans un seul processeur avec une [mémoire](doc:language#state) |
| CY0502 | Entrée déjà câblée | Débranchez l’ancienne source avant d’en ajouter une autre |
| CY0551 | Extrémité inutilisée ou sans câble | Vérifiez le graphe et les identifiants des ressources. Ce code est un avertissement |

## Vérifier le signal {#silence}

Si un instrument reste silencieux, vérifiez l’arrivée d’une note, l’instrument choisi par `--entry` et l’[identifiant de la ressource](doc:voices#sampler). L’outil écrit les échantillons dans le terminal. Pour les écouter sur une carte son, faites passer les tampons par votre hôte.

Si `process` refuse un bloc, consultez `status`. Comparez les nombres de trames et d’événements avec les valeurs de `prepare`, comptez les canaux de chaque port et vérifiez les événements en fin de bloc. Si seul le JIT échoue, vérifiez que la compilation complète trouve LLVM 18.1.8 et `LLVM-C.dll`.
