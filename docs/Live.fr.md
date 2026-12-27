# Modifier un programme pendant qu’il joue

Pour un hôte qui utilise CyAL : il montre un texte ou un graphe, et le son suit les modifications sans s’arrêter. L’exemple complet tient dans [examples/LiveEdit.cpp](../examples/LiveEdit.cpp).

```text
modification -> Document -> programme valide -> Player : entendu au bloc suivant, par l’évaluateur
                                 |
                                 +-> Builder -> cyalc, dans un autre processus
                                                  |
                     Player : même son, en code machine, sans transition
```

| Classe | Rôle | Thread |
|---|---|---|
| `Document` | Texte, graphe, erreurs, dernier programme valide, numéro de révision | Contrôle |
| `Player` | Fait jouer un élément et passe d’une version à la suivante | `process` et `reset` : audio. Le reste : contrôle |
| `Builder` | Produit le code machine et garde les modules en cache | Tous, sauf audio |

L’évaluateur et le code machine donnent les mêmes échantillons. L’hôte n’attend donc jamais le compilateur : il entend la modification tout de suite, puis le programme devient plus léger.

## Le minimum dans un hôte

```cpp
// Après chaque modification, si le programme a changé :
if (document.isValid() && document.program() != before) {
    player->publish(document.program(), document.revision());
    builder.request(id, document.revision(), document.program());
}
// Régulièrement, par exemple dans le minuteur de l’interface :
while (auto build = builder.next())
    if (build->executable)
        player->publish(build->executable, build->revision);
player->collect();
// Dans le rappel audio :
player->process(inputs, outputs, frames, events);
```

Déplacer une carte, changer un commentaire ou un espace garde le même objet `Program` : il n’y a rien à remplacer.

## Fichiers importés

`Document` reçoit la fonction qui trouve un module, par exemple celle de `Library` :

```cpp
cyal::Library library({"examples"}); // Lit les dossiers.
cyal::Document document(name, text, layout, library.finder());
// Quand un de ces fichiers a changé sur le disque :
library.refresh();
document.refresh(library.finder());
```

- `refresh` compile de nouveau le texte. Si le programme change, l’hôte le publie comme après une modification. La révision ne bouge pas, car le texte est le même.
- `document.imported()` donne les fichiers utilisés. Une erreur peut se trouver dans l’un d’eux : `Diagnostic::file` dit lequel.
- `Builder` transmet ces fichiers au compilateur avec le programme. Les modifier sur le disque pendant une compilation ne change donc rien au résultat, et le cache les distingue.

## Ce que la nouvelle version reprend

| Changement | Effet |
|---|---|
| Valeur d’un réglage, modulation, rampe | Un événement daté. Aucun nouveau programme |
| Même programme, compilé autrement | Toute la mémoire est reprise. Le son continue à l’échantillon près |
| Autre programme | La mémoire de même chemin et de même format est reprise, le reste part de sa valeur initiale. Les deux versions sont mélangées pendant 20 ms (`fadeSeconds`) |

- Les chemins se comparent à l’intérieur de l’élément. Renommer le module, ou renommer une mémoire en gardant son `id`, ne perd rien.
- Un réglage fixé par l’hôte garde sa valeur, ramenée à la nouvelle plage. Un réglage jamais fixé prend la valeur initiale du nouveau texte : changer `= 0.5` en `= 1.0` s’entend.
- Une rampe ou une modulation en cours continue dans la nouvelle version, là où elle en était.
- `findParameter` donne un numéro qui reste le même dans toutes les versions. Un réglage supprimé puis remis retrouve sa valeur, même fixée entre-temps.
- Une mémoire devenue infinie ou NaN n’est pas reprise par un autre programme, et le mélange est alors supprimé : corriger le texte rétablit le son aussitôt.
- Les événements du bloc vont aux deux versions pendant le mélange. Seule la nouvelle donne des notes et des demandes : rien n’est émis deux fois.
- La position du morceau continue, même si l’hôte ne la redonne pas.
- `findControl` donne aussi un numéro stable pour chaque commande de l’application.
- Remplacer un programme n’exécute aucun `event`. Une note tenue continue et n’est pas rejouée.
- Les voix d’un nœud continuent si son chemin et les formats de leur mémoire sont les mêmes, même si leur nombre change. Sinon, leurs notes s’arrêtent avec le mélange, et leur fin est annoncée tout de suite.

## Retards et tableaux

Un retard de 2 secondes contient des centaines de milliers de valeurs. Les copier dans un seul bloc s’entendrait.

