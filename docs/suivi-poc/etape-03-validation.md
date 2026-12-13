# Validation indépendante G6 — Étape 3

Le 24 novembre 2026, le cœur de rotation portable a obtenu **PASS — tested, validated** sur le périmètre logiciel de D-12. Le test indépendant Clang C11 a évalué **1 227 assertions dans 14 scénarios**. CTest a réussi **3 tests sur 3** et le même cœur a été compilé pour ESP32. Le contexte mesure **496 octets** dans les deux compilations, pour une réserve de **768 octets**.

La validation repose sur le [contrat D-12](../conception-detaillee/rotation-core-etape03.md), [F16 à F22](../conception-detaillee/firmware-capteur.md#6-calcul-de-rotation), le [profil synthétique D-10](../conception-detaillee/profil-initial.md#5-profil-temporel-initial-réaliste) et les critères [TST024](../../requirements/tst/TST024.yml) et [TST025](../../requirements/tst/TST025.yml). Les résultats ci-dessous ont été produits dans la copie de travail de l’étape 3. Le [test indépendant](../../tests/host/test_rotation_independent.c) utilise les interfaces publiques. Les deux injections au cumul signé modifient le champ public de position pour atteindre des limites impossibles à couvrir en temps raisonnable par une trace.

## Vérifications

| Risque | Résultat observé |
| --- | --- |
| Démarrage, profils invalides et appels incomplets | Temps initial nul accepté. Fenêtre de 1 et de 32 deltas acceptée, capacités hors bornes rejetées. Signe, ordre des seuils, intervalles et budget arithmétique contrôlés. Une initialisation refusée et une erreur d’API conservent la référence de l’instance. La sortie disponible est effacée en erreur d’API. Remise à zéro avec contexte nul exécutée. |
| Angle, déroulement et filtre | Passages de tour dans les deux sens, demi-tour exact rejeté depuis chaque extrémité et même angle pour deux montages opposés. À 20 000 µs la borne de delta accepte 820 comptes et en rejette 821. La borne de vitesse publiée rejette séparément la fenêtre d’un delta de 820 comptes. À 32 deltas, la première fenêtre, le remplacement du plus ancien delta et le rebouclage donnent respectivement 59 875, 61 523 et 61 798 mdeg/s. |
| Temps et admission | Durée I²C simulée de 2 000 µs acceptée et de 2 001 µs rejetée. Doublon, recul et intervalle maximal dépassé d’une microseconde rejetés après des dérivées valides. Âge STATUS à sa borne accepté. STATUS futur, périmé, absent ou aimant malsain rejetés. La qualité complémentaire ne conditionne pas l’admission. |
| Références numériques | Les fenêtres irrégulières donnent 43 643 et 63 717 mdeg/s aux centres 40 277 et 50 003 µs. Un décalage près de UINT64_MAX préserve les centres relatifs. Les deux instances entrelacées conservent leurs états propres. Les égalités à la demi-unité arrondissent l’angle à 2 813 mdeg, la vitesse à ±2 813 mdeg/s et la dérivée à ±1 407 mdeg/s². |
| Dérivée réelle, retenue et fraîcheur | Les centres irréguliers donnent −439 500 et +541 122 mdeg/s² aux centres 15 000 et 34 988 µs. Entre calculs, valeur et centre sont conservés et le drapeau de mise à jour est faux. La preuve qualifiée est encore valide à 54 688 µs d’âge et est retirée à 54 689 µs. Un trop grand intervalle de centres produit une erreur de temps malgré des intervalles d’acquisition admissibles. |
| Dépassements et récupération | Les deux bornes signées 64 bits sont atteintes exactement, puis chaque addition extérieure est rejetée. Dépassements de la borne numérique du profil et de l’accélération signée détectés. UBSan a exécuté toute la trace sans signalement. Après coupure, les dérivées sont absentes et le prochain échantillon repart en préparation sans delta à travers le défaut. |
| Phases et hystérésis | Rampes positives et négatives classées de façon identique. En rotation négative, l’accélération signée négative correspond à une hausse du module. Seuils d’entrée et de sortie vérifiés à l’égalité, ainsi que le maintien dans la bande intermédiaire. Un maintien sans preuve neuve ne termine pas la confirmation. Avec un délai de 36 000 µs, deux acquisitions séparées de 37 625 µs laissent la phase en préparation tant que leurs centres de preuve ne sont séparés que de 32 844 µs. |
| Repos, reprise et inversion | Le bruit et le seuil bas exact retardent l’arrêt. Une fois arrêté, le cœur publie la vitesse non nulle mesurée et sa dérivée datée. Au seuil haut exact, la reprise recommence l’historique. Un changement de signe sous ce seuil ne déclenche pas d’inversion. En inversion, deux vitesses qualifiées dans le même sens sont nécessaires au calcul de la nouvelle dérivée. Une nouvelle bascule relance la qualification. |

Les valeurs de référence proviennent des rapports rationnels de F19 à F21 sur les bornes de la trace, avec arrondi à la demi-unité en s’éloignant de zéro et centres arrondis vers le bas. Par exemple, 40 comptes en 80 555 µs donnent 43 643 mdeg/s, avec un centre à 40 277 µs. Pour la seconde accélération irrégulière, la variation de 10 810 mdeg/s divisée par 19 977 µs donne 541 122 mdeg/s². Aucune circonférence n’intervient dans le calcul.

## Reproduction

Depuis la racine de la copie de travail, avec le cache hôte de l’étape 2 et l’ESP-IDF local déclaré dans le [guide de build](../build.md) :

~~~powershell
$cache = 'C:/Users/{utilisateur}/Documents/Codex/work/treadmill-etape02/work'
$llvm = "$cache/tools/llvm-mingw-20240619-ucrt-x86_64/bin"
$includes = @('-Ifirmware/components/bench_types/include', '-Ifirmware/components/rotation_core/include')
$sources = @('firmware/components/rotation_core/rotation_core.c', 'tests/host/test_rotation_independent.c')
& "$llvm/clang.exe" -std=c11 -Wall -Wextra -Werror -pedantic @includes @sources -o work/g6-rotation-direct.exe
& ./work/g6-rotation-direct.exe
& "$llvm/clang.exe" -std=c11 -Wall -Wextra -Werror -pedantic -fsanitize=undefined -fno-sanitize-recover=all @includes @sources -o work/g6-rotation-ubsan.exe
& ./work/g6-rotation-ubsan.exe
& ./tools/build/build.ps1 host -ToolsRoot $cache -BuildDirectory "$PWD/work/g6-host"
& ./tools/build/build.ps1 firmware -BuildDirectory "$PWD/work/g6-esp32"
$files = Get-ChildItem -Recurse -File -Path firmware/main,firmware/components,tests/host -Include *.c,*.h
& "$llvm/clang-format.exe" --dry-run --Werror $files.FullName
~~~

| Contrôle | Résultat |
| --- | --- |
| Hôte | Clang et clang-format 18.1.8, CMake 3.30.2, Ninja 1.12.1. Test direct et UBSan réussis. CTest composant, indépendant et contrôle de fumée réussis. |
| ESP32 | ESP-IDF v6.1.1 au commit `051e4c4eb20346e043cdd47bc388fde75ff8af63`, GCC 15.2.0 `esp-15.2.0_20251204`, Python 3.11.15, CMake 4.0.3, Ninja 1.12.1. Firmware `0x1e940` octets et chargeur `0x6500` octets. Le compilateur Xtensa s’exécute hors bac à sable pour éviter l’erreur Windows de relocalisation de DLL. |
| Compilations et taille | L’option effective du cœur est `-std=c11` avec `-Wall -Wextra -Werror -pedantic` sur les deux builds. Aucun avertissement du cœur. La configuration SDK initiale a émis des notices de dépréciation Kconfig. Le DWARF de l’objet Xtensa donne `DW_AT_byte_size = 496` pour `rotation_context`. |
| Dépendances et règles C | Les en-têtes du cœur n’importent que les types du banc et des en-têtes standard. Les seuls symboles externes du cœur sont `memcpy` et `memset`, auxquels la cible ajoute deux routines de division entière du compilateur. Le contrôle clang-format standard et la ligne vide finale exigée passent sur les nouveaux C/H. |
| Doorstop | `tools/docs/build.py --check-only` sous l’environnement existant de Doorstop 3.2 a réussi. Les 94 fichiers normatifs de `requirements/` ont conservé leurs empreintes SHA-256 de référence dans la copie et dans le dossier d’origine. |

Le cœur et le test indépendant contrôlés ont respectivement les empreintes SHA-256 `E30456D08D28AD0797D7F067457A5825D6F949E633CFF20F53FBAF58170C8823` et `D86733CBB4E56853A6C4C826F3EB37824719EC0EB72709FCC9BC90C2BD374C3A`.

## Historique des écarts

- Le premier scénario de fraîcheur attendait une accélération qualifiée avec un âge maximal de 39 063 µs. La première preuve était datée à 23 437 µs et la seconde arrivait à 78 125 µs, après expiration du premier candidat à 54 688 µs d’âge. Le scénario a été corrigé pour confirmer la phase puis éprouver l’âge exact et son dépassement d’une microseconde. Les critères de confirmation et de fraîcheur ont été conservés.
- Le contrôle final a relevé que le formatage supprimait la ligne vide finale exigée par les règles C. Le maître a autorisé le réglage `KeepEmptyLinesAtEOF` et son application aux nouveaux fichiers C/H. Le déplacement des commentaires des macros de fixture a ensuite cassé leur continuation de ligne et la compilation l’a détecté. Les deux macros ont été rétablies, puis le test ciblé, UBSan, CTest et le formatage ont réussi sur leurs empreintes finales.

## Portée restante

**SWR030/TST024** a reçu sa preuve logicielle sur traces synthétiques. Pour **SWR031/TST025**, les classifications de l’estimateur et les transitions observables sur trace sont couvertes. Le premier épisode d’inversion du scénario commence à 46 875 µs et se termine à 93 750 µs. Deux polls simulés aux dates 0 et 100 000 µs pourraient le manquer. Le comptage F04, son ordre d’événements et sa saturation relèvent de l’étape 5. Les statuts historiques Doorstop ont été conservés.

L’application ESP32 de l’étape 3 garde son point d’entrée inerte. Les mesures sur carte, le temps réel d’acquisition I²C et les paramètres mécaniques restent à qualifier. Les essais physiques devront confirmer le sens de montage, la cadence et la gigue admissibles, la vitesse et le déplacement maximaux entre lectures, le slack, les fenêtres et durées de dérivée, les seuils et délais de repos et de phase ainsi que la fraîcheur du diagnostic magnétique. Un tour complet entre deux lectures peut être aliasé malgré les contrôles du cœur.

Le retour arrière du lot retire les deux composants, leurs raccordements de build et leurs tests, avec les modifications documentaires propres à l’étape 3. Aucune migration de données n’est requise.

