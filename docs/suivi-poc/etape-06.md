# Étape 6 — intégration STA et HTTP, socle de l’étape 7

## État du lot embarqué — 1er décembre 2026

Le lot G5 embarqué est **implémenté** et ses vérifications indiquées ci-dessous
sont **testées** hors matériel. Les profils `network_simulated` et `network_real`
compilent sur les sources finales formatées. Les douze tests CTest passent et la
fixture issue du véritable encodeur C passe les douze contrôles du validateur de
page. Ce compte rendu ne déclare ni `validated` ni `ready_for_delivery` : ces
états et la synthèse G7 appartiennent au maître et au vérificateur indépendant.

Le périmètre suit D-09 et D-20 : acquisition et estimateur de l’étape 5 conservés,
STA et serveur HTTP standards ESP-IDF, page autonome constante en flash, schéma 1
avec `source` obligatoire `REAL` ou `SIMULATED`. Aucun accès COM, flash, essai
I²C ou Wi-Fi réel n’a été réalisé. Les échecs matériels historiques et les
critères non mesurés ne sont pas transformés en succès logiciels.

Voir la [décision d’intégration](../conception-detaillee/reseau-etape06-integration.md),
le [rapport de vérification indépendant](etape-06-validation.md) et le
[suivi de l’étape 5](etape-05.md).

## Fichiers et comportement du lot

Le propriétaire SDK a modifié exclusivement les fichiers suivants :

- `firmware/main/bench_network_sdk.c`, `include/bench_network_sdk.h`,
  `bench_network_deadline.c`, `include/bench_network_deadline.h` et
  `bench_runtime.c` ;
- `firmware/CMakeLists.txt`, `firmware/main/CMakeLists.txt`,
  `firmware/main/Kconfig.projbuild`, les deux `CMakeLists.txt` des composants
  `bench_network` et `bench_http` ;
- `firmware/profiles/network_real.defaults`, `network_simulated.defaults` et
  `wifi.local.defaults.example` ;
- `tools/build/build.ps1`, `tests/host/CMakeLists.txt`,
  `tests/host/test_network_transport.c` et le présent compte rendu.

Les composants purs réseau/HTTP, leur test composant, la page et les tests
indépendants ont des propriétaires distincts. L’intégration n’a modifié ni leur
API figée, ni les composants capteur/rotation, ni les exigences.

Le service existant possède le cycle de vie STA/HTTP. Un seul producteur, la
boucle d’événements SDK par défaut, copie des événements dans quatre cases
utiles statiques. Le service traite au plus quatre événements par passage ; un
débordement invalide la séquence et impose `DOWN`. La reconnexion attend au
moins cinq secondes ; association et attente IP ont une échéance de quinze
secondes. Aucun nouveau task applicatif n’est créé à la reconnexion.

L’admission HTTP se ferme avant le traitement des événements. Le service
publie ensuite la nouvelle vue et arrête l’ancien serveur en cas de perte ou
changement IP avant toute réouverture. Une requête déjà admise peut encore
terminer et prendre sa copie après la fermeture d’admission : aucune garantie
de copie antérieure à la perte réseau n’est revendiquée. Un nouveau serveur
n’est créé qu’en `READY` après `GOT_IP`. Un arrêt SDK en échec conserve les
ressources et interdit leur réemploi.

Le serveur expose uniquement GET `/` et `/api/snapshot`. Il utilise une session
cliente, deux handlers, une URI maximale de 64 octets et un plafond parser de
512 octets d’en-têtes ; le budget lwIP comporte quatre sockets, dont trois
internes au serveur. Les erreurs SDK réelles produisent notamment 404, 405, 414
et 431. Un corps ou `Transfer-Encoding` est rejeté en 400. Les réponses ont une
longueur explicite, `Cache-Control: no-store`, `Connection: close` et aucun
chunking. L’application ne fabrique pas un nombre d’octets d’en-têtes : le
plafond et le hook d’erreur du parser SDK assurent cette frontière.

La tâche HTTP possède ses buffers et compteurs. Elle prend une seule copie
cohérente du snapshot, puis une seule copie de la vue réseau par CAS. Une copie
indisponible donne 503. Le handler ne fait aucune lecture I²C ni estimation.
Le SDK sérialise les handlers ; la limitation d’admission applicative ne prouve
pas une réponse 503 immédiate à une connexion qui attend dans le backlog TCP.

## Hypothèses et frontières SDK

