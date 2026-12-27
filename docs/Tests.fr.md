# Organisation et tests de CyAL

[Compiler et tester](../README.fr.md) · [Mesures](Measurements.fr.md)

## Organisation

| Dossier | Contenu |
|---|---|
| `include/cyal` | API publique, et contrat des modules en C |
| `src/syntax` | Lecture du texte, sans perte |
| `src/semantics` | Noms, types, identités, graphe |
| `src/edit` | Opérations du graphe et modifications localisées du texte |
| `src/plan` | Dépliage du graphe et évaluateur de référence |
| `src/runtime` | Événements, préparation, état, voix et lecture des sons, communs aux trois moteurs |
| `src/primitives`, `support` | Fonctions de CyDSP et fonctions mathématiques, compilées une fois pour tous les moteurs |
| `src/live` | Remplacement pendant la lecture, compilateur séparé, cache |
| `src/native` | LLVM IR, JIT, liaison par LLD et manifeste |
| `adapters` | Lien facultatif avec CyAudioCore, un seul en-tête |
| `tools` | `cyalc`, et son petit lecteur WAV et SFZ |
| `tests` | Suites de tests et client installé |

## Scénarios par suite

| Demande | Test |
|---|---|
| Texte, commentaires et positions conservés | `Syntax`, et `Robustness` sur des milliers de textes abîmés |
| Port fautif montré avec fichier, ligne, colonne et cause | `Analyzer`, `Tool` |
| Canaux, instance `main-level`, réglage `amount` | `Inspection`, `Tool` |
| Échantillons attendus, événement en trame 2, blocs de deux trames | `Render`, contre `tests/TrimExpected.h` écrit sans le parseur |
| Autre formule, autre constante | `Render`, contre les mêmes calculs écrits en C++ |
| Dernier programme valide conservé après une erreur | `Document` |
| Aucune allocation ni libération pendant le traitement, un remplacement de programme ou de son, ou une rafale de notes qui déborde | `RealTime` |
| Client C++ séparé, installé, sans interface | `Consumer` |
| Second `Level` inséré par l’API : `(0.25, -0.125)`, enregistré, relu, annulé | `Document`, `Tool` |
| Nœud renommé : même identité, même position, même automation de `amount` | `Document` |
| Voix de référence égale au témoin C++, à 44,1, 48 et 96 kHz | `Voice` |
| Note de 128 trames, coupes à 5, 37 et 101, huit voix, enveloppe par pas de 16 | `Voice` |
| État transmis d’une instance à une autre, entre deux moteurs quelconques | `Voice` |
| Mêmes échantillons et mêmes notes par l’évaluateur, le JIT et la DLL, sur 192 processeurs tirés au hasard et leurs graphes, avec canaux, tableaux, retards, rampes, modulations, entiers, boucles, fonctions, mathématiques, voix et ressources remplacées en route | `Random1` à `Random4` |
| Module sans bibliothèque importée, une seule fonction visible, fichier reproductible | `Native` |
| Aucun appel restant dans la boucle | `Native`, sur le code machine |
| Programme écrit après la compilation du client, trouvé par son manifeste et joué | `Module`, avec un client en C |
| Pile limitée à 128 Kio pour le son, 256 Kio pour la compilation | `Native`, `Robustness` |
| Déplacer une carte ne compile rien | `Document` |
| Nœud copié avec son `id` : deux emplacements montrés, identifiant proposé | `Document` |
| Brouillon cassé depuis le texte ou le graphe, puis réparé sans perte | `Document` |
| Évaluateur, JIT et DLL échangés tous les 37 échantillons sous une note : même son, bit pour bit | `Player` |
| Autre programme : mélange droit, sans saut, identique pour des blocs de 1 à 512 trames | `Player` |
| Réglages de l’hôte, mémoires de même chemin et même format repris ; NaN écarté | `Player` |
| Départ à une trame marquée, refus sans effet, retour au programme précédent | `Player` |
| Programmes publiés par un thread pendant qu’un autre joue, sans échantillon perdu | `Player` |
| Compilateur qui plante, se bloque, remplit la mémoire ou rend un faux module : une erreur, et rien ne reste derrière | `Builder` |
| Hôte tué pendant une compilation : le compilateur s’arrête aussi | `Builder` |
| Rafale de 100 modifications : une compilation. Révision dépassée : interrompue, jamais livrée | `Builder` |
| Redémarrage avec ou sans compilateur, autre compilateur, module abîmé, dossier partagé ou plein | `Cache` |
| Un hôte entier : modification, faute, correction, retour, sans saut | `LiveEdit` |
| Touche 48 transposée de 12, règle changée à 7, touche relevée : la basse reçoit une attaque et un relâchement de 60, aucun de 55 | `Router`, `SharedKeyboard`, `CyAudioCore` |
| Deux claviers sur une note, puis le premier débranché : la note reste jusqu’au second relâchement | `Router`, `SharedKeyboard`, `CyAudioCore` |
| Un geste, une action. Aucun retour vers l’appareil qui a fait le changement | `Router`, `SharedKeyboard`, `CyAudioCore` |
| Sortie pleine : attaques refusées et comptées, aucune note bloquée | `Router` |
| Tempo qui varie, boucle, saut, arrêt : même position pour des blocs de 1 à 3 000 trames | `Song` |
| Ordre à la même trame, bornes du bloc, événements faux : bloc refusé sans effet | `Events` |
| Remplacement au milieu d’un bloc : mêmes demandes, mêmes causes, une seule émission | `Player` |
| Notes, commandes et position dans un hôte écrit en C | `Module` |
| Filtre stéréo égal à deux filtres mono, sous les mêmes rampes et modulations | `Example`, `Module` |
| Compresseur réglé par son entrée, puis par l’entrée latérale dès qu’elle est branchée, sans recompiler | `Example`, `Module`, `CyAudioCore` |
| Écho de 2 secondes à 44,1 et 192 kHz | `Example`, `Module` |
| Limiteur : 64 trames annoncées, silence quand on lui soustrait le signal retardé d’autant | `Example`, `Module` |
| Même son pendant une rampe pour des blocs de 1 à 3 000 trames | `Setting` |
| Preset pris au milieu d’une modulation : la base seule | `Setting` |
| Réglages affichés avec leur unité, leurs choix et leur groupe, à partir du manifeste seul | `Module` |
| Long retard rempli avant le départ d’une nouvelle version, sans allocation | `Player`, `RealTime` |
| Entrée absente ou silencieuse, sorties silencieuses signalées | `Signal`, `CyAudioCore` |
| Version sans latence remplacée par une version de 48 trames, sans décalage | `CyAudioCore` |
| Fonctions appelées partout, arguments copiés, récursion refusée | `Function` |
| Entiers : débordement, division par zéro, conversions, places de tableau | `Integer` |
| Boucles bornées, compteur protégé, travail total limité | `Loop` |
| Mathématiques : écart avec la valeur exacte, limites, mêmes bits avec deux compilateurs | `Math` |
| Éléments d’un autre fichier : cercle, nom privé, erreur dans le fichier importé, programme changé avec lui | `Import` |
| Chaque correction proposée est appliquée au texte, puis vérifiée | `Fix` |
| Les listes de `cyalc describe` sont celles que le compilateur accepte | `Words` |
| Réverbération : 60 dB perdus dans la durée demandée, à deux cadences | `Example` |
| Séquenceur : mêmes notes pour la même graine, et relâchement à l’arrêt | `Example` |
| Synthétiseur : une hauteur par note, deux notes sur la même touche, une fin annoncée par note | `Instrument`, `Notes`, `CyAudioCore` |
| Vol de voix, pédale, `mono`, `legato`, glissement, unisson, groupes qui s’arrêtent | `Notes` |
| Expression et modulation d’une seule note | `Notes`, `CyAudioCore` |
| Échantillonneur : sons remplacés sous une note tenue, aucun échantillon changé, ancien contenu libéré avec sa dernière note et pas avant | `Instrument`, `Resources` |
| Un contenu libéré devient NaN dans ces essais : une lecture tardive s’entendrait | `Resources`, `Instrument` |
| Zones par touche, vélocité, tour et relâchement ; boucles sans saut ; table d’ondes sans repliement | `Resources` |
| Fichiers WAV et SFZ, même abîmés | `SoundFiles`, `Tool` |
| Commentaires, câbles et son conservés après 2 520 gestes au hasard, dans sept styles d’écriture | `Edit`, contre un modèle tenu sans le texte |
