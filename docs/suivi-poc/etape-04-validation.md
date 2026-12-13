# Validation indépendante G6 de l’étape 4

25 novembre 2026. **G6 `fail` en intégration physique, état `tested`.** Les contrôles ciblés hôte et les builds ESP32 sont réussis. Le diagnostic série physique a révélé un défaut d’intégration qui impose un retour G1/G2. Les critères [D-13](../decisions.md#d-13--port-i²c-et-diagnostic-série-de-létape-4), [F09–F15](../conception-detaillee/capteur-etape04.md), SWR028, SWR029 et SWR035 sont conservés. TST022, TST023, TST029 et TST031 couvrent aussi des essais au-delà de ce périmètre. Le maître a autorisé l’écriture provisoire de l’image et du manifeste vérifiés sur COM3.

## Vérifications exécutées

| Périmètre | Preuve | Résultat |
| --- | --- | --- |
| F10–F11, port portable | Lectures de 1, 2 et 4 octets, rejets avec longueurs 0 et 5, arguments nuls, attentes 0, 999 et 1 001 µs. NACK et bus bloqué distincts dans le backend injecté, expiration, compte court et compte incohérent, destination préservée. Durées 1 999, 2 000 et 2 001 µs, horloge égale, négative ou en recul, dépassement de la largeur de durée et borne signée. | Réussi sur hôte simulé |
| F12–F15, angle et diagnostics | Toutes les combinaisons MD/ML/MH avec bits réservés. RAW accepté aussi avec STATUS absent ou malsain. Séquences simulées 4095↔0 et 255↔256. Première lecture STATUS en échec puis reprise à la période, priorité STATUS, admission 2 999/3 000 µs, zéro transfert si report et au plus un transfert par appel. AGC/magnitude publiés ensemble, groupe incomplet abandonné au cycle suivant, erreur optionnelle indépendante de STATUS, suppression immédiate sur erreur STATUS. Fraîcheur inclusive à 250 000 µs, expiration à 250 001 µs, fin à l’échéance, ordre des horloges et deux contextes indépendants entrelacés. | Réussi sur hôte simulé |
| F09–F11, adaptateur ESP-IDF | Compilation de `sensor_port_espidf.c` avec les stubs des API utilisées. Adresse 7 bits 0x36, broches 21/22, 400 kHz, ACK actif, file asynchrone et tirages internes désactivés. Un octet pointeur, lecture combinée sans relance, attente exactement 1 ms. `ESP_ERR_INVALID_RESPONSE` reste ambigu même avec grande durée, `ESP_ERR_TIMEOUT` explicite reste distinct. `ESP_OK` représente la complétion de la taille demandée par l’API. | Réussi sur hôte avec shim |
| D-09, cycle de vie | OOM injecté aux deux créations. Nettoyage inverse et conservation des deux statuts natifs lors d’un nettoyage partiel. Refus de suppression du périphérique puis du bus, handles retenus et fermeture explicite reprise en ordre. Lectures et réouverture refusées tant qu’un handle reste à nettoyer. Échec constructeur sans handle mis en quarantaine. | Réussi sur hôte avec shim |
| Non-régression | Build hôte neuf, C11 avec Clang 18.1.8 et `-Wall -Wextra -Werror -pedantic`. CTest 6/6. 536 assertions indépendantes capteur et 332 adaptateur, également exécutées avec UBSan. 1 227 assertions indépendantes de rotation réussies et cœur inchangé par empreinte. | Réussi |
| Conformité et autonomie | `clang-format` 18.1.8 avec contrôle de la dernière ligne vide pour les 16 fichiers C et en-têtes du lot. Inclusion autonome des six en-têtes publics en C11 et C++17. Profil de diagnostic à 100 Hz refusé par le script. Arbre Doorstop REQ → SWR → TST vérifié, 94 fichiers d’exigences et validation comparés à la référence. | Réussi |
| Compilation et intégration ESP32 | Builds propres des profils par défaut et `sensor-diag`, ESP-IDF v6.1.1 commit `051e4c4eb20346e043cdd47bc388fde75ff8af63`, GCC Xtensa 15.2.0, sans avertissement observé. Configuration diagnostique vérifiée à 4 Mio, tick 1 000 Hz, UART 115200. Le désassemblage du profil par défaut montre `app_main` qui retourne sans appel capteur. | Réussi |
| Stockage et dépendances | Sur les ELF G5 et G6 du diagnostic, contexte statique 1 112 octets, pile statique 4 096 octets, bloc de contrôle 100 octets. Création via `xTaskCreateStaticPinnedToCore`. Les archives applicatives inspectées ne référencent aucun allocateur direct. Le diagnostic ne lie ni le cœur d’estimation ni le Wi-Fi/HTTP. | Réussi pour le périmètre applicatif |

La revue a identifié pendant G5 un risque de projection STATUS calculée avant un transfert tardif. La correction du lot firmware retient la fin observée pour recalculer l’âge. Le scénario régresse avec un AGC admis qui finit 250 001 µs après le STATUS. L’appel rend `BENCH_ERROR_TIMING`, conserve le STATUS brut et retire la qualification magnétique. Un second scénario place la fin de MAGNITUDE exactement sur l’échéance tout en gardant la durée I²C à 100 µs. La paire reste absente et le STATUS encore frais reste qualifié.

Le premier build du diagnostic a exposé l’extension `asm` des en-têtes SDK Xtensa en mode ISO C11. La relance propre a réussi avec l’alias SDK limité à l’unité de traduction du diagnostic. Le code applicatif reste compilé en C11.

## Cible et restauration

Le contrôle préalable COM3 a confirmé l’identité de l’ESP32-D0WD-V3 révision 3.1, la flash 4 Mio à 3,3 V et les indicateurs de sécurité attendus. La validation indépendante a comparé les SHA-256 de la sauvegarde privée de 4 Mio, du manifeste final et des images. Les fragments aux offsets 0x1000, 0x8000 et 0x10000, de 28 672, 4 096 et 155 648 octets respectivement, sont alignés sur les secteurs et correspondent octet pour octet à la sauvegarde et aux relectures COM3 préalables. L’empreinte de l’image applicative a changé pendant la finalisation de G5. Le manifeste final couvre les images finales avec les mêmes secteurs de restauration. Suivre la [procédure matérielle et de restauration](etape-04-materiel.md). Un essai synthétique du préparateur a rejeté une empreinte incorrecte, exclu la zone intacte et conservé seulement les quatre secteurs modifiés du scénario.

## Essai COM3 sans aimant

Le flash provisoire a écrit le bootloader, la table de partitions et l’application de 154 688 octets. Esptool a vérifié les empreintes à l’écriture et a redémarré l’ESP32. Les plages d’effacement journalisées correspondent au manifeste. Les trois relectures après flash concordent avec les images approuvées. Le manifeste de retour arrière réduit couvre exactement les 46 secteurs modifiés et chaque fragment restitue les octets de la sauvegarde. Le diagnostic reste sur la carte pour observation. La procédure de restauration est préparée et les octets à restaurer sont vérifiés.

La capture initiale contient douze préfixes `SENSOR`. Chaque préfixe indique `bus=1 init=0 raw_valid=1 raw=0`. Les douze enregistrements sont interrompus après 64 octets au milieu d’`end_us`, par un message `i2c.master: I2C software timeout`. L’adaptateur a observé des lectures RAW réussies, et le SDK a aussi signalé des expirations I²C. STATUS, MD, les durées et les compteurs sont illisibles sur ces enregistrements. Exemple de la capture originale.

```text
SENSOR bus=1 init=0 raw_valid=1 raw=0 end_valid=1 end_us=1313068E (13389) i2c.master: I2C software timeout
```

Le préfixe se termine à une frontière de tranche UART de 16 octets. La console du SDK partage le flux avec le diagnostic applicatif, dont la ligne est publiée en plusieurs créneaux. La capture distingue l’entrelacement série et l’expiration rapportée par le SDK. Elle laisse ouverte la cause des expirations et leur fréquence par transaction. Les vérifications physiques du diagnostic complet et du profil temporel sont en échec. Les preuves originales sont conservées dans le dossier matériel privé. La règle d’arrêt s’applique avant toute correction de profil ou nouveau flash.

### Capture passive de suivi

Une capture UART brute de 35,001 s à 115200 bauds a conservé 221 609 octets, avec index hexadécimal horodaté et DTR/RTS désactivés. Les 14 827 lectures de l’index couvrent le binaire à l’identique et dans l’ordre. Les fichiers `sensor-passive-20261125.bin` et `sensor-passive-20261125.jsonl` restent dans le dossier matériel privé.

Aucun des 34 enregistrements `SENSOR` n’est complet sur le flux d’origine. En analyse, le retrait des seules lignes complètes des tags `i2c.master` et `i2c.common` permet de reconstituer 34 enregistrements suivant le format attendu. Cette reconstruction conserve l’ordre des octets restants. Elle rend les valeurs lisibles pour l’analyse de défaillance et le flux original établit l’échec du cadrage série.

| Observation sur 34 enregistrements reconstruits | Résultat |
| --- | --- |
| RAW admissible | 19 occurrences à 0, durée mesurée 1 085 µs |
| RAW rejeté sur durée | 15 occurrences, durée 2 516 à 2 519 µs. Retour natif `ESP_OK`, erreur applicative `BENCH_ERROR_TIMEOUT` pour dépassement mesuré |
| STATUS et qualité | Absents dans les 34 enregistrements. Les bits affichés à zéro proviennent de cette absence. La lecture de MD n’est pas établie |
| Compteurs cumulés, entre le premier et le dernier échantillon horodatés | En 33,331 s, +852 erreurs RAW, +330 erreurs de diagnostic et +660 échéances manquées |
| Marge de pile observée | 2 336 octets sur les 34 relevés |

Le flux contient 452 messages SDK d’expiration logicielle et 346 d’expiration matérielle, ainsi que 1 145 avertissements pour chacun des GPIO21 et GPIO22. Ces nombres comptent des messages SDK. Ils ne donnent pas un nombre de transactions défaillantes. La source figée montre que la remise en état du bus peut reconfigurer ses broches et rencontrer sa propre réservation. La cause électrique ou temporelle reste à établir. Les échecs d’acquisition et les échéances manquées persistent dans les enregistrements reconstruits. La résolution de l’intégrité série et celle du comportement I²C doivent être vérifiées sur la cible lors du retour G6.

## Limites et essais de qualification

L’analyse de source fixe la distinction entre erreur de progression I²C `ESP_ERR_INVALID_RESPONSE`, refus d’attente explicite et dépassement mesuré. Le shim exerce l’adaptateur compilé et les refus observables du SDK HP. Le quota de mémoire, la fragmentation, les pics et les défaillances internes opaques restent à qualifier selon D-09. L’attente demandée à 1 ms et le rejet au-delà de 2 ms sont vérifiés par injection. La capture physique apporte des durées échantillonnées et des compteurs d’échéances. La distribution complète de la durée murale et l’impact isolé de la console restent à mesurer, en particulier sous défaut.

La qualification TST022 des tours dans les deux sens, du franchissement d’octet, de la santé magnétique et de la précision reste bloquée par l’absence d’aimant. Les passages simulés ne démontrent pas la cohérence physique des deux octets. Le rebasage et l’absence de dérivée valide au travers d’un défaut I²C intégré relèvent de l’étape 5. Les campagnes physiques de filtres et de budget mémoire restent ouvertes dans TST023, TST029 et TST031.

## Reprise observabilité OBS2

L’encodeur réel a réussi 186 contrôles indépendants en C11 strict. Les sept scénarios du parseur Python couvrent la taille maximale, les journaux SDK intercalés, l’ordre, les doublons, les pertes, la troncature et la reprise après redémarrage. La suite hôte intégrée OBS2 reste à exécuter après raccordement de ses cibles. Les essais hôtes n’établissent pas l’atomicité du flux UART réel.

Le candidat de 166 208 octets lie l’écriture VFS et le pilote VFS UART, avec UART0 à 115200 et un tick de 1 kHz. Le périmètre I²C conserve 400 kHz, 1 ms d’attente demandée, le rejet au-delà de 2 ms et la période de 10 ms. Le manifeste de restauration Diag1 couvre 49 secteurs. La vérification hors ligne recoupe les empreintes des trois images et l’identité des fragments avec la sauvegarde d’origine et les relectures Diag1. Le nouvel essai dépend de la comparaison préalable des 49 secteurs sur carte. L’échec d’intégration physique initial demeure enregistré.


## Reproduction

Depuis la racine du projet, définir `$cache_hote` avec le chemin du cache d’outils hôte décrit dans le [guide de build](../build.md), puis utiliser des répertoires de build neufs.

```powershell
pwsh -NoProfile -File tools/build/build.ps1 host -ToolsRoot $cache_hote -BuildDirectory work/g6-host
pwsh -NoProfile -File tools/build/build.ps1 firmware -BuildDirectory work/g6-esp32-default
pwsh -NoProfile -File tools/build/build.ps1 firmware -Profile sensor-diag -BuildDirectory work/g6-esp32-final-sensor-diag
```

## Verdict indépendant sur l’OBS2 phasé

**G6 `pass`, état `validated` pour le build, le cadrage série et la lecture statique sur COM3.** La suite hôte phasée rapporte 7/7 réussites. Le phasage décale le premier instantané de 130 ms et conserve les paramètres I²C ainsi que la cadence d’acquisition. La relecture identifie l’application approuvée de 166 256 octets et confirme le bootloader et la table de partitions.

Sur la capture de 10 s, neuf instantanés SDF1 sont complets et onze fragments de bord restent orphelins. Aucun saut de séquence entre les instantanés complets ni timeout SDK n’est observé. Les compteurs d’échec RAW, de diagnostic, d’échéance manquée et d’abandon série restent à zéro dans ces instantanés. RAW vaut 0 et dure 1 085 µs. STATUS vaut 0x13 avec MD à 0 et une durée de 1 058 µs. AGC vaut 128 et MAG vaut 0 ou 1.

Le premier échec matériel est conservé. Cette fenêtre de lecture statique ne permet pas d’attribuer les anciennes erreurs à une cause ou de conclure sur l’endurance. La qualification magnétique et les passages de tour restent en attente de l’aimant.

