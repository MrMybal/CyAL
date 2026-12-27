# CyAL 0.8.0

**En développement** · [English](VERSION.md) · [Compiler et essayer](README.fr.md)

## Instruments et expression

- [Synth.cyal](examples/Synth.cyal) illustre la polyphonie, l’unisson, le vol de voix et un son solo en legato. Chaque note peut avoir sa propre hauteur, sa pression, son timbre, son volume et sa position stéréo.
- [Sampler.cyal](examples/Sampler.cyal) joue des zones selon la touche, la vélocité, le tour et le relâchement. Après un changement de banque par l’hôte, une note peut finir sur la ressource utilisée au départ.
- `cyalc render` accepte `--voices` et `--resource`. Essayez l’[instrument Bell](examples/sounds/Bell.sfz) et ses cinq fichiers WAV pour découvrir une ressource à plusieurs zones.

## Compatibilité de l’hôte

Le paquet CMake accepte la même version mineure. Demandez `CyAL 0.8`. Le [contrat des modules en C](include/cyal/Module.h) utilise l’ABI 5. Recompilez les modules dont l’ABI diffère de celle de l’hôte. La compilation complète utilise LLVM 18.1.8 et CyDSP 0.7.0 ou ultérieur.

<a id="limits"></a>

## Limites actuelles

- La compilation native et le processus de compilation séparé ciblent Windows x64.
- L’hôte fournit l’accès aux appareils, le décodage MIDI et l’interface utilisateur. L’outil en console affiche des nombres. L’API du graphe modifie le texte et les positions.
- Les ressources doivent tenir en mémoire. Le lecteur SFZ prend en charge une partie des opérations et signale celles qu’il ignore.
- Le langage 0.8.0 ne prend pas encore en charge les câbles MIDI ni les connexions de contrôle entre deux nœuds internes.

[Guide des instruments](Documentation/Documentation.html#/fr/voices) · [Suivi des problèmes](https://github.com/MrMybal/CyAL/issues)
