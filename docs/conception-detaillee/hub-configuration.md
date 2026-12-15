# Hub de configuration, point d’accès et répartition des réglages

Version de travail du 14 décembre 2026. Les sections 1 à 10 ont d’abord été
rédigées sans code ; l’intégration et les mesures sur carte sont au §11, la
refonte des réglages de vitesse et de sprint (D-27) au §12. Les exigences
correspondantes sont REQ024 à REQ031, SWR038 à SWR056 et TST032 à TST042
dans `requirements/`. Les valeurs chiffrées ci-dessous sont des propositions
à qualifier, pas des performances acquises.

Source : demandes d’Extro du 14 décembre 2026, consignées en U08 et U09 dans
[instructions complémentaires](../sources/instructions-complementaires.md),
puis arbitrages d’Extro du même jour (U10) : AP ouvert, bouton de 10 s, LED
RGB adressable, aucune application, AS5600 alimenté en 3,3 V, canal de
configuration en TCP. Validation finale du même jour (U12, D-25) : 3,3 V
conservé, canal TCP ouvert par le driver retenu, Bluetooth abandonné. Le
reste de la table D-24 (section 6) reste à valider.

## 1. Point de départ

- Le firmware actif est `testbench/as5600_onboard`. Il se connecte en station
  avec un SSID et un mot de passe compilés depuis un fichier local ignoré
  (`CONFIG_ONBOARD_WIFI_SSID` / `_PASSWORD`). La persistance Wi-Fi du SDK en
  NVS est interdite à la compilation. Un mode point d’accès existe
  (`CONFIG_ONBOARD_WIFI_DIRECT_AP`) mais il sert au diagnostic isolé, sans
  portail ni configuration.
- HTTP : GET `/`, `/dashboard.js`, `/api/onboard` et l’export de capture,
  trois sessions, page en flash. Aucune route n’accepte de corps.
- UDP : flux `UD01` sur le port 8082, un abonné, abonnement `US01` renouvelé
  chaque seconde par le PC (D-21). L’en-tête contient un champ réservé de
  32 bits qui doit valoir zéro.
- L’acquisition lit STATUS et RAW ANGLE (registres 0x0B à 0x0D) toutes les
  10 ms. Les registres AGC (0x1A) et MAGNITUDE (0x1B–0x1C) ne sont pas lus.
- Les réglages du driver sont lus dans `steamvr.vrsettings` au chargement
  (D-23) : adresse de l’ESP32, gain, injection maximale, direction, sprint.
- Carte : ESP32-D0WD-V3, flash 4 Mio, partition d’application 1 Mio dont
  environ 826 Ko occupés par le dernier candidat avec page.

Le point d’accès Wi-Fi du PC utilisé pendant les essais de D-23 est un mode
dégradé lié aux conditions de travail ; il n’est pas une topologie du
produit. Le point d’accès de l’ESP32 décrit ici est différent : c’est un mode
de **mise en service**, pas un mode de jeu. Le fonctionnement nominal reste
REQ021 : l’ESP32 est client du routeur de l’utilisateur.

## 2. Modes réseau et point d’accès de configuration

```text
            démarrage
                |
   identifiants en NVS ? --non--> AP_SETUP (portail captif)
                | oui                     ^        |
                v                         |        | identifiants saisis
            STA_CONNECTING --échec 60 s---+        v
                | IP obtenue                   AP_TRY (AP+STA)
                v                                  | succès : IP affichée 30 s
            STA_READY <----------------------------+
                | perte du lien
                v
            STA_RECONNECT --5 min sans IP--> AP_SETUP (STA réessayée
                                             toutes les 5 min sans client AP)
```

- **Entrée en AP** : pas d’identifiants ; ou aucune adresse IP 60 s après le
  démarrage ; ou 5 min sans adresse après une perte de lien ; ou action
  explicite depuis le hub ; ou bouton maintenu 10 s (§8). Une coupure
  courte du routeur ne doit pas faire basculer en AP : le
  cycle de reconnexion de SWR032 reste prioritaire pendant 5 min.
- **Routeur redémarré après l’ESP32** (coupure secteur) : en AP sans client
  connecté, l’ESP32 réessaie les identifiants enregistrés toutes les 5 min.
  Il ne réessaie pas tant qu’un client est associé à l’AP, pour ne pas
  changer de canal pendant une configuration.
- **SSID** `TreadmillVR-XXXX` (4 derniers chiffres hexadécimaux de la MAC),
  canal 1 par défaut, 2 clients au plus, adresse 192.168.4.1/24, serveur
  DHCP du SDK sans passerelle annoncée vers Internet.
- **Sécurité de l’AP** : **AP ouvert** (décision U10). C’est ce que les
  téléphones gèrent le mieux avec un portail captif. Conséquences
  acceptées : pendant la mise en service, toute personne à portée peut
  rejoindre l’AP et voir le hub ; le mot de passe saisi transite en clair
  sur la radio de l’AP. Garde-fous : l’AP n’existe qu’en mise en service,
  2 clients au plus, fermeture 30 s après un raccordement réussi, et le hub
  ne renvoie jamais le mot de passe enregistré.
- **Essai des identifiants** : le formulaire envoie SSID et mot de passe ;
  l’ESP32 passe en AP+STA, tente la connexion pendant 20 s au plus et
  renvoie à la page un résultat explicite : connecté avec l’adresse IP et le
  nom mDNS, mot de passe refusé, réseau introuvable, pas d’adresse DHCP. Les
  identifiants ne sont enregistrés qu’après un succès. En cas de succès,
  l’AP reste ouvert 30 s pour que la page affiche l’adresse, puis se ferme.
  Le téléphone se reconnecte ensuite à son réseau habituel.
- **Liste des réseaux** : un balayage Wi-Fi à la demande, borné à 16
  résultats triés par puissance, sans mot de passe ni BSSID affiché.
- **Station** : le hub reste disponible à l’adresse IP de l’ESP32 et sous un
  nom mDNS `treadmill-xxxx.local` proposé. mDNS est un composant du
  gestionnaire d’Espressif à inventorier sous D-09 ; s’il est refusé,
  l’adresse IP reste annoncée sur la page de fin de configuration et sur la
  console série.

## 3. Portail captif

Le portail ne fait qu’ouvrir automatiquement la page de configuration quand
le téléphone ou le PC rejoint l’AP. Il repose sur trois mécanismes
complémentaires, comme l’exemple `captive_portal` d’ESP-IDF :

1. **Option DHCP 114** (RFC 8910) : l’adresse `http://192.168.4.1/` est
   annoncée par le serveur DHCP du SDK
   (`esp_netif_dhcps_option(..., ESP_NETIF_CAPTIVEPORTAL_URI, ...)`).
   Le support dépend de l’OS ; c’est un complément.
