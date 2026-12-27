---
id: setup
title: Compiler les outils
description: Préparez une compilation Windows x64 et choisissez entre le code natif et l’évaluateur seul.
section: Premiers pas
order: 2
parent: overview
previous: overview
next: trim
sourceRevision: 2
---

Si vous disposez uniquement de CyAL, commencez par l'[évaluateur seul](doc:setup#evaluator). Vérifiez la version indiquée dans le fichier CMakeLists.txt de CyDSP avant de choisir la compilation complète. La version 0.4.7 est trop ancienne.

## Compilation complète pour Windows x64 {#native}

Ouvrez Developer PowerShell pour Visual Studio 2022 avec les outils de bureau C++, un SDK Windows et CMake 3.24 ou plus récent. Placez CyDSP 0.7.0 ou ultérieur à côté de CyAL. Installez LLVM 18.1.8 avec `clang++.exe`, `llvm-objcopy.exe`, `LLVM-C.dll` et `lld-link.exe` dans son dossier `bin`.

```powershell
cmake --preset windows-x64
cmake --build --preset windows-x64
ctest --preset windows-x64
./build/windows-x64/Release/cyalc.exe --version
```

La dernière ligne doit afficher `cyalc 0.8.0`. CMake cherche LLVM dans `Program Files/LLVM-18` et `Program Files/LLVM`. Pour d’autres emplacements, ajoutez `-DCYAL_LLVM_ROOT="chemin/vers/LLVM"` et `-DCYAL_CYDSP_SOURCE="chemin/vers/CyDSP"` à la commande de configuration. Indiquez la racine de l’installation de LLVM et celle des sources de CyDSP.

## Évaluateur seul {#evaluator}

Pour une compilation allégée, utilisez un dossier distinct. Un compilateur C++20 et CMake suffisent. Cette configuration accepte `Trim`, `cy.math` et les imports d’autres fichiers CyAL. Les exemples qui importent `cy.dsp` demandent la compilation complète, tout comme le JIT et le compilateur de modules.

```powershell
cmake -S . -B build/evaluator -G "Visual Studio 17 2022" -A x64 -DCYAL_NATIVE=OFF
cmake --build build/evaluator --config Release
ctest --test-dir build/evaluator -C Release --output-on-failure
```

Dans le [premier exercice](doc:trim#inspect), remplacez `windows-x64` par `evaluator` dans le chemin de `cyalc.exe`.
