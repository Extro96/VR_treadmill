# Étape 3 — intégration de build et contrôles locaux

Le projet ESP32 compile `rotation_core` avec `bench_types` comme dépendance publique. `bench_types` fournit les types communs sous forme d’en-tête. Le projet hôte compile le même fichier `rotation_core.c` et enregistre les tests dans CTest. Le point d’entrée du firmware reste celui de l’étape 2. L’appel à ce cœur appartient à l’intégration d’acquisition de l’étape 5.

## Outils et reproductibilité

Le [guide de build](../build.md) donne les commandes à partir d’une session PowerShell sans profil. L’outillage SDK observé est ESP-IDF `v6.1.1` au commit `051e4c4eb20346e043cdd47bc388fde75ff8af63`, GCC Xtensa `15.2.0` (`esp-15.2.0_20251204`), CMake `4.0.3`, Ninja `1.12.1` et Python `3.11.15`. Les 64 versions de paquets du venv actif correspondent au relevé `requirements-sdk-py311.lock`. CMake `3.30.2`, Ninja `1.12.1`, Clang et clang-format `18.1.8` proviennent du cache hôte de l’étape 2.

Le SDK est sélectionné par son manifeste, sans activation du profil EIM. Le build ESP32 démarre avec un répertoire neuf et un `sdkconfig` généré à partir de `firmware/sdkconfig.defaults`. Les répertoires du build, caches et binaires restent locaux. Sur le runner restreint, Git ne peut pas ouvrir le SDK local. Le contrôle des versions et le build cible utilisent une exécution Windows autorisée en dehors de ce runner.

## Compilation ESP32 en staging

`tools/build/build.ps1 firmware -BuildDirectory "$PWD/work/g5-esp32"` a réussi avec l’archive `librotation_core.a`, le binaire d’application de 125 248 octets et l’amorceur de 25 856 octets. La base des commandes de compilation confirme `-std=c11` comme dernière option de standard pour le cœur, avec `-Wall -Wextra -Werror -pedantic`. Les messages de dépréciation Kconfig proviennent du SDK 6.1.1. Le formatage clang-format 18.1.8 a réussi sur les huit fichiers C/H du banc et des tests. `.clang-format` conserve la ligne vide finale requise, vérifiée dans les cinq C/H ajoutés. Le DWARF de l’objet Xtensa mesure le contexte `rotation_context` à 496 octets, comme sur hôte, pour une réserve de 768 octets.

## Compilation et tests hôtes en staging

`tools/build/build.ps1 host -ToolsRoot $host_cache -BuildDirectory "$PWD/work/g5-host"` a compilé les fichiers gelés avec Clang 18.1.8, C11 strict et `-Wall -Wextra -Werror -pedantic`. CTest a réussi les trois tests `bench_host_smoke`, `rotation_core_component` et `rotation_core_independent`. Ce relevé décrit le contrôle d’intégration G5. Le verdict G6 figure dans le [rapport indépendant](etape-03-validation.md).

## Traçabilité et retour arrière

Le contrôle Doorstop `tools/docs/build.py --check-only` a réussi dans le staging. Les 94 fichiers de `requirements/` et `firmware/sdkconfig.defaults` ont les mêmes SHA-256 que la référence de l’étape 2.

Le manifeste d’application fixe les SHA-256 des fichiers du lot et vérifie la référence dans le dépôt original. Le retour arrière restaure les fichiers préexistants depuis la copie SHA-256 de l’application et retire les seuls fichiers introduits dans le manifeste. Les sources et preuves de l’étape 2, son relevé Python 3.12 et les exigences conservent leur historique. Le changement de SDK prend effet pour les futurs builds. Les limites physiques et paramètres à mesurer sont décrits dans le [contrat détaillé](../conception-detaillee/rotation-core-etape03.md).

## Contrôles après application au dépôt original

Le 24 novembre 2026, les 21 fichiers du manifeste ont été appliqués après vérification des SHA-256 de la copie de travail et des originaux. Le répertoire de sauvegarde de l’application, `work/apply-backup-20261124-193106-731` dans le staging de l’étape 3, contient les huit fichiers d’origine. Ses manifestes identifient aussi les treize ajouts à retirer pour restaurer le socle de l’étape 2.

Depuis `Treadmill_VR`, les commandes du guide en PowerShell sans profil ont réussi dans les nouveaux répertoires `work/etape03-postcopy-host` et `work/etape03-postcopy-esp32`. CTest a réussi les trois tests. La compilation ESP-IDF 6.1.1 a produit une application de 125 248 octets et un amorceur de 25 856 octets. Les deux SHA-256 correspondent aux artefacts du staging.

- Application `14339F6EB3D8CD8BD3F2394151025FE97B10ECF67F6CF896FF23EC18A76CF133`
- Amorceur `D077F8F83258AD7F6BEC816663CBF8C6BB0FFAEA2235B3E03DFA1B550D0B6747`

Le formatage des huit fichiers C/H et le contrôle Doorstop `tools/docs/build.py --check-only` ont réussi depuis le dépôt original. Les 94 fichiers normatifs correspondent à la référence SHA-256 de l’étape 2. Aucun binaire n’a été flashé. Le comportement sur banc et les réglages physiques restent à vérifier.