| Changement | Effet |
|---|---|
| Même programme, compilé autrement | Les deux versions échangent leurs mémoires. Rien n’est copié, quelle que soit la longueur |
| Autre programme | La nouvelle version remplit ses retards un peu à chaque bloc, pendant que l’ancienne joue. Elle commence quand ils sont prêts |

- Ce remplissage copie 256 valeurs par trame jouée. Un retard stéréo de 2 secondes à 48 kHz demande donc environ 16 ms, pendant lesquelles l’ancienne version reste seule.
- Un retard plus court garde ses dernières valeurs. Un retard plus long commence par du silence au-delà de ce qui est connu.
- Un tableau est copié en une fois, au départ de la nouvelle version, s’il a la même taille.
- Un retard qui contient un NaN repart vide.

## Ressources

Un programme déclare une ressource, l’hôte lui donne son contenu. Lire le fichier est le travail de l’hôte, hors du thread audio :

```cpp
auto piano = cyal::Resource::multisample(sounds, zones); // Vérifié, puis jamais modifié.
player->give("sounds", piano);                           // Joué dès le prochain bloc.
player->collect();                                       // De temps en temps.
```

| Fonction | Contenu |
|---|---|
| `Resource::sample`, `impulse` | Un son |
| `Resource::multisample` | Des sons et des zones |
| `Resource::wavetable` | Des ondes de même longueur |
| `Resource::model` | Les nombres d’un modèle, avec le nom de leur format |
| `Resource::share` | Une vue en C, dont l’hôte garde la mémoire |

- La création prépare les niveaux pour les notes aiguës, et rend nul un contenu qui n’a pas de sens : boucle hors du son, zone sans son, NaN dans un réglage.
- `give` remplace un contenu à tout moment. Les notes tenues finissent avec le leur. `give(id, nullptr)` le retire.
- `Player` garde l’ancien contenu tant qu’une note le lit, puis `collect`, `publish` ou `give` libère sa mémoire, sur le thread de contrôle. `contents()` donne le nombre de contenus présents.
- Un contenu donné reste pour les versions suivantes. Il peut aussi être donné avant la version qui le déclare.
- Une version dont la ressource a changé de genre ou de format ne le lit pas : elle se tait jusqu’au contenu suivant.
- Quatre contenus au plus vivent ensemble pour une ressource. Au-delà, le suivant attend la fin d’une note.
- Un hôte en C utilise `give` et `takeBack` du module : `takeBack` répond `CYAL_NOT_YET` tant que le contenu est lu.
- Un état enregistré contient la révision de chaque contenu. Pour que des notes reprennent exactement, donner les mêmes révisions avant l’état.

CyAL ne lit pas de fichier de son. L’outil `cyalc` a un petit lecteur WAV et SFZ, pour essayer : `cyalc render Sampler.cyal --resource sounds=Bell.sfz`.

## Latence

`player->latency()` et `player->tail()` donnent les valeurs de la dernière version publiée. Une modification peut changer la latence : l’hôte la relit après chaque `publish` et réaligne les autres pistes. CyAL ne retarde pas l’ancienne version pour l’aligner sur la nouvelle pendant le mélange.

## Moment du remplacement

| Demande | Début |
|---|---|
| `Start::nextBlock`, par défaut | Au prochain bloc |
| `Start::nextMark` | À la trame que le rappel audio marque : temps, mesure ou boucle, au choix de l’hôte |
| `startNow()` | Une version qui attend un repère part au prochain bloc |

L’hôte connaît la musique, pas CyAL. Si une version arrive après le repère, ou si ses retards ne sont pas encore remplis, elle attend le suivant. Si le transport est arrêté, l’hôte appelle `startNow()` ou marque la trame 0.

Deux versions jouent ensemble au plus. Une troisième attend la fin du mélange, et une rafale ne garde que la dernière.

## Notes pendant un remplacement

`process` reçoit les réglages, le MIDI, les changements de l’application et la position du morceau dans `BlockEvents`. Il rend les demandes du programme dans une `ActionList`, dont l’hôte fournit la place.

```cpp
router.begin();
auto result = player->process(inputs, outputs, frames, {settings, midi, changes, song}, actions);
router.route(midi, actions.all(), result.lostRelease);
for (const auto& note : router.output(bass)) { … }
```

`NoteRouter` retient ce que chaque touche a réellement joué. Il vit dans l’hôte, plus longtemps que les programmes :