La cible est l’ESP32 double cœur, ESP-IDF **6.1.1**, commit
`051e4c4eb20346e043cdd47bc388fde75ff8af63`, GCC **15.2.0**
`esp-15.2.0_20251204`. Le tick reste à 1 kHz et la configuration CPU relevée est
160 MHz. L’horloge est `esp_timer_get_time`, microsecondes monotones signées
64 bits ; les conversions et additions d’échéance vérifient leur domaine avant
soustraction ou addition. Les compteurs de diagnostic saturent.

Le code vérifie à la compilation les octets de huit bits, les entiers natifs et
`size_t` de 32 bits, l’alignement naturel d’au moins quatre octets du mot
atomique, et le caractère toujours sans verrou des atomiques `int` et `long`
32 bits. Aucun mot atomique 64 bits, structure compactée, accès DMA ou format
binaire dépendant de l’endianness n’est introduit. L’IPv4 devient du texte par
l’API SDK ; les structures natives ne sont pas envoyées sur le réseau.

D-10/D-20 autorisent les types imposés **uniquement à la frontière ABI SDK** :
signatures `int`/`char*`/`const char*`/`size_t` des callbacks socket,
`esp_err_t` des callbacks HTTP et membres des structures SDK/POSIX telles que
`timeval`. Un callback `recv`/`send` conserve obligatoirement la sémantique
native « nombre d’octets, EOF ou erreur négative » ; il ne représente pas une
fonction classique à code de succès zéro. Ses variables internes restent à
largeur fixe. Aucune conversion de pointeur de fonction incompatible n’est
utilisée. Les helpers internes de statut d’erreur gardent la convention
`ret = 0`, `return ret;`. Seuls les répertoires SDK nécessaires sont classés
`SYSTEM` ; les options strictes des fichiers applicatifs restent actives.

Les contextes durables, tableaux, piles et objets de tâches applicatifs sont
statiques. Les configurations scalaires SDK temporaires ont une taille fixe
sur la pile du service ; les identifiants passent par un buffer SDK de staging
statique, effacé après la configuration synchrone. Aucun `malloc`, `free`,
pool, allocation applicative, boucle de rattrapage ou nouvelle tâche applicative
n’est introduit. Les callbacks SDK ne sont pas des ISR. Les propriétaires HTTP,
service et boucle d’événements restent distincts ; les seuls échanges
concurrents applicatifs passent par les mots atomiques et copies prévues.

## Délai HTTP et indisponibilité

`open_fn` réserve une seule case de session et une échéance absolue de
250 000 µs. Les overrides `recv` et `send` recalculent le restant avant chaque
fragment, fixent `SO_RCVTIMEO` ou `SO_SNDTIMEO` à ce restant positif et
abandonnent sur expiration ou absence de progrès. La fermeture SDK efface la
case et ferme le descripteur ; aucun contexte statique n’est placé dans un
champ que le SDK libère implicitement.

Le `select` interne peut attendre sans trafic. La correction D-20 utilise donc
le service existant : un CAS autorise au plus un `httpd_queue_work` en attente.
Le callback HTTP consulte le descripteur et l’échéance **courants**, sans ancien
descripteur capturé, puis appelle `shutdown` à expiration. Un refus de mise en
file libère la case, incrémente un compteur saturant et ne réessaie qu’au
passage de service suivant. L’arrêt ferme l’admission avant `httpd_stop` ; seule
sa réussite autorise la remise à zéro et un nouveau serveur.

**Le délai mural de 250 ms reste non qualifié.** Les timeouts entiers SDK sont
d’une seconde et ne constituent pas sa preuve. La période de service nominale
de 10 ms n’est pas une garantie de dispatch. `CONFIG_HTTPD_QUEUE_WORK_BLOCKING=n`
rend l’admission au sémaphore immédiate, mais l’envoi de contrôle SDK utilise
encore `sendto(..., 0)`. `httpd_stop` peut attendre le canal de contrôle et la
terminaison de tâche sans borne applicative démontrée. Les événements HTTP SDK,
inutilisés par l’application et dont la publication pouvait attendre
2 000 ms, sont désactivés dans les deux profils finaux. Le garde refuse un
ancien `sdkconfig` qui les réactive. Aucun seuil alternatif de 260 ms n’est adopté.

Un échec récupérable de création, de configuration ou de connexion rend le
réseau indisponible et laisse l’acquisition active. La création partielle est
démontée sur le service dans l’ordre inverse des ressources dépendantes. Une
erreur NVS n’entraîne aucun effacement automatique. Un arrêt HTTP en échec
conserve les handles et interdit leur réutilisation. L’acquisition n’attend
aucun verrou réseau ; cela ne qualifie pas les effets CPU/mémoire du SDK sur
ses échéances. lwIP conserve notamment sa propre priorité et son affinité SDK.