2. **Résolveur DNS captif** : toute requête de type A reçoit l’adresse de
   l’AP, avec une durée de vie courte. Les requêtes AAAA reçoivent une
   réponse vide. Le résolveur est notre code : une tâche statique
   (`xTaskCreateStatic`), un tampon statique de 512 octets, UDP 53, une
   requête traitée à la fois. Il n’existe qu’en mode AP. Le serveur DNS de
   l’exemple ESP-IDF crée sa tâche dynamiquement : il n’est pas repris tel
   quel (D-09).
3. **Redirection HTTP** : les URL de détection connues (Android
   `/generate_204`, Apple `/hotspot-detect.html`, Windows
   `/connecttest.txt` et `/ncsi.txt`, Firefox `/canonical.html` et
   `/success.txt`) et toute URI inconnue reçoivent `302` vers `/` avec un
   court corps, nécessaire à iOS. En mode station, ces redirections sont
   désactivées et une URI inconnue reçoit `404`.

Limite connue : une adresse HTTPS saisie à la main ne peut pas être
redirigée. La page de mise en service doit rappeler l’adresse
`http://192.168.4.1/`.

## 4. Transmission des identifiants sans application

Extro demande une connexion « comme un Chromecast ou un aspirateur
connecté », puis précise (U10) qu’il ne veut pas dépendre d’une
application, encore moins d’une application tierce. Ces produits passent
presque tous par leur application et le Bluetooth ; ce chemin est donc
écarté. Restent les mécanismes que les téléphones et les box offrent sans
rien installer :

| Option | Expérience utilisateur | Application requise | Proposition |
| --- | --- | --- | --- |
| Portail captif (§2, §3) | Rejoindre `TreadmillVR-XXXX`, la page s’ouvre, choisir le réseau, saisir le mot de passe | Aucune : navigateur et réglages Wi-Fi du téléphone | **Chemin principal**, toujours présent |
| WPS bouton-poussoir (`esp_wifi_wps`, PBC) | Appuyer sur le bouton WPS de la box puis appuyer brièvement sur le bouton du tapis : aucune saisie | Aucune | **Retenu en complément** : c’est le seul chemin sans saisie du mot de passe |
| Scan d’un QR code Wi-Fi dans le hub (photo) | Bouton du hub, photo du QR code de la box, SSID et mot de passe préremplis | Aucune : navigateur | **Optionnel, non retenu** : trop coûteux pour le moment (≈ 48 Ko gzip), voir ci-dessous et SWR057 |
| Wi-Fi Easy Connect (DPP) | Scanner un QR code depuis les réglages Wi-Fi d’Android | Aucune sur Android, non pris en charge par iOS | Écarté pour l’instant : pas d’iOS, QR à imprimer par appareil |
| Provisionnement BLE Espressif | Application *ESP BLE Provisioning* | Oui, tierce | Écarté (U10) |
| SmartConfig / ESP-Touch | Application ESP-Touch | Oui, tierce ; v1 non chiffré | Écarté |
| Web Bluetooth depuis une page | Page web hébergée en HTTPS | Non, mais Chrome uniquement, pas d’iOS, page Internet à maintenir | Écarté |
| Application maison | Sur mesure | Oui | Écarté (U10) |

### Coût d’un provisionnement Bluetooth (question U11)

Garder le Bluetooth pour transmettre les identifiants impliquerait :

| Poste | Impact | Source ou méthode |
| --- | --- | --- |
| RAM pendant le provisionnement | Environ 90 Ko de moins : 230 Ko libres en station seule contre 140 Ko avec BLE et Wi-Fi | Mesures d’Espressif sur ESP32 (exemples *station* et *provision*) |
| RAM après le provisionnement | Récupérable en arrêtant le provisionnement et en libérant la mémoire du contrôleur Bluetooth jusqu’au redémarrage | API `esp_bt_controller_mem_release` |
| Flash | Pile NimBLE, contrôleur Bluetooth et protocomm : plusieurs centaines de Ko, estimés à 250–400 Ko, à mesurer sur un build | Estimation, non mesurée |
| Partition | L’application occupe 826 Ko sur 1 Mio : le BLE ne tient pas. Il faut une nouvelle table de partitions (par exemple 1,5 à 2 Mio pour l’application, la flash fait 4 Mio), donc un flash complet et une mise à jour de la procédure de récupération APP-only | Mesure du dernier candidat |
| Radio | Wi-Fi et Bluetooth partagent la même antenne en temps partagé pendant le provisionnement | Coexistence ESP32 |
| Firmware | Modéré : composant `espressif/network_provisioning` à intégrer, épingler et inventorier sous D-09 | Composant Espressif |
| Côté téléphone, sans application tierce | Soit une **page Web Bluetooth** hébergée en HTTPS (Chrome sur Android, Windows, macOS ; **pas d’iPhone**, Safari ne gère pas Web Bluetooth), avec le protocole d’Espressif (SRP6a + AES-GCM) à réimplémenter en JavaScript ou un protocole ouvert plus simple et non chiffré comme Improv Wi-Fi ; soit une **application maison** Android et iOS, avec compte développeur Apple, publication et maintenance | — |

Conclusion : sans application, le Bluetooth ne couvre pas l’iPhone. Il
coûte une partition plus grande, environ 90 Ko de RAM pendant la mise en
service et un client à développer, pour un bénéfice limité à Android et
aux PC. Le portail captif et le WPS restent recommandés.

### Scan d’un QR code Wi-Fi dans le hub (optionnel, non retenu)

> **Note** : fonction étudiée et prototypée le 14 décembre 2026 (commit
> f3f7195, annulé), puis écartée par Extro car **trop coûteuse pour le
> moment** : environ 48 Ko gzip, soit une application portée d’environ
> 886 à 934 Ko sur une partition de 1 Mio. Elle reste une option si la
> partition d’application est agrandie. Exigence non normative : SWR057.

- **Besoin** : préremplir le SSID et le mot de passe en photographiant le
  QR code Wi-Fi de la box (au dos de la box, ou partagé par un autre
  téléphone), au lieu de les saisir.
- **Format** : texte en clair `WIFI:T:<WPA|WEP|nopass>;S:<ssid>;P:<mot de passe>;H:<true|false>;;`,
  champs dans un ordre quelconque, valeurs éventuellement entre guillemets,
  échappements `\;` `\:` `\,` `\\` `\"`. Un QR code Wi-Fi vaut donc le mot de passe lui-même.
- **Caméra** : le flux vidéo en direct (`getUserMedia`) exige HTTPS ; le hub
  est en HTTP sur 192.168.4.1 et la mini-fenêtre du portail captif le
  bloque souvent. On utilise donc un champ fichier
  `<input type="file" accept="image/*" capture="environment">`, qui ouvre
  l’appareil photo sur Android comme sur iPhone.