| Situation | Résultat |
|---|---|
| Transposition, partage du clavier ou texte changé sous une touche tenue | Le relâchement arrête la note jouée, sur sa sortie |
| Deux claviers sur la même note | Elle s’arrête avec la dernière touche |
| Même touche jouée deux fois sans relâchement | La plus ancienne se relâche d’abord |
| Clavier débranché | `endSource` arrête ses notes et ses pédales, pas celles des autres |
| Note sans touche, produite par le programme | Elle s’arrête avec le morceau, à un saut, ou au départ d’un autre programme |
| Sortie pleine | Une attaque est refusée et comptée. Aucun relâchement ne se perd |

- Un `instrument` annonce la fin réelle de chaque note avec `CYAL_NOTE_ENDED` : identité, canal et touche. `player->sounding(notes)` donne aussi les notes qui jouent, pour les montrer ou pour retrouver une fin perdue dans une liste trop courte.
- Un même programme compilé autrement ne coupe aucune note : il continue exactement.
- `router.consumed(i)` dit si le programme a pris l’événement `i`. L’application peut utiliser les autres : c’est elle qui choisit l’ordre entre ses règles et le programme.
- Une action porte sa cause. L’hôte s’en sert pour ne pas renvoyer un changement à l’appareil qui l’a fait.

L’exemple complet est [examples/SharedKeyboard.cpp](../examples/SharedKeyboard.cpp) : deux claviers, une surface et une application, tous simulés.

## Avec CyAudioCore

[adapters/CyAudioCore.h](../adapters/CyAudioCore.h) relie un programme aux services de CyAudioCore, sans que l’un dépende de l’autre. L’application l’inclut si elle utilise les deux. Il faut la version de CyAudioCore dont les modules ont plusieurs ports (commit `9a12bcb`).

| Programme | Fonction | Service |
|---|---|---|
| `controller`, `midiEffect` | `ControllerPath` | Une étape de `EventChain`, avec `EventRouter` et `ControlOutbox` |
| `effect`, `processor` | `makeProcessModule`, avec un programme | `ProcessModuleHost` |
| Les mêmes, avec des retards ou des tableaux | `makeProcessModule`, avec un `Player` | `ProcessModuleHost`, où le module reste en place |
| `instrument` | `makeProcessModule`, avec un `Player` | `ProcessModuleHost`. Ses voix continuent d’une version à l’autre |
| `processor` joué par voix | `makeVoiceModule` | `VoiceModuleHost` et `Synthesizer` |

- Un événement transmis par `send` garde ses bits d’origine.
- `EventRouter` remplace alors `NoteRouter`. Il ne sait pas arrêter une note avant le relâchement de sa touche : un `noteOff` du programme y est ignoré dans ce cas.
- Un message OSC change d’abord l’application, qui le dit au programme. `ControlFeedback` choisit les appareils à prévenir.
- Chaque port audio du programme est un port du module, avec le même format. `portNumber("side")` donne son numéro à partir de son identifiant. Une entrée sans câble ou silencieuse arrive au programme comme telle, et le module annonce ses sorties silencieuses.
- Préparer l’hôte avec `module.inputs`, `module.outputs`, et une latence au moins égale à `module.timing.latencyFrames`. Il retarde alors la version la plus rapide : le remplacement reste aligné.
- Les événements `parameterValue` et `parameterModulation` deviennent la base et la modulation. `ProcessEvent::id` est le numéro donné par `findParameter`. Leur rampe suit la même droite que dans CyAL, sur plusieurs blocs et à travers un remplacement.
- Les expressions d’une note arrivent dans leurs unités, avec l’identité de la note. Une modulation qui porte un `noteId` concerne cette note seulement. Les contrôleurs par note de MIDI 2 donnent la place, l’expression, le timbre, le vibrato et l’inflexion, sur 48 demi-tons.
- CyAudioCore n’a pas de sortie d’événements pour un module. La fin réelle des notes arrive donc dans une fonction de l’hôte, `ModuleOptions::ended`, appelée pendant le bloc avec un événement `noteEnd`.
- Les ressources se donnent par `Player::give`, ou par `giveResource` avant de publier un module fait d’un programme seul.
- `ProcessModuleHost` ne transporte qu’un petit état. Un programme avec des retards, des voix ou des ressources repartirait du silence : le confier à un `Player`, publier ce module une seule fois, puis envoyer les versions au `Player`.
- CyAudioCore n’a pas de sortie de contrôle. Avec `ControlOutputs::ports`, chacune devient un port `discrete` d’un canal, avec une valeur par trame : ne pas la mélanger au son. Sinon elle est laissée de côté.
- Autour d’un `Player`, le module annonce la latence de la version présente. Si `Player::latency()` change, publier un nouveau module.
- Avec `makeVoiceModule`, les réglages nommés `frequency`, `gate` et `velocity` suivent la note. Le synthétiseur ajoute sa propre enveloppe : l’ouvrir en grand si le programme a déjà la sienne.