Des chemins fatals SDK subsistent : `esp_netif_lwip.c` emploie
`ESP_ERROR_CHECK` pour certaines opérations internes et lwIP/FreeRTOS garde
des assertions de cohérence. Un abort, un panic ou un défaut d’allocation fatal
dans ces chemins peut réinitialiser toute la cible ; l’application ne prétend
pas préserver l’acquisition après un arrêt fatal du SDK. La construction STA
décomposée évite le wrapper `esp_netif_create_default_wifi_sta`, qui contient
lui-même `assert` et `ESP_ERROR_CHECK`, sans éliminer ces risques internes.

## Configuration et inventaire SDK autorisé par D-09

| Ressource SDK | Limite/configuration relevée | Propriété et durée |
| --- | --- | --- |
| NVS, initialisation système et lwIP | SDK épinglé, aucune allocation applicative | Initialisation globale, conservée jusqu’au reboot ; pas de déinitialisation lwIP disponible. |
| Boucle d’événements | Queue 32, pile 2 304 octets | Création/suppression SDK ; deux registrations applicatives et handlers STA standards. |
| Interface STA et driver | Une interface, Wi-Fi STA, SoftAP désactivé | Création SDK contrôlée, destruction après Wi-Fi et handlers. |
| Wi-Fi | RX statiques 4 ; RX dynamiques 8 ; TX dynamiques 8 ; gestion RX 5, petits buffers de gestion 32 | Allocations internes SDK au démarrage et en fonctionnement ; tâche Wi-Fi sur cœur 0. |
| Stockage Wi-Fi | `WIFI_STORAGE_RAM`, NVS Wi-Fi désactivé | Aucun identifiant persistant demandé au driver. |
| lwIP | 4 sockets ; mailbox TCP/IP 32, TCP 6, UDP 6 ; pile TCP/IP 3 072 octets | Ressources internes SDK ; tailles par buffer et pics à mesurer. |
| HTTP standard | Une session + 3 sockets internes ; 2 routes ; pile SDK 4 096 octets, priorité 4, cœur 0 ; backlog 1 | Création/suppression de tâche et buffers SDK ; pas de purge LRU ni linger. |
| Parser HTTP | URI 64, en-têtes 512 ; événements HTTP SDK désactivés | Allocations internes SDK dépendant du contenu dans ces plafonds. |

Ces limites ne sont pas des quotas d’octets par composant. Les régions/capacités
de tas, pics, minimum libre, plus grand bloc libre, fragmentation, cycles de
reconnexion/clients et échecs d’allocation restent à mesurer sur cible. Les
rapports de linker ci-dessous ne représentent pas du tas libre à l’exécution.

Les secrets restent dans `firmware/profiles/wifi.local.defaults`, déjà ignoré.
Le seul exemple versionné contient les deux chaînes vides. Le script ne charge
ce fichier que pour les profils réseau et refuse d’autres clés ; il n’affiche
pas les valeurs. Sans SSID, le démarrage réseau retourne indisponible. Le niveau
de log du tag SDK `wifi` est abaissé à `WARN` avant l’initialisation pour éviter
les messages INFO contenant l’identité de station. Seule l’IPv4 est annoncée.
Changer les secrets exige un répertoire de build neuf : les valeurs existantes
de `sdkconfig` ont priorité sur les defaults. Un `sdkconfig`, ELF, image ou log
provenant d’une configuration réellement renseignée reste local et ne doit pas
être redistribué.

## Vérifications finales et rejeu

Les commandes suivantes ont été exécutées depuis
`C:/Users/{utilisateur}/Documents/Codex/work/treadmill-etape05`, dans l’environnement
PowerShell ESP-IDF épinglé. Le build cible emploie les outils Python
`C:/Espressif/tools/python/v6.1.1/venv/Scripts/python.exe` ; aucun sous-ordre
`flash`, `monitor` ou commande série n’est lancé.

```powershell
& tools/build/build.ps1 -target firmware -Profile network_simulated -BuildDirectory "$PWD/work/build-network-simulated-final"
& tools/build/build.ps1 -target firmware -Profile network_real -BuildDirectory "$PWD/work/build-network-real-final"
& tools/build/build.ps1 -target host -ToolsRoot C:/Users/{utilisateur}/Documents/Codex/work/treadmill-etape02/work -BuildDirectory "$PWD/work/build-host-network"
& work/build-host-network/encoder_fixture.exe | Set-Content -Encoding utf8 work/encoder-fixture.txt
node tests/network/test_encoder_page_contract.js
```

