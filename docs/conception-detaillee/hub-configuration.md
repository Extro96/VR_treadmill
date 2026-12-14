# Hub de configuration, point d’accès et répartition des réglages

Version de travail du 14 décembre 2026. **Documentation uniquement : aucun
firmware, page ou driver n’est modifié par ce lot.** Les exigences
correspondantes sont REQ024 à REQ029, SWR038 à SWR053 et TST032 à TST040
dans `requirements/`. Les valeurs chiffrées ci-dessous sont des propositions
à qualifier, pas des performances acquises.

Source : demandes d’Extro du 14 décembre 2026, consignées en U08 et U09 dans
[instructions complémentaires](../sources/instructions-complementaires.md).
La répartition des réglages entre l’ESP32 et le driver (section 6) est une
proposition argumentée : Extro n’a pas encore tranché (D-24 dans
[décisions](../decisions.md)).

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
  explicite depuis le hub ou appui long sur un bouton (point ouvert, voir
  §9). Une coupure courte du routeur ne doit pas faire basculer en AP : le
  cycle de reconnexion de SWR032 reste prioritaire pendant 5 min.
- **Routeur redémarré après l’ESP32** (coupure secteur) : en AP sans client
  connecté, l’ESP32 réessaie les identifiants enregistrés toutes les 5 min.
  Il ne réessaie pas tant qu’un client est associé à l’AP, pour ne pas
  changer de canal pendant une configuration.
- **SSID** `TreadmillVR-XXXX` (4 derniers chiffres hexadécimaux de la MAC),
  canal 1 par défaut, 2 clients au plus, adresse 192.168.4.1/24, serveur
  DHCP du SDK sans passerelle annoncée vers Internet.
- **Sécurité de l’AP** : proposition par défaut, AP ouvert limité à la mise
  en service, car c’est ce que les téléphones gèrent le mieux avec un
  portail captif. Alternative : WPA2 avec un mot de passe choisi par
  l’utilisateur dans le hub et conservé en NVS. Décision à prendre (§9).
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

## 4. Transmission des identifiants depuis un téléphone

Extro demande aussi une connexion « comme un Chromecast ou un aspirateur
connecté » : le téléphone transmet les secrets du réseau sans que
l’utilisateur tape l’adresse de l’ESP32. Ces produits utilisent presque tous
une application qui parle à l’appareil en Bluetooth Low Energy, parfois par
un point d’accès temporaire. Les options étudiées :

| Option | Expérience utilisateur | Sécurité | Coût sur l’ESP32 | Proposition |
| --- | --- | --- | --- | --- |
| Portail captif (§2, §3) | Rejoindre `TreadmillVR-XXXX`, la page s’ouvre, choisir le réseau | AP ouvert ou WPA2 (§9) | Faible, déjà spécifié | Mode universel, toujours présent |
| Provisionnement BLE Espressif (`espressif/network_provisioning`) avec l’application officielle *ESP BLE Provisioning* (Android, iOS) | Ouvrir l’application, l’appareil est trouvé, choisir le réseau, saisir le mot de passe : proche d’un Chromecast | Canal chiffré, sécurité 2 (SRP6a) avec code de preuve de possession | Pile BLE : flash et RAM importantes, partition d’application à agrandir | **Recommandé** en complément du portail |
| WPS bouton-poussoir (`esp_wifi_wps`) | Appuyer sur le bouton WPS de la box puis lancer l’appairage depuis le hub ou le bouton de la carte | Celle du WPS PBC, fenêtre de 2 min | Faible, dans la pile Wi-Fi | Optionnel, à confirmer sur la Livebox |
| SmartConfig / ESP-Touch | Le téléphone, déjà sur le Wi-Fi, diffuse les secrets codés | ESP-Touch v1 non chiffré ; fiabilité variable selon téléphones et routeurs | Faible | Écarté |
| Wi-Fi Easy Connect (DPP, QR code) | Scanner un QR code depuis les réglages Android | Bonne | Modéré | Écarté : pas d’iOS, QR à imprimer par appareil |
| Application maison | Sur mesure | À concevoir | Selon protocole | Écarté pour le POC : une application à maintenir sur deux plateformes |