- **Décodage** : image réduite à 1024 px de côté (puis 640 px en second
  essai) pour la mémoire du téléphone ; `BarcodeDetector` quand le
  navigateur l’offre (Chrome Android, 0 Ko), sinon jsQR 1.4.0
  (Apache 2.0, minifié : 130 Ko, **≈ 47,7 Ko gzip**) embarqué et servi en
  `/qr.js`, chargé seulement au premier scan et mis en cache.
- **Sécurité et ergonomie** : les champs sont seulement préremplis,
  l’utilisateur clique toujours sur « Essayer » ; messages distincts pour
  « aucun QR code lisible » et « QR code non Wi-Fi ».
- **Variante sans coût** : `BarcodeDetector` seul, sans jsQR : 0 Ko, mais
  ni iPhone ni Firefox.

### WPS bouton-poussoir

- **Déclenchement** : appui court de 1 à 3 s sur le bouton du tapis (§8),
  ou bouton « Connexion WPS » du hub en mise en service.
- **Fenêtre** : 2 min, signalée par la LED (§8). L’utilisateur appuie sur
  le bouton WPS de sa box pendant cette fenêtre, avant ou après.
- **Résultat** : succès, échec, expiration ou plusieurs box en WPS en même
  temps (refus de sécurité de PBC). Les identifiants obtenus suivent le même
  chemin que le portail : enregistrés en NVS seulement après obtention
  d’une adresse IP. Le résultat est visible sur la LED et, si un client est
  connecté au portail, dans le hub.
- **Mode** : WPS fonctionne en station. Si l’AP de mise en service est
  ouvert, il est suspendu pendant la fenêtre WPS si le SDK ne permet pas
  WPS en AP+STA ; ce point est à vérifier sur la version épinglée.
- **Code PIN** : non proposé (faible sécurité, saisie nécessaire).
- **Limites** : certaines box ont WPS désactivé par défaut ou le désactivent
  après un délai ; WPS ne fonctionne pas avec WPA3 seul. Le portail captif
  reste alors le chemin complet. La compatibilité avec la Livebox d’Extro
  est à vérifier.
- **Coût** : faible, dans la pile Wi-Fi du SDK ; aucune pile Bluetooth et
  aucun agrandissement de la partition d’application ne sont nécessaires.

## 5. Hub de configuration et de tests

La page actuelle devient un hub à onglets servi depuis la flash, sans
ressource externe. Il garde les contraintes déjà qualifiées : HTML et
script séparés, script précompressé gzip, trois sessions HTTP, réponses
bornées, acquisition indépendante de HTTP.

| Onglet | Contenu | Routes proposées |
| --- | --- | --- |
| État | Tableau de bord actuel : angle, vitesse, phase, état magnétique, compteurs | `GET /api/onboard` (contrat JSON 1 inchangé) |
| Wi-Fi | Mode courant, SSID, RSSI, IP, balayage, saisie et essai des identifiants, oubli du réseau | `GET /api/wifi`, `POST /api/wifi/scan`, `POST /api/wifi/connect`, `POST /api/wifi/forget` |
| Aimant | Test de compatibilité et de position (§7) | `POST /api/magnet/start`, `GET /api/magnet` |
| Tapis | Direction de montage, diamètre du rouleau | `GET`/`POST /api/profile` |
| Jeu | Mesure de la vitesse de marche (= joystick à fond), injection maximale en pourcentage, sprint (clic ou maintien, début, hystérésis), échelle visuelle avec la vitesse en direct (§12) | `GET`/`POST /api/profile`, `GET /api/calib`, `POST /api/calib/start`, `POST /api/calib/cancel` |
| Driver | Connexion TCP de configuration, génération de profil offerte et dernier acquittement du driver (§6) | `GET /api/driver` (schéma `driver/2`) |
| Système | Version du firmware, `boot_id`, mémoire, état de la LED, luminosité, redémarrage, réinitialisation | `GET /api/system`, `POST /api/system/reboot`, `POST /api/system/reset` |

Règles communes :

- Les écritures sont des `POST` au corps `application/x-www-form-urlencoded`
  de 512 octets au plus, lu dans un tampon statique ; tout dépassement
  donne `413`. Chaque champ est validé (type, bornes, longueur) avant toute
  écriture ; une requête invalide ne modifie rien et la réponse nomme le
  champ refusé.
- Une écriture de profil est atomique : nouvelle version complète, somme de
  contrôle, puis bascule. Une coupure pendant l’écriture laisse l’ancienne
  version valide.
- Aucun secret n’est renvoyé : le mot de passe Wi-Fi n’apparaît ni dans les
  réponses, ni dans les journaux, ni dans la page.
- Les actions destructrices (oubli du réseau, réinitialisation) demandent
  une confirmation dans la page et redémarrent l’ESP32 après la réponse.
- Le JSON 1 de `/api/onboard` n’est pas modifié ; les nouvelles routes ont
  leurs propres schémas versionnés.
- Protection contre une page tierce qui écrirait dans le hub depuis le
  navigateur de l’utilisateur : les `POST` refusent un en-tête `Origin`
  présent et différent de l’hôte servi.

## 6. Répartition de la configuration entre l’ESP32 et le driver

### Constat

Aujourd’hui tout réglage de jeu est dans `steamvr.vrsettings`, un fichier
JSON caché dans le dossier Steam, relu seulement au démarrage de SteamVR.
Le hub ouvre la possibilité d’un seul endroit de réglage, depuis un
téléphone. La question est de savoir où chaque réglage doit vivre.

### Critère de répartition

Un réglage appartient à l’appareil qui en est la cause physique :

- ce qui décrit **le tapis** (montage, mécanique, capteur) suit le tapis et
  vit dans l’ESP32 ;
- ce qui décrit **l’expérience de jeu** est une préférence de l’utilisateur :
  proposé dans l’ESP32 aussi, pour qu’il se règle depuis le hub et suive le
  tapis d’un PC à l’autre ;
- ce qui décrit **le PC, SteamVR ou la manette** reste dans le driver, car
  l’ESP32 ne peut pas le connaître ou parce qu’il faut le connaître avant
  de joindre l’ESP32.

### Table proposée

