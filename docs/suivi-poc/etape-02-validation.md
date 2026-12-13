# Revue indépendante — étape 2

Date : 23 novembre 2026. Responsable : `tester`. Conclusion : **PASS G6 du socle logiciel**.

## Contrôles exécutés

| Contrôle | Résultat |
| --- | --- |
| Versions observées | PASS : ESP-IDF `v5.4.4`, Python `3.12.14`, GCC Xtensa `14.2.0`, CMake `3.30.2`, Ninja `1.12.1`, Clang et clang-format `18.1.8`. |
| Build ESP32 propre | PASS : `pwsh -File tools/build/build.ps1 firmware -ToolsRoot "$PWD\work" -BuildDirectory "$PWD\work\validation-esp32-final"`, exécuté sans flash ; binaire `treadmill_vr_bench.bin` produit (136 864 octets). |
| C11 ESP32 | PASS : la commande de compilation de `bench_main.c` contient `-std=c11`. |
| Build et test hôte propres | PASS : Clang 18.1.8, CMake configure/build réussis, CTest `1/1` réussi dans `work/validation-host-g6-c11`. La commande effective contient `-std=c11 -Wall -Wextra -Werror -pedantic`. |
| Formatage | PASS : `clang-format --dry-run --Werror` sur les trois fichiers C/H du lot. |
| Mémoire et périmètre | PASS par inspection : aucun pilote capteur, réseau, PSRAM, tâche applicative ou allocation applicative n'est ajouté. Les allocations internes du SDK restent dans le périmètre D-09. |
| Secrets et artefacts | PASS par inspection : `wifi.local.defaults` est ignoré ; son exemple est vide. Les sorties sont sous `work/`, `firmware/build/` ou `tests/host/build/` ignorés. |

## Fichiers C validés

- `firmware/main/bench_main.c` — SHA-256 `3EFDC44253879C7447F02FF62AE72D6DAF306AEBD4D4B5EF56305E9C6061B590`
- `firmware/main/include/bench_main.h` — SHA-256 `829B901EBD58F0CDDCB54F4FA3D4D03D4A2D93867D7DA1EC0CC74A3702B40772`
- `tests/host/test_smoke.c` — SHA-256 `B29E4D392CFFFB7C2127096F0F1D9B7F004BB8B8A649D197CF2A01C10D172A25`

## Limites

Le build ESP32 ne constitue ni un flash ni un essai de carte, de capteur, de Wi-Fi, de mémoire réelle ou de PSRAM. Le test hôte ne couvre qu'un smoke test C11. Une tentative initiale sans le script a utilisé le CMake du PATH (`3.19.0-rc2`) et a échoué ; le script final préfixe explicitement les outils épinglés et la commande ci-dessus est la preuve retenue.

État : `implemented`, `tested` et `validated` pour le socle de l'étape 2. `ready_for_delivery` n'est pas revendiqué.

## Addendum — reproductibilité documentaire

Contrôle indépendant complémentaire : **PASS**. `docs/build.md` documente le bootstrap sans prétendre l'avoir rejoué depuis zéro, la vérification du commit, le cache réutilisable, le téléchargement et l'empreinte LLVM, ainsi que les limites d'intégrité hors ligne. `capture-versions.ps1` a été exécuté avec le cache SDK : commit `296b6eab9445fd720e71aecab961e2d3fbca9944`, Python, CMake, Ninja, GCC, Clang et clang-format concordent avec le profil.

Le verrou Python a été comparé à `python -m pip freeze` de cet environnement : correspondance complète. Aucun secret n'apparaît dans le modèle Wi-Fi ou la documentation contrôlée. Les trois empreintes C ci-dessus sont inchangées ; aucun build, flash ou essai matériel supplémentaire n'a été exécuté pour cet addendum.

## Addendum — artefacts générés après déploiement

Contrôle indépendant sur le dépôt original : **PASS**. `firmware/sdkconfig` et `firmware/sdkconfig.old` sont exclus explicitement, tandis que `sdkconfig.defaults` demeure la source versionnée. Un dépôt temporaire neuf utilisant la même règle confirme les deux exclusions avec `git check-ignore -v`. Les trois empreintes C validées restent inchangées. Aucun contenu de configuration générée n'a été inspecté.
