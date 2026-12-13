# Build et restauration de l’étape 5

Lot L2, contrôles locaux dans la copie de travail de l’étape 5. Les rapports du [lot embarqué et du test indépendant](etape-05.md) déterminent les autres états de livraison.

## Reproduire les builds

Depuis la racine de la copie de travail, utiliser PowerShell sans profil et le cache hôte existant. Le script contrôle ESP-IDF `v6.1.1` au commit `051e4c4eb20346e043cdd47bc388fde75ff8af63`, GCC Xtensa 15.2.0 (`esp-15.2.0_20251204`), CMake 4.0.3, Ninja 1.12.1 et Python 3.11.15. Le cache hôte fournit Clang et clang-format 18.1.8, CMake 3.30.2 et Ninja 1.12.1. Le build ne télécharge ni ne publie d’artefact.

```powershell
$host_cache = 'C:/Users/{utilisateur}/Documents/Codex/work/treadmill-etape02/work'
pwsh -NoProfile -File tools/build/build.ps1 host -ToolsRoot $host_cache -BuildDirectory "$PWD/work/g5-component-host"
pwsh -NoProfile -File tools/build/build.ps1 firmware -BuildDirectory "$PWD/work/build-esp32-idf611"
pwsh -NoProfile -File tools/build/build.ps1 firmware -Profile sensor-diag -BuildDirectory "$PWD/work/build-esp32-sensor-diag"
pwsh -NoProfile -File tools/build/build.ps1 firmware -Profile bench_real -BuildDirectory "$PWD/work/build-esp32-bench_real"
pwsh -NoProfile -File tools/build/build.ps1 firmware -Profile bench_simulated -BuildDirectory "$PWD/work/build-esp32-bench_simulated"
```

Chaque répertoire possède son propre `sdkconfig`. Le choix Kconfig sélectionne une seule application. `default` garde le point d’entrée inerte et `sensor-diag` le diagnostic AS5600. Les deux profils d’acquisition ajoutent VFS UART0 à 115 200 bauds, tick à 1 000 Hz et flash de 4 Mio. Le script exige aussi deux cœurs pour ces deux profils et refuse un `sdkconfig` incompatible. `firmware/sdkconfig.defaults` a gardé son empreinte de l’étape 4.

La première compilation réelle a détecté `#include_next` dans le wrapper atomique du SDK. La première compilation simulée après ce correctif a détecté un attribut C23 dans l’en-tête SoC de l’horloge. CMake classe les deux répertoires concernés du SDK en inclusions système dans les composants concernés. Les options C11 et `-Wall -Wextra -Werror -pedantic` restent actives sur les sources du projet. Les compilations incrémentales après ces corrections ont réussi. Git/MSYS et les exécutables Xtensa ne démarrent pas dans le sandbox Windows à cause d’une erreur de repositionnement de DLL. Les builds et les lectures de binaires ont utilisé l’exécution locale autorisée hors sandbox avec les mêmes outils.

La revue indépendante a détecté le réglage CRLF de la sortie UART. Une trame SDF1 de 64 octets aurait occupé 65 octets sur la ligne. Aucune lecture COM3 ni écriture n’avait commencé. Les deux profils d’acquisition sélectionnent désormais `CONFIG_LIBC_STDOUT_LINE_ENDING_LF=y`. La branche liée `esp_stdio_register` utilise le VFS UART et son mode TX initial issu de cette configuration. Le chemin d’installation de pilote qui impose CRLF dans `stdio_port.c` n’est pas lié. Les `sdkconfig` de build des deux profils ont été régénérés et conservés avant modification locale sous `sdkconfig.pre-lf`.

## Contrôles préparatoires

