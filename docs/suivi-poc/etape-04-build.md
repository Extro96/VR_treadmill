# Étape 4 — intégration de build et restauration

Le raccordement de build compile les deux composants C11 `sensor_port` et `angle_sensor`. Le diagnostic et son appel au démarrage sont activés par le profil explicite `sensor-diag`. Le build de référence garde l’application inerte. Le cœur de rotation conserve son rôle de composant compilable pour la suite.

## Entrées épinglées

ESP-IDF `v6.1.1` au commit `051e4c4eb20346e043cdd47bc388fde75ff8af63`, GCC Xtensa `15.2.0` (`esp-15.2.0_20251204`), Python `3.11.15`, esptool `5.6.0`, CMake `4.0.3` et Ninja `1.12.1`. Outils hôte issus du cache de l’étape 2, CMake `3.30.2`, Ninja `1.12.1`, Clang et clang-format `18.1.8`. Le SDK et les outils installés ont servi au contrôle sans réinstallation.

Le script de build génère le `sdkconfig` dans le répertoire de build. Le diagnostic exige une flash de 4 Mio et `FREERTOS_HZ=1000`. Le tick permet d’exprimer le timeout demandé de 1 ms dans le SDK. Les attentes successives du pilote et la sortie série laissent la durée totale à mesurer sur le matériel. [Guide de build](../build.md), [contrat capteur](../conception-detaillee/capteur-etape04.md)


## Contrôles d’intégration

Le build firmware utilise le runner Windows autorisé. Le premier build par défaut a exposé quatre diagnostics `-pedantic` dans les en-têtes ESP-IDF, liés à `#include_next`, à un attribut C23 et à une structure vide. Le CMake du port traite `esp_libc/platform_include`, `soc/esp32/include` et `esp_driver_i2c/include` comme en-têtes système. Les sources du projet gardent `-Wall -Wextra -Werror -pedantic` et `-std=c11` après l’option de standard du SDK. La base des commandes de compilation confirme les trois inclusions système ciblées. Le SDK installé et ses sources suivies conservent leur état.

Les fixtures de l’outil de restauration ont exercé les secteurs à la limite d’alignement et les plages disjointes. Elles ont aussi confirmé le rejet d’une empreinte différente, d’une relecture de secteur absente et du profil 2 Mio. PowerShell reconnaît uniquement les profils firmware documentés et refuse un `sdkconfig` préexistant incompatible avant l’accès au SDK.


L’en-tête FreeRTOS Xtensa utilise aussi le mot-clé GCC `asm` pour ses accès aux registres. Le CMake ajoute l’alias `asm=__asm__` au seul fichier `bench_sensor_diag.c` et traite `esp_libc/platform_include` comme système dans ce profil. L’application conserve les diagnostics bloquants et la dernière option `-std=c11`. Les sources et les options globales ESP-IDF conservent leur configuration du SDK.

Les commandes ont été exécutées depuis le staging.

```powershell
$hostCache = 'C:/Users/{utilisateur}/Documents/Codex/work/treadmill-etape02/work'
pwsh -NoProfile -File tools/build/build.ps1 host -ToolsRoot $hostCache -BuildDirectory "$PWD/work/g5-host"
pwsh -NoProfile -File tools/build/build.ps1 firmware -BuildDirectory "$PWD/work/g5-esp32-default"
pwsh -NoProfile -File tools/build/build.ps1 firmware -Profile sensor-diag -BuildDirectory "$PWD/work/g5-esp32-sensor-diag"
```

| Contrôle local | Résultat |
| --- | --- |
| Tests hôtes | 6/6 CTest sous Clang 18.1.8. Le test adaptateur compile le vrai port ESP-IDF avec le shim de test. |
| Formatage et exigences | clang-format 18.1.8 sur 22 C/H et Doorstop `--check-only` réussis. |
| Profil par défaut | Application 125 248 octets. `app_main` désassemblé se limite à l’entrée et au retour, sans symbole de diagnostic, de port, du capteur ou d’initialisation Wi-Fi dans l’ELF. |
| Profil diagnostic | Application 154 688 octets, amorceur 25 856 octets. Le `sdkconfig` confirme 4 Mio, FreeRTOS 1 000 Hz, allocation statique FreeRTOS disponible, UART 115200. L’ELF lie le diagnostic, le port et le capteur. |

La carte de liens du diagnostic indique 18 458 octets de DRAM statique, dont 7 936 en BSS, et 44 463 octets d’IRAM. Ces valeurs de lien ne mesurent ni le tas en fonctionnement ni le pic des piles.

## D-09

