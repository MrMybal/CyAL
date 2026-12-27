---
id: modules
title: Modules natifs et ABI C
description: Compilez une DLL Windows x64, examinez son manifeste et repérez la fonction d’entrée en C.
section: Intégration dans un hôte
order: 11
parent: host
previous: live
next: troubleshooting
sourceRevision: 1
---

## Compiler une DLL {#build}

Utilisez la compilation Windows complète. Dans la [session PowerShell](doc:trim#inspect), compilez une voix dans le dossier de construction.

```powershell
& $cyalc build examples/ReferenceVoice.cyal --output build/ReferenceVoice.dll
```

`ReferenceVoice.dll` contient le code exécutable. `ReferenceVoice.dll.json` décrit le module, ses points d’entrée, les ports, les réglages, la mémoire et les versions du compilateur. Lisez ce JSON pour proposer un choix de points d’entrée avant de charger le code. Une sortie en `.obj` arrête la compilation avant l’édition des liens.

## Charger le module en C++ {#load}

Chargez uniquement des modules de confiance. Le module s’exécute avec les droits de l’hôte. Appelez `cyal::loadModule(path, error)` depuis `<cyal/Executable.h>` hors du rappel audio. Si le résultat est nul, `error` indique la raison. En cas de réussite, passez le résultat à `Instance::create` avec un point d’entrée du manifeste, puis [préparez et traitez les blocs](doc:host#block). La lecture fonctionne sans installation de LLVM.

## Utiliser le contrat C {#abi}

Suivez `tests/client/client.c` avec `<cyal/Module.h>`. Résolvez `cyal_module` comme une `CyalModuleFunction`. Demandez `CYAL_MODULE_ABI`, qui vaut 5 dans CyAL 0.8.0. Arrêtez-vous si le résultat est nul. Vérifiez la taille de chaque description avant de lire les champs facultatifs.

1. Choisissez le point d’entrée. Allouez `memorySize` octets alignés sur `memoryAlignment` et initialisez une fois.
2. Préparez la cadence et les limites des blocs de l’hôte. Relevez la latence, la durée de fin du son et la mémoire nécessaire.
3. Allouez le stockage aligné sur `CYAL_STORAGE_ALIGNMENT`, démarrez et traitez les blocs. Si la cadence change, recommencez la préparation et le démarrage.
4. Gardez le module chargé jusqu’à la fin de toutes les instances et de leurs rappels.