- Doorstop 3.2 `tools/docs/build.py --check-only` a réussi. Le lanceur historique du venv documentaire pointait vers une version du runtime Codex absente. Python de base 3.11.15 avec `PYTHONPATH` pointant vers les paquets du venv documentaire existant a permis le contrôle. Les 94 fichiers d’exigences correspondent avant et après à `baseline.json` (`55994E2F14A58A74FFACC7F10A9915922A660996C5E4B47CD8B2175A93B6184E`).
- Le script PowerShell est syntaxiquement valide et refuse une configuration `bench_real` à un seul cœur avant d’appeler le SDK. Le plan de secteurs vérifie sur l’image Obs2 phasée les tailles arrondies de 28 672, 4 096 et 167 936 octets aux adresses `0x1000`, `0x8000` et `0x10000`. Un jeu de données synthétique confirme l’arrondi, la compatibilité du mode historique et le refus d’une table de partitions qui dépasserait son secteur.
- Les sources épinglées `esp_hw_support/hw_random.c` et `include/esp_random.h` décrivent le registre RNG matériel et la temporisation interne des lectures. `bootloader_support/src/bootloader_utility.c` désactive la source d’entropie additionnelle de démarrage avant l’application. Sans radio ni source d’entropie additionnelle activée, les deux appels prévus par D-14 produisent un jeton de session au mieux, sans garantie d’unicité ni de sécurité cryptographique.
- `esp_stdio/stdio_vfs.c` et `esp_driver_uart/src/uart_vfs.c` montrent le verrou de console, le verrou récursif UART par écriture et l’attente de place dans le FIFO TX. `O_NONBLOCK` concerne la lecture sur ce chemin. Les limites applicatives sont un enregistrement de 767 octets, des trames de 64 octets, une émission au plus par seconde et l’abandon de l’enregistrement en cas d’écriture courte ou d’erreur signalée. Le SDK ne fournit ici aucun délai dur ni abandon d’une écriture déjà bloquée. La tâche d’acquisition n’émet pas les trames, mais les journaux d’erreur du SDK I²C peuvent partager la console.
- L’inventaire SDK inclut le démarrage FreeRTOS, les entrées VFS et les verrous de console. Le profil réel utilise aussi les objets internes du pilote I²C synchrone (bus, périphérique, interruption, sémaphores et file d’événements, profondeur de transactions asynchrones nulle). La tâche `main` du SDK a une création dynamique suivie d’un `assert` et l’enregistrement VFS UART passe par `ESP_ERROR_CHECK`. Ces points peuvent échouer avant que l’application puisse traiter une erreur. Les mesures de mémoire libre ou de bloc contigu restent des observations globales de mémoire interne et n’imposent aucun quota par composant SDK.

## Contrôles hôte et binaires

La suite finale hôte a réussi 9 tests sur 9 avec `tools/build/build.ps1 host`. Le journal est `work/g5-host-final.log`. Le contrôle clang-format 18.1.8 et la vérification de la dernière ligne vide passent pour les 13 fichiers C et en-têtes modifiés. Le codec SDF1 historique a gardé les mêmes empreintes que l’étape 4. Le contrôle exploratoire sur tout l’arbre a retrouvé ses écarts de formatage préexistants, laissés hors du lot.

Les quatre builds ESP32 ont réussi sans avertissement de compilation dans les journaux finaux. `bench_real` lie le port AS5600 et le pilote I²C, `bench_simulated` lie le port simulé sans code I²C physique. Le point d’entrée de `default` retourne directement et celui de `sensor-diag` appelle `bench_sensor_diag_start`. Les deux images d’acquisition ont `CONFIG_SPIRAM` désactivé et ne lient aucun symbole d’initialisation PSRAM, Wi-Fi, Bluetooth, Ethernet ou TCP/IP. `esp_psram` apparaît dans le graphe du SDK sans code PSRAM utilisé dans ces images. Le `sdkconfig` résolu active LF et désactive CRLF et CR dans les deux profils d’acquisition. Les données ELF de `s_context[0]` confirment `tx_mode = 2`, la valeur de `ESP_LINE_ENDINGS_LF`, à l’offset ABI 20.