| Réglage | Clé actuelle | Propriétaire proposé | Raison |
| --- | --- | --- | --- |
| Identifiants Wi-Fi, nom d’appareil | Kconfig local | ESP32 | Nécessaires avant tout réseau |
| Direction du montage | `direction` | ESP32 (profil tapis) | Dépend du sens de pose du capteur |
| Diamètre du rouleau | `roller_diameter_mm` | ESP32 (profil tapis) | Propriété mécanique du tapis |
| Vitesse de marche de référence (§12) | — | ESP32 (profil jeu) | Mesurée depuis le hub ; sert de base aux pourcentages |
| Pleine échelle du stick (vitesse ↔ profondeur) | `stick_full_scale_deg_per_s` | ESP32 (profil jeu, en % de la marche), poussé au driver | Réglé par l’utilisateur depuis le hub |
| Injection maximale | `max_injection` | ESP32 (profil jeu), poussé au driver | Idem |
| Sprint : activé, seuil, hystérésis (en % de la marche), mode, impulsion | `sprint_*` | ESP32 (profil jeu), poussé au driver | Idem |
| Injection activée | `injection_enabled` | Driver | Interrupteur local de sécurité du PC |
| Adresse de l’ESP32, port local | `esp32_host`, `local_udp_port` | Driver | Nécessaire pour joindre l’ESP32 |
| Main ciblée, chemins d’axes, toucher forcé | `target_hand`, `stick_axis_paths`, `force_thumbstick_touch` | Driver | Dépend de la manette et de SteamVR |
| Cadence de republication, débogage, journaux | `republish_hz`, `debug_*`, `log_*` | Driver | Réglages techniques du PC |
| Seuils de fraîcheur et de reprise D-21 | constantes | Code du driver, non configurable | Sécurité validée par D-21 |

La vitesse est convertie en profondeur de stick par le driver ; seule la
valeur de configuration voyage. L’ESP32 ne calcule pas l’injection et ne
connaît pas la manette.

### Canal dédié en TCP

Extro demande un lien TCP pour garantir l’envoi et la réception (U10), et
se demande si l’ESP32 peut l’ouvrir ponctuellement, à sa demande.

**Réponse : c’est possible, mais je recommande l’inverse.** L’ESP32 connaît
l’adresse du PC grâce à l’abonnement `US01` ; il pourrait donc se connecter
à un port TCP ouvert par le driver. Cela impose au driver d’écouter en
serveur dans vrserver. Le pare-feu Windows bloque par défaut les connexions
entrantes vers un programme : il faudrait une règle ou accepter une invite
au premier lancement, et le réseau doit être classé « privé ». C’est la
première chose qui casse chez un utilisateur. À l’inverse, une connexion
**sortante** du PC vers l’ESP32 passe sans réglage.

Proposition : le driver ouvre une connexion TCP vers l’ESP32 et la garde
ouverte ; l’ESP32 y pousse le profil **quand il veut**. Pour l’utilisateur
et pour le firmware, c’est équivalent à un envoi à la demande de l’ESP32,
sans serveur côté PC.

| Élément | Proposition |
| --- | --- |
| Port | TCP 8083 sur l’ESP32, en station seulement |
| Clients | Un seul, et seulement depuis l’adresse IP de l’abonné `US01` courant ; un autre client est refusé |
| Ouverture | Par le driver, dès la première trame `UD01` valide ; nouvel essai après 1 s, puis 2 s, puis toutes les 5 s en cas d’échec |
| Messages | Binaires, taille fixe, champs décodés un par un. En-tête `TC01`, type, longueur, `session` du flux UDP |
| `PROF` (ESP32 → PC) | Profil complet : version de schéma, génération (non nulle, incrémentée à chaque écriture), valeurs à largeur fixe, CRC-32 du profil |
| `PACK` (PC → ESP32) | Acquittement d’une génération : `APPLIQUE`, `DIFFERE_EN_MOUVEMENT`, `REFUSE_BORNES` ou `SCHEMA_INCONNU`. Un profil différé reçoit un second `PACK` quand il est appliqué |
| Vie du lien | Aucun message périodique sur TCP : l’abonnement `US01`, déjà renouvelé chaque seconde en UDP (D-21), sert de preuve de vie. L’ESP32 ferme la connexion TCP quand l’abonnement expire (3 s) |
| Envoi | À l’acceptation de la connexion, puis après chaque écriture du profil |
| Changement de session | Un nouveau `boot_id` de l’ESP32 ferme la connexion ; le driver la rouvre et reçoit le profil courant |

TCP garantit que les octets arrivent dans l’ordre ou que la connexion
tombe. Il ne garantit pas que le driver a **appliqué** le profil : c’est le
rôle de `PACK`. Le CRC protège contre une incohérence entre la version
stockée et la version lue, pas contre le transport.

Le flux temps réel `UD01` reste en UDP et inchangé : TCP retransmet et
retarde, ce qui est bon pour un réglage et mauvais pour une mesure qui
doit être fraîche (D-21). Une perte du lien TCP n’arrête pas le flux UDP
ni le mouvement : le driver garde son dernier profil valide.

Côté ESP32, le service réseau existant gère la socket d’écoute et la
socket client en mode non bloquant, avec des tampons statiques de 128
octets. Le service ne touche ni le bus I²C ni le flux de mesure.

### Coût du canal TCP sur l’ESP32

Extro accepte le TCP à condition qu’il ne dégrade pas les performances
(U11). Estimation, à confirmer par mesure (TST038) :

| Ressource | Coût | Ordre de grandeur |
| --- | --- | --- |
| Sockets lwIP | 2 de plus (écoute + client). Le profil actuel en utilise 8 sur 8 (3 sessions HTTP, 3 internes HTTP, 2 pour le flux) : `CONFIG_LWIP_MAX_SOCKETS` passe de 8 à 10, la valeur par défaut d’ESP-IDF | Une entrée de table par socket |
| RAM SDK | Deux blocs de contrôle TCP et des tampons uniquement pendant un envoi. Un profil fait moins de 128 octets : une seule trame, loin des fenêtres TCP | Environ 1 Ko au repos, quelques centaines d’octets en plus pendant un envoi |
| RAM propre | Deux tampons statiques de 128 octets | 256 octets |
| Tâche | Aucune : le service réseau existant interroge les sockets non bloquantes à sa cadence de 10 ms | 0 |
| CPU et radio en régime établi | Aucun trafic : la vie du lien passe par `US01` | 0 trame par seconde |
| CPU et radio à un changement de profil | Un `PROF` (moins de 128 octets), un `PACK` et leurs acquittements TCP | 4 trames, une fois, contre 100 trames UDP par seconde pour la mesure |
| À l’ouverture | Poignée de main TCP et premier `PROF` | Moins de 10 trames, une fois par session |

L’acquisition reste sur le cœur 0 ; la pile réseau et le service sont sur
le cœur 1. Le flux UDP à 100 Hz n’attend jamais le TCP : il passe par sa
propre socket, et TCP n’envoie rien en régime établi. Le seul risque est
une retransmission TCP sur un lien dégradé, qui ne porte que sur une trame
de moins de 128 octets. Pour comparaison, une seule recharge de la page du
hub transmet environ 4 Ko.

Alternatives écartées : maintien du lien par un `PING` TCP chaque seconde
(trafic inutile, `US01` suffit) ; messages de configuration sur UDP avec
acquittement et répétitions (premier jet, remplacé à la demande d’Extro) ;
connexion ouverte par l’ESP32 vers un serveur du driver (pare-feu) ;
lecture HTTP `GET /api/profile` par le driver (client HTTP dans le driver,
trois sessions HTTP déjà sensibles, pas de notification de changement).

### Règles de sécurité côté driver