## Refus et retour

Un refus laisse la version présente intacte.

| Réponse de `publish` | Cause |
|---|---|
| `older` | Une révision plus récente existe, ou celle-ci a été abandonnée |
| `noEntry` | L’élément n’existe plus sous ce chemin ni sous ce nom |
| `otherPorts` | Ports différents : l’hôte crée un autre `Player` et refait ses câbles. Un port renommé avec le même `id` est accepté |
| `refusedRate` | Une constante est impossible à cette cadence |
| `tooManyParameters` | Plus de `maximumParameters` réglages, toutes versions réunies |

`goBack()` revient au programme différent entendu avant, ou abandonne celui qui n’a pas commencé. Le code machine qui arrive ensuite pour la révision abandonnée est refusé.

## Le compilateur séparé

`Builder` lance `cyalc` pour chaque compilation, sans fenêtre et en priorité basse. Il attend 50 ms sans nouvelle modification du même document (`quiet`), puis interrompt une compilation dépassée.

| Panne | Résultat |
|---|---|
| Plantage, mauvaise réponse, module illisible ou d’une autre version de CyAL | Une erreur dans `Build::error` |
| Blocage | Arrêt après 30 s (`timeout`), avec les programmes qu’il a lancés |
| Mémoire excessive | Limitée à 2 Gio (`compilerBytes`) |
| Fin brutale de l’hôte | Le compilateur s’arrête aussi |

Dans tous les cas, le son continue par l’évaluateur.

`Builder` donne une DLL et non un objet chargé par LLVM. L’hôte n’a donc pas besoin de LLVM, et le même fichier sert au cache. Les [mesures](Measurements.fr.md) comparent les deux.

## Le cache

- Un fichier par programme et par compilateur, dans le dossier choisi par l’hôte. Plusieurs applications peuvent le partager.
- Son nom vient du texte sans espaces ni commentaires, de la version de CyAL et du contenu de `cyalc`. Celui-ci contient les primitives de CyDSP : un autre `cyalc` recompile, sans effacer les anciens fichiers.
- Chaque fichier porte une empreinte. Un module coupé, modifié ou renommé est refusé, effacé, puis recompilé.
- L’écriture se fait en une étape. Un module à moitié écrit n’est jamais utilisé.
- Au-delà de 64 Mio (`cacheBytes`), les modules les moins récents partent d’abord. Aucun autre fichier du dossier n’est touché.
- Sans `cyalc`, le cache répond encore. Un programme absent du cache joue par l’évaluateur, avec une erreur qui le dit.
- Le dossier peut être effacé à tout moment : un projet n’en dépend pas.

L’empreinte détecte un fichier abîmé, pas une attaque. Un module s’exécute avec les droits de l’application : le dossier doit appartenir à l’utilisateur.

## Règles pour l’audio

`process` n’alloue pas, ne libère pas, n’attend pas et ne charge rien. Les versions sont détruites par `publish` ou `collect`, sur le thread de contrôle. `Player` se détruit une fois l’audio arrêté.

## Limites

- Un état calculé par un `event` garde sa valeur si le texte de cet `event` change. Il se met à jour au prochain événement.
- Reprendre la mémoire coûte environ 10 ns par valeur dans le bloc du remplacement, tableaux compris. Un tableau de 65 536 valeurs s’y entendrait peut-être : préférer un retard pour un long historique.
- Le mélange est linéaire et dure le même temps pour tous les programmes. Les notes que la nouvelle version ne reprend pas s’arrêtent avec lui : l’ancienne ne joue pas leur relâchement jusqu’au bout.
- Le remplacement d’un contenu n’a pas d’événement. Un programme compare avec `player.current()`.
- Un programme n’est pas prévenu d’un clavier débranché. S’il compte lui-même les touches tenues, son compte devient faux.
- Quand la latence change, le mélange de 20 ms superpose deux sons décalés.
- Changer de cadence demande un nouveau `Player`.
- Compiler en processus séparé n’existe que sous Windows x64. Ailleurs, l’évaluateur joue.