L’application fournit son contexte, sa pile de tâche, son objet de tâche et ses tampons en stockage statique. Le démarrage ESP-IDF et ses tâches système conservent leurs allocations internes. Dans le profil synchrone HP, le pilote SDK alloue les objets bus et contrôleur, deux sémaphores, une queue d’événement d’une entrée, la ressource d’interruption, l’objet périphérique et son entrée de liste. La profondeur de queue asynchrone vaut zéro. La création de la tâche principale du SDK comporte une assertion sur l’échec. Le profil laisse la mesure des volumes, pics, plus grands blocs et comportements en charge aux étapes de caractérisation et de qualification. [D-09](../decisions.md#d-09--application-statique-et-allocations-internes-sdk-encadrées)

## Préflight matériel et restauration

Sur COM3, les lectures ROM `chip-id` et `flash-id` ont identifié un ESP32-D0WD-V3 révision 3.1, identifiant flash JEDEC `68:4016`, capacité 4 Mio et tension de flash 3,3 V. Les lectures des indicateurs de chiffrement et de Secure Boot ont renvoyé `FLASH_CRYPT_CNT=0` et `ABS_DONE_0=ABS_DONE_1=False`. Le téléchargement UART restait ouvert.

La sauvegarde complète récupérée le 24 novembre 2026 compte 4 194 304 octets, SHA-256 `6B1AA70ED0417A8A09C8C311685224A72778B5322C7E177100CD1C8B2E6EC6E2`. Elle est conservée dans le répertoire privé ignoré `work/etape04-hardware-private` du staging. Sa taille et son empreinte ont été revérifiées le 25 novembre. La préparation sectorielle a réussi sur une fixture couvrant l’alignement, les changements disjoints, les données invalides et le rejet du profil 2 Mio. L’opération sur la carte exige des images contrôlées et la comparaison des plages visées avec la sauvegarde. [Procédure matérielle](etape-04-materiel.md)


Le préflight du 25 novembre a reconfirmé l’identité et les quatre indicateurs de sécurité, puis relu à 460800 bauds chaque plage de secteurs. Les trois SHA-256 correspondent aux fragments de la sauvegarde. Le manifeste final associe les offsets `0x1000`, `0x8000` et `0x10000` aux 28 672, 4 096 et 155 648 octets préparés. L’image d’application utilisée pour ce plan a pour SHA-256 `EA993400439FCC0A4F295B7F39548AD0A358F95491F8FE55F27891B885505988`.

Le retour arrière source restaure depuis la référence de l’étape 3 les fichiers préexistants du manifeste et retire uniquement les ajouts de ce manifeste. Le retour arrière flash repart des fragments sectoriels vérifiés. Les lectures physiques restent conditionnées par le montage et l’alignement de l’aimant.

## Flash et observations du 25 novembre

Le profil matériel approuvé a été programmé sur COM3 après un nouveau préflight. Les configurations générées de l’application et de l’amorceur ne sélectionnaient ni Secure Boot ni chiffrement de flash. Esptool a écrit les trois plages du manifeste et vérifié leurs empreintes. Les relectures après redémarrage correspondent aux images et à leur remplissage de secteur. Pour l’amorceur, la comparaison utilise l’image obtenue avec les paramètres flash du build, qui mettent à jour l’en-tête et son digest. Le manifeste privé `changed-final/manifest.json`, SHA-256 `7E7942406BCC7DE9371B4A69B1EC39B4DA9DAC1DD8A74E9AE90C7AD47696F94A`, couvre les 46 secteurs effectivement changés. Les fragments préparés correspondent à la sauvegarde d’origine. Leur écriture de restauration reste une opération distincte.

La première capture à 115200 bauds a enregistré 12 débuts de ligne `SENSOR`. Ils montrent l’initialisation du port, une lecture brute marquée disponible avec valeur nulle et un horodatage de fin disponible. Dans les 12 cas, le journal SDK `i2c.master: I2C software timeout` interrompt la ligne, avant les champs STATUS, MD, AGC et magnitude. L’aimant était annoncé non positionné. Le diagnostic démarre sur la carte et la lisibilité de la trame physique reste en échec. Le relevé initial est privé sous `work/etape04-hardware-private/sensor-no-magnet-20261125.txt`.

La capture passive suivante a conservé 221 609 octets sur 35 secondes, avec un index hexadécimal et l’intervalle de réception côté hôte. RTS et DTR étaient désassertis et aucune bannière de redémarrage n’a été observée dans les premiers octets. Les fichiers privés `sensor-passive-20261125.bin` et `sensor-passive-20261125.jsonl` conservent les messages du pilote. La promotion des sources et les nouvelles écritures flash sont suspendues pendant l’analyse.

## Essai Obs2 sur le circuit d’origine

Après rebranchement avec les tirages d’origine et sans aimant, Diag1 émettait encore 129 timeouts logiciels et 99 matériels en dix secondes. Dans cette même fenêtre, les dix en-têtes `SENSOR` étaient tronqués et indiquaient `raw_valid=0`. Le préflight Obs2 a confirmé l’identité, la sécurité et les 49 secteurs de la base Diag1. Esptool a écrit uniquement l’application entre `0x10000` et `0x38fff`. Les trois plages relues correspondent aux images attendues. Les manifestes privés de restauration `changed-obs2-to-diag1` et `changed-obs2-to-original` couvrent les secteurs différents de chaque référence.

La capture Obs2 unique de dix secondes donne dix trames SDF1 complètes, sans perte de séquence, erreur I²C ni échéance manquée observée. RAW vaut 0 avec des durées de 278 à 279 µs. STATUS vaut `0x13` avec MD à 0 et 249 µs sur les dix relevés. AGC et magnitude restent indisponibles. L’essai confirme la lecture sur cette fenêtre sans aimant. La cause des timeouts de Diag1 et les passages de tour restent à établir.

Le build Obs2 phasé occupe 166 256 octets et a pour SHA-256 `4E8BC0E0F6C7DFA1D519A61D3AF4C362A83DFED35E0796ED0FCB4B261BCA90F9`. CTest passe 7/7. Le préflight a retrouvé les 49 secteurs d’Obs2. Après écriture de la seule application, la relecture des trois plages correspond aux images attendues. Les restaurations privées `changed-phase-to-obs2` et `changed-phase-to-original` sont préparées.

La capture unique de dix secondes compte neuf trames complètes, sans perte de séquence entre elles, et onze fragments orphelins au bord de la fenêtre. Les neuf relevés donnent RAW 0 à 1 085 µs, STATUS `0x13` à 1 058 µs, MD 0, AGC 128 et magnitude 0 à 1. Aucun timeout SDK ni échec RAW, diagnostic ou échéance manquée n’apparaît. L’absence d’AGC et de magnitude dans les clichés de l’Obs2 précédent venait de la phase de relevé. Les passages de tour et la cause des timeouts de Diag1 restent à établir.
