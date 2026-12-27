<table width="100%">
  <tr>
    <td width="300" align="left" valign="top">
      <a href="Documentation/Documentation.html#/fr/overview">Manuel</a><br>
      <a href="https://github.com/MrMybal/CyAL">GitHub</a><br><br>
      <a href="README.md">English</a> · <a href="README.fr.md">Français</a>
    </td>
    <td width="400" align="center" valign="middle">
      <strong>CyAL</strong><br><sub>CyAudioLanguage</sub><br><code>.cyal</code> · <code>C++20</code>
    </td>
    <td width="300" align="right" valign="top">
      <p><sub>Licence</sub><br><a href="LICENSE"><strong>MIT</strong></a></p>
      <p><sub>Version</sub><br><a href="VERSION.fr.md"><strong>0.8.0</strong></a><br><sub>En développement</sub></p>
    </td>
  </tr>
</table>

<h1 align="center">CyAL</h1>

**CyAL est un langage pour écrire des effets audio, des instruments et des contrôleurs MIDI.** Décrivez un processeur dans un fichier `.cyal`, reliez-le à d’autres processeurs dans un graphe, puis exécutez-le en ligne de commande ou dans un hôte audio C++20.

> **En développement** · La version [0.8.0](VERSION.fr.md) ajoute la polyphonie, l’expression par note et les banques de sons remplaçables pendant une note tenue. La compilation native cible Windows x64. Consultez les [limites actuelles](VERSION.fr.md#limits) et le [suivi des problèmes](https://github.com/MrMybal/CyAL/issues).

## De l’échantillon au graphe

Le processeur `Level` de [Trim.cyal](examples/Trim.cyal) multiplie les deux canaux stéréo par le même gain. L’effet qui le contient raccorde son entrée et sa sortie, puis expose `gain` à l’hôte sous le nom `amount`.

```text
pub processor Level {
    in  audio<2> x;
    out audio<2> y;
    param float gain = 0.5
        range(0.0, 2.0) id("gain");
    sample { y = x * gain; }
}
```

L’évaluateur permet d’essayer une modification immédiatement. Le JIT exécute le même programme en mémoire sous forme de code machine. Un module natif expose une interface C pour qu’une autre application puisse le jouer sans le compilateur. Pendant l’édition en direct, l’hôte peut garder le dernier programme valide en lecture pendant la compilation du suivant.

| Tâche | Exemple |
| --- | --- |
| Automatiser un compresseur à entrée latérale ou compenser une anticipation de 64 trames | [Compressor](examples/Compressor.cyal) · [Limiter](examples/Limiter.cyal) |
| Écrire un filtre, un écho ou une réverbération | [StereoFilter](examples/StereoFilter.cyal) · [Echo](examples/Echo.cyal) · [Reverb](examples/Reverb.cyal) |
| Importer les fonctions d’un autre module | [Chorus](examples/Chorus.cyal) · [Studio](examples/Studio.cyal) |
| Jouer un synthétiseur polyphonique ou un instrument à plusieurs zones | [Synth](examples/Synth.cyal) · [Sampler](examples/Sampler.cyal) · [Bell.sfz](examples/sounds/Bell.sfz) |
| Partager un clavier ou suivre l’horloge du morceau | [StudioKeys](examples/StudioKeys.cyal) · [Sequencer](examples/Sequencer.cyal) |
| Remplacer un programme en lecture ou router des notes dans un hôte | [LiveEdit](examples/LiveEdit.cpp) · [SharedKeyboard](examples/SharedKeyboard.cpp) |

---

## Installation

Le dépôt contient les sources de la bibliothèque, de `cyalc` et des exemples, ainsi que le manuel hors ligne. Pour lire le manuel seul, ouvrez [Documentation.html](Documentation/Documentation.html#/fr/overview) dans un navigateur **depuis la copie locale**, en gardant tout le dossier `Documentation` ensemble. GitHub affiche le code HTML. La lecture locale fonctionne sans Node.js ni serveur.

### Récupérer les sources

```powershell
git clone https://github.com/MrMybal/CyAL.git
cd CyAL
```

### Compiler l’évaluateur pour Windows x64

Utilisez Developer PowerShell pour Visual Studio 2022 avec les outils de bureau C++20, un SDK Windows et CMake 3.24 ou plus récent. Cette configuration fonctionne avec les seules sources de CyAL. Elle accepte `Trim`, `cy.math` et les imports entre fichiers.

```powershell
cmake -S . -B build/evaluator -G "Visual Studio 17 2022" -A x64 -DCYAL_NATIVE=OFF
cmake --build build/evaluator --config Release
ctest --test-dir build/evaluator -C Release --output-on-failure
```

### Essayer

Exécutez ces commandes à la racine de CyAL. L’événement passe le gain à 1 avant le calcul de la trame 2. L’outil affiche les échantillons sous forme de texte et laisse la lecture audio à l’hôte.

```powershell
$cyalc = "./build/evaluator/Release/cyalc.exe"
& $cyalc check examples/Trim.cyal
& $cyalc inspect examples/Trim.cyal --format json
```

```powershell
& $cyalc render examples/Trim.cyal --entry Trim --frames 4 --input "1,-0.5" --event 2:amount=1
```

```text
0: 0.5 -0.25
1: 0.5 -0.25
2: 1 -0.5
3: 1 -0.5
```

### Activer le JIT, les modules et CyDSP

La compilation complète demande **LLVM 18.1.8** et les sources de **CyDSP 0.7.0 ou ultérieur**. Vérifiez la version dans le `CMakeLists.txt` de CyDSP. La version 0.4.7 disponible sur sa branche `main` lors de la publication de CyAL 0.8.0 est trop ancienne. Si vous disposez de la version requise, placez-la dans `../CyDSP`.

```powershell
cmake --preset windows-x64
cmake --build --preset windows-x64
ctest --preset windows-x64
$cyalc = "./build/windows-x64/Release/cyalc.exe"
& $cyalc --version
```

CMake cherche LLVM dans `Program Files/LLVM-18` et `Program Files/LLVM`. Pour changer les chemins par défaut, passez `-DCYAL_LLVM_ROOT=...` et `-DCYAL_CYDSP_SOURCE=...` à la configuration. Les exemples qui importent `cy.dsp` nécessitent cette compilation.

Ajoutez `--engine jit` pour comparer le résultat natif. Prévisualisez une modification du graphe sans écrire dans le fichier d’origine, puis compilez une voix pour obtenir une DLL et son manifeste JSON.

```powershell
& $cyalc edit examples/Trim.cyal Trim --insert Level second main-level/y result
& $cyalc build examples/ReferenceVoice.cyal --output build/ReferenceVoice.dll
```

<details>
<summary>Variantes de compilation et adaptateur CyAudioCore facultatif</summary>

Les autres préréglages incluent `windows-x64-asan` pour AddressSanitizer et `windows-x64-clang` pour clang-cl et Ninja dans une invite de développement Visual Studio. Pour tester l’adaptateur, placez CyAudioCore avec prise en charge de plusieurs ports (commit `9a12bcb` ou ultérieur) dans `../CyAudioCore` ou définissez `CYAL_CYAUDIOCORE_SOURCE`. Vérifiez la présence de cette révision dans votre copie, car plusieurs révisions portent le numéro 0.2.1.

```powershell
cmake --preset windows-x64-cyaudiocore
cmake --build --preset windows-x64-cyaudiocore
ctest --preset windows-x64-cyaudiocore
```

</details>

### Intégrer CyAL

```powershell
# Utilisez build/windows-x64 pour la compilation complète.
cmake --install build/evaluator --config Release --prefix "$PWD/out"
```

Passez le chemin absolu de cette installation dans `CMAKE_PREFIX_PATH` à la configuration du projet C++. Liez la cible après l’avoir définie.

```cmake
find_package(CyAL 0.8 CONFIG REQUIRED)
target_link_libraries(host PRIVATE CyAL::CyAL)
```

Incluez `<cyal/CyAL.h>`. Utilisez `compile` et `Instance::create`, préparez l’instance puis traitez les blocs. Consultez le [client C++ complet](tests/consumer/main.cpp). Pour une DLL, reportez-vous à [Module.h](include/cyal/Module.h) et à l’[hôte C](tests/client/client.c). Le paquet installé permet la lecture. La cible `CyALNative` qui dépend de LLVM est disponible lors de la compilation des sources.

---

## Licence

CyAL utilise la [licence MIT](LICENSE). Pour distribuer un module compilé, joignez la notice de CyAL et celle de CyDSP s’il l’utilise. L’installation complète place les deux dans `share/CyAL`.

| Composant et source | Licence ou texte | Utilisation |
| --- | --- | --- |
| [CyDSP](https://github.com/MrMybal/CyDSP) ≥ 0.7.0 | [MIT](https://github.com/MrMybal/CyDSP/blob/main/LICENSE) | Primitives DSP de la compilation complète et des modules qui les utilisent |
| [LLVM, Clang, LLD](https://github.com/llvm/llvm-project/tree/llvmorg-18.1.8) 18.1.8 | [Apache 2.0 avec exceptions LLVM](https://github.com/llvm/llvm-project/blob/llvmorg-18.1.8/llvm/LICENSE.TXT) | Compilation native, JIT et édition des liens |
| [CyAudioCore](https://github.com/MrMybal/CyAudioCore) | [MIT](https://github.com/MrMybal/CyAudioCore/blob/main/LICENSE) | Adaptateur et test facultatifs |
| [SplitMix64](https://prng.di.unimi.it/splitmix64.c) · Sebastiano Vigna | Domaine public | Opérations de mélange utilisées par `noise` |
| [CyDoc](https://github.com/MrMybal/CyDoc/tree/v0.2.0) 0.2.0 | [MIT](Documentation/DocData/assets/LICENSE-CyDoc.txt) | Lecteur du manuel et graphe interactif |
| [Marked](https://github.com/markedjs/marked) · [Prism](https://github.com/PrismJS/prism) · [esbuild](https://github.com/evanw/esbuild) | [MIT](https://github.com/markedjs/marked/blob/v17.0.6/LICENSE.md) · [MIT](https://github.com/PrismJS/prism/blob/master/LICENSE) · [MIT](https://github.com/evanw/esbuild/blob/main/LICENSE.md) | Génération de la documentation avec CyDoc |

## Références

- [Manuel](Documentation/Documentation.html#/fr/overview) · [Graphe du signal stéréo](Documentation/Documentation.html#/fr/graph/path) · [Intégration C++](Documentation/Documentation.html#/fr/host/block)
- [Exemples](examples) · [En-têtes publics](include/cyal) · [Génération du manuel](.CyDocBuild/README.md)
- [Spécification du langage](docs/Language.fr.md) · [Édition en direct](docs/Live.fr.md) · [Mesures](docs/Measurements.fr.md) · [Guide des tests](docs/Tests.fr.md)
- [Notes de version](VERSION.fr.md) · [GitHub](https://github.com/MrMybal/CyAL) · [Suivi des problèmes](https://github.com/MrMybal/CyAL/issues)