| Profil | Application `.bin` (octets) | DRAM globale (octets) | IRAM globale (octets) | SHA-256 de l’application |
| --- | ---: | ---: | ---: | --- |
| `default` | 125 248 | 12 906 | 42 279 | `BF6353B7A4CA9338725B06B348A9164A374FEFE20A75AAF77BC94B4EF2BC93ED` |
| `sensor-diag` | 166 256 | 19 266 | 46 431 | `80B3264579566FA4B95574F819FC383EF5A3B58216BB42E73359436356B1F910` |
| `bench_real` initial | 174 224 | 24 498 | 46 695 | `BC0A52ABFB95D554A63F6B2E38DCF1C39E3BB022D2EF4A7084CDC45EC158EA4D` |
| `bench_real` D-15 | 174 304 | 24 530 | 46 695 | `9AB7D771976CE6FF4083D09A919F1875FCDA80AD09118B1EDEEE08E116F3AAD8` |
| `bench_simulated` | 150 288 | 24 346 | 44 507 | `6BFFCCFCF92A0C1F8E0E23DF0DD7E4F970C3913B1AB04704EB28B7E76ACC62EE` |

Les cartes `treadmill_vr_bench.map` ont été analysées avec `python -m esp_idf_size --format text`. Les valeurs DRAM et IRAM globales comprennent le SDK. Les symboles ELF attribuent 10 676 octets de DRAM propre à l’image réelle initiale, 10 696 au candidat réel D-15 et 10 720 à l’image simulée. Le reste de la DRAM globale couvre les autres objets et l’alignement de la carte, hors allocations SDK dynamiques. Les trois totaux applicatifs restent sous 20 Kio.

| Objet propre statique | Réel (octets) | Simulé (octets) |
| --- | ---: | ---: |
| Piles acquisition et service | 2 × 4 096 | 2 × 4 096 |
| TCB acquisition et service | 2 × 100 | 2 × 100 |
| Contexte d’application, deux vues incluses | 1 120 | 1 120 |
| Console et vue de service | 1 112 | 1 112 |
| Contrôleur des tâches | 40 | 40 |
| Backend capteur | 12 | 56 |
| Adaptateur D-15 (callback et table statiques) | 20 sur le candidat | 0 |
| Profil immuable, en flash | 80 | 80 |

DWARF donne 168 octets par vue, trois vues déjà comprises dans les totaux. Le contexte console comprend l’enregistrement de 767 octets, la trame de 64 octets et 20 octets de travail pour les chiffres. Ces réserves remplacent l’enveloppe console initiale de 192 octets selon D-14. Les adresses initiales du mot de verrou sont `0x3ffb5e14` et `0x3ffb5d94`, alignées sur quatre octets, à l’offset 1 100 de leurs contextes d’application.