- Le driver borne chaque valeur reçue avec ses propres limites (par exemple
  `max_injection` dans [0, 1]) ; hors bornes, le profil entier est refusé et
  le dernier profil valide est conservé.
- Un nouveau profil n’est appliqué que lorsque la vitesse publiée est nulle
  ou que la machine D-21 est hors mouvement. Sinon l’acquittement est
  `DIFFERE_EN_MOUVEMENT` et l’application attend le prochain arrêt. Un
  changement de gain en pleine course ne peut donc pas faire bondir le
  joueur.
- Tant qu’aucun profil valide n’a été reçu pour la session courante, le
  driver utilise les valeurs de `steamvr.vrsettings` ; avec les valeurs par
  défaut du dépôt (gain nul), l’injection reste nulle. Un firmware sans le
  port TCP 8083 reste donc compatible.
- `injection_enabled` reste local au PC : l’ESP32 ne peut pas activer
  l’injection à distance.
- L’arrêt D-21 reste prioritaire sur toute configuration.

### Ce que l’utilisateur voit

Dans l’onglet Driver du hub : « Driver connecté depuis 192.168.1.20,
profil 7 appliqué » ou « profil 8 en attente : joueur en mouvement ». Dans
le journal du driver : chaque génération appliquée ou refusée, avec la
cause.

## 7. Test de compatibilité et de position de l’aimant

### Principe physique

L’AS5600 règle un gain interne (AGC) pour compenser l’intensité du champ.
Le registre AGC (0x1A) vaut de 0 à 255 en alimentation 5 V et de 0 à 128 en
3,3 V. Un AGC proche du minimum signale un champ trop fort (aimant trop
puissant ou trop proche) ; proche du maximum, un champ trop faible. Les bits
de STATUS le confirment : MD aimant détecté, ML gain maximal atteint
(trop faible), MH gain minimal atteint (trop fort). Le registre MAGNITUDE
(0x1B–0x1C) donne l’amplitude du CORDIC. La fiche technique indique une
plage de champ de 30 à 90 mT, un entrefer typique de 0,5 à 3 mm selon
l’aimant, un excentrement maximal de 0,25 mm pour un aimant de 6 mm, et
recommande de régler la distance pour placer l’AGC vers le milieu de sa
plage.

### 3,3 V ou 5 V ?

L’AGC est le gain automatique du capteur : il amplifie plus ou moins le
signal des sondes à effet Hall pour le garder constant, et compense
l’entrefer, la température et le vieillissement de l’aimant. Sa valeur dit
donc combien le capteur doit « tendre l’oreille ».

Alimenter l’AS5600 en 5 V ne donne pas une meilleure mesure. La fiche
technique donne la même résolution (12 bits), la même plage de champ
(30–90 mT) et la même non-linéarité (±1°) pour les deux modes ; seule
l’échelle du registre AGC passe de 0–128 à 0–255, une graduation plus fine
d’un indicateur et non un gain de précision. En 5 V, le seuil haut d’entrée
I²C vaut 0,7 × 5 V = 3,5 V, au-dessus des 3,3 V de l’ESP32, dont les broches
ne tolèrent pas le 5 V : il faudrait un adaptateur de niveau. Le 3,3 V est
conservé, avec VDD3V3 relié à VDD5V comme l’exige la fiche technique.

### Lecture sans perturber l’acquisition

La tâche d’acquisition reste seule propriétaire du bus I²C. Une lecture
supplémentaire de AGC et MAGNITUDE (3 octets) est planifiée par elle, à
10 Hz au plus, dans un créneau qui ne retarde pas la lecture d’angle
suivante. Son échec n’invalide pas l’angle ; il est compté à part. L’AS5600
est alimenté en 3,3 V (déclaration d’Extro, U10) : le maximum de l’AGC
vaut donc 128. En 3,3 V, la fiche technique demande de relier VDD3V3 à
VDD5V ; le câblage du breakout reste à vérifier sur la carte.

### Déroulement du test

1. L’utilisateur ouvre l’onglet Aimant et lance le test.
2. Une jauge AGC en direct, colorée par zone, aide à régler la distance.
3. La page demande de faire tourner le rouleau d’au moins 3 tours sur
   10 s environ. Le firmware agrège, sans historique : AGC minimal, maximal
   et moyen, MAGNITUDE minimale et maximale, nombre d’échantillons avec ML,
   MH ou sans MD, secteurs angulaires visités (16 secteurs, un mot de
   16 bits).
4. Le verdict s’affiche avec un conseil.

### Verdict proposé (seuils en pourcentage du maximum de l’AGC, soit 128 en 3,3 V, à calibrer)

| Verdict | Condition sur tout le tour | Conseil affiché |
| --- | --- | --- |
| Absent | MD absent sur au moins un échantillon | Vérifier la présence et l’aimantation diamétrale |
| Trop faible | ML vu, ou AGC max > 90 % (115) | Rapprocher l’aimant ou en prendre un plus puissant |
| Trop fort | MH vu, ou AGC min < 10 % (13) | Éloigner l’aimant ou en prendre un moins puissant |
| Limite | AGC entre 10 et 25 % (13–32) ou entre 75 et 90 % (96–115) | Fonctionne, faible marge : ajuster la distance |
| Décentré | Écart de MAGNITUDE sur le tour > 15 % de sa moyenne | Recentrer l’aimant sur l’axe ou corriger son inclinaison |
| Incomplet | Les 16 secteurs n’ont pas été vus | Faire un tour complet de plus |
| Compatible | Aucun des cas ci-dessus, AGC entre 25 et 75 % (32–96) | Aimant compatible et bien placé |

« Compatible » répond à la question de l’utilisateur : l’aimant donne un
champ dans la plage du capteur, à cette distance, sur tout le tour, avec une
marge de réglage. Les seuils de 10, 25, 75, 90 et 15 % sont des valeurs de
départ ; ils doivent être calibrés sur le banc avec au moins trois aimants
ou entrefers connus avant d’être considérés comme fiables.

## 8. Bouton et LED d’état

Décision U10 : un bouton maintenu 10 s force le retour en point d’accès ;
une LED RGB adressable, à ajouter au montage, indique l’état du module en
permanence et sert au débogage.

### Bouton

| Appui | Effet |
| --- | --- |
| Court, 1 à 3 s | Lance une fenêtre WPS de 2 min (§4) |
| Maintenu, de 3 à 10 s | Compte à rebours visible sur la LED ; relâcher annule |
| Maintenu 10 s | Efface les identifiants Wi-Fi, conserve les profils tapis et jeu, redémarre en mise en service (AP_SETUP) |

- **Broche** : un bouton dédié vers la masse avec pull-up interne est
  recommandé. Le bouton BOOT (GPIO0) de la carte peut servir, à condition
  d’être appuyé seulement après le démarrage : maintenu à la mise sous
  tension, il fait entrer l’ESP32 en mode de téléchargement ROM. La broche
  est fixée dans le contrat matériel de la carte.