### Provisionnement BLE proposé

- **Quand** : seulement en mise en service, c’est-à-dire dans les mêmes cas
  qu’AP_SETUP (§2). Le BLE et l’AP captif sont actifs ensemble ; le premier
  qui réussit l’emporte, l’autre est arrêté.
- **Composant** : `espressif/network_provisioning`, qui remplace
  `wifi_provisioning` retiré d’ESP-IDF 6.0, avec la pile NimBLE. Sa version
  est épinglée dans le manifeste. Il entre dans l’inventaire D-09 comme
  composant SDK (allocations internes admises, qualifiées) ; il n’autorise
  aucune allocation dans notre code.
- **Sécurité** : sécurité 2 (SRP6a + AES-GCM). Le code de preuve de
  possession est propre à chaque appareil : généré au premier démarrage,
  stocké en NVS, affiché sur la console série et imprimable sur une
  étiquette. Le hub peut l’afficher en mode station, à un client déjà sur
  le réseau. Les sécurités 0 et 1 restent désactivées.
- **Nom BLE** : `TreadmillVR-XXXX`, le même que le SSID de l’AP.
- **Résultat** : l’application reçoit l’état de connexion (succès, mot de
  passe refusé, réseau introuvable). En cas de succès, les identifiants
  suivent le même chemin que le portail : enregistrés en NVS seulement après
  obtention d’une adresse IP.
- **Fin** : après succès, le gestionnaire de provisionnement est arrêté et la
  mémoire du contrôleur Bluetooth est libérée jusqu’au redémarrage. Le BLE
  n’est donc jamais actif pendant le jeu et ne partage pas la radio avec le
  flux UDP. Revenir en provisionnement demande un redémarrage en mode mise
  en service.
- **Mémoire et flash** : la partition d’application actuelle (1 Mio, environ
  826 Ko occupés) ne suffira probablement pas avec NimBLE et le hub. La flash
  de 4 Mio permet une table de partitions avec une application plus grande ;
  ce changement touche la procédure de flash APP-only et doit être décidé
  et qualifié séparément. La taille réelle sera mesurée sur un build, pas
  estimée.
- **Repli** : si le BLE est refusé (place, mémoire, décision), le portail
  captif reste le chemin complet ; le reste de la spécification n’en dépend
  pas.

### WPS optionnel

Le hub en mode AP propose « Connexion par bouton WPS » : l’ESP32 lance une
session WPS PBC de 2 min et affiche le résultat. Aucun code PIN n’est
proposé. La compatibilité de WPS en mode AP+STA et sur la Livebox est à
vérifier ; en cas d’échec, l’option est retirée sans effet sur le reste.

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
| Jeu | Gain du stick, injection maximale, sprint | `GET`/`POST /api/profile` |
| Driver | Abonné UDP actif, génération de profil reçue et appliquée par le driver (§6) | `GET /api/driver` |
| Système | Version du firmware, `boot_id`, mémoire, redémarrage, réinitialisation | `GET /api/system`, `POST /api/system/reboot`, `POST /api/system/reset` |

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
| Pleine échelle du stick (vitesse ↔ profondeur) | `stick_full_scale_deg_per_s` | ESP32 (profil jeu), poussé au driver | Réglé par l’utilisateur depuis le hub |
| Injection maximale | `max_injection` | ESP32 (profil jeu), poussé au driver | Idem |
| Sprint : activé, seuil, hystérésis, mode, impulsion | `sprint_*` | ESP32 (profil jeu), poussé au driver | Idem |
| Injection activée | `injection_enabled` | Driver | Interrupteur local de sécurité du PC |
| Adresse de l’ESP32, port local | `esp32_host`, `local_udp_port` | Driver | Nécessaire pour joindre l’ESP32 |
| Main ciblée, chemins d’axes, toucher forcé | `target_hand`, `stick_axis_paths`, `force_thumbstick_touch` | Driver | Dépend de la manette et de SteamVR |
| Cadence de republication, débogage, journaux | `republish_hz`, `debug_*`, `log_*` | Driver | Réglages techniques du PC |
| Seuils de fraîcheur et de reprise D-21 | constantes | Code du driver, non configurable | Sécurité validée par D-21 |

