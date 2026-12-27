# Mesures

Quatre séries. Les [instruments de la version 0.8](#instruments) datent du 27 décembre 2026, poste au repos. Les [effets et les fonctions de la version 0.7](#effets), puis la [comparaison entre les versions 0.5 et 0.6](#rampes), datent du même jour, sur un poste chargé. Tout le reste date de la version 0.5, le 26 décembre 2026, sur le même poste au repos : un Ryzen 9 7900X sous Windows 10, avec LLVM 18.1.8 et CyDSP 0.5.0. L’hôte et le témoin C++ sont compilés par MSVC 14.40 en `Release`. Le calcul utilise un seul cœur, à 48 kHz.

Pour les refaire, machine au repos. Le premier programme mesure les moteurs, le second l’[édition en direct](#direct) :

```powershell
./build/windows-x64/tests/Release/CyALMeasure.exe
```

```powershell
./build/windows-x64/tests/Release/CyALMeasureLive.exe
```

Chaque durée est la médiane de 61 essais. D’une série à l’autre, les valeurs changent en général de moins de 3 %. Une valeur isolée peut être plus haute quand Windows interrompt le programme. Le programme compare aussi les sons : les quatre versions donnent les mêmes échantillons et les mêmes demandes, bit pour bit. La suite `Measure` le lance en version courte à chaque série de tests, sans juger les durées.

<a id="instruments"></a>

## Version 0.8 : voix et sons

Meilleure valeur de trois séries, en nanosecondes par trame, pour tout l’instrument. À 48 kHz, une trame dure 20 833 ns. Les notes sont tenues, sauf dans la dernière ligne.

| [Synth](../examples/Synth.cyal), stéréo | Module | JIT | Évaluateur |
| --- | ---: | ---: | ---: |
| Sans note, blocs de 512 | 0,4 | 0,4 | 6,5 |
| 1 note | 3,3 | 3,3 | 114 |
| 8 notes | 24 | 24 | 865 |
| 16 notes | 48 | 48 | 1 723 |
| 16 notes, blocs de 64 | 51 | 51 | 1 783 |
| 16 notes, blocs d’une trame | 258 | 257 | 6 314 |
| 4 attaques et 4 fins par bloc de 64 | 100 | 100 | 2 291 |

| [Sampler](../examples/Sampler.cyal), stéréo | Module | JIT | Évaluateur |
| --- | ---: | ---: | ---: |
| Sans note, blocs de 512 | 0,4 | 0,4 | 6,3 |
| 1 note | 25 | 25 | 99 |
| 8 notes | 200 | 199 | 750 |
| 16 notes | 399 | 399 | 1 473 |
| 16 notes, blocs de 64 | 404 | 403 | 1 493 |
| 16 notes, blocs d’une trame | 692 | 691 | 3 756 |
| 4 attaques et 4 fins par bloc de 64 | 467 | 465 | 1 827 |

- Une note de synthétiseur coûte 3 ns par trame. Seize notes prennent 0,23 % d’un cœur.
- Une note d’échantillonneur coûte 25 ns en stéréo, soit 1,9 % d’un cœur pour seize. Chaque canal lit quatre échantillons et vérifie qu’il reste dans le son.
- Une note qui glisse avance trame par trame, comme un réglage en [rampe](#rampes).

Ce que l’hôte fait hors du fil audio, meilleure valeur en millisecondes :

| Travail | Durée |
| --- | ---: |
| Préparer 10 s de stéréo à 48 kHz | 17 |
| Préparer une table de 64 ondes de 2 048 trames | 14 |
| Donner un contenu prêt | 0,001 |

La préparation calcule des versions du son sans aigus, pour les notes hautes, et vérifie chaque nombre. Donner un contenu ne copie rien.

**Compilation.** `cyalc build` complet, médiane de onze passages, et taille de la DLL :

| Programme | Durée, ms | DLL, 0.7 puis 0.8 |
| --- | ---: | ---: |
| `Trim` | 257 | 19,0 et 26,0 Kio |
| `StereoFilter` | 266 | 22,5 et 30,5 Kio |
| `ReferenceVoice` | 275 | 25,5 et 33,5 Kio |
| `Synth` | 776 | 83,5 Kio |
| `Sampler` | 800 | 96,0 Kio |

- Le contrat 5 ajoute 7 à 8 Kio à chaque DLL, même sans voix ni ressource. Le code des voix et des sons n’y est que si le programme s’en sert.
- `Trim` se compile en 75 ms de plus qu’avec la version 0.6, relancée le même jour. LLVM optimise à chaque fois le code commun à tous les modules. Le livrer déjà compilé supprimerait ce travail, surtout pour les instruments. À faire.
- Pendant l’édition, l’évaluateur joue la modification sans attendre ce code. Voir [Édition en direct](#direct).

<a id="effets"></a>

## Version 0.7 : effets, fonctions et JIT

D’autres programmes occupaient environ 73 % du processeur. Meilleure valeur de trois séries, en nanosecondes par trame. À 48 kHz, une trame dure 20 833 ns.

Les effets écrits avec les fonctions et les boucles, en stéréo, blocs de 512 trames :

| Exemple | Module | JIT | Évaluateur | Part d’un cœur, module |
| --- | ---: | ---: | ---: | ---: |
| [Chorus](../examples/Chorus.cyal) | 72 | 84 | 259 | 0,35 % |
| [Reverb](../examples/Reverb.cyal) | 22 | 22 | 676 | 0,10 % |
| [Studio](../examples/Studio.cyal), `SmoothDrive` | 18 | 19 | 149 | 0,09 % |
| [Echo](../examples/Echo.cyal) | 5 | 5 | 76 | 0,02 % |

Le module et le JIT exécutent le même code : leurs écarts viennent ici des autres programmes du poste.

Une fonction calculée à chaque trame, en mono, blocs de 64 trames. Le coût de la boucle, 1 ns, est compris. L’erreur est la plus grande trouvée, en unités du dernier chiffre d’un `double` :

| Fonction | Module | Évaluateur | Erreur |
| --- | ---: | ---: | ---: |
| `abs`, `clamp`, `sqrt` | 1,1 à 1,4 | 15 à 24 | 0,5 pour `sqrt` |
| `noise` | 2,1 | 15 | |
| `tanh` | 7,0 | 25 | 1,27 |
| `sin` | 7,5 | 25 | 0,76 |
| `log` | 7,8 | 27 | 0,74 |
| `exp` | 8,1 | 27 | 0,80 |
| `gainToDecibels` | 11 | 42 | 1,20 |
| `atan` | 12 | 30 | 1,01 |
| `decibelsToGain` | 13 | 47 | 0,80 |
| `cos` | 13 | 29 | 0,72 |
| `tan` | 14 | 40 | 1,79 |
| `pow` | 65 | 102 | 0,82 |

- `pow` coûte cinq à neuf fois plus que les autres. Pour un carré ou un cube, écrire `x * x`. Pour un réglage, la calculer dans un `derived`.
- MSVC et clang-cl donnent les mêmes bits pour toutes ces fonctions.

**JIT.** Jusqu’à la version 0.6, le JIT pouvait être deux fois plus lent que le module avec le même code. LLVM range chaque constante de 8 octets dans une section à part. Le chargeur donnait une page de mémoire à chacune : toutes tombaient au même endroit du cache du processeur et se chassaient l’une l’autre. Les sections de même protection partagent maintenant leurs pages :

| ns par trame | JIT avant | JIT après | Module |
| --- | ---: | ---: | ---: |
| `SmoothDrive` | 51 | 19 | 18 |
| `Chorus` | 149 | 84 | 72 |
| `exp` | 25 | 8,2 | 8,1 |
| `StereoFilter`, coupure en rampe | 103 à 119 | 55 | 55 |

**Compilation.** `cyalc build` complet, versions 0.6 et 0.7 lancées en alternance, douze fois chacune. En millisecondes, meilleure valeur puis médiane :

| Programme | 0.6 | 0.7 | DLL, 0.6 puis 0.7 |
| --- | ---: | ---: | ---: |
| `Trim` | 195, 213 | 199, 234 | 17,5 et 19,0 Kio |
| `StereoFilter` | 209, 227 | 218, 242 | 21,5 et 22,5 Kio |
| `ReferenceVoice` | 220, 248 | 219, 245 | 24,0 et 25,5 Kio |

- Les nouvelles fonctions ajoutent 1 à 1,5 Kio à chaque DLL, qu’elle s’en serve ou non.
- La meilleure durée augmente de 4 % au plus, la médiane de 10 % au plus. Sur ce poste chargé, c’est à peine plus que le bruit.
- Un programme de 1 000 filtres demande 0,7 s pour produire son code.

<a id="rampes"></a>

## Version 0.6 : rampes, modulations et coût du contrat 3

Les deux versions ont été mesurées en alternance, cinq fois chacune, en gardant la meilleure valeur. D’autres programmes occupaient 70 à 95 % du processeur : comparer les colonnes entre elles, pas avec les autres tableaux de cette page. À refaire au repos. La version 0.6 utilisait CyDSP 0.6.0, dont les primitives donnent le même code que celles de la 0.7.0, demandée aujourd’hui.

Un réglage qui bouge sans arrêt, blocs de 512 trames, module natif, en nanosecondes par trame :

| Mouvement | `Trim`, contrat 2 | `Trim`, contrat 3 | `StereoFilter`, contrat 3 |
| --- | ---: | ---: | ---: |
| Immobile | 0,34 | 0,41 | 2,9 |
| Un événement par trame | 6,8 | 12,1 | 66 |
| Rampe de la base | impossible | 18,8 | 59 |
| Rampe de la modulation | impossible | 19,3 | 66 |
| Les deux | impossible | 20,1 | 60 |

- Une rampe prend environ 19 ns par trame, soit 0,09 % d’un cœur à 48 kHz. Elle coûte plus qu’un événement par trame, mais l’hôte n’en envoie qu’un par rampe.
- Pendant un mouvement, le programme avance trame par trame et perd le calcul groupé. Le prix ne dépend donc presque pas du nombre de rampes sur un même réglage.
- Pour le filtre, l’essentiel du temps sert à recalculer les coefficients, avec un sinus et un cosinus par trame.
- Avec le JIT de cette version, ce filtre en mouvement demandait 103 à 119 ns, contre 56 à 69 pour le module. La cause est corrigée [en version 0.7](#effets).

Ce que le contrat 3 ajoute à un programme qui n’en profite pas :

| Mesure | Contrat 2 | Contrat 3 |
| --- | ---: | ---: |
| `Trim`, blocs de 512, ns par trame | 0,32 | 0,39 |
| `Trim`, blocs de 64, ns par trame | 0,58 | 0,75 |
| `Trim`, blocs d’une trame, ns par trame | 19 | 35 à 49 |
| Une voix, blocs de 512, ns par trame | 2,7 | 2,8 |
| `StudioKeys` sans événement, ns par bloc | 49 | 76 |
| `StudioKeys` avec 256 événements, ns par bloc | 1 880 | 2 180 |
| Produire le code machine de `Trim`, ms | 71 | 117 |
| Produire le code machine de la voix, ms | 89 | 138 |
| DLL de `Trim` / de la voix, Kio | 11 / 19 | 18 / 24 |

- Un appel coûte environ 5 à 30 ns de plus : états des ports, recherche du silence et liste des réglages en mouvement. La différence compte surtout pour des blocs d’une trame.
- Chaque module contient plus de code commun, d’où 50 ms de compilation en plus. L’évaluateur joue pendant ce temps. Première piste d’économie : ne plus optimiser ce code commun à chaque compilation.

Édition en direct sur le même poste chargé : une modification s’entend par l’évaluateur en 0,8 ms pour `Trim` et 1,1 ms pour la voix, comme avant. Le code machine arrive en 283 et 388 ms, contre 178 et 198 au repos avec la version 0.5. Pendant 23 compilations, 4 534 rappels audio, aucun en retard. Le plus long a pris 0,68 ms, sur 1,33 disponible.

Remplir un retard stéréo de 2 secondes demande 192 000 valeurs, copiées à raison de 256 par trame jouée. Par calcul, une nouvelle version attend donc 750 trames, soit 16 ms à 48 kHz, sans pic dans un bloc.

## Voix de référence

Dent de scie, enveloppe calculée à chaque trame et filtre passe-bas. En nanosecondes par trame et par voix, avec 8 voix :

| Bloc | C++ | Module | JIT | Évaluateur |
| ---: | ---: | ---: | ---: | ---: |
| 1 | 12,2 | 27,1 | 27,0 | 134 |
| 16 | 3,4 | 4,5 | 4,5 | 63 |
| 17 | 3,4 | 4,2 | 4,3 | 63 |
| 64 | 3,4 | 3,0 | 3,0 | 59 |
| 512 | 3,4 | 2,6 | 2,6 | 57 |

- Avec 1 ou 32 voix, les valeurs par voix sont les mêmes à 10 % près, sauf pour des blocs d’une seule trame : 32 ns avec 1 voix.
- À 512 trames, une voix prend environ 0,012 % du temps d’un cœur à 48 kHz.
- Le module est plus lent que le C++ pour des blocs d’une trame. Chaque appel vérifie les quatre listes d’événements et les canaux, et cherche des NaN en entrée et en sortie. Le témoin C++ ne cherche pas de NaN dans le son.
- Un appel coûte environ 10 ns de plus qu’en M3, à cause des notes, des commandes et du transport. La différence disparaît pour des blocs de 512 trames.
- Le même témoin compilé par clang-cl donne 3,3 ns à 512 trames, contre 2,9 pour le module dans cet hôte.

## Enveloppe par pas de 16 trames

`SteppedVoice`, 8 voix, même unité :

| Bloc | C++ | Module | JIT | Évaluateur |
| ---: | ---: | ---: | ---: | ---: |
| 16 | 2,9 | 4,6 | 4,5 | 91 |
| 64 | 2,5 | 3,0 | 3,0 | 84 |
| 512 | 2,4 | 2,6 | 2,6 | 83 |

Ici le C++ est plus rapide de 10 à 55 %. Il traite chaque pas dans une petite boucle, alors que CyAL décrit une trame et demande donc à chaque trame si le pas est fini. Une écriture par pas, avec un corps `block`, est une piste pour plus tard. En CyAL, calculer l’enveloppe par pas ne fait rien gagner sur cette voix.

Les deux algorithmes diffèrent quand une note arrive au milieu d’un pas : l’exemple de CyDSP coupe le pas, `SteppedVoice` attend le suivant.

| Comparaison, sur une phrase de 40 000 trames | Écart maximal |
| --- | ---: |
| `SteppedVoice` et le même algorithme écrit en C++, à 44,1, 48 et 96 kHz | 0 |
| `SteppedVoice` et l’exemple de CyDSP, notes placées au début d’un pas | 0 |
| `SteppedVoice` et l’exemple de CyDSP, notes placées n’importe où | 0,015 |
| Exemple de CyDSP en blocs de 17 trames, et lui-même en un seul bloc | 0,0004 |
| `SteppedVoice` en blocs de 1, 16, 17, 64 ou 512 trames, et elle-même en un seul bloc | 0 |

## Trim

Gain stéréo, en nanosecondes par trame :

| Bloc | Module | JIT | Évaluateur |
| ---: | ---: | ---: | ---: |
| 1 | 18,3 | 18,6 | 47 |
| 16 | 1,47 | 1,45 | 9,5 |
| 17 | 1,44 | 1,42 | 9,9 |
| 64 | 0,58 | 0,56 | 7,2 |
| 512 | 0,32 | 0,32 | 6,6 |

## Notes et commandes

`StudioKeys`, le contrôleur des exemples, en blocs de 64 trames, soit 1 333 µs à 48 kHz. La moitié des événements sont des attaques, l’autre des relâchements. Chaque paire donne trois demandes. En nanosecondes par bloc :

| Événements | Module | JIT | Évaluateur | Module et `NoteRouter` |
| ---: | ---: | ---: | ---: | ---: |
| 0 | 47 | 47 | 391 | 62 |
| 2 | 56 | 56 | 769 | 118 |
| 16 | 159 | 163 | 3 358 | 532 |
| 64 | 584 | 592 | 12 609 | 2 071 |
| 256 | 1 867 | 1 869 | 31 806 | 7 772 |

- Un événement coûte environ 7 à 9 ns au programme, et 25 ns de plus au routeur.
- 256 événements dans un bloc prennent 0,6 % du temps disponible. Un clavier en envoie quelques-uns.
- Ici, une seule note est tenue à la fois. Le routeur parcourt les notes tenues : le coût monte avec leur nombre, 256 au plus par défaut.

## JIT et module natif

Un premier essai, avant ce projet, donnait 4,6 ns par trame pour le module et 6,2 à 7,1 pour le JIT. Aujourd’hui, les deux exécutent le même fichier objet, produit une seule fois par le même générateur. L’écart qui restait pour les programmes avec beaucoup de constantes venait de leur rangement en mémoire. Il est corrigé [en version 0.7](#effets).

## Compilation

En millisecondes, meilleur de 10 essais :

| Étape | Voix, deux processeurs | Trim, deux processeurs |
| --- | ---: | ---: |
| Produire le code machine | 85 | 66 |
| Charger par JIT | 0,8 | 0,5 |
| Lier la DLL par `lld-link` | 41 | 41 |
| Charger la DLL | 6 | 6 |

Le premier chargement d’une DLL neuve peut prendre 30 ms, sans doute à cause de l’antivirus. Les DLL font 19 Kio pour la voix, 11 Kio pour `Trim` et 16 Kio pour `StudioKeys`.

Produire le code prend 24 ms de plus qu’en M3 : chaque module contient aussi le traitement des notes, des commandes et du transport, même s’il ne s’en sert pas. L’évaluateur joue pendant ce temps. À reprendre si un projet compile beaucoup de petits modules.

## Grands programmes

Des filtres mono en série, blocs de 64 trames :

| Filtres | Produire le code, ms | ns par trame et par filtre |
| ---: | ---: | ---: |
| 10 | 73 | 0,82 |
| 100 | 107 | 1,27 |
| 300 | 187 | 1,29 |
| 1 000 | 474 | 1,31 |

Un long calcul est coupé en plusieurs fonctions, car le temps de LLVM augmente bien plus vite que la taille. En une seule fonction, 1 000 filtres demandaient 14 s et 1,69 ns par trame et par filtre. Le poids d’une part, 1 000 opérations, vient de cette comparaison :

| Poids d’une fonction entière / d’une part | 100 filtres, ms | 1 000 filtres, ms | 1 000 filtres, ns par trame |
| --- | ---: | ---: | ---: |
| 1 000 / 250 | 99 | 436 | 1 382 |
| 1 000 / 1 000, retenu | 97 | 512 | 1 298 |
| 2 000 / 500 | 209 | 468 | 1 328 |
| 3 000 / 1 500 | 235 | 589 | 1 290 |

Limite connue : une condition n’est jamais coupée. Un seul `if` qui contient des milliers d’opérations reste une seule fonction, lente à compiler.

## Instructions du processeur

Le code machine utilise le jeu x86-64 de base. Un essai avec AVX2, primitives comprises, a donné les mêmes temps, aux écarts de mesure près, sur la voix, `Trim` et les filtres en série. Un module reste donc le même pour toutes les machines x64, et le cache n’a pas à distinguer les processeurs. À revoir si le langage reçoit des calculs par blocs.

<a id="direct"></a>

## Édition en direct

Un thread joue des blocs de 64 trames à la cadence d’une carte son, soit 1 333 µs par bloc. Pour chaque programme, 15 modifications d’un nombre. En millisecondes, médiane puis valeur la plus longue :

| Programme | Analyser le texte | Entendu, évaluateur | Entendu, code machine | Repris du cache | Module |
| --- | ---: | ---: | ---: | ---: | ---: |
| `Trim` | 0,1 / 0,1 | 1,1 / 1,4 | 178 / 184 | 0,4 / 9 | 12 Kio |
| `ReferenceVoice` | 0,3 / 0,4 | 1,2 / 1,6 | 198 / 207 | 0,4 / 9 | 19 Kio |
| 100 filtres | 0,6 / 0,9 | 1,4 / 2,4 | 225 / 234 | 0,6 / 9 | 37 Kio |
| 1 000 filtres | 7,9 / 8,3 | 9,6 / 10 | 617 / 635 | 2,6 / 10 | 255 Kio |

- « Entendu » part de la frappe et s’arrête quand un bloc utilise la nouvelle version. Le mélange de 20 ms commence à cet instant.
- Les délais du code machine partent de la demande à `Builder`, sans son attente de 50 ms qui regroupe les frappes.
- La première lecture du cache prend 9 ms : `Builder` lit alors `cyalc` pour connaître sa version.
- Le compilateur utilise 8 Mio pour un filtre et 24 Mio pour 1 000, sans compter l’éditeur de liens. La limite de 2 Gio ne sert qu’en cas de panne.
- Les 64 Mio du cache contiennent environ 3 400 versions de la voix.

### Bloc qui change de version

Code machine, 64 trames, en microsecondes, médiane sur 300 remplacements ou plus :

| Filtres | Valeurs reprises | Bloc ordinaire | Même programme | Autre programme | Pendant le mélange |
| ---: | ---: | ---: | ---: | ---: | ---: |
| 1 | 2 | 0,2 | 0,3 | 0,5 | 0,4 |
| 10 | 20 | 0,7 | 0,8 | 1,4 | 1,3 |
| 100 | 200 | 11,4 | 12,0 | 20,3 | 19,6 |
| 1 000 | 2 000 | 126 | 147 | 242 | 249 |

Reprendre une valeur coûte environ 10 ns. Pendant le mélange, les deux versions jouent : le programme coûte deux fois son prix pendant 20 ms.

### Rappels audio pendant les compilations

16 programmes de 10 filtres joués ensemble pendant 6 s. Dans le second cas, une modification toutes les 150 ms environ, donc deux compilateurs occupés en permanence :

| Pendant ce temps | Médiane | 99,9 % | Plus long | En retard |
| --- | ---: | ---: | ---: | ---: |
| Rien | 9 µs | 18 µs | 30 µs | 0 sur 4 511 |
| 41 modifications, 40 compilations | 21 µs | 35 µs | 42 µs | 0 sur 4 539 |

La médiane monte parce que des programmes passent par l’évaluateur en attendant leur code machine, et à cause des mélanges. Ces essais n’utilisent ni pilote ni carte son.

### Objet chargé par LLVM ou DLL liée par LLD

Le plan demandait de comparer deux façons de rapporter le résultat dans l’hôte. Pour `ReferenceVoice`, en millisecondes :

| Façon | Processus séparé | Chargement dans l’hôte | Total |
| --- | ---: | ---: | ---: |
| Objet, chargé par ORC | 118 | 2,4 | 120 |
| DLL, liée par LLD | 157 | 28 | 185 |

L’objet gagne 65 ms, que l’évaluateur cache entièrement. **La DLL est retenue** : l’hôte n’a pas à charger LLVM, soit une bibliothèque de 86 Mio, et le même fichier sert au cache et à la distribution. Le chargement de 28 ms concerne des fichiers neufs, sans doute à cause de l’antivirus. `cyalc build --output programme.obj` garde l’autre voie ouverte.