- **Lecture** : échantillonnée toutes les 10 ms par la tâche de service
  existante, anti-rebond de 50 ms, sans interruption ni nouvelle tâche.
- **Sûreté** : l’effacement n’agit que sur l’enregistrement des
  identifiants (§9), par écriture atomique. Il ne touche jamais au reste de
  la NVS.

### LED RGB adressable

- **Composant proposé** : une LED WS2812B ou SK6812 (un fil de données),
  pilotée par le périphérique RMT d’ESP-IDF avec l’encodeur d’octets du
  SDK. Trame statique de 3 octets. Le composant `espressif/led_strip`
  n’est pas utilisé, pour rester dans le périmètre SDK de D-09. Le RMT
  génère la trame en matériel : pas d’attente active ni de lecture I²C
  retardée.
- **Électrique** : alimentée en 5 V, une WS2812B attend un niveau haut d’au
  moins 0,7 × VDD, soit 3,5 V, au-dessus des 3,3 V de l’ESP32. Choisir une
  LED spécifiée pour 3,3 V, l’alimenter en 3,3 V si sa fiche le permet, ou
  ajouter un adaptateur de niveau. Prévoir une résistance série sur la
  donnée et un condensateur de découplage.
- **Luminosité** : plafonnée à 25 % par défaut, réglable dans le hub
  (onglet Système), extinction possible hors défaut.
- **Mise à jour** : la tâche de service calcule l’état affiché et l’envoie
  au RMT au plus à 50 Hz. Les motifs sont décrits par une table constante
  en flash.
- **Lisibilité** : chaque état combine une couleur et un rythme distincts,
  pour rester lisible par une personne qui distingue mal les couleurs. Le
  hub affiche le nom et le code de l’état courant, et la console série le
  journalise à chaque changement.

### Séquences proposées

Un seul état est affiché, le plus prioritaire. Priorité 1 = la plus haute.

| Priorité | État | Couleur | Rythme |
| --- | --- | --- | --- |
| 1 | Défaut fatal (NVS illisible, erreur SDK non récupérable) | Rouge | Fixe |
| 2 | Bouton maintenu de 3 à 10 s | Violet | Clignotement qui accélère de 1 à 5 Hz |
| 2 | Bouton maintenu 10 s, effacement en cours | Violet | Fixe 1 s puis redémarrage |
| 3 | Capteur absent ou erreur I²C répétée | Rouge | 2 éclats brefs toutes les 2 s |
| 4 | Aimant absent, trop faible ou trop fort (STATUS) | Orange | 2 éclats brefs toutes les 2 s |
| 5 | Démarrage | Blanc | Fixe jusqu’au premier état réseau |
| 6 | Mise en service, aucun client sur l’AP | Bleu | Respiration lente, 3 s |
| 6 | Mise en service, client connecté au portail | Bleu | Respiration rapide, 1 s |
| 6 | Fenêtre WPS ouverte | Cyan | Clignotement 2 Hz |
| 6 | Essai d’identifiants en cours | Jaune | Clignotement 2 Hz |
| 6 | Essai réussi | Vert | 3 éclats rapides |
| 6 | Essai ou WPS échoué | Rouge | 3 éclats rapides, puis retour à l’état précédent |
| 7 | Station, connexion au routeur en cours | Jaune | Clignotement 1 Hz |
| 7 | Station connectée, aucun driver abonné | Vert | Fixe faible |
| 7 | Driver abonné, profil appliqué | Vert | Fixe |
| 7 | Driver abonné, profil en attente ou refusé | Vert | Fixe avec un éclat orange toutes les 2 s |
| 7 | Rouleau en mouvement | Vert | Respiration dont le rythme suit la vitesse |
| 8 | Test d’aimant en cours | Couleur du verdict instantané : vert, orange ou rouge | Fixe |

Le motif de mouvement ne doit jamais masquer un défaut : les priorités 1
à 4 l’emportent toujours. Les couleurs, rythmes et priorités sont des
propositions à valider sur le montage réel.

## 9. Stockage persistant et mémoire

- Un espace NVS propre à l’application (`tvr_cfg`) contient quatre
  enregistrements versionnés avec CRC : identifiants Wi-Fi, profil tapis,
  profil jeu, réglages de l’appareil (luminosité de la LED). La persistance Wi-Fi du SDK reste désactivée
  (`CONFIG_ESP_WIFI_NVS_ENABLED=n`) : notre code passe les identifiants au
  driver Wi-Fi au démarrage.
- La NVS n’est jamais effacée automatiquement. Une NVS illisible donne un
  démarrage en AP avec un message dans le hub, pas un effacement silencieux.
- Sans chiffrement de la flash, le mot de passe Wi-Fi est lisible par
  quiconque lit physiquement la flash. Cette limite est documentée ; le
  chiffrement de la flash est un point ouvert.
- Les identifiants compilés restent possibles pour les builds de banc ; ils
  ne sont utilisés que si la NVS ne contient aucun identifiant.
- Mémoire, selon D-09 : DNS captif, tampons de corps POST et TCP, agrégats
  du test aimant, trame LED et profils sont statiques. Les composants SDK
  ajoutés (NVS, AP, DHCP serveur, balayage, WPS, RMT, sockets TCP, mDNS si
  retenu) sont inventoriés et qualifiés
  comme les autres. Taille revérifiée avec le hub complet : application de
  **886 Ko** sur la partition de 1 Mio (§11).

## 10. Décisions et points ouverts

Tranché par Extro le 14 décembre 2026 (U10) :

- AP de mise en service **ouvert** ;
- bouton maintenu **10 s** : retour en point d’accès ;
- **LED RGB adressable** avec séquences de couleur et de clignotement ;
- **aucune application**, encore moins tierce : BLE retiré, WPS retenu ;
- **AS5600 en 3,3 V** : maximum de l’AGC à 128 ;
- D-24 validée comme **premier jet**, avec un **canal de configuration en
  TCP**.

Tranché ensuite (U12, D-25) : AS5600 en 3,3 V conservé, canal TCP ouvert
par le driver retenu, Bluetooth abandonné.

Écarté pour le moment (14 décembre 2026) : le **scan d’un QR code Wi-Fi**
dans le hub, trop coûteux (≈ 48 Ko gzip, application à ≈ 934 Ko sur
1 Mio). Il reste documenté en option au §4 et dans SWR057.

Tranché ensuite sur carte (14 décembre 2026, D-26) : profil de bus I²C du
hub, envoi UD01 immédiat sans rattrapage des lignes périmées et console
silencieuse. Les mesures sont au §11.

Encore ouverts :

1. **Détail de D-24** : table du §6. Le canal TCP est retenu (U12) ; sa
   non-dégradation reste à mesurer (TST038).