La vitesse est convertie en profondeur de stick par le driver ; seule la
valeur de configuration voyage. L’ESP32 ne calcule pas l’injection et ne
connaît pas la manette.

### Canal dédié proposé

Le flux temps réel `UD01` est un contrat binaire fixe de 52 octets. Y
mélanger la configuration casserait cette taille fixe. Le canal proposé
réutilise la même socket et le même port 8082, avec des messages distincts
par leur signature :

| Message | Sens | Contenu |
| --- | --- | --- |
| `UD02` | ESP32 → PC, 100 Hz | `UD01` dont le champ réservé devient la **génération du profil** (entier non nul, incrémenté à chaque écriture) |
| `UP01` | ESP32 → PC | Profil complet : version de schéma, `session`, génération, valeurs à largeur fixe, CRC-32. Taille fixe, une trame |
| `UA01` | PC → ESP32 | Acquittement : `session`, génération reçue, verdict (`APPLIQUE`, `REFUSE_BORNES`, `DIFFERE_EN_MOUVEMENT`, `SCHEMA_INCONNU`) |

Déroulement : à l’acceptation d’un nouvel abonné `US01`, et après chaque
écriture du profil, l’ESP32 pousse `UP01`. Il le répète toutes les 200 ms
jusqu’à l’acquittement de la génération courante, 10 fois au plus, puis à
chaque renouvellement d’abonnement. Le driver compare la génération lue
dans chaque `UD02` à celle qu’il a appliquée ; un écart signale une trame
`UP01` perdue et déclenche une nouvelle demande. Un `UP01` d’une autre
session ou d’une génération plus ancienne est ignoré. Cela répond à
« l’ESP32 pousse les réglages dès les premiers échanges » et tolère les
pertes UDP sans file ni rattrapage.

Alternative écartée : le driver lit `GET /api/profile` en HTTP. C’est plus
simple côté ESP32 mais impose un client HTTP dans le driver, dépend des trois
sessions HTTP déjà sensibles (troncatures du 10 décembre) et n’avertit pas
d’un changement sans interrogation régulière.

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
  canal (`UD01`) reste donc compatible.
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

### Lecture sans perturber l’acquisition

La tâche d’acquisition reste seule propriétaire du bus I²C. Une lecture
supplémentaire de AGC et MAGNITUDE (3 octets) est planifiée par elle, à
10 Hz au plus, dans un créneau qui ne retarde pas la lecture d’angle
suivante. Son échec n’invalide pas l’angle ; il est compté à part. Le mode
d’alimentation (3,3 V ou 5 V) fixe le maximum de l’AGC : il fait partie du
contrat matériel de la carte, à relever.

### Déroulement du test

1. L’utilisateur ouvre l’onglet Aimant et lance le test.
2. Une jauge AGC en direct, colorée par zone, aide à régler la distance.
3. La page demande de faire tourner le rouleau d’au moins 3 tours sur
   10 s environ. Le firmware agrège, sans historique : AGC minimal, maximal
   et moyen, MAGNITUDE minimale et maximale, nombre d’échantillons avec ML,
   MH ou sans MD, secteurs angulaires visités (16 secteurs, un mot de
   16 bits).
4. Le verdict s’affiche avec un conseil.

### Verdict proposé (seuils en pourcentage du maximum de l’AGC, à calibrer)

| Verdict | Condition sur tout le tour | Conseil affiché |
| --- | --- | --- |
| Absent | MD absent sur au moins un échantillon | Vérifier la présence et l’aimantation diamétrale |
| Trop faible | ML vu, ou AGC max > 90 % | Rapprocher l’aimant ou en prendre un plus puissant |
| Trop fort | MH vu, ou AGC min < 10 % | Éloigner l’aimant ou en prendre un moins puissant |
| Limite | AGC entre 10 et 25 % ou entre 75 et 90 % | Fonctionne, faible marge : ajuster la distance |
| Décentré | Écart de MAGNITUDE sur le tour > 15 % de sa moyenne | Recentrer l’aimant sur l’axe ou corriger son inclinaison |
| Incomplet | Les 16 secteurs n’ont pas été vus | Faire un tour complet de plus |
| Compatible | Aucun des cas ci-dessus, AGC entre 25 et 75 % | Aimant compatible et bien placé |