Résultats : **deux builds cible finaux et un build représentatif réussis**, **12/12 CTest**, composant réseau
**5 440 contrôles**, indépendant réseau/délai **31 contrôles**, composant délai
**27 contrôles**, contrat C vers JavaScript **12 contrôles**, tous sans échec au
rejeu final. C11, `-Wall -Wextra -Werror -pedantic` restent actifs. Les erreurs
initiales de dépendances CMake, d’ABI native SDK et de symbole d’asset ont été
corrigées avant ces builds ; les journaux antérieurs ne sont pas des preuves
de réussite. Le premier échec indépendant du calcul de délai et la correction
du code de sortie de son harness restent décrits dans le rapport indépendant.

Le contrôle `clang-format 18.1.8 --dry-run --Werror` passe pour
`bench_network_sdk.c`, `bench_network_deadline.c`, leurs deux en-têtes,
`bench_runtime.c` et `test_network_transport.c`. Les builds finaux ne produisent
aucun avertissement C applicatif. Les configurations fraîches peuvent encore
émettre les notices Kconfig et avertissements de dépendances internes
Wi-Fi/WPA du SDK épinglé ; aucun flag applicatif n’a été affaibli pour les cacher.

Les journaux locaux sont `work/network-simulated-build.log`,
`work/network-real-build.log`, `work/network-host-build.log` et
`work/build-host-network/Testing/Temporary/LastTest.log`. Les sources SDK
inspectées sont notamment `esp_http_server/src/httpd_main.c`, `httpd_txrx.c`,
`httpd_parse.c`, `util/ctrl_sock.c`, `esp_wifi/src/wifi_default.c` et les en-têtes
publics du commit épinglé. Le rendu dans un navigateur réel reste bloqué par
l’environnement de navigation ; les tests JavaScript ne remplacent pas ce rendu.

## Images et mémoire mesurée sur les builds sans identifiants

| Profil | Taille `.bin` | SHA-256 de l’application |
| --- | ---: | --- |
| `network_simulated` | 585 104 octets | `0C8233B5AE95E667BF297E378BFBAF864D40B92310C15B30FE65DE0DED9A6FE1` |
| `network_real` | 609 312 octets | `6E07F6FECA74B6171A1863F028D362649E7E7317A4B14B98C2740A774155A1E0` |

Les deux images sont postérieures à la dernière source SDK formatée. Les maps
locales sont `work/build-network-simulated-final/treadmill_vr_bench.map`
(SHA-256 `267679438C5E3678A59959F3111BBB558617242403AB9EC212BD1FE33309876B`)
et `work/build-network-real-final/treadmill_vr_bench.map`
(`1849B2805FBAE19DCCA64C5D1011B0F9813229691D68D3E30A9A7B9FB9FDE359`).
Les résumés rejouables sont générés par l’outil officiel :

```powershell
& C:/Espressif/tools/python/v6.1.1/venv/Scripts/python.exe C:/esp/v6.1.1/esp-idf/tools/idf_size.py --format json2 work/build-network-simulated-final/treadmill_vr_bench.map
& C:/Espressif/tools/python/v6.1.1/venv/Scripts/python.exe C:/esp/v6.1.1/esp-idf/tools/idf_size.py --format json2 work/build-network-real-final/treadmill_vr_bench.map
```

Une troisième compilation représentative utilise exclusivement le profil
simulé et des valeurs **synthétiques, non vides et sans réseau réel associé**,
conservées dans `work/network-synthetic-compile.defaults`. Elle ne lit ni ne
remplace `firmware/profiles/wifi.local.defaults` et ne constitue pas une image
de livraison. Son objectif est de conserver la branche de démarrage réseau et
ses buffers dans le code généré, sans exécuter Wi-Fi ou HTTP :

```powershell
$synthetic_build = "$PWD/work/build-network-synthetic-compile"
$synthetic_defaults = "$PWD/firmware/sdkconfig.defaults;$PWD/firmware/profiles/network_simulated.defaults;$PWD/work/network-synthetic-compile.defaults"
& tools/build/capture-versions.ps1 -FirmwareOnly
& C:/Espressif/tools/python/v6.1.1/venv/Scripts/python.exe "$env:IDF_PATH/tools/idf.py" --no-ccache -C "$PWD/firmware" -B $synthetic_build -D "SDKCONFIG=$synthetic_build/sdkconfig" -D "SDKCONFIG_DEFAULTS=$synthetic_defaults" -D IDF_TARGET=esp32 build
```