`nm -S --defined-only`, `nm -u` et `objdump -d --disassemble=<symbole>` documentent `app_main`, `bench_init`, `prv_try_claim`, `bench_snapshot_publish` et `bench_snapshot_copy`. Le format ELF est `elf32-xtensa-le`. Les deux chemins de snapshot appellent chacun une fois `prv_try_claim`. Ce dernier exécute `WSR.SCOMPARE1` puis une seule instruction `S32C1I`, avec retour direct sans boucle ni appel. L’instruction assure l’ordre acquire du succès. La libération est un store précédé de `MEMW`. L’archive snapshot ne référence que `memcpy` et `memset`. Les assertions de compilation couvrent l’alignement et le caractère sans verrou du mot de 32 bits. `bench_init` vérifie `atomic_is_lock_free` sur le mot concret, vérification résolue à la compilation pour ce mot naturellement aligné. Deux appels consécutifs à `esp_random` précèdent les deux appels `xTaskCreateStaticPinnedToCore`. [ISA Xtensa, § 4.3.13.5](https://www.cadence.com/content/dam/cadence-www/global/en_US/documents/tools/silicon-solutions/compute-ip/isa-summary.pdf)

Les extraits finaux pour les deux profils d’acquisition sont sous `work/g5-l2-evidence-lf`. Les preuves des deux profils historiques sont sous `work/g5-l2-evidence`. Ces répertoires restent des sorties locales de vérification.

## Préparer le retour arrière cible

La référence de restauration est **Obs2 phasé**, application de 166 256 octets, SHA-256 `4E8BC0E0F6C7DFA1D519A61D3AF4C362A83DFED35E0796ED0FCB4B261BCA90F9`. Le préfixe de cette taille dans la sauvegarde privée `post-phase/after-0x10000.bin` donne la même empreinte. Les trois plages historiques couvrent 49 secteurs. Les fichiers privés de l’étape 4, dont la sauvegarde complète, restent dans son espace de travail privé.

Après autorisation du maître, contrôler COM3 selon la [procédure matérielle de l’étape 4](etape-04-materiel.md). Exiger le même ESP32-D0WD-V3 révision 3.1 et MAC connu, une flash JEDEC `68:4016` de 4 Mio à 3,3 V, `FLASH_CRYPT_CNT=0`, `ABS_DONE_0=ABS_DONE_1=False` et le téléchargement UART ouvert. Avant toute écriture, comparer les trois plages historiques lues sur la carte à la sauvegarde `post-phase`. Les deux builds et l’Obs2 phasé ont les mêmes empreintes de chargeur et de table de partitions. L’écriture prévue porte donc sur l’application à `0x10000`. Calculer l’union des plages applicatives des deux images avant la première écriture.

```powershell
$py = 'C:/Espressif/tools/python/v6.1.1/venv/Scripts/python.exe'
& $py tools/build/prepare-sensor-rollback.py work/build-esp32-bench_simulated --plan-only
& $py tools/build/prepare-sensor-rollback.py work/build-esp32-bench_real --plan-only
```

Le mode `--plan-only` lit les images locales et leurs métadonnées de flash. Conserver les SHA-256 des images et des arguments sur la session. Sauvegarder les secteurs actuellement présents pour toute extension au-delà des plages historiques, puis vérifier les nouvelles plages par une seconde lecture. Conserver la sauvegarde avec ses tailles et SHA-256 dans un dossier privé neuf sous `work/`. En cas de différence d’identité, d’empreinte historique ou de configuration de sécurité, interrompre la préparation.

La plage app simulée arrondie occupe 151 552 octets. La plage app réelle arrondie occupe 176 128 octets. L’union à lire avant l’essai commence à `0x10000` et se termine à `0x3b000` exclu. Elle inclut deux secteurs supplémentaires par rapport à la plage app historique. Relire séparément les 8 192 octets à partir de `0x39000` pour vérifier cette extension.

Après vérification de l’écriture autorisée, reprendre le parseur SDF1 de l’étape 4 et utiliser au plus dix secondes de capture par profil. Conserver la trace brute et les compteurs de décodage, identifier `source=simulated` puis `source=real` et distinguer mesures observées, durée de capture et essais hors cible. Utiliser un nom de capture propre à chaque profil dans le répertoire privé `$private`.

```powershell
$raw_trace = Join-Path $private 'bench_simulated.uart.bin'
& $py tools/build/sensor-serial.py capture --port COM3 --seconds 9 $raw_trace
& $py tools/build/sensor-serial.py decode $raw_trace
```

Pour restaurer, réutiliser les tranches vérifiées de cette sauvegarde et les options `--flash-mode keep --flash-freq keep --flash-size keep`. Relire et comparer le contenu des plages restaurées, puis vérifier le redémarrage d’Obs2 phasé. En cas d’écriture interrompue, restaurer toute plage affectée dont le contenu reste incertain. Les écritures sont limitées aux secteurs d’image préparés. Aucun effacement global, changement d’eFuse ni accès aux secteurs NVS n’est nécessaire.

Le retour arrière des sources restaure les seuls fichiers modifiés de chaque lot et retire ses ajouts à partir de la référence `work/rollback-etape04-sources` et du manifeste de promotion final.

## Contrôles sur COM3

Le préflight a confirmé la carte et les indicateurs de sécurité attendus. Les secteurs du chargeur et de la table de partitions ont correspondu à `post-phase`. La sauvegarde physique privée `work/g6-etape05-hardware-private/before-0x10000.bin` couvre les 176 128 octets de la plage app, y compris les 8 192 octets relus séparément. Son SHA-256 est `C031CB26C5F511B30EBE6FE4202187312672603D8008FBDAA9CD786D435DAC26`. Le manifeste `rollback.json` a été établi avant la première écriture.

L’image simulée LF a été écrite à `0x10000` et son empreinte a correspondu à la relecture. Le suffixe hors de sa plage est resté identique. La capture de neuf secondes a produit neuf enregistrements `source=simulated`, 116 trames complètes de 64 octets au maximum avec LF, sans séquence manquante. Les validations du brut, de STATUS et de l’aimant étaient actives dans ces neuf enregistrements.

Après l’essai simulé, la restauration a réécrit les secteurs applicatifs de la plage simulée. La relecture des 176 128 octets a reproduit exactement l’empreinte de la sauvegarde initiale, y compris le remplissage historique et les deux secteurs supplémentaires. Le premier contrôle local de la trace a échoué parce qu’il attendait un champ `phase=` dans l’ancien format de sortie. Ce champ est absent des neuf enregistrements de référence `post-phase/decoded.txt`. La comparaison des deux enregistrements du redémarrage avec l’archive a confirmé la même suite ordonnée de 45 champs, le préfixe `SENSOR bus=1` et l’absence de séquence manquante. Le contrôle corrigé a réutilisé la capture initiale. Les résultats sont conservés dans `restore-offline-check.json` et l’ancien garde dans `run-hardware.pre-legacy-check.ps1`, sous le répertoire privé de session.

## Candidat réel D-15

L’image réelle LF initiale a échoué lors du premier essai et du rejeu de neuf secondes. Chacune de ces captures se termine avec 129 erreurs bus, 11 erreurs de diagnostic et 39 échéances manquées. Les observations A/B instrumentées montrent un écart de durée selon la phase, avec zéro erreur dans les deux variantes. La cause des erreurs de l’image initiale reste indéterminée. [Validation indépendante](etape-05-validation.md)

Une fois les sources de la sonde restaurées selon leurs SHA-256, le lot D-15 a modifié l’adaptateur dans `bench_runtime.c` et le test composant associé. `bench_real` appelle `vTaskDelay(1)` avant de déléguer une fois au callback I²C d’origine. L’attente entre dans la durée mesurée. Le timeout demandé au SDK reste de 1 ms, le seuil d’admission de 2 000 µs, les périodes RAW et diagnostic de 10 et 100 ms et la réserve de diagnostic de 3 ms. Le build incrémental réel et les deux tests hôte concernés ont réussi avec le formatage ciblé. Les contrôles des trois autres images s’appuient sur leurs builds existants.

La carte D-15 donne 24 530 octets de DRAM globale et 46 695 octets d’IRAM globale. La DRAM propre modifiable augmente de 20 octets, dont 4 pour le callback conservé et 16 pour la table des opérations. `target_app` commence à `0x3ffb59e8`. Son mot de verrou est à l’offset 1 100, soit `0x3ffb5e34`, aligné sur quatre octets. Le désassemblage D-15 confirme une seule tentative CAS par chemin, avec `WSR.SCOMPARE1` puis `S32C1I` dans le helper. La libération garde `MEMW` avant l’écriture. L’adaptateur de transfert appelle `vTaskDelay` avec un tick, puis le callback indirect une seule fois. Les traces de sonde applicative sont absentes de l’image. Le hook de tick du SDK existe dans les images avant et après D-15.

Les sorties locales sont `work/d15-candidate-private/real.build.log` et `real.final.*`. L’ELF D-15 a pour SHA-256 `9261796B0B4DA923AF7E747062FE0BB325ABCA62179363B25FB5C1AD85937F85` et la carte mémoire `75A14C9FBF351FACBD102E4CC06636542637A26D8596F437B87255E611835BCA`. Le plan `--plan-only` confirme que l’application D-15 de 174 304 octets tient dans la même union de 176 128 octets à `0x10000`. Les empreintes du chargeur et de la table sont `4FB97305788DF81ED1BB29BB8EED11D49DE58B5A5707CC8C8D83E873D016B380` et `7F00B6C042A89B15B0CAC534F82ED988CAF29278FF5700B0C511EB1B5BB7C820`.

Le premier démarrage D-15 a échoué. La cadence de publication a atteint 100,052 Hz sans échéance manquée, mais RAW est resté invalide et le compteur d’erreurs bus est passé de 1 à 801. Le deuxième démarrage a été annulé. Obs2 phasé a été restauré et l’union applicative relue a donné le SHA-256 historique `C031CB26C5F511B30EBE6FE4202187312672603D8008FBDAA9CD786D435DAC26`. Trois enregistrements confirment le retour du diagnostic. La promotion des sources et de l’image D-15 est suspendue. [Validation indépendante](etape-05-validation.md)

## État final du candidat D-17 — 29 novembre 2026

Cette section remplace les tailles et dispositions initiales pour le candidat courant ; les tableaux précédents restent l’historique des images et échecs. Les outils et commandes de reproduction en tête de rapport restent applicables : ESP-IDF `v6.1.1`, commit `051e4c4eb20346e043cdd47bc388fde75ff8af63`, GCC Xtensa `15.2.0`, Python `3.11.15`, CMake SDK `4.0.3`, Ninja `1.12.1`, Clang/clang-format hôte `18.1.8`. Aucun téléchargement ni publication n’a été effectué. Les quatre builds finaux et les neuf tests hôte ont réussi selon les journaux `work/d17-validation/d17-build-*.log` et `d17-component-host.log`. Aucun build n’a été relancé pour préparer cette livraison. Le contrôle indépendant R9 rapporte 5 907 contrôles sans échec hors carte ; sa portée et ses critères restent ceux du [rapport indépendant](etape-05-validation.md).

| Profil final | Application (octets) | SHA-256 application |
| --- | ---: | --- |
| `default` | 125 248 | `BF6353B7A4CA9338725B06B348A9164A374FEFE20A75AAF77BC94B4EF2BC93ED` |
| `sensor-diag` | 166 432 | `FE6DF8DDD3F0EA1FE3C3D32D6025EE7FA6669E945B990BCC0059B375B35CD7A0` |
| `bench_real` | 175 008 | `24798EDA3D8576CA34C694BF956508732AEAC95EFF60E004A532F90B44370E6D` |
| `bench_simulated` | 150 928 | `50756F9360C0595D66A0C1A86F3F4524EECDF7AC2820D740642BBFEE6AD7628E` |

Les ELF réels et simulés ont respectivement les SHA-256 `50A4F91BC185E93BD001F3D97244C20C6C956C4E2B900B62084562D289174321` et `11A73D8549ED173ABE80224923B461350190E2A1B74D226CE78D5005A5C6B551`. `work/d17-validation/d17-artifacts.json` conserve aussi les empreintes des configurations. Les deux profils d’acquisition restent ESP32 classique, deux cœurs, tick de 1 kHz, UART LF 115 200 bauds, flash 4 Mio, sans PSRAM, Wi-Fi ni HTTP. Le profil par défaut conserve sa configuration historique de flash 2 Mio et tick 100 Hz.

La lecture locale des cartes finales avec `python -m esp_idf_size --format text` donne DRAM/IRAM globales de 24 650/46 695 octets en réel et 24 498/44 507 en simulé. Les totaux propres modifiables relevés dans les symboles sont de 10 828 et 10 872 octets, hors alignements entre symboles, sous 20 Kio. Chacun comprend deux piles de 4 096 octets, deux TCB de 100 octets, le runtime de 40 octets, `target_app` de 1 224 octets et la console de 1 160 octets. Le backend occupe 12 octets en réel et 56 en simulé. Les vues sont désormais de 216 octets, sous leur réserve de 320, et le mot de publication à l’offset 1 204 reste aligné sur quatre octets. Les ressources propres restent statiques ; ces chiffres ne bornent pas les allocations SDK.

Les désassemblages finaux archivés dans `work/d17-validation` confirment un helper `prv_try_claim` avec `WSR.SCOMPARE1` et une seule instruction `S32C1I`, sans boucle ni verrou logiciel. Chaque chemin de publication/copie ne tente le CAS qu’une fois ; `MEMW` précède le store de libération, puis le lecteur consulte l’horloge après libération. Les observations 64 bits sont copiées sous cette protection. Les contrôles R9 recoupent les dispositions ELF et les empreintes de sources gelées. Les sondes applicatives A/B, l’adaptateur D-15 et ses tables sont absents du candidat ; l’API standard de hook FreeRTOS du SDK ne constitue pas une sonde applicative.

D-17 retire l’attente du callback de transfert. Le port F10, l’adaptateur ESP-IDF et le cœur de rotation restent identiques à la référence de l’étape 4 ; le SDK I²C n’a aucun diff. Le runtime réel prépare RAW et STATUS initial par une attente d’un tick, puis relit l’horloge et contrôle arrêt/recul. F14 propose une variante avec callback optionnel ; l’entrée historique passe `NULL` et préserve le diagnostic et la simulation. La réserve de 3 000 µs est vérifiée avant et après préparation ; un report conserve phase et cache. L’attente consomme la grille de cycle, tandis que F10 mesure seulement son backend direct, toujours avec timeout demandé de 1 ms et admission inclusive de 2 000 µs. Les limites 767/64 octets restent inchangées.

Les allocations internes SDK inventoriées selon D-09 restent autorisées : démarrage FreeRTOS, tâche SDK `main`, VFS/console et objets I²C synchrones du profil réel. Les points fatals déjà identifiés (`assert` de création de tâche SDK et `ESP_ERROR_CHECK` d’enregistrement VFS) restent hors récupération applicative. La sortie VFS UART ne donne toujours aucun délai dur à une écriture bloquée ; aucun quota dur par composant SDK n’est déduit des configurations ni du tas libre. La qualification prolongée des marges mémoire et de l’ordonnancement demeure ouverte.

### Essai R9 et retour arrière effectif

**G6 réel FAIL au premier démarrage ; promotion G7 suspendue.** L’écriture autorisée a porté uniquement sur l’APP à `0x10000`, dans l’union sauvegardée de 176 128 octets. La relecture a confirmé le candidat D-17. La capture de neuf secondes contient neuf enregistrements, 116 trames LF de 64 octets au maximum, sans perte de séquence. Les compteurs bus, diagnostic et échéances passent respectivement de 0 à 2, de 0 à 1 et de 0 à 1 ; un timeout logiciel SDK et deux avertissements GPIO sont présents. Les huit observations RAW postérieures à l’initialisation sont admissibles à 279 µs et les abandons restent nuls. Ces observations ne satisfont pas les critères transport ; le second démarrage a été annulé.

Obs2 phasé est restauré et actif. La relecture APP de 176 128 octets retrouve `C031CB26C5F511B30EBE6FE4202187312672603D8008FBDAA9CD786D435DAC26`, le chargeur et la table leurs empreintes historiques ; trois enregistrements de redémarrage reproduisent les 45 champs historiques sans perte. Les preuves et l’oracle initial sont conservés sous `work/d17-validation/R9-2026-11-29`. L’analyse indépendante distingue le faux positif magnétique de l’oracle initial (masque 1 : angle seul valide, dérivées invalides) et le calcul de cadence depuis la vue initiale sans date ; ces précisions ne reclassent pas l’échec transport. Le STATUS faible `MD=1, ML=1` reste connu et aucune qualification physique de mouvement n’est déclarée.

Le lot livraison est `implemented` et ses contrôles locaux sont `tested`. Les échecs initiaux, D-15 et D-16 restent conservés. Le retour à G2 prévu par D-17 s’applique ; aucune application de sources au dépôt original ni publication d’artefact n’est autorisée par ce rapport.

### Contrôles du lot livraison

Le contrôle Doorstop 3.2 `tools/docs/build.py --check-only` a de nouveau réussi avec Python SDK 3.11.15 et `PYTHONPATH` vers les paquets existants de `work/docs-venv` du dépôt original, sans modification des exigences. L’audit privé `work/d17-delivery-audit.json` confirme les 247 empreintes originales, les 247 de la sauvegarde de référence et les 95 fichiers protégés du staging. La baseline conserve le SHA-256 `55994E2F14A58A74FFACC7F10A9915922A660996C5E4B47CD8B2175A93B6184E`.

Le contrôle supplémentaire clang-format 18.1.8 sur les **16 C/H ajoutés ou modifiés de tout le lot**, avec le style D-17 imposant `IndentCaseLabels: true`, échoue sur l’indentation du `switch` de `sensor_port_simulated.c` (lignes 188–195). Ce résultat reste distinct du contrôle ciblé D-17 réussi ; aucun correctif de production n’a été appliqué pendant la préparation de livraison. Les 16 fichiers possèdent exactement une ligne vide finale. Le codec SDF1 historique reste hors modification, avec sa dette de formatage connue.

Le garde privé `work/apply-step05.ps1` a été conservé et sa liste documentaire étendue, avec l’accord du maître, à la mise à jour D-16 du layout dans `firmware-capteur.md`, ainsi qu’aux trois fichiers capteur autorisés par D-17. Sa préparation provisoire constate 32 chemins, dont 16 ajouts et 16 modifications, et refuse tout autre écart de source. Sa syntaxe PowerShell est valide. Les répertoires privés, binaires, traces, environnements, sauvegardes et secrets ne font pas partie de cette liste. Aucun manifeste final ni GO G7 n’existe : le provisoire reste une photographie mobile, inutilisable pour appliquer les sources. Le garde exige une empreinte finale approuvée, revérifie les sources et l’original, sauvegarde les modifications puis contrôle les empreintes après application, avec retour arrière ciblé en cas d’erreur. L’original est resté à l’étape 4 ; aucune réparation Git, installation, opération réseau, publication ni écriture COM3 n’a été faite par le lot livraison. Aucun runner distant n’a été exécuté ; les preuves sont locales et aucun identifiant distant n’est requis pour ces contrôles.

## Gel logiciel D-18 et continuité hors carte — 30 novembre 2026

Le candidat D-18 construit après le dernier essai matériel est figé pour la poursuite sur source simulée. Le profil réel fait 175 280 octets (`D8BFE7F9E4F3A3059209AD06894C1CFA02DB2DEF7524046B923E16CBC2443739`) et le profil simulé 151 184 octets (`2C2E1F91F4802364481BC52776FE6FB974463B73DBACEE2012DE9743AD5A1D5B`). Ils utilisent le même SDK, les mêmes limites I²C et les mêmes stocks applicatifs que le lot D-17, sauf l’armement du premier rapport console après la période existante de une seconde. L’image réelle n’a pas été écrite ni exécutée à ce stade.

Les neuf tests hôte du lot composant ont réussi avec C11, `-Wall -Wextra -Werror -pedantic`. Le test indépendant D-18 a rapporté 4 842 contrôles sans échec ; son exécutable, les traces et le contrôle de trames sont sous `work/d18-validation`. Il couvre notamment les cent cycles d’acquisition avant le premier rapport, la conservation des compteurs cumulés, les bornes temporelles, le second rapport à cadence nominale et les refus sans mutation. Les contrôles globaux existants de formatage et les contrôles Doorstop sont rejoués avant la promotion des sources.

La configuration `.clang-format` inclut désormais explicitement `IndentCaseLabels: true`, règle déjà imposée par AGENTS.md et utilisée par les contrôles gouvernés précédents. Cette correction de configuration permet au contrôle `clang-format --style=file --dry-run --Werror` de vérifier les 16 fichiers C et en-têtes de l’étape 5 sans modifier leur code. Elle ne change ni une règle fonctionnelle ni un critère d’acceptation.

L’inventaire issu des artefacts D-18 est de 10 828 octets propres modifiables en réel et 10 872 octets en simulé, avec un snapshot de 216 octets, une application de 1 224 octets, une console de 1 160 octets, deux piles de 4 096 octets et deux TCB de 100 octets. Cette somme exclut toujours les allocations et pics SDK. La décision D-19 autorise la promotion du socle testé et la suite des étapes 6 et 7 sans nouvelle campagne I²C ; elle ne requalifie aucun échec matériel ni les essais Wi-Fi/capteur, qui restent différés jusqu’au retour de la carte.
