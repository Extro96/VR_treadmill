# Compte rendu de l’étape 3

24 novembre 2026. Lot G5 du cœur de rotation. États du lot `implemented` et `tested`. Les résultats des autres lots figurent dans les comptes rendus dédiés. [Build](etape-03-build.md), [validation indépendante](etape-03-validation.md)

## Périmètre réalisé

- [bench_types.h](../../firmware/components/bench_types/include/bench_types.h) fixe les types du profil, de la mesure et du diagnostic, les résultats et les codes du cœur.
- [rotation_core.h](../../firmware/components/rotation_core/include/rotation_core.h) expose F16–F18 et le stockage typé fourni par l’acquisition.
- [rotation_core.c](../../firmware/components/rotation_core/rotation_core.c) réalise l’admission, le déroulement signé, la vitesse sur temps réels, les deux dérivées datées, le rebasage et la qualification des phases.
- [test_rotation_component.c](../../tests/host/test_rotation_component.c) vérifie les résultats sur traces synthétiques et aux frontières temporelles et numériques.

Les codes C de phase suivent l’ordre `WARMUP`, `STOPPED`, `STEADY`, `ACCELERATING`, `DECELERATING`, `REVERSING`, `INVALID`, de 0 à 6. Le cœur émet une phase par mesure. F04 conserve la propriété des compteurs saturants et de l’intégration de l’acquisition à l’étape 5. [Contrat F16–F22 et D-12](../conception-detaillee/rotation-core-etape03.md)

## Hypothèses d’exécution

- L’acquisition possède seule la mutation du contexte et de la sortie. L’appelant fournit un contexte typé aligné selon l’ABI et une configuration constante qui dure toute la session. Les entrées de chaque appel et la sortie occupent des objets distincts.
- Le cœur travaille en contexte de tâche. Les tableaux du contexte ont une capacité fixe, le parcours de vitesse traite au plus 32 deltas et les réinitialisations ont une taille fixe. Le cœur n’alloue aucune mémoire, ne prend aucun verrou et ne manipule ni périphérique ni ISR.
- Le capteur livre un angle déjà décodé sur 12 bits et le port lui associe une date monotone de fin de lecture en microsecondes sur `uint64_t`. Le cœur opère sur les valeurs entières alignées selon l’ABI. Les octets du bus et les structures sérialisées relèvent de leurs ports respectifs.
- La continuité suppose que le déplacement réel entre lectures respecte le domaine mécanique. La borne quantifiée inclusive est arrondie vers le haut avec un slack initial nul. Un déplacement d’un tour entier entre lectures peut rester invisible après repliement.
- Les taux signé et en module utilisent les mêmes dates centrales. Une estimation retenue garde sa valeur et sa date. La phase `STOPPED` ignore la preuve de mouvement et conserve l’accélération observable. Une reprise ancre la dérivée avec la vitesse courante. Après inversion, deux vitesses qualifiées du même sens sont requises. L’intervalle maximal de la référence est inclusif. Un arrêt confirmé pendant l’inversion crée un nouveau segment de dérivation.

## Vérifications réalisées

| Contrôle | Observation |
| --- | --- |
| Clang et clang-format 18.1.8 | Formatage des quatre fichiers C/H avec la configuration versionnée. Compilation hôte C11 et exécution des tests du composant réussies. |
| Avertissements et analyse | Clang hôte et GCC Xtensa 15.2.0 avec `-Wall -Wextra -Werror -pedantic -Wconversion -Wsign-conversion -Wshadow -Wvla -Wstrict-prototypes`. Aucun diagnostic. Analyse statique Clang réussie. En-tête public compilé en C++11. |
| Mémoire du cœur | `sizeof(rotation_context_t)` vaut 496 octets sous UCRT x86-64 et Xtensa ESP32. Marge de 272 octets sur la réserve de 768, vérifiée par assertion statique. |
| Objet Xtensa isolé | DWARF `DW_AT_byte_size` à 496. Références externes `__divdi3`, `__moddi3`, `memcpy` et `memset`. `-fstack-usage` reporte des cadres statiques de 32 octets pour F16/F17 et 80 octets pour F18 avec `-Og`. Le pic global de pile de l’acquisition reste à mesurer. |
| Compilation ESP32 observée | ESP-IDF v6.1.1, commit `051e4c4eb20346e043cdd47bc388fde75ff8af63`, Python 3.11.15, CMake 4.0.3, Ninja 1.12.1. Le journal confirme la compilation de `rotation_core.c`, la création de `librotation_core.a` et l’image de l’application minimale à `0x1e940` octets. |