2. **Délais de repli** : 60 s au démarrage et 5 min après une perte.
3. **Broches** du bouton et de la LED, modèle de LED et adaptation de
   niveau.
4. **Séquences de la LED** : couleurs, rythmes et priorités du §8.
5. **WPS** : compatibilité avec la Livebox et en AP+STA.
6. **AGC** : 128 lu en continu sur la carte, soit le maximum en 3,3 V.
   Cette valeur peut traduire un champ faible ; elle est à vérifier avec
   plusieurs aimants et entrefers (TST037) avant de régler les seuils du §7.
7. **Pertes en mode AP** : environ 15 % des trames UD01 perdues quand le PC
   est client du point d’accès. Le mode station est le mode nominal ;
   l’AP reste un mode de mise en service.
8. **Découverte de l’ESP32 par le driver** : aujourd’hui `esp32_host` est
   saisi à la main. Une découverte mDNS ou par diffusion UDP éviterait cette
   étape ; elle n’est pas spécifiée ici.
9. **Réglages de vitesse et de sprint (D-27, §12)** : seuils de la mesure de
   marche (20 °/s, 12 %, 3 s + 3 s, 30 s) à calibrer sur le tapis (TST043) ;
   chaîne hub → TC01 → driver à essayer de bout en bout (TST044). La
   direction de montage du profil ESP32 n’est pas transmise par TC01 : le
   driver garde son réglage `direction`.

## 11. Intégration et résultats sur carte

Branche `feature/hub-integration`, essais sur la carte d’Extro le
14 décembre 2026, profil `hub_real`. Ces résultats sont partiels : ils ne
remplacent pas les procédures TST032 à TST042.

| Point | Réglage retenu | Résultat mesuré |
| --- | --- | --- |
| Bus I²C (profil hub) | 100 kHz, attente 10 ms, durée maximale 5 ms, pull-ups internes. Wi-Fi, lwIP, httpd et DNS épinglés sur le cœur 0 | **0 erreur** I²C en rotation, hub ouvert. L’épinglage seul ne supprimait pas les dépassements |
| Flux UD01 en station | Tâche `hub_udp` dédiée (cœur 0, priorité 6), réveillée à chaque créneau par l’acquisition. Envoi immédiat des lignes les plus récentes, **2 lignes de retard au plus**, ligne de plus de **50 ms** rejetée et comptée (`ud01_skipped`) | **990/990** trames reçues, âge médian **0,3 ms**, p99 **6,7 ms** |
| Flux UD01 en point d’accès | Identique | Environ **15 %** de pertes : mode de mise en service seulement |
| Console série | Niveau de journal WARN (application et bootloader), rapport console désactivé (`CONFIG_BENCH_HUB_CONSOLE_REPORT=n`) | Console **silencieuse** en régime établi |
| En-têtes HTTP | `CONFIG_HTTPD_MAX_REQ_HDR_LEN=1024`, URI 128 | Plus d’erreur « Header fields are too long » avec les navigateurs courants |
| Routes | `/api/wifi/try` pour l’essai du portail, `/api/live` à 10 Hz, 404 JSON pour toute route `/api/*` inconnue | Vérifié au navigateur |
| AGC et MAGNITUDE | Dernière valeur valide conservée quand une lecture échoue ou revient à 0 | AGC stable à **128**, à vérifier (§10) |
| Taille | Hub complet, ressources gzip embarquées | Application de **886 Ko** sur 1 Mio |

Pourquoi l’envoi immédiat : une trame UD01 sert à SteamVR à l’instant où
elle arrive. Une ligne retardée de plus de 50 ms décrit un mouvement passé ;
la rattraper ajouterait de la latence sans information utile. Les compteurs
`ud01_skipped` et `ud01_send_fail` restent visibles dans `/api/live`.

## 12. Réglage de la vitesse de marche et du sprint (D-27)

Demande d’Extro du 14 décembre 2026 (U13, REQ032) : rendre les réglages du
hub plus simples. Proposition implémentée sur la branche dédiée, à valider
sur le tapis : SWR058, SWR059, TST043, TST044.

### Constat de départ

- L’onglet Jeu demandait une pleine échelle et un seuil de sprint en mm/s,
  convertis avec le diamètre du rouleau. Le diamètre n’est pas mesuré
  (50 mm par défaut) : à 100 °/s, il donnerait 0,2 km/h, sans rapport avec
  la marche. Le driver, lui, raisonne en °/s au rouleau.
- Le modèle n’avait ni mode de sprint, ni hystérésis, ni durée de clic : ces
  champs partaient à 0 dans TC01, et le code du mode de sprint différait
  entre l’ESP32 (« 0 maintien ») et le driver (`Pulse = 0`).
- La chaîne TC01 n’était pas branchée de bout en bout : l’ESP32 ne
  fournissait jamais de profil au serveur TCP, le drapeau `HUB_FLAG_DRIVER`
  n’était jamais levé et le driver n’ouvrait pas la connexion. Les réglages
  du hub n’avaient donc aucun effet en jeu.
- Réglages actuels d’Extro dans `steamvr.vrsettings` : pleine échelle
  120 °/s pour une marche d’environ 100 °/s, sprint en impulsion dès
  110 °/s, relâché sous 99 °/s. Une rotation à la main fait des pics de
  120 à 145 °/s.

### Modèle : la marche est le joystick à fond, le sprint au-dessus

La vitesse de marche, mesurée ou saisie, devient la référence et
correspond au joystick à fond (100 %, précision d’Extro du 15 décembre
2026). Le sprint en est un pourcentage, toujours au-dessus de 100 %, de
sorte qu’une nouvelle mesure déplace tout ensemble :

| Champ (hub et NVS) | Bornes | Défaut | Envoyé au driver (TC01) |
| --- | --- | --- | --- |
| `walk_speed_dps` : vitesse de marche = joystick à fond | 10 à 1000 °/s | 100 | `stick_full_scale` = marche |
| `max_injection_permille` : inclinaison maximale | 0 à 1000 ‰ | 1000 | inchangé |
| `sprint_enabled` | 0 ou 1 | 0 | inchangé |
| `sprint_mode` : 0 un clic par sprint, 1 maintenu | 0 ou 1 | 0 | même codage que `SprintMode` du driver |
| `sprint_start_pct` : début du sprint, au-dessus de la marche | 101 à 200 % | 110 | seuil = marche × % |
| `sprint_hyst_pct` : hystérésis, sous le début | 1 à 50 % | 10 | hystérésis = marche × % |
| `sprint_pulse_ms` : durée du clic | 20 à 1000 ms | 100 | inchangé |

À la marche habituelle, le joystick est à fond ; le sprint commence au-delà
(110 % par défaut) et se relâche à 100 % (hystérésis 10 %). Les bornes sont
choisies pour que tout profil accepté par le hub soit dans les bornes du
driver (2000 °/s au plus). Le seuil de sprint dépasse toujours la pleine
échelle : le sprint se décide sur la vitesse mesurée, pas sur le joystick
saturé ; le driver accepte désormais ce cas. Un début de sprint à 100 % ou
moins est refusé par le hub, qui nomme le champ.

