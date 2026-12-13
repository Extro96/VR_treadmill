# Compte rendu — étape 2 : socle de build

Date : 23 novembre 2026. Responsable du lot : devops_engineer. État : **implémenté ; testé ; validation indépendante G6 réussie ; non flashé et non qualifié physiquement.**

## Réalisé

Le socle versionne le projet ESP-IDF minimal, les profils sans comportement, le test hôte C11, le formatage et les scripts locaux. L'application est inerte : aucun capteur, réseau, allocation applicative, secret ou flash n'a été ajouté. Le profil minimal ne sélectionne aucune dépendance PSRAM et n'expose aucune option PSRAM.

La compilation vise `esp32`, conformément au silicium ESP32-D0WD-V3 identifié sur COM3. Elle ne confirme ni carte, ni brochage, ni taille de flash, ni compatibilité physique.

## Entrées et commandes

- ESP-IDF `v5.4.4`, commit `296b6eab9445fd720e71aecab961e2d3fbca9944`, sous-modules clonés dans `work/tools/esp-idf`.
- Toolchain ESP `esp-14.2.0_20260121` (GCC 14.2.0), CMake 3.30.2, Ninja 1.12.1 : manifesté avec SHA-256 par `tools/tools.json` du SDK.
- Python SDK dédié 3.12.14 sous `work/idf-python-env`; les paquets résolus sont affichables par `tools/build/capture-versions.ps1`.
- Hôte llvm-mingw 20240619 / clang et clang-format 18.1.8 UCRT x86-64 sous `work/tools`.

```powershell
pwsh -File tools/build/build.ps1 host
pwsh -File tools/build/build.ps1 firmware
```

## Résultats observés

| Contrôle | Résultat |
| --- | --- |
| CMake hôte, clang 18.1.8 | Succès |
| CTest `bench_host_smoke` | `1/1` succès |
| clang-format 18.1.8 des trois fichiers C/H | Succès, rapporté par le propriétaire C |
| Build ESP32 minimal hors sandbox | Succès : `treadmill_vr_bench.bin` `0x216a0`, bootloader construit |
| Validation indépendante G6 | Succès, voir `etape-02-validation.md` |

Dans le runner sandboxé, Ninja ne peut pas créer `xtensa-esp32-elf-gcc.exe` : Windows retourne `Illegal System DLL Relocation`, et MSYS Git affiche `NtCreateDirectoryObject ... 0xC0000022`. Le même build avec les mêmes sources et outils, exécuté hors sandbox avec les variables staging explicitement fixées, réussit. Les commandes réelles et le cache réutilisable sont dans `docs/build.md`. Cette dépendance au runner ne constitue ni un essai matériel ni une justification pour modifier la sécurité.

## Secrets, retour arrière et limites

`firmware/profiles/wifi.local.defaults` est ignoré; son modèle versionné est vide. Les builds et outils sous `work/` sont régénérables et ignorés.

Retour arrière : retirer uniquement les fichiers de socle ajoutés et restaurer les modifications ciblées à `.gitignore` et `README.md`; ne pas faire de reset global ni supprimer les documents de l'étape 1 ou l'identification COM3.

## Addendum — application au dépôt original

Le manifeste approuvé a été appliqué au dépôt original le 23 novembre 2026. Les builds sortent sous `work/build-esp32` et `work/build-host`, tous deux ignorés. Depuis le dépôt original, le build ESP32 hors sandbox a réussi (`treadmill_vr_bench.bin` `0x216a0`), le test hôte CTest a réussi (`1/1`), le formatage a été contrôlé et Doorstop `--check-only` a réussi. La copie ciblée de rollback de `README.md` et `.gitignore` est dans le staging `work/apply-backup`; retirer les nouveaux fichiers du manifeste et restaurer ces deux copies revient au socle antérieur.