Commandes exécutées depuis le staging, avec les répertoires d’outils consignés dans le compte rendu de build.

~~~powershell
$src = 'firmware/components/rotation_core/rotation_core.c'
$header = 'firmware/components/rotation_core/include/rotation_core.h'
$types = 'firmware/components/bench_types/include/bench_types.h'
$test = 'tests/host/test_rotation_component.c'
$includes = @('-Ifirmware/components/rotation_core/include', '-Ifirmware/components/bench_types/include')
$warnings = @('-Wall', '-Wextra', '-Werror', '-pedantic', '-Wconversion', '-Wsign-conversion',
    '-Wshadow', '-Wvla', '-Wstrict-prototypes')
& "$llvm/clang-format.exe" --dry-run --Werror $src $header $types $test
& "$llvm/clang.exe" -std=c11 @warnings @includes $src $test -o work/core-g5/rotation-component.exe
& work/core-g5/rotation-component.exe
& "$llvm/clang.exe" --analyze -std=c11 -Wall -Wextra -Werror -pedantic @includes $src -o work/core-g5/rotation-core.plist
& "$llvm/clang++.exe" -std=c++11 -Wall -Wextra -Werror -pedantic -x c++ -fsyntax-only @includes $header
& "$xtensa/xtensa-esp32-elf-gcc.exe" -std=c11 @warnings -Og -g -fstack-usage @includes -c $src -o work/core-g5/rotation-xtensa.o
& "$xtensa/xtensa-esp32-elf-objdump.exe" --dwarf=info work/core-g5/rotation-xtensa.o
& "$xtensa/xtensa-esp32-elf-nm.exe" -u work/core-g5/rotation-xtensa.o
~~~

Les outils Xtensa ont été exécutés hors du runner restreint après l’erreur Windows de repositionnement des DLL. Le formatage versionné conserve la ligne vide finale exigée par les règles C. Les sorties générées restent sous `work/`.

## Traçabilité et risques résiduels

| Exigence | Résultat du lot |
| --- | --- |
| SWR030 / TST024 | Tests des dérivées entières sur temps réels, tours franchis dans les deux sens, demi-tour ambigu, fenêtre pleine et rebouclage, centres et arrondi, rejet puis rebasage. Essais synthétiques à 100 Hz et à intervalles irréguliers. |
| SWR031 / TST025 | Partie estimateur testée sur repos et reprise, accélération et décélération, inversion, preuves fraîches, âge maximal inclusif et dépassement d’une microseconde. Compteurs, transitoires entre polls et saturation relèvent de F04 à l’étape 5 et des essais d’intégration. |

Le build cible compile le composant et le point d’entrée reste inerte. L’intégration doit mesurer le temps de calcul, la pile de l’acquisition et les intervalles réels sous charge. Le banc physique devra établir le sens de montage, la vitesse mécanique limite et le déplacement maximal sur l’intervalle mesuré. Des traces au repos, des rotations dans les deux sens à des vitesses de référence, des accélérations et décélérations servent à caractériser le bruit, le retard du filtre et les seuils de confirmation. Le profil D-10 sert de point de départ.

## Retour arrière

Retirer les quatre fichiers C/H et de test ci-dessus et leurs raccordements CMake avec le propriétaire du build. Ce retour arrière ne requiert aucune migration de données. Les adaptations du SDK et de l’outillage suivent le retour arrière du lot de build.

