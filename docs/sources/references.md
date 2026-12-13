# Références techniques

Consultation : 22 novembre 2026. Sources primaires. Les versions citées établissent les faits documentés ; elles ne constituent pas encore une configuration de build approuvée. Les descriptions ci-dessous sont des synthèses, pas des extraits normatifs copiés.

| ID | Source | Fait retenu et limite |
| --- | --- | --- |
| ESP-WIFI-54 | [ESP-IDF 5.4.2, tampons Wi-Fi](https://docs.espressif.com/projects/esp-idf/en/v5.4.2/esp32s3/api-guides/wifi.html#wi-fi-buffer-configure) | RX dynamique sur tas à la réception ; tampons dits statiques créés à l’initialisation, pas garantie de stockage à l’édition de liens |
| ESP-WIFI-CLASSIC | [ESP-IDF 5.4.2, Wi-Fi ESP32 classique](https://docs.espressif.com/projects/esp-idf/en/v5.4.2/esp32/api-guides/wifi.html#wi-fi-buffer-configure) | Preuve distincte sur ESP32 classique : RX/management dynamiques, tampons dits statiques init→deinit |
| ESP-WIFI-61 | [ESP-IDF 6.1.1, performance Wi-Fi](https://docs.espressif.com/projects/esp-idf/en/v6.1.1/esp32s3/api-guides/wifi-driver/wifi-performance-and-power-save.html) | La branche consultée ne supprime pas le problème général d’allocation Wi-Fi/lwIP |
| ESP-LWIP | [ESP-IDF 6.1.1, lwipopts.h](https://github.com/espressif/esp-idf/blob/v6.1.1/components/lwip/port/include/lwipopts.h#L90-L96) | Configuration des allocations lwIP via `MEM_LIBC_MALLOC` et `MEMP_MEM_MALLOC` |
| ESP-BOOT | [ESP-IDF 5.4.2, app_startup.c](https://github.com/espressif/esp-idf/blob/v5.4.2/components/freertos/app_startup.c#L76-L79) | Création dynamique de la tâche principale avant `app_main` |
| ESP-I2C | [ESP-IDF 5.4.2, i2c_master.c](https://github.com/espressif/esp-idf/blob/v5.4.2/components/esp_driver_i2c/i2c_master.c#L911) | Contextes de bus et de périphérique alloués par API tas |
| ESP-RTOS | [ESP-IDF 5.4.2, FreeRTOS](https://docs.espressif.com/projects/esp-idf/en/v5.4.2/esp32s3/api-reference/system/freertos_idf.html) | API de tâche statique avec pile/TCB fournis ; ne prouve pas la statique de tout le démarrage ou des autres composants |
| ESP-PSRAM | [ESP-IDF 5.4.2, RAM externe](https://docs.espressif.com/projects/esp-idf/en/v5.4.2/esp32s3/api-guides/external-ram.html) | PSRAM, placement BSS externe, contraintes de cache/DMA et piles internes par défaut ; capacité de carte à confirmer |
| ESP-PSRAM-CLASSIC | [ESP-IDF 5.4.2, RAM externe ESP32](https://docs.espressif.com/projects/esp-idf/en/v5.4.2/esp32/api-guides/external-ram.html) | PSRAM sur interface flash SPI, contraintes cache/tension ; ne prouve pas l’ajout sur une carte WROOM existante |
| ESP-WROOM | [ESP32-WROOM-32, datasheet 3.8](https://documentation.espressif.com/esp32-wroom-32_datasheet_en.html) | ESP32-D0WDQ6 classique ; distinct du S3. La SRAM physique n’est pas une capacité intégralement disponible au firmware |
| ESP-MODULES | [Tableau des modules, ESP-IDF release 4.3](https://docs.espressif.com/projects/esp-idf/en/release-v4.3/esp32/hw-reference/modules-and-boards.html) | WROOM-32 sans PSRAM ; WROVER distinct. Identifier variante et carte avant extension |
| VALVE-OPENVR | [OpenVR Driver API, compatibilité](https://github.com/ValveSoftware/openvr/blob/master/docs/Driver_API_Documentation.md#application-compatibility) | Entrées de pilote et bindings ; les commandes d’un nouveau périphérique ne fusionnent pas automatiquement les contrôleurs existants. Référence `master` non figée pour un build |
| VALVE-FRAME | [Steamworks, compatibilité Steam Frame](https://partner.steamgames.com/doc/steamhardware/steamframe/compatibility) | SteamOS/ARM64 autonome à distinguer de l’hôte PC de streaming |
| AMS-UG-POTUINO | [AS5600 AB-POT, UG0003781-00, p8](https://look.ams-osram.com/m/dea9085545cea895/original/AS5600_AB-POT_UG000378_1-00.pdf) | Adresse I²C 0x36, RAW_ANGLE 0x0C/0x0D et STATUS 0x0B. Ne documente pas ici l’interprétation complète des bits de diagnostic |
| AMS-UG-EK | [AS5600 kit, UG0002542-00](https://look.ams-osram.com/m/4f8342513a447495/original/AS5600_UG000254_2-00.pdf) | Résolution12 bits et filtres configurables. Ne pas en déduire que RAW_ANGLE est sans filtrage ni reprendre les latences exactes de l’ancienne réponse |

Les premières spécifications utilisent 400 kHz comme cible I²C conservatrice de travail, pas la promesse de 1 MHz de l’ancien échange. Le profil matériel doit vérifier fréquence autorisée, pull-up, alimentation et brochage sur les fiches applicables avant de passer le jalon matériel.

La fiche DS000365 à son ancienne adresse officielle renvoie 404 lors de la collecte. Les manuels constructeur ci-dessus soutiennent les registres/résolution ; les seuils et bits de diagnostic, réglages de filtre et limites dynamiques restent à vérifier sur une fiche applicable avant code. Aucune latence capteur chiffrée de l’historique n’est reprise comme fait prouvé.

L’existence de ces API ne prouve aucune compilation, latence, compatibilité runtime ou conformité de la politique mémoire sur la carte du projet. Les constats d’allocations initialement utilisés pour discuter l’interdiction globale restent des faits techniques ; U07/D-09 les autorise désormais dans le périmètre SDK sous qualification. Les sources SDK doivent être figées par version/commit et archivées avec les résultats du futur POC.

## Compléments pour le banc capteur U05

| ID | Source et provenance | Fait retenu |
| --- | --- | --- |
| AMS-DS-V106 | [AS5600 datasheet v1-06, 2018-06-20, auteur ams, copie hébergée par SparkFun](https://cdn.sparkfun.com/assets/f/a/b/b/a/AS5600_Datasheet.pdf) | Résolution 12 bits ; STATUS : MD bit 5, ML bit 4, MH bit 3 ; validité magnétique si MD établi et ML/MH effacés. Période d’échantillonnage interne typique 150 µs ; temps de stabilisation du filtre lent selon SF : 2,2 / 1,1 / 0,55 / 0,286 ms. Les limites de validité et la cohérence du burst doivent être vérifiées sur le montage |
| ESP-HTTP-54 | [ESP-IDF 5.4.2, source httpd_main.c](https://github.com/espressif/esp-idf/blob/v5.4.2/components/esp_http_server/src/httpd_main.c) | `httpd_create` alloue structures et contextes avec `calloc` : les réponses applicatives statiques ne rendent pas le serveur standard sans allocation |
| ESP-HTTP-API | [ESP-IDF 5.4.2, serveur HTTP ESP32](https://docs.espressif.com/projects/esp-idf/en/v5.4.2/esp32/api-reference/protocols/esp_http_server.html) | Cycle de vie du serveur, handlers et arrêt ; les opérations potentiellement bloquantes n’appartiennent pas à la tâche d’acquisition |
| ESP-STA-54 | [ESP-IDF 5.4.2, scénario STA](https://docs.espressif.com/projects/esp-idf/en/v5.4.2/esp32/api-guides/wifi.html#wi-fi-station-general-scenario) | Attendre `IP_EVENT_STA_GOT_IP` avant les sockets ; déconnexion et nouvelle adresse imposent de traiter les connexions devenues invalides |
| ESP-I2C-54 | [ESP-IDF 5.4.2, I²C ESP32](https://docs.espressif.com/projects/esp-idf/en/v5.4.2/esp32/api-reference/peripherals/i2c.html) | Cible de bus au plus 400 kHz ; lecture combinée par écriture/lecture sans STOP intermédiaire et délai d’attente borné. La création standard des contextes reste une dépendance allocatrice |

La lacune historique sur les bits de diagnostic est désormais levée par un document fabricant récupéré sur un hébergement tiers. Le constat antérieur d’URL officielle DS000365 en erreur 404 est conservé : il ne doit pas être confondu avec l’absence actuelle de datasheet. L’exemple Arduino des manuels d’évaluation n’est pas copié comme implémentation ni comme preuve de cohérence atomique.
