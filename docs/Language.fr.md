# CyAL, mini-spécification

Cette spécification décrit le langage accepté par CyAL 0.8.0. Cette version ajoute les voix, l’expression de chaque note et les ressources que l’hôte charge. Le [manuel](../Documentation/Documentation.html#/fr/overview) propose un premier exercice avec un gain stéréo.

## Un programme

```cpp
module demo.level;

pub processor Level {
    in  audio<2> x;
    out audio<2> y;
    param float gain = 0.5 range(0.0, 2.0) id("gain");

    sample {
        y = x * gain;
    }
}

pub effect Trim {
    in  audio<2> source;
    out audio<2> result;
    node level = Level() id("main-level");
    publish level.gain as amount id("amount");

    graph {
        source -> level.x;
        level.y -> result;
    }
}
```

- Le premier mot dit à quoi sert l’élément. Il ne change pas le calcul :

| Mot | Usage | Ports exigés |
|---|---|---|
| `processor` | Tout calcul, y compris un instrument qui lit ses notes | Aucun |
| `effect` | Effet audio | Une entrée et une sortie audio |
| `instrument` | Joue des notes | Une entrée MIDI et une sortie audio |
| `voice` | Joue une seule note. Toujours un nœud, dont le graphe fait plusieurs copies : voir [Voix](#voix) | Une entrée `note` et une sortie audio |
| `midiEffect` | Transforme ou produit des notes | Une entrée et une sortie MIDI |
| `controller` | Relie un appareil à l’application. L’hôte le fait tourner, il n’est jamais un nœud | Une entrée MIDI ou une commande |

- `pub` rend l’élément visible à l’hôte. Sans `pub`, il sert seulement dans son module.
- Un élément a un seul corps. `sample` décrit le calcul d’une trame, `graph` relie des nœuds. Sans sortie audio, des événements suffisent.
- Un élément sans `graph` peut aussi avoir de la mémoire, des valeurs préparées et des événements. Voir plus bas.
- L’ordre des déclarations est libre. Un élément peut être utilisé avant d’être écrit, jamais se contenir lui-même.
- À côté de ses éléments, un module peut avoir des [constantes et des fonctions](#constantes-et-fonctions).

## Grammaire

```text
fichier     = "module" nom { "." mot } ";" { import | partagé | fonction | élément }
import      = "import" nom { "." nom } "." ( nom | "{" nom { "," nom } "}" ) ";"
partagé     = [ "pub" ] "const" simple nom "=" expression ";"
fonction    = [ "pub" ] simple nom "(" [ simple nom { "," simple nom } ] ")" "{" { instruction } "}"
élément     = [ "pub" ] ( "processor" | "effect" | "instrument" | "voice" | "midiEffect"
            | "controller" ) nom "{" { membre } "}"
membre      = port | réglage | commande | ressource | mémoire | préparé | annonce | événement
            | nœud | publication | calcul | graphe
port        = ( "in" [ "optional" ] audio | "out" audio | ( "in" | "out" ) "midi"
            | "in" "transport" | "in" "note"
            | "out" "control" [ "<" ( "unipolar" | "bipolar" ) ">" ] )
              nom [ identité ] ";"
audio       = "audio" "<" ( N [ "," "discrete" ] | format ) ">"
N           = nombre entier | nom d’une constante du module
format      = "mono" | "stereo" | "lcr" | "quad" | "5.0" | "5.1" | "7.0" | "7.1"
commande    = "control" nom identité ";"
ressource   = "resource" genre [ "<" N ">" ] nom identité [ "format" "(" texte ")" ] ";"
genre       = "sample" | "multisample" | "wavetable" | "impulse" | "neural" | "soundModel"
réglage     = "param" ( simple nom "=" constante | "choice" nom "=" nom ) { précision } ";"
précision   = identité | "range" "(" constante "," constante ")" | "step" "(" constante ")"
            | "unit" "(" ( unité | texte ) ")" | "scale" "(" ( "linear" | "logarithmic" ) ")"
            | "smooth" "(" constante ")" | "group" "(" texte ")"
            | "modulation" "(" ( "on" | "off" ) ")"
            | "choices" "(" nom identité { "," nom identité } ")"
mémoire     = "state" ( ( simple | audio ) nom [ "[" expression "]" ] "=" constante
            | type-importé nom [ "(" ressource ")" ]
            | "delay" "<" N ">" nom "(" expression ")" ) [ identité ] ";"
préparé     = ( "const" | "derived" ) ( simple | type-importé ) nom "=" expression ";"
            | ( "const" | "derived" ) simple nom "[" expression "]" "=" "{" expression { "," expression } "}" ";"
annonce     = "latency" "=" expression ";" | "tail" "=" ( expression | "endless" ) ";"
            | "unrepeatable" ";"
événement   = "event" nom [ "." nom [ "(" nom { "," nom } ")" ] ] "{" { instruction } "}"
nœud        = "node" nom "=" nom "(" ")" { identité | partage } ";"
partage     = "voices" "(" nombre ")" | "mode" "(" ( "poly" | "mono" | "legato" ) ")"
            | "steal" "(" ( "oldest" | "none" ) ")"
            | ( "glide" | "bend" | "unison" ) "(" ( nombre | nom ) ")"
publication = "publish" nom "." nom "as" nom { identité | "group" "(" texte ")" } ";"
identité    = "id" "(" texte ")"
calcul      = "sample" "{" { instruction } "}"
instruction = [ simple | audio ] nom "=" expression ";"
            | nom [ "[" expression "]" ] ( "=" | "+=" | "-=" | "*=" | "/=" | "%=" ) expression ";"
            | appel ";"
            | "if" "(" expression ")" bloc [ "else" bloc ]
            | "for" "(" "int" nom "=" expression ";" nom comparaison expression ";" pas ")" bloc
            | "return" expression ";"
pas         = ( "++" | "--" ) nom | nom ( "++" | "--" ) | nom ( "+=" | "-=" ) expression
comparaison = "<" | "<=" | ">" | ">="
bloc        = "{" { instruction } "}" | instruction
simple      = "float" | "double" | "int" | "bool"
graphe      = "graph" "{" { extrémité "->" extrémité ";" } "}"
extrémité   = nom [ "." nom ]
expression  = facteur { opérateur facteur }
opérateur   = "||" | "&&" | "==" | "!=" | "<" | "<=" | ">" | ">=" | "+" | "-" | "*" | "/" | "%"
facteur     = "-" facteur | "!" facteur | "(" expression ")" | appel
            | ( "float" | "double" | "int" ) "(" expression ")" | constante | nom [ "." nom ]
            | nom "[" expression "]"
appel       = nom [ "." nom ] "(" [ expression { "," expression } ] ")"
constante   = [ "-" ] nombre | "true" | "false"
nombre      = chiffres [ "." chiffres [ ( "e" | "E" ) [ "+" | "-" ] chiffres ] ]
```

Les opérateurs sont donnés du plus faible au plus fort, dans cet ordre : `||`, puis `&&`, puis `==` et `!=`, puis les quatre comparaisons, puis `+` et `-`, puis `*`, `/` et `%`. À égalité, le calcul va de gauche à droite.

Un nom contient des lettres sans accent, des chiffres et `_`, et ne commence pas par un chiffre. Les commentaires s’écrivent `// …` ou `/* … */` et acceptent tout texte UTF-8. Les mots des prochains jalons (`modulator`, `struct`…) sont déjà réservés : les employer donne une erreur claire. Les mots nouveaux, comme `transport`, `control`, `derived`, `delay`, `note` ou `resource`, n’ont un sens qu’à leur place et restent libres ailleurs.

## Nombres

- `float` fait 32 bits, `double` 64 bits, `int` 32 bits avec un signe. Un échantillon `audio<N>` est un `float`.
- Un littéral prend le type de l’opérande voisin, sinon celui de la déclaration ou de la conversion qui l’entoure. Dans `y = x * 0.1`, `0.1` est un `float`. C’est différent du C++.
- Le point est facultatif : `y = x * 2;` et `float a = 7 / 2;` donnent `2.0` et `3.5`. Un `int` n’a jamais de point. Un nombre sans point doit tenir exactement dans son type : `16777217` est refusé dans un `float`, et le message propose `16777217.0`.
- `float` devient `double` sans rien écrire, et le calcul continue en `double`. L’inverse s’écrit `float(x)`. L’oublier est une erreur.
- `float(x)` et `double(x)` d’un signal à un canal donnent une valeur simple. D’un signal plus large, `float(x)` garde ses canaux.
- Les opérations se font dans l’ordre écrit, chacune arrondie à son type, sans FMA ni simplification.
- `bool` vaut `true` ou `false`. Il ne se mélange pas aux nombres : `if (gate)` est refusé quand `gate` est un nombre, écrire `gate > 0.0`.
- Une comparaison porte sur une seule valeur, pas sur un signal à plusieurs canaux. Avec un NaN, toutes les comparaisons sont fausses, sauf `!=`.
- `a && b` ne calcule pas `b` si `a` est faux. `a || b` ne calcule pas `b` si `a` est vrai.
- Une division par zéro donne une valeur infinie ou NaN. Elle n’arrête pas le calcul.

### Entiers

```cpp
state int now = 0;
sample {
    now = (now + 1) % 8;
    double place = now;             // toujours exact
    y = x * float(now) / 8.0;       // la conversion s’écrit
}
```

- `int` devient `double` sans rien écrire. Entre `int` et `float`, ou de `double` vers `int`, la conversion s’écrit.
- `int(x)` enlève la partie après le point : `int(-2.7)` donne -2. Hors des limites, le résultat est la limite. Un NaN donne 0.
- `+`, `-` et `*` recommencent de l’autre côté quand le résultat est trop grand, comme un compteur qui a fait le tour.
- `/` et `%` vont vers zéro : `-7 / 2` donne -3 et `-7 % 2` donne -1. Diviser par 0 donne 0. `%` existe seulement pour `int`.
- Deux nombres écrits sans point se comparent comme des entiers. Dans `7 / 2 == 3`, la division est entière.
- Une place de tableau écrite avec des entiers est entière : `steps[now / 2]`.

## Canaux

```cpp
in audio<2> x;
out audio<2> y;
sample {
    float middle = (x[0] + x[1]) * 0.5;
    y[0] = middle;
    y[1] = x[1] - middle;
}
```

- Une opération entre deux signaux demande le même nombre de canaux. Elle s’applique canal par canal.
- Une valeur simple s’applique à tous les canaux.
- `x[0]` est le premier canal, une valeur simple. Le numéro est connu et vérifié pendant la compilation : un nombre, une constante, ou le compteur d’une boucle.
- `y[0] = …` écrit un canal. Une sortie peut être écrite canal par canal, tant qu’il n’en manque aucun.
- Pour envoyer un signal mono sur plusieurs canaux, passer par une valeur simple : `y = mono[0];`. La conversion est ainsi visible.
- Un câble ne change jamais le nombre de canaux. Celui d’un port est fixé à la compilation.

### Formats

Un port audio annonce un format, pour que l’hôte sache à quoi sert chaque canal :

| Écriture | Format | Canaux, dans l’ordre |
|---|---|---|
| `audio<1>`, `audio<mono>` | `mono` | M |
| `audio<2>`, `audio<stereo>` | `stereo` | L R |
| `audio<lcr>` | `lcr` | L R C |
| `audio<quad>` | `quad` | L R Ls Rs |
| `audio<5.0>` | `5.0` | L R C Ls Rs |
| `audio<5.1>` | `5.1` | L R C LFE Ls Rs |
| `audio<7.0>` | `7.0` | L R C Lb Rb Ls Rs |
| `audio<7.1>` | `7.1` | L R C LFE Lb Rb Ls Rs |
| `audio<6>`, `audio<2, discrete>` | `discrete` | Sans position |

### Entrée facultative

```cpp
in optional audio<2> side;
sample {
    audio<2> heard = x;
    if (side.connected) { heard = side; }
}
```

L’hôte branche ou débranche l’entrée sans rien recompiler. Sans câble, elle contient du silence et `side.connected` vaut `false`. Une entrée branchée mais silencieuse reste branchée. Dans un graphe, une entrée facultative sans câble ne donne pas d’avertissement.

### Sortie de contrôle

`out control level;` donne une valeur par trame, de 0 à 1. `out control<bipolar> level;` va de -1 à 1. L’hôte s’en sert pour piloter n’importe quel réglage. La valeur est ramenée à ces limites ; un NaN reste un NaN et il est signalé.

Un câble mène une sortie de contrôle d’un nœud à une sortie de contrôle de l’élément. Entre deux nœuds, il n’est pas encore pris en charge.

## Mémoire

```cpp
state float last = 0.0;
state audio<2> before = 0.0;
state BiquadCell filter id("main-filter");
```

- `state` garde sa valeur d’une trame à la suivante. La valeur écrite est celle du départ.
- Un nom désigne la valeur du moment : une lecture placée après une écriture voit la nouvelle valeur.
- `state audio<2>` garde une valeur par canal.
- Chaque nœud a sa propre mémoire, même quand plusieurs nœuds utilisent le même élément.
- L’hôte peut remettre la mémoire au départ. Les réglages gardent alors leur valeur.
- Un retard d’une trame s’écrit `y = last; last = x;`. Une boucle entre deux nœuds reste une erreur : elle doit tenir dans un seul élément.

**Une mémoire par canal** — `y = filter.next(lowPass, x);` avec un `x` stéréo utilise deux mémoires, une par canal. Le résultat est celui de deux filtres mono. Un même objet suit toujours le même nombre de canaux : le premier appel décide.

### Tableaux

```cpp
state float steps[16] = 0.0;
const float weights[3] = {0.25, 0.5, 0.25};
sample { steps[position] += weights[1] * x[0]; }
```

- Un tableau contient 1 à 65 536 valeurs simples, `float`, `double`, `int` ou `bool`. Sa taille est connue pendant la compilation : `state float memory[lines * 1024] = 0.0;`. `memory.length` la donne.
- La place est un nombre : sa partie entière est utilisée. Trop petite, trop grande ou NaN, elle est ramenée dans le tableau. Aucune lecture ne sort de la mémoire.

### Retards

```cpp
state delay<2> line(2.0 * sampleRate) id("line");
sample {
    audio<2> old = line.read(time * sampleRate);
    line.write(x + old * feedback);
    y = old;
}
```

- La parenthèse donne le plus long retard, en trames. Elle est calculée à la préparation : le même programme garde 2 secondes à 44,1 et à 192 kHz.
- `line.write(x)` range la trame. Il faut exactement une écriture par trame, sur tous les chemins de `sample`.
- `line.read(age)` rend la valeur d’il y a `age` trames, avec une interpolation droite entre deux trames. L’âge est ramené entre 0 et le plus long retard. L’âge 0 est la trame du moment, une fois écrite ; avant l’écriture, la plus récente est celle d’avant, d’âge 1.
- `line.clear()` vide le retard.
- Une longueur impossible fait échouer la préparation.

## Valeurs préparées

```cpp
const double step = 1.0 / sampleRate;
const PreparedBiquad lowPass = PreparedBiquad.lowPass(sampleRate, 2400.0, 0.9);
```

- `const` est calculé une fois, quand l’hôte annonce la cadence. Il utilise des nombres, `sampleRate`, des fonctions et les constantes écrites plus haut.
- Une constante impossible, comme un filtre au-dessus de la moitié de la cadence, fait échouer la préparation. L’hôte le sait et rien n’est joué.
- `sampleRate` est un `double`, lisible partout dans l’élément.

```cpp
param double cutoff = 1000.0 range(20.0, 20000.0) id("cutoff");
derived PreparedBiquad lowPass = PreparedBiquad.lowPass(sampleRate, cutoff, 0.7);
derived double rise = 1.0 / (1.0 + attack * sampleRate);
```

- `derived` peut aussi lire les réglages. Il est recalculé quand l’un d’eux change, et à chaque trame pendant une rampe. Un réglage immobile ne coûte rien.
- Un réglage qui rend le calcul impossible, comme une fréquence trop haute pour le filtre, laisse la dernière valeur possible. Si la valeur initiale est impossible, la préparation échoue.

## Latence, fin du son et qualité

```cpp
latency = 64.0;
tail = 2.0 * sampleRate;
unrepeatable;
```

- `latency` annonce le retard des sorties, en trames. L’hôte retarde d’autant ce qui joue à côté. Le calcul du retard reste à écrire : l’annonce ne retarde rien par elle-même.
- Dans un graphe, les branches parallèles sont retardées toutes seules pour rester ensemble. La latence du graphe est celle de son chemin le plus long.
- `tail` dit combien de trames le son peut durer après la dernière entrée. `tail = endless;` n’a pas de fin connue. Sans annonce, un élément sans mémoire a une durée de 0, les autres sont sans fin. L’hôte peut arrêter un module devenu silencieux.
- `unrepeatable` signale un son qui dépend du hasard ou d’une phase libre : deux rendus peuvent différer.
- Ces valeurs sont calculées à la préparation, avec `sampleRate` et les `const`. Elles ne changent pas pendant le son.
- `quality` vaut `quality.economy`, `quality.direct` ou `quality.offline`, au choix de l’hôte. Il se lit dans `sample` et dans les `const` : `if (quality == quality.offline) { … }`.

## Conditions

- Une variable créée dans une branche n’existe que dans cette branche.
- Une sortie doit être écrite dans tous les cas. L’outil montre celle qui manque.

## Boucles

```cpp
float sum = 0.0;
for (int i = 0; i < weights.length; ++i) {
    sum += weights[i] * line.read(double(i));
}
```

- Le nombre de tours est connu pendant la compilation. Le départ, la fin et le pas utilisent des nombres, des constantes, la taille d’un tableau et le compteur d’une boucle autour. Pour un nombre variable, tourner jusqu’au plus grand et ajouter un `if`.
- Le compteur est un `int` qui n’existe que dans la boucle et que le corps ne peut pas changer.
- Une boucle fait au plus 65 536 tours. Toutes les boucles d’une trame réunies font au plus 4 194 304 instructions : au-delà, la compilation est refusée.
- `x[i]` choisit un canal. Ces boucles-là sont écrites tour par tour dans le code, 4 096 tours au plus.
- Un retard s’écrit après la boucle, pas dedans.
- `while` n’existe pas : rien ne dirait quand il s’arrête.

## Constantes et fonctions

```cpp
module studio.tools;
import cy.math.tanh;

pub const int width = 2;

pub float soften(float x, float drive) {
    return tanh(x * drive) / drive;
}

pub effect Soft {
    in  audio<width> x;
    out audio<width> y;
    param float drive = 1.0 range(0.1, 10.0) id("drive");
    sample { y = soften(x, drive); }
}
```

**Constante du module** : un nombre calculé par le compilateur, à partir de nombres et des constantes écrites plus haut. Elle sert partout, y compris pour un nombre de canaux, la taille d’un tableau ou la fin d’une boucle. Changer `width` change donc le format de tout un module.

**Fonction** :

- Les arguments et le résultat sont `float`, `double`, `int` ou `bool`. Les arguments sont des copies que le corps peut modifier.
- Une fonction voit ses arguments, ses variables, `sampleRate`, les constantes du module et les autres fonctions. Elle ne voit ni les ports, ni les réglages, ni la mémoire d’un élément : on les lui donne en argument. Le même appel donne ainsi toujours le même résultat.
- Elle s’utilise partout où l’on calcule : `sample`, un événement, un `const`, un `derived`.
- Avec un signal, elle s’applique à chaque canal, comme `soften(x, drive)` ci-dessus.
- `return` est la dernière instruction de son bloc. Chaque chemin doit rendre une valeur.
- Une fonction ne peut pas s’appeler elle-même, ni par une autre. L’ordre dans le texte est libre.
- Chaque appel est recopié à sa place : une fonction ne coûte rien de plus que son contenu.

## Plusieurs fichiers

```cpp
module demo.lead;
import studio.tools.{Soft, soften};
```

- Un fichier importe les éléments, les fonctions et les constantes marqués `pub` d’un autre. Le reste lui est caché.
- L’import utilise le nom écrit dans la ligne `module`, pas celui du fichier. Les noms qui commencent par `cy.` appartiennent à CyAL.
- `cyalc` cherche dans les fichiers `.cyal` du même dossier, puis dans ceux donnés par `--library`. Un hôte en C++ décide lui-même où chercher : voir [Library.h](../include/cyal/Library.h). Deux fichiers avec le même nom de module sont une erreur.
- L’import ne se transmet pas : importer un fichier ne donne pas ce qu’il importe.
- Deux fichiers ne peuvent pas s’importer l’un l’autre, même par un troisième.
- Seuls les éléments `pub` du fichier compilé sont proposés à l’hôte. Un effet d’une bibliothèque s’utilise comme nœud.
- Une erreur dans un fichier importé est montrée à sa place, et aussi sur l’import qui l’amène.
- L’empreinte d’un programme contient les fichiers qu’il importe : modifier une bibliothèque change le programme.

## Événements d’un réglage

```cpp
event gate {
    if (gate > 0.0) { envelope.noteOn(); } else { envelope.noteOff(); }
}
```

- `event gate` s’exécute quand l’hôte fixe le réglage `gate`, avant le calcul de cette trame. Tous les réglages ont déjà leur nouvelle valeur.
- Il s’exécute à chaque arrivée immédiate, même si la valeur ne change pas : une note peut être rejouée.
- Pendant une rampe, un lissage ou une modulation, il s’exécute à chaque trame où la valeur change.
- Il ne s’exécute pas pour la valeur de départ du réglage.
- Il peut lire et changer la mémoire. Il ne voit pas les ports audio.
- Un réglage que l’hôte ne peut pas atteindre, ni publié ni câblé, ne déclenche jamais son événement.

## Notes et MIDI

```cpp
pub midiEffect Split {
    in midi keys;
    out midi bass;
    out midi lead;
    param double split = 60.0 range(0.0, 128.0) id("split");

    event keys.noteOn(key, velocity) {
        if (key < split) { bass.noteOn(key + 12.0, velocity); } else { lead.send(keys); }
    }
    event keys {
        bass.send(keys);
        lead.send(keys);
    }
}
```

### Recevoir

| Événement d’une entrée | Arguments, tous `double` |
|---|---|
| `noteOn`, `noteOff` | touche, vélocité de 0 à 1, canal |
| `notePressure` | touche, pression de 0 à 1, canal |
| `noteBend` | touche, écart en demi-tons, canal |
| `noteVolume` | touche, gain de 0 à 4, canal |
| `notePan` | touche, place de 0 à gauche à 1 à droite, canal |
| `noteTimbre`, `noteExpression`, `noteVibrato` | touche, valeur de 0 à 1, canal |
| `noteStop` | touche, canal. La note s’arrête tout de suite, sans son relâchement |
| `control` | numéro, valeur de 0 à 1, canal |
| `pressure` | valeur de 0 à 1, canal |
| `pitchBend` | valeur de -1 à 1, canal |
| `program` | numéro, canal |

- Les valeurs gardent la précision du message : rien n’est réduit à 7 bits. Touches et numéros vont de 0 à 127, canaux de 1 à 16.
- On écrit seulement les arguments utiles, dans cet ordre : `event keys.noteOn(key) { … }`.
- `event keys { … }` reçoit tout ce qui n’a pas son propre événement, y compris un message que le langage ne décrit pas, comme un SysEx.
- Un élément sans corps pour `noteStop` reçoit cet arrêt dans son `noteOff` : aucune note ne reste tenue.
- Un `Note On` MIDI 1.0 de vélocité nulle arrive comme `noteOff`. C’est l’hôte qui décode les messages.
- Un élément qui n’a pas de corps pour un événement l’ignore. Rien ne passe tout seul de l’entrée à la sortie.

### Envoyer

| Appel | Effet |
|---|---|
| `bass.noteOn(key, velocity)`, `bass.noteOff(key)` | Une note. La vélocité de `noteOff` est facultative |
| `bass.control(number, value)`, `bass.program(number)` | Un contrôleur, un programme |
| `bass.pressure(value)`, `bass.pitchBend(value)` | Une valeur pour le canal |
| `bass.send(keys)` | Transmet l’événement reçu, tel quel |
| `keys.consume()` | Personne d’autre ne doit utiliser cet événement |

- Un canal peut s’ajouter en dernier argument. Sinon, c’est celui de l’événement reçu, ou 1.
- `send` et `consume` s’utilisent seulement dans un événement de la même entrée.
- `sample` peut aussi envoyer. L’événement est daté de la trame calculée.
- Un numéro est arrondi au plus proche. Hors limites ou NaN, l’événement n’est pas envoyé. Une valeur est ramenée à ses limites.

### Fin des notes

Un programme ne retient pas ce qu’il a joué. L’hôte le fait, et la règle reste vraie même si le programme ou ses réglages changent sous les doigts :

- une note envoyée pendant un `noteOn` appartient à cette touche. Elle s’arrête quand la touche se relève, sur la bonne sortie et à la bonne hauteur ;
- le programme peut l’arrêter plus tôt avec `noteOff` ;
- une note envoyée ailleurs n’a pas de touche. Le programme l’arrête lui-même. Sinon, elle s’arrête avec le morceau, à un saut, ou quand un autre programme prend la place.

[NoteRouter.h](../include/cyal/NoteRouter.h) applique ces règles pour un hôte en C++. Voir [Live.fr.md](Live.fr.md).

## Voix

Une `voice` décrit le son d’une seule note. Un `instrument` en fait un nœud, qui en contient plusieurs copies :

```cpp
voice Tone {
    in note note;
    out audio<2> y;
    param double cutoff = 1200.0 range(60.0, 18000.0) unit(hertz) id("cutoff");
    derived double increment = 440.0 * pow(2.0, (note.pitch - 69.0) / 12.0) / sampleRate;
    state ExponentialAdsr envelope;
    …
    event note.on { envelope.noteOn(); }
    event note.off { envelope.noteOff(); }
    sample {
        …
        if (!envelope.active()) { note.end(); }
    }
}
pub instrument Synth {
    in midi keys;
    out audio<2> y;
    param double glide = 0.0 range(0.0, 2.0) unit(seconds) id("glide");
    node tone = Tone() voices(16) steal(oldest) glide(glide) bend(2.0) id("tone");
    publish tone.cutoff as cutoff id("cutoff");
    graph { keys -> tone.note; tone.y -> y; }
}
```

[examples/Synth.cyal](../examples/Synth.cyal) est ce programme, complet.

### Partage des voix

| Mot du nœud | Sens |
|---|---|
| `voices(16)` | Notes entendues en même temps, de 1 à 256. Le seul mot obligatoire. L’hôte peut en demander moins, avec `CyalPreparation::voices` |
| `mode(poly)` | Une voix par note. `mono` : une note à la fois. `legato` : une note liée continue la même voix, sans nouvelle attaque |
| `steal(oldest)` | Quand toutes les voix jouent, la plus ancienne laisse sa place : d’abord une note relâchée, puis une note tenue par la pédale, puis une note tenue. `none` : la nouvelle note n’est pas jouée |
| `glide(0.05)` | Durée du glissement depuis la dernière hauteur, en secondes. En `legato`, seulement entre deux notes liées |
| `bend(2.0)` | Étendue de la molette, en demi-tons de chaque côté. 2 sans rien écrire |
| `unison(2)` | Voix qui jouent chaque note, de 1 à 16 |

- `glide`, `bend` et `unison` acceptent aussi le nom d’un `param` de l’élément.
- Une voix qui perd sa place disparaît en 5 ms. Elle ne compte plus parmi les autres.
- La pédale 64 tient les notes relâchées. Les contrôleurs 120, 121 et 123 arrêtent, réinitialisent et relâchent les notes de leur canal.
- En `mono` et en `legato`, relâcher une touche fait revenir la précédente, si elle est encore tenue. Jusqu’à 16 touches sont retenues.
- La même touche peut jouer deux notes. Avec une identité, l’hôte relâche celle qu’il veut. Sans identité, c’est la plus ancienne.
- Une voix reçoit une note, des signaux audio et le transport, et ne donne que de l’audio. Son corps est un `sample` ou un `graph`, dont les nœuds peuvent aussi avoir une entrée `note`. Une voix ne contient pas de voix.

### Valeurs d’une note

| Valeur | Sens |
|---|---|
| `note.pitch` | Hauteur à jouer : la touche, son glissement et toutes ses inflexions, en demi-tons |
| `note.key`, `note.velocity` | Touche de 0 à 127, vélocité de 0 à 1 |
| `note.bend` | Inflexion, celle de la note plus celle de son canal |
| `note.pressure` | De 0 à 1. La plus forte des pressions de la note et de son canal |
| `note.volume`, `note.pan` | Gain de 0 à 4, place de 0 à 1. Sans message : 1 et 0.5 |
| `note.timbre`, `note.expression`, `note.vibrato` | De 0 à 1. Sans message : 0.5, 1 et 0 |
| `note.held` | `bool` : la touche ou la pédale tient encore la note |
| `note.channel` | `int` : canal |
| `note.part`, `note.parts` | `int` : numéro de cette voix dans l’unisson, et nombre de voix de la note |
| `note.turn` | `int` : nombre de notes déjà jouées par cette touche |

- Un `derived` peut lire ces valeurs, sauf `note.held`. Il est recalculé quand elles changent, pour cette voix seulement.
- `event note.on` et `event note.off(velocity)` arrivent au début et au relâchement. Avec la pédale, le relâchement attend.
- `note.end()` termine la voix après cette trame. Sans cet appel, la voix ne finirait jamais : c’est une erreur.
- `note.group(n)` place la note dans un groupe, et `note.mute(n)` arrête les autres notes d’un groupe : un charley fermé arrête l’ouvert. 0 ne désigne aucun groupe.
- Une modulation peut concerner une seule note, par son identité. Elle s’ajoute à celle de toutes les voix.
- L’hôte apprend la fin réelle de chaque note par `CYAL_NOTE_ENDED`, une seule fois, quand sa dernière voix se tait. Une note refusée finit tout de suite.

## Ressources

Une ressource est un contenu que l’hôte charge et prête au programme. Le module n’ouvre aucun fichier.

```cpp
voice Zones {
    in note note;
    out audio<2> y;
    resource multisample<2> sounds id("sounds");
    state ZonePlayer player(sounds);
    event note.on { player.start(note.key, note.velocity, note.turn); }
    event note.off { player.release(); }
    sample {
        y = player.next(note.pitch);
        if (!player.active()) { note.end(); }
    }
}
```

| Genre | Contenu | Lecture |
|---|---|---|
| `sample<N>` | Un son, avec sa touche et sa boucle | `tone.read(position)`, ou un `SamplePlayer` |
| `multisample<N>` | Des sons, et des zones qui choisissent parmi eux | Un `ZonePlayer` |
| `wavetable<N>` | Des ondes d’une période | `waves.read(phase, wave, step)` |
| `impulse<N>` | Réponse d’une salle ou d’un haut-parleur | `room.read(position)` |
| `neural`, `soundModel` | Des nombres en lignes. `format("…")` nomme ce qu’ils veulent dire | `model.at(row, place)` |

- `N` est le nombre de canaux que le programme lit. Un son mono se lit sur chaque canal ; un canal absent du son est remplacé par le dernier.
- Lire un son mono donne un `audio<1>`, comme un retard : écrire `float(tone.read(p))` dans une expression.
- `read` accepte une position entre deux trames. Avant et après le son, c’est le silence.
- Dans une table d’ondes, `phase` compte les périodes, `wave` peut tomber entre deux ondes, et `step` est l’avance de la phase par trame : les harmoniques qui se replieraient sont retirés.
- Sans contenu, une lecture donne 0 et un lecteur se tait. `tone.loaded` le dit.
- Autres valeurs : `frames`, `channels`, `sampleRate`, `key`, `loopStart` et `loopEnd` pour un son ; `frames` et `waves` pour une table ; `zones` ; `rows` et `values` pour un modèle.
- Le code ne peut pas modifier une ressource.

### Lecteurs, `cy.sample`

| Appel | Effet |
|---|---|
| `player.start(position)` | `SamplePlayer` : joue le son depuis cette trame |
| `player.start(key, velocity, turn)` | `ZonePlayer` : joue les zones qui répondent à cette note |
| `player.next(pitch)` | Trame suivante, à cette hauteur. À appeler une fois par trame |
| `player.release()` | Quitte les boucles qui attendent le relâchement, et joue les zones de relâchement |
| `player.stop()` | S’arrête en 5 ms |
| `player.active()` | Un son joue encore |
| `player.current()` | Ce qui joue est le contenu présent |
| `player.group()`, `player.mutedBy()` | `ZonePlayer` : groupes de la dernière note, pour `note.group` et `note.mute` |

- Un lecteur monte jusqu’à 12 octaves au-dessus de l’enregistrement, avec des niveaux préparés d’avance qui limitent le repliement.
- Une zone choisit par touche, par vélocité et chacune à son tour. Elle a sa hauteur, son gain, sa place, sa boucle, son début et sa fin, et des fondus entre vélocités voisines. Huit sons au plus jouent ensemble dans un lecteur.
- Une position négative ou NaN commence au début. Une touche infinie ou NaN ne joue aucune zone, et une vélocité NaN vaut 0.

### Remplacement

L’hôte remplace un contenu entre deux blocs :

- une note tenue finit avec le contenu de son attaque, zones de relâchement comprises. La suivante prend le nouveau ;
- une lecture directe par `read` passe de l’un à l’autre en 10 ms ;
- l’ancien contenu reste en place tant que quelque chose le lit. Le module annonce ensuite qu’il est libre, et l’hôte peut libérer sa mémoire. Voir [Live.fr.md](Live.fr.md#ressources).

### Dans un graphe

Une ressource d’un nœud vient de l’hôte, `publish player.sounds as sounds id("sounds");`, ou d’un câble : `sounds -> player.sounds;` partage une ressource de l’élément entre plusieurs nœuds. Le genre, les canaux et le format doivent être les mêmes. Une ressource que rien ne donne est un avertissement, avec la ligne à ajouter.

## Commandes de l’application

```cpp
pub controller Surface {
    in midi surface;
    out midi feedback;
    control volume id("track/selected/volume");

    event surface.control(number, value) {
        if (number == 21.0) { volume.set(value); surface.consume(); }
    }
    event volume.changed(value) { feedback.control(21.0, value); }
}
```

- `control` nomme quelque chose de l’application. L’hôte donne un sens à l’identifiant avant de jouer, et refuse ceux qu’il ne connaît pas. Cet identifiant peut contenir des `/`.
- `volume.set(value)` demande une valeur, `play.press()` et `play.release()` un appui et un relâchement. Ce sont des demandes : l’application décide.
- `event volume.changed(value)` arrive quand la valeur a changé, quelle qu’en soit la cause. Une commande n’a pas de valeur à lire autrement.
- L’hôte ne renvoie pas un changement à l’appareil qui l’a fait. Le programme n’a pas à y penser.
- Seul un `controller` a des commandes.

## Position du morceau

```cpp
in transport song;
event song.start { … }
sample { if (song.playing) { double inBar = song.beat - song.barStart; … } }
```

| Valeur | Sens |
|---|---|
| `song.playing` | `bool` : le morceau avance |
| `song.beat` | Position en noires, à cette trame |
| `song.tempo` | Noires par minute |
| `song.barStart` | Position du début de la mesure |
| `song.beatsPerBar` | Longueur de la mesure en noires, 0 si l’hôte ne la connaît pas |

- `event song.start`, `song.stop` et `song.jump` signalent un départ, un arrêt et un saut pendant la lecture : boucle ou déplacement.
- La position avance à chaque trame, au tempo donné. Elle ne dépend pas de la taille des blocs.
- Un élément a une seule entrée `transport`. Sans câble, le morceau ne démarre jamais.

## Fonctions importées

`import cy.dsp.{BiquadCell, wrappedSaw};` rend ces noms utilisables. Les lecteurs de `cy.sample` sont décrits avec les [ressources](#ressources). Dans le tableau, un nom sans module vient de `cy.dsp`, calculé par CyDSP, à partir de la version 0.7.0. CyAL calcule les autres.

| Nom | Usage |
|---|---|
| `cy.midi.noteFrequency(key)` | Fréquence d’une touche, 440 Hz pour 69. Accepte les hauteurs intermédiaires |
| `wrappedSaw(phase, increment)` | Dent de scie au repliement réduit, pour une phase entre 0 et 1 |
| `PreparedBiquad.lowPass(sampleRate, frequency, q)` | Réglages d’un filtre passe-bas, dans un `const` |
| `BiquadCell` | Mémoire d’un filtre : `next(prepared, x)`, `reset()` |
| `PreparedExponentialAdsr.timeConstants(sampleRate, stepFrames, attack, decay, sustain, release)` | Réglages d’une enveloppe, dans un `const`. Durées en secondes, et nombre de trames entre deux appels de `next` |
| `ExponentialAdsr` | Mémoire d’une enveloppe : `next(prepared)`, `noteOn()`, `noteOff()`, `active()`, `value()`, `reset()` |

### Mathématiques, `cy.math`

| Nom | Résultat |
|---|---|
| `abs(x)`, `min(a, b)`, `max(a, b)`, `clamp(x, low, high)` | Pour `float`, `double` et `int` |
| `floor(x)` | Le plus grand nombre entier qui ne dépasse pas `x` |
| `sqrt(x)`, `exp(x)`, `log(x)`, `pow(x, y)` | `log` est le logarithme naturel |
| `sin(x)`, `cos(x)`, `tan(x)`, `atan(x)`, `tanh(x)` | Angles en radians |
| `decibelsToGain(db)`, `gainToDecibels(gain)` | 0 dB pour 1. À -160 dB et en dessous, le gain est exactement 0, et le silence donne -160 dB |
| `noise(seed, position)` | Bruit `float` de -1 à 1. Deux `int` : les mêmes donnent toujours la même valeur |

- Le résultat a le type des arguments : `float` si tous le sont, sinon `double`. Le calcul se fait en `double`, puis il est arrondi.
- Ces fonctions viennent de CyAL et n’utilisent pas celles du système. Elles donnent donc les mêmes bits en direct, à l’export, et dans les trois moteurs. L’écart avec la valeur exacte est mesuré dans [Measurements.fr.md](Measurements.fr.md).
- `min` et `max` rendent le second argument si l’un des deux est un NaN. `clamp` d’un NaN rend `low`.
- Un bruit continu demande une position qui avance : `state int n = 0;` puis `n += 1; y = noise(7, n);`. Repartir de la même position redonne le même son.

### Règles

- Un type préparé s’écrit avec `const`, un type à mémoire avec `state`. Se tromper est une erreur qui donne le bon mot.
- Un objet à mémoire ne se copie pas et ne change que par ses fonctions.
- Les arguments suivent les règles des nombres : `float` devient `double` sans rien écrire, l’inverse s’écrit.

## Réglages

```cpp
param double cutoff = 1000.0 range(20.0, 20000.0) unit(hertz) scale(logarithmic)
    smooth(0.02) group("Filter") id("cutoff");
param bool on = true id("on");
param choice mode = soft choices(soft id("soft"), hard id("hard")) id("mode");
sample { if (mode == mode.hard) { … } }
```

L’hôte affiche et parcourt un réglage à partir de sa description. L’ordre des mots est libre, seul `id` est obligatoire.

| Mot | Sens |
|---|---|
| `range(a, b)` | Plage. Une valeur hors plage est ramenée à la borne |
| `step(1.0)` | Écart entre deux valeurs, compté depuis le début de la plage. Un `param int` avec une plage a déjà un pas de 1 |
| `unit(…)` | `hertz`, `seconds`, `milliseconds`, `decibels`, `gain`, `semitones`, `metres`, `degrees`, `percent` (1.0 s’affiche 100 %), `beats` (en noires), `none`, ou un texte libre : `unit("voix")` |
| `scale(logarithmic)` | Échelle d’affichage et de parcours. La plage doit être positive |
| `smooth(0.02)` | Durée, en secondes, pour rejoindre une nouvelle valeur. Le module la fait lui-même, une seule fois |
| `group("Filter")` | Groupe d’affichage |
| `modulation(off)` | L’hôte ne peut pas moduler ce réglage. C’est déjà le cas d’un `bool` et d’un `choice`, sauf avec `modulation(on)` |
| `choices(…)` | Noms possibles d’un `choice`. Chacun a son `id` : ajouter un choix ne décale ni un preset ni une automation |

- Un `param int` est arrondi au nombre entier le plus proche. `smooth` n’a pas de sens pour lui et il est refusé.
- Un `choice` se compare seulement à ses propres choix, avec `==` et `!=`.
- `publish level.gain as amount id("amount")` montre le même réglage un niveau plus haut, avec la même description. `group` peut y être changé.
- `volume -> level.gain`, où `volume` est un `param` du parent, pilote le réglage du nœud. Types et plages doivent être identiques.
- Un réglage reçoit une seule source. Deux câbles, deux publications, ou un câble et une publication, sont une erreur.
- Le code ne peut pas modifier un réglage. Seul l’hôte le fait, par un événement.

### Base, modulation et rampe

L’hôte envoie deux sortes de valeurs, et le programme lit leur somme, ramenée à la plage :

- la **base** est le réglage lui-même. C’est la seule valeur d’un preset ;
- la **modulation** s’ajoute à la base et n’est jamais enregistrée.

Chacune peut arriver avec une rampe : une ligne droite de la valeur du moment à la nouvelle, sur un nombre de trames. `smooth` s’applique aux valeurs envoyées sans rampe. Ce qui arrive avant la première trame calculée est le point de départ et s’applique tout de suite.

Un preset enregistré au milieu d’une modulation retrouve la base. Enregistré au milieu d’une rampe, il retient son arrivée.

## Identité

- `id` est obligatoire pour `param`, `publish` et `control`. Ailleurs, le nom sert d’identifiant tant qu’aucun `id` n’est écrit.
- Un identifiant est unique parmi les ports, réglages, commandes, mémoires, nœuds et publications de l’élément. Il contient 1 à 64 lettres sans accent, chiffres, `-`, `_` ou `.`.
- Le chemin complet réunit le module, l’élément et les identifiants traversés : `demo.level/Trim/main-level/gain`.
- La mémoire a aussi un chemin et un format, par exemple `demo.voice/ReferenceVoice/filter/z1` et `cydsp.biquad.float32.1`. Avec une mémoire par canal, le numéro du canal s’y ajoute : `…/filter/0/z1`. `Instance::restoreState` accepte un état seulement si tous les chemins et tous les formats sont les mêmes. Une mémoire de voix a une valeur par copie. Pendant la lecture, `Player` reprend chaque mémoire séparément : voir [Live.fr.md](Live.fr.md).
- Renommer un nœud en gardant son `id` ne change ni son chemin, ni celui de ses réglages.
- Un doublon est une erreur qui montre les deux endroits et propose un identifiant libre.

## Graphe

- Un câble part d’une entrée de l’élément ou d’une sortie de nœud. Il arrive sur une entrée de nœud ou une sortie de l’élément.
- Une entrée reçoit un seul câble. Une sortie peut en alimenter plusieurs.
- Un câble de note va d’une entrée MIDI à l’entrée `note` d’une voix, ou de la note d’une voix à ses nœuds. Plusieurs voix peuvent écouter la même entrée : une note finit alors avec la dernière.
- Un câble MIDI va d’une entrée de l’élément à un nœud, d’un nœud à une sortie, ou directement de l’entrée à la sortie. Entre deux nœuds, il n’est pas encore pris en charge.
- Une entrée ou une sortie sans câble vaut silence, avec un avertissement. Une entrée `optional` n’en donne pas.
- Quand un nœud a une latence, les câbles qui le contournent sont retardés d’autant.
- Un nœud s’exécute après ceux qu’il écoute. À égalité, l’ordre des déclarations décide. L’ordre des câbles ne change rien.
- Une boucle sans retard est une erreur qui nomme les nœuds concernés. Une mémoire se met à l’intérieur d’un élément, avec `state`.

## Exécution

- Le calcul avance trame par trame. La taille des blocs ne change pas le résultat.
- Un événement fixe un réglage à partir de sa trame, incluse, ou commence sa rampe à cette trame. Une rampe de 100 trames arrive 100 trames plus tard.
- À la même trame, les rampes avancent d’abord. Viennent ensuite la position du morceau, puis les réglages, les commandes, le MIDI et les modulations d’une seule note. Chaque liste garde l’ordre reçu. La trame est calculée ensuite.
- À la même trame, le dernier événement d’un réglage l’emporte.
- Les demandes du programme sortent dans l’ordre où il les fait, avec leur trame et leur cause. Si l’hôte a donné trop peu de place, il le sait, et sait si un relâchement est perdu.
- Un événement daté de la longueur du bloc appartient au bloc suivant. Le donner trop tôt est refusé.
- Une valeur hors plage est ramenée à la borne la plus proche. Une valeur infinie ou NaN est refusée.
- Un bloc refusé ne modifie rien, ni les sorties ni les réglages.
- Des échantillons infinis ou NaN sont signalés, en entrée comme en sortie, et ne sont pas remplacés.
- L’hôte peut dire qu’une entrée est silencieuse ou sans câble : ses échantillons ne sont alors pas lus. Le module dit quelles sorties sont restées silencieuses.
- Le traitement d’un bloc n’alloue pas de mémoire. Une sortie peut partager la mémoire d’une entrée.

## Trois moteurs, un seul résultat

| Moteur | Usage |
|---|---|
| Évaluateur | Référence. Il interprète le plan du programme, sans LLVM |
| JIT | Code machine produit en mémoire, pour écouter pendant l’écriture |
| Module natif | Le même code machine dans une DLL, pour un hôte qui ne connaît pas CyAL |

Les trois donnent les mêmes échantillons et les mêmes demandes, bit pour bit. Un NaN reste un NaN, mais ses bits internes ne sont pas garantis.

- Le calcul n’utilise aucune fonction mathématique du système : toutes celles de `cy.math` viennent de CyAL.
- Le code vise tout processeur x64. Il ne change jamais le mode de calcul du processeur.
- Un module n’a besoin d’aucune autre bibliothèque et montre une seule fonction, `cyal_module`. Le contrat en C est dans [Module.h](../include/cyal/Module.h).
- `cyalc build` écrit aussi `<module>.json`, qui décrit le fichier sans le charger : version du contrat, processeur visé, versions, empreinte du code de calcul, ports, réglages, commandes, mémoire, retards et tableaux.
- Un module répond seulement au numéro de contrat pour lequel il a été écrit. Un autre numéro est refusé proprement.

Durées et vitesses : [Measurements.fr.md](Measurements.fr.md).

## Édition par le graphe

Le texte est le document. Le graphe le modifie par des opérations, qui changent seulement les lignes concernées. Tout le reste est conservé octet par octet, y compris les fins de ligne et l’indentation du fichier.

| Opération | Effet sur le texte |
|---|---|
| `AddNode` | Ajoute une déclaration après les autres nœuds, avec `voices(16)` pour une voix, et publie ses ressources. Un type d’un autre fichier se donne avec son module, `studio.tools.Soft` : l’import est écrit s’il manque |
| `InsertNode` | Coupe un câble audio ou MIDI et place un nœud au milieu |
| `CopyNode` | Nouveau nom, et nouvel `id` si l’original en avait un. Les câbles ne sont pas copiés |
| `RenameNode` | Change le nom partout. Écrit `id("ancien-nom")` si la déclaration n’avait pas d’`id` |
| `RemoveNode` | Retire le nœud, ses câbles, les réglages qu’il publie et sa position |
| `Connect` | Câble deux extrémités. Remplace le câble qui arrivait déjà à cette entrée, ou la publication d’une ressource |
| `Disconnect` | Retire un câble. Une ressource est de nouveau publiée |
| `MoveCard` | Change une position, sans toucher au texte |

- Un élément est désigné par son identifiant : `main-level` pour un nœud, `main-level/x` pour son entrée, `result` pour une sortie de l’élément édité.
- Un geste réunit plusieurs opérations. Il est appliqué en entier ou pas du tout, et s’annule en une fois.
- Un commentaire n’est jamais supprimé, même si l’instruction qu’il explique disparaît.
- Une opération peut rendre le programme faux, par exemple en créant une boucle. Le brouillon garde ce texte avec ses erreurs, et la dernière version valide reste disponible.
- Une erreur de syntaxe dans un élément bloque l’édition de son graphe jusqu’à sa correction. Les autres éléments restent éditables, sauf si l’erreur les avale, comme une accolade oubliée.
- Changer une position, une espace ou un commentaire ne crée pas de nouveau programme : l’hôte n’a rien à remplacer.

Chaque édition indique la révision du texte pour laquelle elle a été faite. Si le texte a changé entre-temps :

- un texte complet est refusé, car il effacerait la modification plus récente ;
- un geste du graphe est appliqué au texte actuel si ses éléments existent encore. Sinon, il est refusé comme conflit ;
- dans ce cas, `Connect` ne remplace jamais un câble que son auteur n’a peut-être pas vu.

## Positions des cartes

Elles sont dans un fichier voisin, `Trim.cyal.layout`, avec une carte par ligne :

```text
cyal-layout 1
demo.level/Trim/main-level 120 80
```

Sans ce fichier, les cartes n’ont pas de position et le son ne change pas. La position d’un élément absent du texte est conservée, car il peut revenir. Changer le nom du module ou de l’élément dans le texte change les chemins : les positions ne suivent pas encore.

## Pour les éditeurs et les assistants

`cyalc check <fichier> --format json` et `cyalc build <fichier> --format json` écrivent leurs erreurs en JSON :

```json
{
  "schema": 7,
  "valid": false,
  "file": "Drive.cyal",
  "imported": [],
  "diagnostics": [
    {"code": "CY0403", "severity": "error", "file": "Drive.cyal", "line": 5, "column": 85, "length": 5, "begin": 155, "end": 160,
     "message": "'y' is a float and this value is a double; the loss of precision must be written",
     "notes": [],
     "suggestion": "float(...)", "fixes": [
       {"file": "Drive.cyal", "line": 5, "column": 85, "length": 0, "begin": 155, "end": 155, "text": "float("},
       {"file": "Drive.cyal", "line": 5, "column": 90, "length": 0, "begin": 160, "end": 160, "text": ")"}]}
  ]
}
```

- `imported` donne les fichiers importés, dans l’ordre où ils ont été lus.
- `line`, `column` et `length` comptent des caractères. `begin` et `end` sont des octets du fichier, à partir de 0.
- `notes` donne les autres endroits qui expliquent l’erreur, chacun avec son fichier.
- `fixes` est la correction proposée : remplacer chaque partie par `text`, toutes ensemble. Appliquer une seule correction, puis vérifier de nouveau. La liste est vide quand il n’y a pas une seule réponse évidente.
- Le code de sortie reste le même : 0 sans erreur, 1 avec des erreurs. Une commande fausse ou un fichier illisible donne 2 et un texte sur la sortie d’erreur.

`cyalc describe` écrit tout ce que cette version connaît : rôles, types, fonctions avec leurs arguments, mots d’un réglage, unités, formats, événements MIDI, mots d’une voix, genres de ressources, mots réservés et codes d’erreur. Ces listes sont celles que le compilateur utilise lui-même.

En C++, `toJson(source, diagnostics, imported)` et `languageToJson()` donnent les mêmes textes sans lancer `cyalc`.

## Diagnostics

Chaque diagnostic a un numéro stable, un fichier, une ligne, une colonne et une cause. Une colonne compte les caractères Unicode, à partir de 1. Une tabulation compte pour un. Les erreurs de syntaxe sont montrées d’abord ; les vérifications suivantes attendent qu’elles soient corrigées.

| Code | Sens |
|---|---|
| CY0101 | Caractère inattendu |
| CY0102 | Commentaire jamais fermé |
| CY0103 | Texte entre guillemets non fermé sur sa ligne |
| CY0104 | Nombre mal écrit |
| CY0105 | Fichier trop grand ou qui n’est pas en UTF-8 |
| CY0201 | Élément attendu absent |
| CY0202 | Mot réservé ou écriture pas encore prise en charge, comme un câble MIDI ou de contrôle entre deux nœuds, ou `while` |
| CY0203 | Expression trop longue ou trop imbriquée, ou fonctions qui s’appellent sur trop de niveaux |
| CY0301 | Nom déjà déclaré |
| CY0302 | Identifiant déjà utilisé |
| CY0303 | `id` manquant sur un réglage ou une commande |
| CY0304 | Identifiant mal écrit |
| CY0305 | Nom inconnu, ou module qu’aucun fichier ne donne |
| CY0306 | Élément qui se contient lui-même, ou fonction qui s’appelle elle-même |
| CY0307 | Fichiers qui s’importent en rond |
| CY0308 | Fichier importé qui a des erreurs. La note montre la première |
| CY0401 | Connexion entre éléments incompatibles, par exemple audio vers MIDI |
| CY0402 | Nombres de canaux différents |
| CY0403 | Perte de précision non écrite |
| CY0404 | `int` mélangé à un `float` ou à un nombre avec un point, sans l’écrire |
| CY0405 | Nombre de canaux hors de 1 à 64, ou format inconnu |
| CY0406 | Type interdit à cet endroit, ou nombre à la place d’un `bool` |
| CY0407 | Écriture dans une entrée, un réglage, une ressource ou une constante, ou seconde écriture d’un retard dans la même trame |
| CY0408 | Plage inversée, valeur initiale hors plage, pas ou échelle impossible avec cette plage |
| CY0409 | Nombre trop grand ou trop petit pour son type, ou nombre sans point qui n’y tient pas exactement |
| CY0410 | Arguments qui ne correspondent pas à la fonction, au mot d’un réglage ou au mot d’une voix |
| CY0411 | Valeur utilisée au mauvais moment, par exemple un signal dans un `const` ou `send` hors de son événement |
| CY0412 | Numéro de canal, place, taille de tableau ou nombre de tours hors des limites, ou boucle qui n’arrive jamais à sa fin |
| CY0501 | Boucle sans retard |
| CY0502 | Entrée qui reçoit déjà un câble |
| CY0503 | Câble dans le mauvais sens |
| CY0504 | Réglage qui a déjà une source |
| CY0505 | Corps absent, en double ou inadapté, `return` mal placé, ou voix que rien ne termine |
| CY0506 | Sortie ou retard jamais écrit, sortie lue avant d’être écrite, ou fonction qui ne rend pas toujours une valeur. Pour un signal, le canal manquant est nommé |
| CY0507 | Programme trop grand, ou trop de tours en tout |
| CY0551 | Avertissement : entrée ou sortie sans câble, sortie MIDI jamais utilisée, ou ressource que rien ne donne |

Limites actuelles : 1 Mio par fichier, 4 096 déclarations par élément, 4 096 variables par calcul, 256 niveaux par expression ou par suite de conditions, environ 80 fonctions appelées l’une dans l’autre, 64 niveaux de nœuds, 256 voix par nœud, 65 536 valeurs par tableau, environ 268 millions de trames par retard, 262 144 éléments après dépliage du module, 256 fichiers importés sur 64 niveaux. La lecture d’un fichier et sa compilation par `compile` demandent moins de 256 Kio de pile.

## Choix faits pendant ces jalons

Le document de départ laissait ces points ouverts.

1. Une entrée sans câble est un avertissement et vaut silence, pour pouvoir écouter pendant le câblage.
2. Un nombre sans point prend le type de ce qui l’entoure. Dans un `float`, `7 / 2` donne 3.5 : le type demandé décide, pas la façon d’écrire le nombre.
3. Un signal mono ne s’étend pas tout seul en stéréo.
4. Une valeur de réglage hors plage est limitée, pas refusée.
5. Un NaN est signalé et transmis tel quel.
6. Supprimer un nœud supprime aussi les réglages qu’il publie. L’automation de ces réglages n’a plus de cible : l’hôte devra la conserver et le signaler.
7. Un nœud ajouté n’a pas d’`id` écrit. Son nom suffit, et l’outil écrira l’`id` au premier renommage.

8. Une condition demande un `bool`. Un nombre n’est jamais vrai ou faux.
9. Un événement s’exécute à chaque message de l’hôte, même avec la même valeur.
10. Un `const` est recalculé quand la cadence change, jamais pendant le son. Un filtre dont la fréquence suit un réglage s’écrit avec `derived`.
11. L’enveloppe de `SteppedVoice` ne coupe pas son pas de 16 trames quand une note arrive au milieu, contrairement à l’exemple de CyDSP. Ainsi, la taille des blocs ne change pas le son.
12. Une note appartient à la touche qui l’a produite. Le programme n’a rien à écrire pour l’arrêter, et ne peut donc pas l’oublier.
13. Rien ne traverse un effet MIDI sans l’écrire. `event keys { out.send(keys); }` suffit pour tout laisser passer.
14. Les arguments d’une note sont des `double`, et non des entiers. Une touche se compare avec `60.0`.
15. Une touche ou un numéro hors de 0 à 127 ne donne aucune note. Le ramener à la limite jouerait une fausse note.
16. Un changement de tempo ou de mesure n’a pas d’événement. Les valeurs se lisent quand elles servent.
17. Une place hors d’un tableau est ramenée à l’intérieur, sans erreur : le son ne s’arrête pas pour un calcul faux.
18. Une rampe est une droite, même pour un réglage d’échelle logarithmique. L’hôte qui veut une autre courbe envoie plusieurs rampes.
19. Un retard s’écrit une fois par trame, ni plus ni moins. Sinon, son âge ne voudrait plus rien dire.
20. Une rampe vers la valeur déjà présente ne déclenche pas l’événement du réglage.
21. Une division entière par zéro donne 0, et un `int` trop grand fait le tour. Aucun calcul n’arrête le son, et les trois moteurs donnent le même nombre.
22. Une boucle a un nombre de tours connu. Le temps de calcul d’une trame est ainsi borné avant de jouer.
23. Une fonction ne voit pas l’élément qui l’appelle. Elle se partage entre fichiers sans surprise.
24. Un import nomme un module, pas un fichier. Déplacer ou renommer un fichier ne casse rien.
25. Le bruit n’a pas de mémoire cachée. Sa graine et sa position sont dans le programme : deux rendus sont identiques.
26. Une voix se termine elle-même. Une durée devinée couperait un son, ou ferait tourner des voix muettes.
27. `note.pitch` contient déjà le glissement et les inflexions. Une voix qui l’utilise suit la molette et l’expression sans rien écrire.
28. En `legato`, la vélocité reste celle de l’attaque : le son ne saute pas au milieu d’une phrase.
29. Une note tenue garde le contenu de son attaque. Passer d’un son à l’autre au milieu d’une note ferait entendre deux enregistrements qui ne sont pas alignés.
30. Un son est lu sur quatre échantillons, comme dans CyDSP. Au-dessus de l’enregistrement, les niveaux gardent les aigus des notes graves au prix d’un léger repliement dans la dernière demi-octave.

## Décidé, pas encore dans le langage

- **Zones** : déclenchement par une touche muette, première note ou note liée, et règles par contrôleur. Aujourd’hui, une zone répond à une attaque ou à un relâchement.
- **Longs enregistrements** : lecture depuis le disque. Aujourd’hui, l’hôte garde un contenu entier en mémoire.
- **Expression d’une note muette** : en `mono`, les messages d’une touche qui attend sous une autre ne sont pas retenus.
- **Chaîne MIDI** : un câble MIDI entre deux nœuds.
- **Modulation** : `lfo.y -> filter.cutoff by depth;` dans un graphe. `by` donne la profondeur, un nombre ou un `param` du parent, dans l’unité du réglage. Les modulations s’ajoutent à la valeur de base, puis la somme est ramenée à la plage. Un câble sans `by` reste la valeur de base.
- **Fonction comme nœud d’un graphe** : avec les câbles de modulation. Aujourd’hui, une fonction s’utilise dans un calcul, et un petit élément la met dans un graphe.
- **Mémoire dans un graphe** : un nœud de retard qui autorise une boucle.
- **Suréchantillonnage** : cadence interne multiple, déclarée sur l’instance, avec sa latence.
- **Coefficients gardés** : quand un réglage est refusé par un `derived`, la dernière valeur possible n’est pas dans l’état transmis. Une version qui prend la suite à cet instant repart de la valeur initiale.
- **Renommage** : ports, réglages et éléments, avec toutes leurs utilisations. Seuls les nœuds se renomment par l’outil aujourd’hui.