| Région linker | Simulé utilisé / restant | Réel utilisé / restant |
| --- | ---: | ---: |
| DRAM | 46 895 / 133 841 octets | 47 071 / 133 665 octets |
| dont `.data` / `.bss` | 20 479 / 26 416 octets | 20 543 / 26 528 octets |
| IRAM | 64 759 / 66 313 octets | 66 715 / 64 357 octets |
| Code flash | 389 078 octets | 405 298 octets |
| Données flash | 110 624 octets | 116 600 octets |
| RTC SLOW | 64 / 8 128 octets | 64 / 8 128 octets |

Inventaire propre modifiable effectivement lié, par symboles ELF :

| Stockage | Octets |
| --- | ---: |
| `sdk` : réseau, HTTP, session, admission et bookkeeping | 3 592 |
| `target_app` | 1 224 |
| `target_console` | 1 160 |
| `acquisition_stack`, `service_stack` | 4 096 chacun |
| `acquisition_control`, `service_control` | 100 chacun |
| `runtime` | 40 |
| `sensor_backend` | 56 simulé / 12 réel |
| **Total propre modifiable lié** | **14 464 simulé / 14 420 réel** |

La page compte **19 040 octets** envoyés directement depuis la flash ; la
ressource texte liée compte 19 041 octets avec son NUL SDK. L’événement constant
`unavailable_event` ajoute 20 octets en flash. Les déclarations statiques
`station_config` et `callback_event` sont supprimées par l’optimisation dans ces
images à identifiants vides, car la branche de démarrage n’est pas exécutée.
Le build représentatif synthétique conserve bien `station_config` de
184 octets et `callback_event` de 20 octets, en plus du même `sdk` de
3 592 octets. Son total propre modifiable est donc **14 668 octets**. Il produit
une image de **811 472 octets**, SHA-256
`DF4D03D17706DD9069B592BB9327445827074DF4022A0FD0D8F67F27E6BA7C9D`,
et sa map porte l’empreinte
`E22C8312732FCC54256506D8778BE317E96C5462E9EBE0409C54C5BAF7A226CE`.
Sa DRAM est de **51 727 octets** (21 639 `.data`, 30 088 `.bss`), restant
129 009 ; son IRAM est de **87 667 octets**, restant 43 405. Code flash :
569 334 octets ; données flash : 132 676 octets ; RTC SLOW : 64 octets.
Cette preuve supplémentaire qualifie uniquement la génération et le lien de
la branche réseau non vide, sans aucune exécution matérielle. Une future
configuration réellement renseignée doit produire son propre inventaire et sa
propre qualification mémoire ; aucun de ces totaux n’est un budget de pic SDK.
Les piles et objets HTTP/Wi-Fi/lwIP/événement SDK ne sont pas compris dans le
total propre modifiable. L’ensemble des empreintes, régions et symboles est
conservé dans `work/network-sdk-final-evidence.json`.

## Retour arrière et essais différés

Le retour arrière des sources reprend la copie figée
`work/step05-delivery-snapshot-20261130-1640` et retire uniquement les ajouts
réseau/page du manifeste approuvé. Le dépôt original n’a pas été modifié par
ce propriétaire du lot et aucune carte n’a été écrite.

Une restauration matérielle future doit calculer **avant toute écriture**
l’union des secteurs arrondis touchés par l’ancienne et la nouvelle image, lire
les octets supplémentaires et vérifier les empreintes avec la procédure de
préparation existante. L’ancienne sauvegarde de 176 128 octets n’est pas
suffisante pour restaurer octet pour octet une écriture applicative dépassant
585 ko. Il faut restaurer toute l’union sauvegardée, sans effacement global ni
effacement NVS automatique. Cette préparation n’a pas été exécutée avec la
carte débranchée.

À son retour, rester d’abord sur `network_simulated` : mesurer zéro trafic,
lectures/envois partiels et clients lents jusqu’à la fermeture, pertes et
changements IP, saturation, refus de `httpd_queue_work`, arrêt réussi/échoué
avec travail en attente et réemploi de descripteur. Vérifier le délai mural
strict de 250 ms, la continuité d’acquisition, les piles et régions de tas,
puis les cycles de reconnexion et les échecs d’allocation SDK. Le banc réel et
les essais navigateur réel restent des étapes séparées et différées.