Stockage : enregistrement NVS de schéma 2 (24 octets). Un enregistrement de
schéma 1 garde la direction, le diamètre et l’injection maximale ; les
champs de jeu repartent des défauts, car leurs valeurs en mm/s n’ont jamais
été appliquées par un driver. Le format TC01 (`PROF`, 48 octets, schéma 1)
ne change pas : seuls ses champs de sprint sont enfin remplis.

### Mesure de la vitesse de marche par stabilisation

Plutôt qu’une fenêtre fixe de 10 s, qui mélange le démarrage et la marche
établie, la mesure attend que la vitesse se stabilise :

1. Le bouton « Mesurer ma marche » appelle `POST /api/calib/start`.
2. La tâche de service fournit la vitesse du rouleau à chaque publication
   de `/api/live` (10 Hz), sans lecture I²C supplémentaire, en valeur
   absolue (le sens dépend du montage).
3. Sur une fenêtre glissante de 3 s (30 échantillons), le firmware calcule
   la moyenne et le coefficient de variation (CV = écart-type / moyenne),
   en entiers. Moyenne sous 20 °/s : « commencez à marcher ».
4. Quand le CV reste sous 12 % pendant 3 s de plus, la mesure s’arrête. Le
   résultat est la moyenne des 3 dernières secondes : tous ces échantillons
   appartiennent à des fenêtres stables, la fin d’une accélération n’y entre
   pas.
5. Durée maximale 30 s. Si l’utilisateur a marché sans se stabiliser, la
   fenêtre la plus régulière est proposée avec la mention « irrégulière » ;
   sinon « aucune marche détectée ». Une vitesse invalide vide la fenêtre.
6. Le résultat n’est enregistré que sur un clic (« Enregistrer 97 °/s ») :
   une mesure ratée ne modifie rien.

Retour visuel dans l’onglet Jeu : vitesse moyenne courante en grand,
régularité (± x % pour un seuil de ± 12 %), barre de progression de la
confirmation, message d’état et temps écoulé. Ces seuils sont des valeurs de
départ : la variation propre à la foulée sur le tapis n’est pas encore
mesurée (TST043).

Ressources : un contexte statique d’environ 300 octets (fenêtre de 64
entrées au plus), aucun tampon dynamique ni tâche (D-09). Le calcul tient
dans une courte section critique de la tâche de service, sur 30 valeurs.

### Onglet Jeu

- Carte « Vitesse de marche » : bouton de mesure, annulation, résultat et
  enregistrement en un clic.
- Carte « Joystick » : vitesse de marche (= joystick à fond), inclinaison
  maximale en %, et une échelle qui place la marche, le début et la fin du
  sprint, avec la vitesse
  en direct et l’inclinaison du joystick estimée.
- Carte « Sprint » : activation, « Un clic par sprint » ou « Maintenu
  pendant le sprint », début et hystérésis en curseurs avec leurs valeurs
  en °/s (« relâché sous 100 °/s »), durée du clic en mode clic seulement.
- Un refus du hub nomme le champ en clair, par exemple « hystérésis : elle
  doit rester sous le début du sprint ».

Coût en flash : environ 4 Ko gzip de plus pour la page et le script.

### Chaîne vers le driver

- L’ESP32 transmet le profil stocké au serveur TC01 au démarrage, puis à
  chaque enregistrement (révision du hub → nouvelle génération). Le drapeau
  `HUB_FLAG_DRIVER` suit la connexion TCP.
- Le driver (`ConfigLink`, fil de réception) ouvre la connexion dès qu’une
  session UD01 est confirmée, réessaie après 1 s, 2 s puis toutes les 5 s,
  acquitte chaque `PROF`, n’applique un profil qu’à l’arrêt et journalise
  chaque génération : « profil ESP32 7 en vigueur : pleine échelle
  100.0 deg/s, injection max 1.00, sprint actif (seuil 110.0 deg/s, relâché
  sous 100.0 deg/s, impulsion) ».
- Le profil remplace la pleine échelle, l’injection maximale et le sprint
  de `steamvr.vrsettings`. `injection_enabled`, la direction, la main et les
  axes restent locaux. Sans profil pour la session (firmware sans TC01,
  ESP32 redémarré), les valeurs de `steamvr.vrsettings` s’appliquent.
- Le suivi du clic du joystick est activé dès que le récepteur l’est, pour
  qu’un sprint activé depuis le hub fonctionne sans relancer SteamVR ; un
  clic jamais pressé republie la valeur physique.
- L’onglet Driver affiche la génération offerte et le dernier acquittement
  (« profil 3 en attente : joueur en mouvement »).

### Vérifications faites et restantes

Faites, sur hôte : modèle, migration du schéma 1, formulaire, mesure de
marche (marche régulière, sens inversé, marche irrégulière, absence de
marche, trous de mesure, annulation), codec TC01 entre le C du firmware et
le C++ du driver, et `ConfigLink` sur sockets locales (application à
l’arrêt, report en mouvement puis second `PACK`, refus hors bornes,
reconnexion, `PROF` d’une autre session, changement de session). Page
vérifiée dans un navigateur avec des API simulées. Les fichiers du
firmware ont été contrôlés par compilation syntaxique hôte, pas par un
build ESP-IDF.

Restent : build ESP-IDF et taille de l’application, essai sur la carte et
le tapis (TST043), chaîne complète avec SteamVR et un jeu (TST044).

## Références

- [Fiche technique AS5600](https://www.infineon.com/assets/row/public/documents/24/49/infineon-as5600-datasheet-en.pdf) :
  registres STATUS, AGC, MAGNITUDE, plage 30–90 mT, entrefer, excentrement.
- [Exemple `captive_portal` d’ESP-IDF](https://sourcevu.sysprogs.com/espressif/examples/protocols/http_server/captive_portal/files/main/main.c) :
  DNS captif, redirection 302 et option DHCP 114.
- [Consommation mémoire ESP32 selon les exemples Espressif](https://docs.espressif.com/projects/esp-techpedia/en/latest/esp-friends/advanced-development/system/ram-usage.html) :
  RAM libre en station seule et avec provisionnement BLE.
- [Exemple `wps` d’ESP-IDF](https://sourcevu.sysprogs.com/espressif/examples/wifi/wps/files/main/wps.c) :
  `esp_wifi_wps_enable` / `esp_wifi_wps_start` en mode PBC, en station.
- [Pilote RMT d’ESP-IDF](https://docs.espressif.com/projects/esp-idf/en/stable/esp32/api-reference/peripherals/rmt.html) :
  encodeur d’octets utilisé pour les LED adressables.
- RFC 8910, *Captive-Portal Identification in DHCP and Router Advertisements*.