« Compatible » répond à la question de l’utilisateur : l’aimant donne un
champ dans la plage du capteur, à cette distance, sur tout le tour, avec une
marge de réglage. Les seuils de 10, 25, 75, 90 et 15 % sont des valeurs de
départ ; ils doivent être calibrés sur le banc avec au moins trois aimants
ou entrefers connus avant d’être considérés comme fiables.

## 8. Stockage persistant et mémoire

- Un espace NVS propre à l’application (`tvr_cfg`) contient quatre
  enregistrements versionnés avec CRC : identifiants Wi-Fi, profil tapis,
  profil jeu, code de preuve de possession BLE. La persistance Wi-Fi du SDK reste désactivée
  (`CONFIG_ESP_WIFI_NVS_ENABLED=n`) : notre code passe les identifiants au
  driver Wi-Fi au démarrage.
- La NVS n’est jamais effacée automatiquement. Une NVS illisible donne un
  démarrage en AP avec un message dans le hub, pas un effacement silencieux.
- Sans chiffrement de la flash, le mot de passe Wi-Fi est lisible par
  quiconque lit physiquement la flash. Cette limite est documentée ; le
  chiffrement de la flash est un point ouvert.
- Les identifiants compilés restent possibles pour les builds de banc ; ils
  ne sont utilisés que si la NVS ne contient aucun identifiant.
- Mémoire, selon D-09 : DNS captif, tampons de corps POST, agrégats du test
  aimant et profils sont statiques. Les composants SDK ajoutés (NVS, AP,
  DHCP serveur, balayage, mDNS si retenu) sont inventoriés et qualifiés
  comme les autres. La taille de l’application (1 Mio) doit être revérifiée
  avec le hub complet.

## 9. Points ouverts pour Extro

1. **Répartition des réglages (D-24)** : valider la table du §6, en
   particulier que le profil jeu vive dans l’ESP32 et soit poussé au
   driver.
2. **Sécurité de l’AP** : ouvert pendant la mise en service (proposé) ou
   WPA2 avec mot de passe choisi.
3. **Retour forcé en AP** : action du hub seulement, ou aussi appui long de
   5 s sur le bouton BOOT (GPIO0) après le démarrage. GPIO0 est une broche
   de démarrage : son usage doit être compatible avec la carte.
4. **Délais de repli** : 60 s au démarrage et 5 min après une perte.
5. **Découverte de l’ESP32 par le driver** : aujourd’hui `esp32_host` est
   saisi à la main. Une découverte mDNS ou par diffusion UDP éviterait cette
   étape ; elle n’est pas spécifiée ici.
6. **Provisionnement BLE** : accepter le composant Espressif, l’application
   officielle et l’agrandissement de la partition d’application qu’il
   entraîne ; WPS en option ou non.
7. **Alimentation de l’AS5600** (3,3 V ou 5 V) à relever pour le maximum
   de l’AGC.

## Références

- [Fiche technique AS5600](https://www.infineon.com/assets/row/public/documents/24/49/infineon-as5600-datasheet-en.pdf) :
  registres STATUS, AGC, MAGNITUDE, plage 30–90 mT, entrefer, excentrement.
- [Exemple `captive_portal` d’ESP-IDF](https://sourcevu.sysprogs.com/espressif/examples/protocols/http_server/captive_portal/files/main/main.c) :
  DNS captif, redirection 302 et option DHCP 114.
- [Migration du provisionnement dans ESP-IDF 6.0](https://docs.espressif.com/projects/esp-idf/en/v6.0/esp32/migration-guides/release-6.x/6.0/provisioning.html) :
  `wifi_provisioning` remplacé par `espressif/network_provisioning`,
  sécurités 0 et 1 désactivées par défaut.
- [Provisionnement unifié Espressif](https://docs.espressif.com/projects/esp-idf/en/v5.1/esp32/api-reference/provisioning/provisioning.html) :
  transports BLE et SoftAP, sécurités et application ESP BLE Provisioning.
- RFC 8910, *Captive-Portal Identification in DHCP and Router Advertisements*.
