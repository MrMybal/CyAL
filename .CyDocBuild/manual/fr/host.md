---
id: host
title: Intégrer la bibliothèque C++
description: Installez le paquet CMake, compilez un texte et traitez un bloc sur place.
section: Intégration dans un hôte
order: 9
previous: controllers
next: live
sourceRevision: 1
---

## Lier la bibliothèque à l’hôte {#install}

Après la [compilation Windows](doc:setup#native), installez le paquet dans un dossier local.

```powershell
cmake --install build/windows-x64 --config Release --prefix "$PWD/out"
```

Passez le chemin absolu de ce dossier `out` comme `CMAKE_PREFIX_PATH` à la configuration de votre projet C++20. Ajoutez ces lignes après avoir créé la cible `host`.

```cmake
find_package(CyAL 0.8 CONFIG REQUIRED)
target_link_libraries(host PRIVATE CyAL::CyAL)
```

## Traiter un bloc mono {#block}

L’exemple complet dans `tests/consumer/main.cpp` définit un effet mono `Gain` avec un seul réglage à l’indice 0. Cette fonction reçoit son texte et un tableau de quatre échantillons. Passez quatre valeurs de 1 pour obtenir `0.5, 0.5, 1, 1`.

```cpp
#include <cyal/CyAL.h>

bool renderGain(const cyal::SourceFile& source, float (&samples)[4]) {
    const auto result = cyal::compile(source);
    if (!result.program) return false;
    auto instance = cyal::Instance::create(result.program, "Gain");
    if (!instance || !instance->prepare({48000, 4, 1})) return false;

    const float* in[] = {samples};
    float* out[] = {samples};
    const cyal::ParameterEvent events[] = {{2, 0, 1.0}};
    return instance->process(in, out, 4, events).status == cyal::ProcessStatus::ok;
}
```

`compile` renvoie un programme et des diagnostics. Si le programme est nul, affichez chaque diagnostic avec `cyal::format`. Le nom transmis à `create` doit désigner un point d’entrée public. `prepare` fixe la cadence, le nombre maximal de trames par bloc et la capacité de chaque liste d’événements. L’événement passe le réglage 0 à 1 à la trame 2.

## Séparer la préparation du traitement audio {#threads}

Dans un hôte en lecture, compilez, créez et préparez l’instance **une seule fois hors du rappel audio**. Réutilisez-la pour les blocs successifs. Prévoyez un pointeur par canal dans l’ordre des ports. Un seul thread traite une instance à la fois. Vérifiez `ProcessResult::status`, les indicateurs de valeurs non finies et la place disponible pour les actions. Triez les événements de chaque liste. Un décalage égal à la longueur du bloc appartient au bloc suivant, à la trame zéro.

Utilisez `Library::finder()` pour résoudre les imports. Choisissez [Player](doc:live#publish) pour modifier le programme pendant la lecture ou [chargez un module natif](doc:modules#load) pour éviter la compilation dans l’hôte.
