# Conception détaillée du firmware de banc capteur

Version de travail du 22 novembre 2026. Périmètre : roue libre portant un aimant, AS5600 fixe, carte annoncée « ESP32 Wroom-32 », acquisition et diagnostic accessibles dans un navigateur sur le réseau local. Ce document décrit les fonctions à développer ; il ne contient pas une implémentation ni un résultat d’essai.

Le lecteur commence par le [périmètre du banc](index.md), le [profil initial arrêté à l’étape 1](profil-initial.md) et le [contrat de la page de diagnostic](reseau-visualisation.md). Le profil D-10 précise les ports et remplace les propositions temporelles initiales pour ce premier banc, sans réécrire les cibles du produit futur. Les exigences et choix antérieurs de locomotion restent dans le dossier général ; UDP vers un PC, pilote SteamVR et mécanique du tapis ne sont pas nécessaires à ce banc.

## 1. Découpage et règle de conformité

```text
Acquisition périodique                         Service de diagnostic
sensor_port -> angle_sensor -> rotation_core -> bench_snapshot -> HTTP -> navigateur
  bus/temps      lecture         calcul          copie courte     STA
```

| Module prévu | Responsabilité et propriétaire de ses données |
| --- | --- |
| `sensor_port` | Accès I²C et compteur monotone. Appartient au port matériel ; appelé uniquement par la tâche d’acquisition. |
| `angle_sensor` | Lecture du capteur et diagnostics. Son contexte et ses octets de transaction appartiennent à l’acquisition. |
| `rotation_core` | Angle, vitesse, accélération et phase. Contexte propre à l’acquisition ; aucun appel réseau. |
| `bench_snapshot` | Dernière vue publiée, compteurs et copie cohérente vers le service. Aucune file d’attente de mesures. |
| `bench_network` | Connexion STA au routeur, IP et reconnexion. Événements copiés vers le service, jamais traités dans l’acquisition. |
| `bench_http` | Ressources en flash, validation de requête, réponse JSON fixe. Une connexion traitée à la fois. |
| `bench_app` | Configuration, ordre d’initialisation, échéances, supervision et arrêt. |

L’application réserve tous ses contextes, piles de tâches propres, TCB propres, files, fenêtres et buffers avant exécution. Son code n’emploie ni tas, ni pool distribuant des objets, ni tableau de taille variable. Une case réutilisée dans un tampon circulaire statique reste un objet déjà réservé.

**Politique mémoire en vigueur.** L’utilisateur a autorisé une exception pour les allocations internes du SDK ESP-IDF standard, au démarrage **et en fonctionnement**. Les services standard retenus — démarrage, RTOS, I²C, Wi-Fi/lwIP et HTTP — peuvent donc créer leurs objets internes. Appeler leur API de création n’est plus un motif de non-conformité à lui seul. Ces appels restent soumis à une version/configuration inventoriées, des limites de ressources et une qualification de leur consommation mémoire et de leurs erreurs. Voir [D-09 et l’historique de décision](../decisions.md).

La limite reste stricte pour le code propre : aucun appel direct applicatif à `malloc`, `calloc`, `realloc`, `free` ou aux allocateurs `heap_caps_*`, aucun stockage de mesures, JSON ou historique déporté dans le tas du SDK. Une bibliothèque tierce ou un sérialiseur choisi par l’application ne bénéficie pas automatiquement de l’exception parce qu’il est fourni dans un dépôt ou inclus par un outil. Les composants SDK autorisés et leurs dépendances doivent être identifiés ; l’exception ne couvre pas arbitrairement toute bibliothèque externe.

**Historique.** La version initiale exigeait zéro allocation dans tout le système et bloquait le port standard. Cette contrainte globale est remplacée par la décision utilisateur ; elle demeure conservée comme ancienne dans le registre. La qualification matérielle, les budgets SDK et les essais mémoire ne sont pas réputés réalisés par cette autorisation.

## 2. Conventions communes aux contrats

Les identifiants C sont en anglais, minuscules et underscores. Le nom du capteur ne figure pas sous forme numérique dans les identifiants de fonctions. Les signatures présentées sont des contrats, pas des fichiers d’en-tête prêts à compiler.

- Une fonction classique renvoie `int32_t` : `0` en réussite, code nommé non nul en erreur. Son implémentation utilisera `ret = 0`, des blocs successifs conditionnés par `ret == 0` après la première condition et un seul `return ret;` final.
- Une fonction `void` ne renvoie pas de statut. Les getters et fonctions de statut sont identifiés séparément ; toutes les autres signatures de ce document sont des fonctions classiques.
- Les pointeurs d’entrée sont `const`. Le contexte modifiable et les sorties sont fournis par l’appelant ; aucun pointeur ne désigne un stockage éphémère conservé après l’appel.
- Précondition commune : pointeurs non `NULL`, contexte initialisé, configuration validée et appel dans le contexte d’exécution indiqué. Pour les fonctions classiques, toute violation donne `BENCH_ERROR_ARGUMENT` ou `BENCH_ERROR_STATE` sans accès au matériel. Une fonction `void` ne peut pas renvoyer ces codes : son comportement spécifique est défini dans son contrat ci-dessous.
- Une sortie de lecture est d’abord rendue invalide. En erreur, aucune ancienne valeur n’est présentée comme nouvelle. Les copies de configuration et d’instantané restent inchangées si la validation de leurs paramètres échoue.
- Un appel standard SDK autorisé peut allouer ses ressources internes ; chaque retour d’erreur est traduit et traité, dont le manque de mémoire. Cette permission n’allonge pas un timeout ni ne remplace une borne d’acquisition. Les fonctions propres de calcul, copie et formatage gardent leur stockage entièrement statique.
- Les calculs emploient des types fixes, des intermédiaires signés 64 bits contrôlés avant l’opération et aucun flottant. L’arrondi signé est au plus proche, demi-unité en s’éloignant de zéro, sans appeler `abs` sur la valeur minimale d’un entier signé.
- Chaque boucle a une borne de compilation. Un timeout est un délai depuis un compteur monotone, jamais un nombre illimité de tentatives. `volatile` ne remplace pas une synchronisation.
- Les temps sont des microsecondes monotones sur `uint64_t`. Recul du compteur, soustraction hors domaine ou débordement attendu entraînent une faute, pas un rebouclage silencieux.

### Codes communs proposés

| Code nommé | Valeur proposée | Signification et action |
| --- | --- | --- |
| `BENCH_ERROR_ARGUMENT` | −1 | Entrée ou sortie absente/hors domaine ; ne pas effectuer l’action. |
| `BENCH_ERROR_STATE` | −2 | Mauvais ordre d’appel ou contexte non disponible. |
| `BENCH_ERROR_IO` | −3 | Transaction ou émission échouée ; compter et invalider ce résultat. |
| `BENCH_ERROR_TIMEOUT` | −4 | Délai dépassé ; aucune attente supplémentaire dans ce cycle. |
| `BENCH_ERROR_RANGE` | −5 | Valeur capteur, paramètre ou domaine physique impossible. |
| `BENCH_ERROR_DIAGNOSTIC` | −6 | Diagnostic magnétique invalide ou trop ancien. |
| `BENCH_ERROR_TIMING` | −7 | Échantillon trop tardif, intervalle invalide ou horloge incohérente. |
| `BENCH_ERROR_OVERFLOW` | −8 | Calcul ou capacité dépassé ; ne pas exécuter l’opération débordante. |
| `BENCH_ERROR_BUSY` | −9 | Copie/ressource indisponible dans le budget autorisé ; abandonner cette tentative. |
| `BENCH_ERROR_UNAVAILABLE` | −10 | Port absent, service indisponible ou composant hors du périmètre SDK autorisé ; pas le simple fait qu’un SDK autorisé alloue. |
| `BENCH_ERROR_NO_MEMORY` | −11 | Ressource interne du SDK impossible à créer ou épuisée ; appliquer le repli du service concerné, sans allocation de secours applicative. |

Ces valeurs deviendront des macros documentées dans le futur code. Les erreurs SDK ne traverseront pas les modules : le port les traduira et conservera, si utile, un diagnostic numérique borné pour la console locale. `BENCH_ERROR_NO_MEMORY` distingue l’épuisement d’une ressource de l’absence du capteur ou du routeur. Le retour d’erreur est traité lorsqu’il existe ; une allocation interne menant à un assert, un abort ou un redémarrage SDK reste possible et doit faire échouer la qualification correspondante, sans promesse de récupération universelle.

## 3. Données et configuration

### 3.1 Types du contrat à transcrire dans les futurs en-têtes

| Type prévu | Contenu, unités et durée de vie |
| --- | --- |
| `bench_config_t` | Profil immuable : broches et paramètres de bus, périodes, limites mécaniques, fenêtre du filtre, seuils et capacités. Stockage de toute la session. |
| `sensor_port_t` | État du port, buffers I²C applicatifs de taille fixe et référence du compteur. Les handles d’objets internes I²C autorisés peuvent être créés par le SDK et sont inventoriés séparément. |
| `angle_sensor_t` | État de lecture, dernier diagnostic, date et compteurs. Propriété exclusive de l’acquisition. |
| `sensor_sample_t` | Angle brut `uint16_t`, fin de lecture et durée `uint64_t`/`uint32_t`, validité `bool`. Objet de travail réutilisé à chaque cycle. |
| `sensor_diagnostic_t` | STATUS/AGC `uint8_t`, magnitude `uint16_t`, temps `uint64_t`, champs présents et état magnétique `bool`. Validités distinctes de la valeur brute. |
| `rotation_context_t` | Référence d’angle/temps, position observée `int64_t`, fenêtres statiques, dernière vitesse utilisée par l’accélération, seuils et phase. |
| `rotation_result_t` | Angle en millidegrés `uint32_t`, vitesse en mdeg/s `int32_t`, accélération en mdeg/s² `int32_t`, temps centraux et validités indépendantes. |
| `bench_snapshot_t` | Dernière mesure, résultat, diagnostic et compteurs, identifiant de démarrage et séquence. Copie par valeur, jamais un pointeur vers un contexte mutable. |
| `bench_network_t` | État STA, adresse IPv4, temporisation de reconnexion et compteurs. Stockage du service. Les identifiants Wi-Fi n’apparaissent pas dans l’instantané public. |
| `bench_http_t` | Un instantané de travail, corps JSON, en-têtes et état de la connexion courante. Stockage du service. |
| `bench_app_t` | Contient les contextes précédents, les échéances et les états de démarrage/supervision. Réservé statiquement par le module d’application. |

Les contextes applicatifs ci-dessous sont des **types de stockage publics intentionnels de l’API**, fournis par l’appelant et documentés dans les futurs en-têtes. Leurs membres ne sont pas présentés comme des détails privés cachés : leur disposition fait partie du contrat de stockage et impose de reconstruire les consommateurs lorsqu’elle change. Pendant l’exécution, l’appelant ne les modifie qu’à travers les fonctions du module. Les helpers, types réellement privés et objets internes au port restent dans les fichiers source. Une autre solution serait un singleton statique privé par module ; elle est écartée ici pour conserver des instances de test séparées et des tailles visibles, sans arène d’octets ni conversion de stockage potentiellement non conforme au typage C.

### 3.1.1 Membres logiques fixés pour le cœur

Les lignes regroupant plusieurs noms indiquent **un membre distinct par nom** dans le futur C. `bool` utilise les valeurs projet `TRUE`/`FALSE`. Les capacités sont des constantes de compilation nommées ; les nombres de cette table ne seront pas dispersés comme littéraux dans le code.

| Type | Membres publics et types fixés |
| --- | --- |
| `bench_config_t` | `bus_clock_hz`, `sda_pin`, `scl_pin`, `sample_period_us`, `sample_max_interval_us`, `bus_timeout_us`, `diagnostic_period_us`, `diagnostic_max_age_us`, `speed_window_length`, `acceleration_interval_us`, `acceleration_max_age_us`, `max_speed_mdeg_per_second`, `stop_threshold_mdeg_per_second`, `resume_threshold_mdeg_per_second`, `phase_enter_threshold`, `phase_exit_threshold`, `stop_hold_us`, `phase_hold_us` : chacun `uint32_t` ; `speed_sign` : `int32_t` ; `delta_slack_counts` : `uint16_t`. Les deux seuils de phase sont en mdeg/s². |
| `sensor_sample_t` | `sample_us` : `uint64_t` ; `bus_duration_us` : `uint32_t` ; `raw_angle` : `uint16_t` ; `valid` : `bool`. |
| `sensor_diagnostic_t` | `status_time_us`, `quality_time_us` : `uint64_t` ; `magnitude` : `uint16_t` ; `status`, `automatic_gain` : `uint8_t` ; `status_present`, `quality_present`, `magnet_ok` : `bool`. STATUS qualifie le champ magnétique ; AGC/magnitude sont un groupe de qualité complémentaire. |
| `rotation_result_t` | `speed_center_us`, `acceleration_center_us` : `uint64_t` ; `angle_mdeg`, `phase` : `uint32_t` ; `speed_mdeg_per_second`, `acceleration_mdeg_per_second_squared` : `int32_t` ; `angle_valid`, `speed_valid`, `acceleration_valid`, `acceleration_updated` : `bool`. `phase` est un code de largeur fixe associé aux constantes nommées du contrat web. |
| `rotation_context_t` — fenêtre | `sample_times_us[33]` : tableau de `uint64_t` ; `deltas[32]` : tableau de `int32_t` ; `observed_position_counts` : `int64_t` ; `last_sample_us` : `uint64_t` ; `last_angle` : `uint16_t` ; `window_head`, `window_count` : `uint32_t` ; `reference_present` : `bool` ; `config` : `const bench_config_t*`. Les tableaux ont une capacité maximale fixe ; les indices sont modulo leur capacité, avec domaine vérifié. |
| `rotation_context_t` — dérivée/phase | `acceleration_reference_center_us`, `last_acceleration_center_us`, `stop_candidate_since_us`, `phase_candidate_since_us` : `uint64_t` ; `acceleration_reference_speed`, `last_acceleration`, `magnitude_change_rate`, `last_direction` : `int32_t` ; `phase`, `phase_candidate` : `uint32_t` ; `acceleration_reference_present`, `last_acceleration_valid`, `phase_evidence_new`, `stop_candidate_present`, `phase_candidate_present`, `reversal_pending` : `bool`. Les trois grandeurs d’accélération sont en mdeg/s² ; `last_direction` vaut −1, 0 ou +1. |
| `bench_phase_counts_t` | `stopped`, `steady`, `accelerating`, `decelerating`, `reversing`, `invalid` : chacun `uint32_t`, saturant ; `last_phase_us` : `uint64_t`. Une transition observée, pas une durée, est comptée. |
| `bench_sensor_counters_t` | `bus_error`, `diagnostic_error`, `missed_deadline`, `publish_drop` : chacun `uint32_t`, saturant. Écriture exclusive acquisition. |
| `bench_http_counters_t` / `bench_network_counters_t` | HTTP possède `http_reject`, `json_overflow` ; service réseau possède `wifi_reconnect`. Tous `uint32_t` saturants. L’ancien type de compteurs service commun est séparé par D-10 pour éviter des écrivains concurrents. |
| `bench_network_view_t` / `bench_response_context_t` | Vue publique de taille fixe : état, IPv4, présence, compteur de reconnexion, date de publication ; aucune donnée secrète. Le contexte de réponse privé HTTP contient cette copie et les compteurs HTTP utilisés par F33. |
| `bench_snapshot_t` | `sample` : `sensor_sample_t` ; `raw_attempt` : `sensor_port_attempt_t` ; `raw_error` : `int32_t`, retour F13 ; `diagnostic` : `sensor_diagnostic_t` ; `rotation` : `rotation_result_t` ; `phase_counts` : `bench_phase_counts_t` ; `counters` : `bench_sensor_counters_t` ; `boot_id`, `published_us` : `uint64_t` ; `sequence`, `sample_interval_us`, `sample_age_us`, `diagnostic_age_us` : `uint32_t` ; `sample_age_present`, `diagnostic_age_present` : `bool`. Aucun pointeur vers des données de travail. |
| `bench_network_event_t` | `event_time_us` : `uint64_t` ; `kind` : `uint32_t` ; `port_status` : `int32_t` ; `ip_address[4]` : octets `uint8_t` ; `address_present` : `bool`. Événement copié, sans pointeur SDK conservé. |
| `bench_network_mailbox_t` | `events[4]` : quatre `bench_network_event_t` ; `read_index`, `write_index`, `overflow_state` : `_Atomic(uint32_t)`. Un producteur callback unique et un consommateur service unique. Le port doit prouver des primitives atomiques sans verrou ni allocation ; aucun repli bibliothèque non audité n’est accepté. |
| `bench_network_t` | `mailbox` : `bench_network_mailbox_t` ; `state` : `uint32_t` ; `ip_address[4]` : `uint8_t` ; `state_since_us`, `retry_due_us`, `last_event_us` : `uint64_t` ; `counters` : `bench_network_counters_t` ; `address_present` : `bool`. Les paramètres secrets appartiennent au port local, pas à cette vue publique de diagnostic. |
| `bench_http_request_t` | `method`, `route`, `uri_length`, `header_bytes`, `content_length`, `rejection` : chacun `uint32_t` ; `uri[65]` : `uint8_t` pour au plus 64 octets d’URI et un NUL ; `content_length_present`, `transfer_encoding_present`, `complete` : `bool`. Copie locale à une requête ; aucun pointeur vers une pile SDK. |
| `bench_http_t` | `response_snapshot` : `bench_snapshot_t` ; `response_context` : `bench_response_context_t` ; `request` : `bench_http_request_t` ; `request_bytes[640]`, `json_bytes[2049]`, `response_headers[256]` : tableaux de `uint8_t` ; `request_started_us` : `uint64_t` ; `request_length`, `json_length` : `uint32_t` ; `active`, `client_present` : `bool` ; `platform_context` : `void*` vers l’état du port ou un handle interne SDK autorisé, jamais vers un corps de réponse applicatif alloué. |
| `sensor_port_t` | `transaction_bytes[4]` : `uint8_t` ; `ready` : `bool` ; `platform_context` : `void*` vers le contexte du port et ses handles internes SDK autorisés. Leurs ressources sont mesurées séparément de la structure applicative. La lecture du compteur ne modifie pas d’état partagé de contrôle du temps. |
| `angle_sensor_t` | `port` : `sensor_port_t*` ; `config` : `const bench_config_t*` ; `last_diagnostic` : `sensor_diagnostic_t` ; `diagnostic_due_us` : `uint64_t` ; `diagnostic_step` : `uint32_t` ; `initialized` : `bool`. |
| `bench_app_t` | `config` : `const bench_config_t*` ; `port` : `sensor_port_t` ; `sensor` : `angle_sensor_t` ; `rotation` : `rotation_context_t` ; `published`, `publication_work` : `bench_snapshot_t` ; `network` : `bench_network_t` ; `http` : `bench_http_t` ; `phase_counts` : `bench_phase_counts_t` ; `sensor_counters` : `bench_sensor_counters_t` ; `next_sample_us` : `uint64_t` ; `state` : `uint32_t` ; `publication_lock_state` : `_Atomic(uint32_t)` ; `running` : `bool`. Le verrou est un mot atomique qualifié du port, avec états libre/occupé nommés. |

D-10 ajoute les vues partagées réseau/compteurs HTTP et leurs mots atomiques, ainsi qu’une copie capteur et la ligne de console propres au service, distinctes des espaces HTTP. Les contextes sont toujours fournis statiquement.

La carte de liens et les `sizeof` devront ajouter le padding, l’alignement et les objets système : aucune somme de champs logiques ne constitue à elle seule un nombre d’octets ABI garanti. Les données réseau sont fusionnées par la tâche HTTP depuis ses copies de réponse ; `wifi.state` signifie dernier événement traité par ce service, pas une mesure radio simultanée au `sample_us` du capteur.

Correspondances obligatoires entre noms C et clés JSON : `bus_duration_us` → `i2c_duration_us`, `bus_error` → `i2c_error`, `ip_address` formatée en décimal pointé → `ipv4`, `speed_mdeg_per_second` → `speed_mdeg_s`, `acceleration_mdeg_per_second_squared` → `acceleration_mdeg_s2`. Les chiffres de ces clés de protocole ne deviennent pas des chiffres dans les identifiants C du projet.

### 3.2 Profil de départ proposé

| Paramètre | Proposition et domaine vérifié |
| --- | --- |
| Bus capteur | I²C 400 kHz ; adresse 7 bits `0x36`. Broches de la carte à confirmer, pas de brochage S3 supposé. |
| Acquisition | Profil initial D-10 : période 10 000 µs (100 Hz), une lecture par échéance sans rattrapage. L’ancienne cible 1 kHz n’est pas qualifiée par ce profil. |
| Intervalle accepté | Profil initial D-10 : strictement positif, au plus 20 000 µs. Une échéance manquée est comptée et coupe la continuité de calcul. |
| Transaction angle | Profil D-10 : timeout SDK 1 ms, durée admissible mesurée ≤ 2 000 µs ; un rejet après mesure ne préempte pas l’API. Ancienne cible 400 µs conservée dans D-10. |
| Diagnostic magnétique | Cible 100 ms ; fraîcheur maximale proposée 250 ms. Les opérations de diagnostic ne débordent pas sur l’échéance angle suivante. |
| Vitesse | Fenêtre active de 8 deltas ; capacité maximale proposée 32 deltas, donc 33 références d’échantillons au maximum. |
| Accélération | Deux vitesses filtrées dont les temps centraux sont espacés d’au moins 100 ms ; résultat périmé après 250 ms. |
| Arrêt/phase | Seuil d’arrêt inférieur au seuil de reprise ; seuil de changement de vitesse et durées de confirmation à calibrer sur le bruit. Aucune valeur numérique de sensibilité n’est prétendue validée. |
| Domaine de rotation | Vitesse mécanique maximale à déclarer. Il faut prouver déplacement réel strictement inférieur à un demi-tour sur l’intervalle maximal accepté. |
| Affichage | Acquisition indépendante du navigateur ; lecture HTTP toutes les 100 ms, historique uniquement dans le navigateur. |

Les paramètres de temps et de filtre sont des propositions de diagnostic ; les valeurs initiales applicables sont dans D-10/profil-initial.md. Les exemples numériques suivants à 8 ms conservent leur rôle d’illustration de la proposition antérieure, pas la cadence du profil actuel à 80 ms de fenêtre. La dérivée amplifie le bruit ; à 8 ms de fenêtre, une différence de 1 LSB entre extrémités représente environ 10 986 mdeg/s. Sur 100 ms, ce niveau de quantification peut produire environ 109 860 mdeg/s² de variation apparente. Les seuils de phase doivent donc être confrontés à une mesure au repos puis à une rotation de référence. Une décélération sous le seuil reste affichable comme grandeur estimée mais ne doit pas être annoncée comme phase détectée fiable.

## 4. Démarrage et fonctions d’application

### F01 — `int32_t bench_validate_config(const bench_config_t* config)`

- **Rôle / entrées :** contrôler le profil sans effet matériel. Configuration empruntée en lecture seule ; pas de sortie.
- **Traitement :** vérifier broches et fréquence autorisées par le port confirmé ; périodes positives ; capacité de fenêtre ; cohérence des seuils/durées ; contraintes de demi-tour ; tailles JSON/en-têtes ; bornes des multiplications et divisions. Rejeter également une accélération sans historique suffisant ou une marge temporelle négative.
- **Résultat :** `0` si toutes les bornes sont prouvées ; erreur d’argument, de domaine ou de dépassement sinon. Aucune valeur n’est corrigée implicitement.
- **Appel / coût :** une fois au démarrage, avant tout périphérique ; nombre fixe de contrôles. Tests : zéro, minimum, maximum et dépassement de chaque capacité.

### F02 — `int32_t bench_init(bench_app_t* app, const bench_config_t* config)`

- **Rôle :** initialiser les objets statiques fournis par l’application. Précondition : aucun appel concurrent et aucun périphérique actif.
- **Traitement :** F01 ; remettre compteurs et validités à l’état initial ; lier les contextes aux stockages déjà réservés ; initialiser rotation et instantané ; demander l’initialisation du port ; effectuer le diagnostic capteur initial ; préparer, sans encore l’activer, le service réseau.
- **État :** `BOOT` puis `SENSOR_READY` si le capteur est disponible, sinon `SENSOR_FAULT` avec vue publique invalide. L’absence réseau ne transforme pas une lecture capteur en réussite ou en échec.
- **Erreur / sortie :** un échec structurel empêche le démarrage et retourne non zéro. Si les contextes et le bus sont initialisés mais le capteur ne répond pas à la lecture initiale, `bench_init` retourne `0`, conserve `SENSOR_FAULT` et autorise `bench_start` : le défaut opérationnel est dans la vue diagnostic, pas masqué. Le contexte logiciel du capteur reste initialisé pour les tentatives périodiques suivantes. Un composant hors périmètre autorisé ou l’échec d’une ressource système indispensable reste bloquant ; un échec de création SDK par manque de mémoire est traduit en `BENCH_ERROR_NO_MEMORY`, jamais assimilé à un routeur absent.
- **Appel / coût :** démarrage seulement ; durée égale à la somme des appels bornés, à mesurer sur la cible. Les allocations internes SDK attendues sont autorisées, inventoriées et mesurées ; elles ne constituent pas un échec automatique. En revanche, une allocation directe du code propre ou une capacité applicative redimensionnée reste une violation.

### F03 — `int32_t bench_start(bench_app_t* app)`

- **Rôle :** activer l’exécution des deux responsabilités acquisition/service avec piles, TCB et notifications **applicatifs** statiques fournis par le port. Les tâches internes du SDK restent dans l’enveloppe SDK autorisée et ne sont pas présentées comme ces deux tâches propres.
- **Traitement :** vérifier état initialisé ; initialiser l’échéance monotone ; activer d’abord l’acquisition, puis la connexion STA et le service de diagnostic. Aucune création de tâche à la demande.
- **Postcondition :** `RUNNING` signifie ordonnanceur applicatif actif, pas connexion Wi-Fi obtenue. Un échec de démarrage du cœur ou de l’ordonnanceur provoque le nettoyage des ressources déjà créées et laisse les données invalides. Si le cœur fonctionne mais le service réseau échoue proprement, conserver l’acquisition, déclarer le réseau indisponible et appliquer sa reprise bornée ; cela ne garantit pas la survie à un abort interne du SDK.
- **Appel / coût :** une fois au démarrage. Erreurs : état, indisponibilité du port, I/O ou mémoire SDK insuffisante. Test : échec de chacun des sous-démarrages et absence d’accumulation de handles après reprise.

### F04 — `int32_t bench_acquisition_step(bench_app_t* app, uint64_t now_us)`

- **Rôle :** exécuter au plus un cycle dû. Appel exclusif par l’acquisition ; `now_us` provient du compteur partagé du port.
- **Traitement :** si aucune échéance n’est atteinte, ne rien lire ; si une ou plusieurs échéances sont manquées, compter et invalider la continuité, sans rejouer d’anciens échantillons ; lire un angle ; contrôler durée/intervalle et fraîcheur du diagnostic ; traiter la rotation ; mettre à jour les compteurs de phase ; publier une vue. Le diagnostic périodique est exécuté seulement dans un créneau dont le budget restant le permet.
- **Échéance suivante :** avancer vers le premier instant planifié strictement futur, avec calcul de saut et débordement contrôlés. Ne pas utiliser l’heure de retour de la page web comme cadence.
- **Erreur :** lecture invalide → résultat invalide et remise à zéro des fenêtres de calcul ; publication occupée → `publish_drop` et abandon de cette publication, sans bloquer la prochaine acquisition.
- **Coût :** une transaction angle, un nombre constant de calculs et une copie bornée ; aucune attente réseau. Tests : retard de plusieurs périodes, horloge reculée, I²C bloqué et navigateur saturant le service.

### F05 — `int32_t bench_supervise(bench_app_t* app, uint64_t now_us)`

- **Rôle :** détecter absence d’échantillon récent, diagnostic périmé, faute de pile/port signalée et service inactif.
- **Traitement :** comparer les dates sans calcul non signé négatif ; rendre invalides les grandeurs concernées ; enregistrer la première cause et compter les nouvelles occurrences. Ne pas inventer une nouvelle lecture à chaque tick de supervision.
- **Appel / coût :** acquisition ou supervision du même propriétaire, période proposée 10 ms ; parcours fixe d’états. Le service HTTP contrôle aussi l’âge au moment de copier une réponse pour ne pas exposer un résultat ancien comme frais.
- **Mémoire SDK :** les erreurs d’épuisement sont enregistrées par leur propriétaire ; les indicateurs de tas sont relevés par le service F29 et la campagne de qualification, sans ajouter une opération de diagnostic non bornée au cycle d’acquisition. Si une défaillance SDK provoque une erreur I²C ou un retard, les règles d’invalidation existantes s’appliquent. Une mesure ne devient pas artificiellement zéro parce qu’un indicateur de mémoire est faible.
- **Sortie :** `0` si vérification effectuée, statut de défaut dans l’état ; erreur de temps/état si cette vérification n’est pas exploitable.

### F06 — `static void prv_acquisition_task(void* context)` et F07 — `static void prv_service_task(void* context)`

Ce sont les deux points d’entrée privés du port RTOS. `context` est explicitement converti vers le contexte statique attendu ; `NULL` provoque la faute du port avant utilisation.

- **Acquisition :** attendre la prochaine échéance par mécanisme borné du port, lire le temps, appeler F04/F05, répéter sans travail réseau. Aucune lecture d’I²C depuis une interruption ; une interruption éventuelle ne fait que notifier.
- **Service :** traiter au plus quatre événements STA, appeler l’étape réseau, gérer démarrage/arrêt du serveur et console. Il ne sert pas les connexions : F31/F32/F36/F39 s’exécutent dans la tâche HTTP du SDK selon D-10. Ne jamais tenir un verrou pendant I/O, formatage, attente socket ou `httpd_stop`.
- **Temps / mémoire :** piles réservées à la compilation, profondeur d’appel bornée. Les boucles de vie sont intentionnellement permanentes mais chaque itération et chaque attente ont une borne définie. Pas de `return` dans leur fonctionnement normal.

### F08 — `int32_t bench_stop(bench_app_t* app)`

- **Rôle :** arrêt explicite de banc, pas commande mécanique.
- **Traitement :** empêcher de nouvelles requêtes et échéances ; publier une dernière vue invalide ; fermer la connexion courante et le port réseau ; arrêter le port capteur lorsque ses appels sont terminés. Aucun stockage applicatif statique n’est libéré ou réaffecté. Les objets internes SDK créés par le banc sont détruits par leurs API de fermeture/suppression correspondantes, dans l’ordre inverse de leur acquisition ; le code propre ne libère pas directement leurs pointeurs.
- **Appel / coût :** supervision, hors interruption ; somme des délais de fermeture configurés. Tout échec laisse le système arrêté/invalide et sa cause enregistrée ; il ne relance pas l’acquisition implicitement.

## 5. Port matériel et accès au capteur

### F09 — `int32_t sensor_port_init(sensor_port_t* port, const bench_config_t* config)`

Valider le profil de broches/tension et initialiser le bus/compteur avec les buffers applicatifs fournis. La fonction ne découvre pas des broches à l’exécution. Une API standard telle que `i2c_new_master_bus`, puis l’ajout de l’unique périphérique, peut créer ses objets internes conformément à l’exception SDK. Ces objets et la configuration effective sont inventoriés ; l’appel n’est pas refusé uniquement parce qu’il alloue. État de sortie : port utilisable ou port fermé. Sur échec partiel, supprimer par les API SDK les objets déjà créés et remettre leurs handles à `NULL` ; traduire un manque de mémoire en `BENCH_ERROR_NO_MEMORY`. Appel au démarrage, aucun accès concurrent. Tests : périphérique absent, configuration impossible, échec mémoire de chaque création et absence de fuite après reprise.

### F10 — `int32_t sensor_port_read_registers(sensor_port_t* port, uint8_t register_address, void* destination, uint32_t length, uint32_t timeout_us)`

- **Rôle :** transaction combinée écriture du pointeur de registre, repeated START, lecture et STOP. Adresse I²C fixée par la configuration du capteur.
- **Bornes :** `length` strictement positif et au plus la capacité de transaction proposée de 4 octets ; `timeout_us` positif et au plus la réserve du cycle. Aucun autre demandeur du bus pendant cet appel.
- **Sortie :** ne transférer vers `destination` que si le nombre exact d’octets attendus a été reçu. Sinon contenu de destination inchangé et statut d’erreur ; le niveau capteur rend sa sortie invalide.
- **Appel / coût :** acquisition uniquement ; le profil D-10 fournit 1 000 µs, convertis explicitement en timeout SDK 1 ms avec tick de 1 ms. Une valeur incompatible avec la résolution retenue est refusée, pas arrondie silencieusement. Les attentes SDK et la préemption empêchent de déduire une borne murale stricte de ce paramètre ; mesurer puis rejeter au-delà de 2 000 µs. Pas de nouvelle tentative dans ce même appel. NACK, bus bloqué, transfert court et timeout sont traduits en erreurs distinctes dans le diagnostic local, sans croissance de chaîne ou de tampon.
- **Épuisement SDK :** si le pilote retourne un manque de mémoire interne, renvoyer `BENCH_ERROR_NO_MEMORY`, conserver la destination inchangée et laisser F13/F18 invalider la mesure. Aucun buffer applicatif de secours n’est alloué. Les allocations internes et délais sont qualifiés sur v5.4.4 ; l’ancienne proposition de 400 µs est historisée dans D-10, pas prétendue garantie par le timeout milliseconde.

### F11 — `int32_t sensor_port_now_us(const sensor_port_t* port, uint64_t* now_us)`

Lire le compteur monotone commun sans allocation applicative ni création de timer par lecture, en garantissant une lecture cohérente sur le cœur utilisé. Son initialisation système relève du SDK autorisé. Le résultat n’est pas un temps civil. Sur lecture impossible ou recul détecté par le propriétaire, temps indisponible et traitement de mesure refusé. Appel court, borné et utilisable avant/après I²C ; pas d’appel réseau ou de journal dans cette fonction. Acquisition et service peuvent lire ce compteur ; chacun contrôle ses propres dates précédentes sans modifier un « dernier temps » partagé. Cette permission ne donne pas au service l’accès aux transactions I²C.

### F12 — `int32_t angle_sensor_init(angle_sensor_t* sensor, sensor_port_t* port, const bench_config_t* config)`

Associer le port statique et initialiser complètement l’état logiciel avant la première tentative diagnostic. Ne jamais programmer OTP, ZPOS, MPOS, MANG ni modifier un réglage permanent. L’état magnétique est inconnu jusqu’à une lecture diagnostic réussie. Un NACK de cette première tentative retourne une erreur opérationnelle mais conserve `initialized = TRUE` si le port et la configuration sont valides : F02 peut enregistrer `SENSOR_FAULT` et les cycles suivants peuvent retenter leurs lectures. Une erreur de configuration ou de port laisse `initialized = FALSE` et interdit les lectures. Le profil matériel/filtrage est relevé lors de la qualification ; aucune correction silencieuse de registre. Appel initial et éventuelle réinitialisation explicite hors lecture concurrente, avec un nombre fini de transactions.

### F13 — `int32_t angle_sensor_read_sample(angle_sensor_t* sensor, sensor_sample_t* sample)`

- **Traitement :** invalider `sample` ; lire le temps de début ; lire 2 octets à partir de `RAW_ANGLE` (`0x0C`, puis `0x0D`) en une transaction combinée ; prendre le temps de fin ; vérifier transfert et durée ; extraire les 12 bits utiles et enregistrer angle/temps/durée.
- **Validité :** succès de transport et domaine brut rendent `sample.valid` vrai. Cela ne signifie pas encore que l’aimant est correct ; la qualification magnétique est vérifiée séparément avant vitesse/accélération.
- **Cohérence de registre :** l’usage d’une lecture groupée minimise l’écart entre octets. La documentation examinée n’établit pas un verrou matériel garantissant un instantané atomique de la paire. Cette propriété doit être contrôlée autour des transitions d’octet ; ne pas la présenter comme acquise. Un port/capteur ne respectant pas la cohérence requise est un défaut à résoudre avant qualification de vitesse.
- **Erreur / coût :** aucune nouvelle lecture de secours dans le cycle ; compteur I²C/durée et sortie invalide. Appel aux échéances du profil D-10 ; timeout SDK 1 ms et rejet d’une durée mesurée supérieure à 2 ms, sans prétendre interrompre une opération en cours à cette limite.

### F14 — `int32_t angle_sensor_read_diagnostics(angle_sensor_t* sensor, sensor_diagnostic_t* diagnostic)`

- **Lectures :** STATUS à `0x0B`, AGC à `0x1A`, magnitude à `0x1B–0x1C`, selon la carte de registres constructeur référencée. Chaque champ porte une présence et une date de lecture ; une ancienne lecture conservée pour diagnostic ne devient pas une nouvelle donnée.
- **Traitement :** effectuer **au plus une transaction par appel**. `diagnostic_step` sélectionne STATUS, puis AGC, puis magnitude dans trois créneaux disponibles. STATUS est prioritaire. Un appel n’est admis que si son timeout maximal et le budget de calcul restant tiennent avant l’échéance angle suivante ; sinon il est reporté sans erreur I²C fictive. Le cycle suivant ne recommence pas avant sa période de diagnostic configurée.
- **Échec :** un échec de STATUS rend immédiatement sa qualification indisponible et invalide les dérivées ; la dernière valeur peut rester dans l’état local de diagnostic, sans être annoncée fraîche. Un échec du groupe optionnel AGC/magnitude rend ce groupe absent et compte l’erreur, sans invalider à lui seul un STATUS sain encore frais.
- **Freshness :** le dernier STATUS réussi doit dater d’au plus 250 ms proposés pour autoriser les dérivées. `diagnostic_age_us` représente l’âge de STATUS. AGC/magnitude ne sont présents dans la vue publique que si le groupe complémentaire a été lu entièrement pendant le même cycle de diagnostic ; sinon les deux sont `null`, même si une ancienne lecture est conservée en mémoire privée de travail. Un état magnétique invalide est pris en compte dès sa lecture, pas après expiration du groupe. Les lectures successives ne sont pas un instantané matériel simultané.
- **Appel :** acquisition seule, cadence cible de cycle 10 Hz ; trois transactions au plus par rafraîchissement complet, chacune dans son créneau. Une requête HTTP ne déclenche jamais cette fonction. L’admission et le report sont vérifiés avec des temps réels, pas seulement avec le nombre de transactions restant.

### F15 — `static int32_t prv_decode_diagnostics(uint8_t status, bool* magnet_ok)`

Décoder les bits fabricant : MD `0x20` = aimant détecté ; ML `0x10` = champ trop faible ; MH `0x08` = champ trop fort. `magnet_ok` vaut `TRUE` seulement avec MD présent et ML/MH absents. Les bits réservés ne deviennent pas des états métier. La fonction est pure, sans I²C et de coût constant. Un statut non disponible n’est pas passé comme zéro : l’appelant conserve la présence distincte. Cas de vérification : `0x20` sain ; `0x00`, `0x10`, `0x08`, `0x30`, `0x28` non sains.

## 6. Calcul de rotation

### F16 — `int32_t rotation_init(rotation_context_t* context, const bench_config_t* config)`

Valider/coller les paramètres immuables utiles au calcul et vider les fenêtres fixes. Sortie initiale `WARMUP`, aucune vitesse ni accélération valide ; angle absent jusqu’à la première lecture. Pas de mise à zéro du capteur physique. Appel au démarrage ou à l’arrêt explicite ; boucle bornée à la capacité maximale du filtre. Test : capacités et seuils incohérents refusés.

### F17 — `void rotation_reset(rotation_context_t* context)`

Effacer les références d’angle/temps et les fenêtres de dérivées après défaut ; position observée désormais discontinue. Le propriétaire conserve les compteurs de session séparément : ils ne sont pas effacés par un incident. Appel exclusif acquisition, coût borné par la capacité du filtre. Avec un pointeur `NULL`, ne rien modifier et n’effectuer aucun accès ; ce cas n’est pas une réinitialisation réussie et le propriétaire reste tenu de fournir le contexte valide avant reprise. La prochaine mesure est une nouvelle référence, pas un delta à travers la coupure. L’implémentation `void` protège le bloc par une condition explicite, sans inventer de valeur de retour.

### F18 — `int32_t rotation_process(rotation_context_t* context, const sensor_sample_t* sample, const sensor_diagnostic_t* diagnostic, rotation_result_t* result)`

- **Préparation :** rendre les dérivées de `result` invalides ; recopier un angle brut valide et convertir en millidegrés par arrondi de `raw * 360000 / 4096`, dans le domaine 0 à moins de 360 000 mdeg. Une erreur magnétique n’interdit pas l’affichage du registre brut, mais interdit sa qualification en mesure de mouvement.
- **Admission :** exiger échantillon nouveau, temps strictement croissant, intervalle valide, durée de transaction acceptable, diagnostic magnétique sain et frais. Toute violation remet les fenêtres à zéro ; la phase devient `INVALID` avec cause observable.
- **Calcul :** établir une première référence ; pour chaque paire suivante appeler le déroulement, contrôler le delta maximal physique et l’addition à la position ; alimenter la fenêtre ; calculer vitesse quand la fenêtre est complète ; actualiser accélération seulement lorsque son intervalle de référence est atteint ; classifier.
- **Postcondition :** une sortie `WARMUP` est un traitement réussi, mais vitesse/accélération restent invalides jusqu’à leurs historiques complets. Un défaut de calcul retourne un code d’erreur et ne publie aucune ancienne dérivée comme fraîche.
- **Appel / coût :** acquisition ; opérations constantes et parcours au plus de 32 deltas. Tests unitaires sur séries synthétiques, indépendants d’ESP-IDF.

### F19 — `static int32_t prv_unwrap_delta(uint16_t previous_angle, uint16_t current_angle, int32_t* delta)`

Vérifier les deux angles dans `0..4095` ; former leur différence dans un type signé ; retirer 4 096 au-delà de +2 048 ou ajouter 4 096 sous −2 048. Rejeter exactement ±2 048. Résultat borné `−2047..2047` ; coût constant. Ce calcul ne peut pas détecter un tour complet manqué : la borne mécanique et temporelle est une précondition du système, pas une propriété déduite du delta replié.

### F20 — `static int32_t prv_update_speed(rotation_context_t* context, int32_t delta, uint64_t sample_us, rotation_result_t* result)`

- Conserver une fenêtre circulaire de deltas et les deux dates extrêmes correspondantes. Une fenêtre de 8 deltas nécessite 9 références valides ; avant son remplissage, ne pas renvoyer une moyenne de longueur variable comme si c’était le filtre nominal.
- Calculer `speed_mdeg_s = round(sum_delta * 360000 * 1000000 / (4096 * elapsed_us))`. Vérifier chaque produit, le dénominateur positif et la représentabilité dans `int32_t` avant conversion.
- Date de cette vitesse : `left_us + (right_us - left_us) / 2`, arrondie vers le bas au plus d’une demi-microseconde. Elle n’est ni la date de requête HTTP ni celle du dernier échantillon.
- Une vitesse dépassant le domaine physique configuré invalide le résultat ; la saturation graphique ne masque pas l’erreur. Le signe de montage vaut exclusivement +1 ou −1 et est appliqué avec contrôle de dépassement.
- Appel acquisition ; nombre fixe d’opérations ou parcours borné de la fenêtre. L’addition au cumul de position est contrôlée séparément avant écriture.

### F21 — `static int32_t prv_update_acceleration(rotation_context_t* context, rotation_result_t* result)`

- Au début de chaque appel, remettre `phase_evidence_new` et `result.acceleration_updated` à `FALSE`. Si un résultat antérieur demeure valide et assez récent, recopier explicitement sa valeur et son temps central dans `result`, sans les redater : F18 a réinitialisé les validités de sortie.
- La première vitesse filtrée valide devient une référence, sans accélération valide. Attendre au moins 100 ms proposés entre **temps centraux** de vitesses ; ne pas utiliser le tick nominal ou les dates HTTP.
- Calculer `acceleration_mdeg_s2 = round((speed_now - speed_reference) * 1000000 / (center_now_us - center_reference_us))` avec différences élargies avant soustraction. La date d’accélération est le milieu entre ces deux temps centraux.
- Avant de remplacer la référence, calculer aussi `magnitude_change_rate = round((|speed_now| - |speed_reference|) * 1000000 / elapsed_center_us)` en arithmétique élargie. Conserver ce résultat dans le contexte avec `phase_evidence_new = TRUE` pour F22. Ensuite seulement remplacer la référence vitesse/temps, mettre à jour `last_acceleration` et sa date, et marquer `acceleration_updated = TRUE`. F22 ne compare donc pas une vitesse à la référence déjà remplacée.
- Entre deux calculs, conserver le dernier résultat et sa date, sans le redater ; sa validité expire après le maximum configuré. Toute coupure de continuité invalide immédiatement cette référence et le résultat.
- Garder séparément `sample_us` courant et les dates centrales : la dérivée est une estimation moyenne sur un intervalle, avec retard de traitement et bruit, pas une accélération instantanée garantie.
- Appel acquisition, coût constant ; zéro/retour en arrière/trop grand intervalle et dépassement numérique donnent une erreur avec dérivée invalide.

### F22 — `static int32_t prv_classify_motion(rotation_context_t* context, uint64_t now_us, rotation_result_t* result)`

| Phase | Décision proposée |
| --- | --- |
| `INVALID` | Défaut, timing invalide ou diagnostic magnétique invalide/périmé. |
| `WARMUP` | Angle admis mais historique de vitesse ou preuve de variation nécessaire à la phase non complet ; la vitesse peut déjà être valide sans que la phase soit qualifiée. |
| `STOPPED` | Module de vitesse inférieur au seuil bas pendant la durée de confirmation ; reprise au seuil haut distinct. |
| `REVERSING` | Changement de signe qualifié sans arrêt confirmé entre les deux sens ; signalé pendant une période de classification, puis reprise de la phase correspondante. |
| `ACCELERATING` | Variation du **module** de la vitesse au-dessus du seuil positif de phase, sur l’intervalle réel qualifié. |
| `DECELERATING` | Variation du **module** de la vitesse sous le seuil négatif de phase. |
| `STEADY` | Vitesse valide en mouvement et variation du module qualifiée dans la bande de phase ; absence de dérivée n’est pas une preuve de stabilité. |

La classification consomme la variation du module conservée par F21 **avant** remplacement de sa référence ; elle ne se contente pas du signe de l’accélération signée. En marche arrière, une accélération angulaire négative peut correspondre à une augmentation de vitesse. La nouvelle preuve de phase n’est utilisée qu’une fois ; maintenir une accélération entre deux calculs ne crée pas de preuve, de délai de confirmation ou de compteur supplémentaire.

La confirmation des phases en mouvement est pilotée uniquement par des preuves nouvelles : passage du seuil d’entrée et maintien sur des preuves couvrant `phase_hold_us`, sortie dans la bande du seuil de sortie plus faible. La phase candidate et son premier temps sont mémorisés ; un résultat tenu ne complète pas cette durée. Tant qu’aucune preuve de stabilité/variation n’est qualifiée, la phase reste `WARMUP`, sauf arrêt confirmé, inversion ou défaut. La confirmation d’arrêt, elle, utilise les vitesses courantes valides à chaque acquisition.

L’arrêt confirmé est prioritaire et repose sur les vitesses valides courantes ; il ne force pas le nombre de vitesse mesuré à zéro. À la reprise après un arrêt confirmé, effacer la référence d’accélération pour ne pas classifier le redémarrage avec une ancienne dérivée. Une inversion sans arrêt confirmé produit `REVERSING`, invalide la dérivée traversant l’inversion et attend une référence puis une nouvelle dérivée dans le sens retrouvé ; la vitesse reste observable. Jusqu’à cette nouvelle preuve, `reversal_pending` maintient l’indication, sans répéter son compteur.

Un échantillon invalide ne démarre/achève aucune durée de confirmation d’arrêt. La confirmation repose sur le temps monotone de mesures valides, pas sur le nombre de rafraîchissements du navigateur. Une transition de phase augmente une seule fois son compteur saturant et enregistre la date de décision ; elle ne l’augmente pas à chaque échantillon. `WARMUP` ne possède pas de compteur dédié dans le schéma V1. Les compteurs conservent des transitions **détectées par cet estimateur** mais manquées par le navigateur à 10 Hz. Ils ne prouvent pas que tous les transitoires physiques ont été vus : une variation filtrée ou plus brève que l’intervalle de dérivée peut rester non détectée malgré l’acquisition à 1 kHz.

## 7. Instantané et concurrence

### F23 — `int32_t bench_snapshot_init(bench_snapshot_t* snapshot, uint64_t boot_id)`

Créer une vue invalide initiale, séquence nulle, compteurs nuls et dates absentes. `boot_id` change à chaque démarrage selon une méthode de génération auditée ; il identifie une session de diagnostic, pas une authentification. Appel avant les tâches. Aucune mémoire publiée ne pointe vers les identifiants Wi-Fi ou vers la pile d’une fonction.

### F24 — `int32_t bench_snapshot_publish(bench_app_t* app, const sensor_sample_t* sample, const sensor_diagnostic_t* diagnostic, const rotation_result_t* result, uint64_t published_us)`

Construire la vue dans une case de travail propre à l’acquisition, puis tenter **une seule fois**, sans boucle ni attente, la prise du mot atomique libre/occupé. Si libre, copier et libérer avec les barrières mémoire du port ; si occupé, abandonner immédiatement cette publication et compter `publish_drop`. L’acquisition ne peut donc pas attendre un lecteur HTTP préempté. Incrémenter la séquence modulo 2^32 pour chaque publication réellement effectuée ; les lectures HTTP n’incrémentent pas cette séquence. Aucun formatage ni I/O dans la copie ; son temps maximal doit être mesuré et inclus dans le budget d’acquisition.

### F25 — `int32_t bench_snapshot_copy(bench_app_t* app, bench_snapshot_t* destination)`

- Tenter une seule fois la même prise atomique non bloquante. Si occupée : `BENCH_ERROR_BUSY`, destination inchangée et réponse 503 bornée ; sinon copier puis relâcher avant tout formatage. Cette copie de `bench_snapshot_t` contient seulement les compteurs appartenant à l’acquisition ; aucun champ réseau supplémentaire n’est ajouté à ce type. F33 joint la copie publique réseau et les compteurs propres à HTTP de son contexte de réponse, jamais un état service vivant.
- Lire le compteur commun **après la copie et le relâchement**, puis calculer les âges. Un temps lu avant la copie pourrait précéder une publication arrivée entre-temps : ce n’est pas un recul d’horloge. Avec l’ordre défini ici, une date de la copie réellement future est incohérente. Un âge dépassant `uint32_t` est saturé et le champ correspondant déclaré invalide, jamais replié.
- Si l’acquisition ne publie plus, la copie peut contenir le dernier brut avec âge explicite ; les validités et phases de réponse sont rendues périmées/invalides selon les délais. Ne pas fabriquer un nouvel échantillon ni une nouvelle transition de phase.
- Appel par le service ou console, copie bornée. Un consommateur occupé n’a aucun effet sur l’état d’estimation. Pas de boucle de seqlock non bornée ni de lecture 64 bits concurrente supposée atomique.

Le mot `_Atomic(uint32_t)` doit être réellement sans verrou ni allocation sur le port retenu ; sinon cette réalisation est refusée au jalon de portage. Le test de prise est unique, avec acquisition mémoire à la réussite et libération mémoire après copie. Aucun fallback par spinlock à nombre d’essais inconnu n’est permis. La taille de copie et son temps entre cœurs restent à mesurer. D-10 définit deux lecteurs avec copies propres : callback HTTP SDK et console du service. La même tentative atomique unique sérialise les copies ; aucun lecteur n’attend ni ne partage sa case de travail avec l’autre.

## 8. Réseau STA et découverte de l’IP

### F26 — `int32_t bench_network_init(bench_network_t* network, const bench_config_t* config)`

Valider les paramètres de station, associer les buffers d’événements et initialiser `DOWN`. Pour ce banc, les identifiants du routeur sont fournis **avant build** par un fichier local sous `work/`, répertoire déjà exclu de Git ; le port les transcrit dans des tableaux constants privés de capacité fixe. Ils ne figurent ni dans la réponse JSON ni dans la console et l’image de firmware contenant ces secrets ne doit pas être publiée comme artefact public. Aucun portail de configuration, AP de secours ou mDNS n’est nécessaire. Les services standard d’initialisation RTOS/réseau, station et stockage de configuration éventuellement requis peuvent créer leurs objets internes au titre de D-09 ; leurs composants et versions doivent figurer dans l’inventaire autorisé. Sur erreur mémoire, détruire les objets créés par cette tentative avec leurs API SDK et retourner `BENCH_ERROR_NO_MEMORY`, en conservant `DOWN`. Ni l’estimateur ni ses buffers ne sont alloués par ce chemin.

### F27 — `int32_t bench_network_on_event(bench_network_t* network, const bench_network_event_t* event)`

Appliquer, dans le service seulement, un événement neutre issu de la boîte F38 : démarrage, association, déconnexion, adresse reçue/perdue. Cette fonction est l’unique écriture de l’état STA/IP public avec F28. Le callback SDK ne l’appelle pas directement : il publie seulement une copie en F38, sans I²C, JSON ni reconnexion bloquante. Un événement perdu rend l’état réseau incertain et impose une interrogation/reprise contrôlée du port, sans inventer `READY`. Les compteurs saturent. Les signatures imposées par l’ABI fournisseur sont isolées dans le port et revues avant code.

### F28 — `int32_t bench_network_step(bench_network_t* network, uint64_t now_us)`

| État | Action du service |
| --- | --- |
| `DOWN` | Préparer une tentative si autorisée par le délai local. |
| `CONNECTING` | Attendre l’association avec timeout, sans bloquer l’acquisition. |
| `WAIT_IP` | Attendre une adresse IPv4 valide fournie par DHCP ; pas de page annoncée avant adresse obtenue. |
| `READY` | Autoriser le serveur ; signaler l’adresse sur la console. |

En perte de connexion/IP, invalider l’adresse publiée, fermer les connexions HTTP et repasser dans la séquence de connexion. Reconnexion proposée : une tentative espacée d’au moins 5 s, timeout d’association/IP de 15 s chacun, compteurs et délai fixes ; aucune nouvelle tâche applicative ni collection de handles n’est ajoutée à chaque tentative. Les allocations/libérations internes Wi-Fi/lwIP attendues pendant reconnexion sont autorisées, mais leur pic, leur stabilisation et l’absence de fuite doivent être mesurés. Sur manque de mémoire retourné par le SDK : laisser le service indisponible, compter/signaler la cause et attendre l’échéance de reprise prévue, sans boucle immédiate de nouvelles créations. Le capteur demeure indépendant au niveau applicatif ; un abort ou une privation d’ordonnancement système reste un échec de qualification. Appel du service, parcours d’un seul état par itération. Les délais ne servent pas à masquer des échecs répétés du port.

### F29 — `int32_t bench_console_report(bench_app_t* app, uint64_t now_us)`

Imprimer une ligne bornée à chaque changement d’état réseau et une synthèse périodique proposée à 1 Hz : état capteur, adresse IPv4 quand `READY`, compteur d’erreurs et validités. La ligne peut inclure `http://adresse/` pour ouvrir la page. Le routeur peut également afficher son bail DHCP ; aucune IP fixe supposée. Si la console est occupée, abandonner la ligne et compter localement, sans attente réseau ou acquisition. Le formatage propre reste sans allocation ; `printf` n’est pas présumé conforme à ce rôle. Les ressources internes du transport console SDK doivent être inventoriées dans son périmètre autorisé. Mot de passe et SSID ne sont pas journalisés.

Le profil de qualification peut aussi émettre, à 1 Hz au plus, des lignes mémoire de taille fixe : mémoire interne libre, minimum libre observé et plus grand bloc libre, puis mêmes informations pour la mémoire externe seulement si cette région existe. Les API de lecture `heap_caps_get_*` ne sont pas des allocateurs applicatifs et sont autorisées ; elles ne créent pas un historique dynamique. Réutiliser le buffer console fixe, limiter à trois lignes périodiques de 192 octets et abandonner une émission occupée. Ces relevés et les traces SDK sont des preuves de campagne, pas des quotas matériels garantis. Aucune clé JSON de télémétrie capteur n’est ajoutée par cette adaptation de politique.

## 9. Serveur de diagnostic et sérialisation

Les limites partagées avec le navigateur sont définies dans [le contrat web](reseau-visualisation.md) : port HTTP 80 sur LAN maîtrisé, page HTML avec CSS/JavaScript intégrés et route JSON `/api/snapshot`, corps JSON d’au plus 2 048 octets, une connexion traitée à la fois, requêtes et délais bornés. Le serveur n’a aucune fonction de commande moteur ni de modification du capteur.

### F30 — `int32_t bench_http_start(bench_http_t* http, const bench_network_t* network)`

Vérifier réseau `READY`, buffers applicatifs statiques prêts et absence de serveur actif ; enregistrer uniquement `/` et `/api/snapshot`. La page HTML en flash contient son CSS et son JavaScript : aucun chargement parallèle de ressources n’est requis pour le premier affichage. `httpd_start` standard est désormais autorisé à créer ses objets, buffers et tâche internes ; la version, la configuration de connexions/piles et leur consommation sont inventoriées côté SDK. Sur échec, fermer les ressources partiellement créées par leurs API ; retourner `BENCH_ERROR_NO_MEMORY` si cette cause est disponible et laisser l’interface indisponible sans allocation de secours propre.

**Binding choisi à l’étape 1 (D-10).** Serveur ESP-IDF standard, callbacks sérialisés dans sa tâche SDK. Cette tâche est l’unique propriétaire des buffers HTTP et de `http_reject`/`json_overflow`. Le service reste seul propriétaire de STA/IP et `wifi_reconnect`. Il publie une vue réseau sans secrets ; le callback la copie par prise atomique unique vers son contexte de réponse et renvoie `503` si indisponible. Aucun transfert de requête ni attente callback↔service. Le service et la console ne formatent jamais dans le buffer HTTP. Les compteurs HTTP sont publiés séparément pour la console, sans lecture concurrente libre. Les propriétaires, types et capacités du profil initial précisent ce binding ; l’implémentation et ses délais restent à vérifier.

`uri.user_ctx` référence un contexte statique. Un contexte statique placé dans un champ que le SDK libère par défaut impose un destructeur sans libération explicite. D-10 définit les hooks socket, la fermeture de session et la vérification du délai total ; un timeout par opération ne démontre pas 250 ms au total.

### F31 — `int32_t bench_http_handle_asset(bench_http_t* http, const bench_http_request_t* request)`

Valider méthode GET, URI exacte `/` et absence de corps ; transmettre les octets constants de la page en flash avec longueur et type MIME connus. Pas de système de fichiers, génération de page dynamique, CDN, compression à la volée ou copie de toute la ressource en RAM. Aucun chemin fourni par le client n’est ouvert comme fichier. Erreur : statut HTTP borné et fermeture de connexion. Le temps d’envoi respecte le délai total de requête proposé de 250 ms ; client lent → abandon, pas allongement de la tâche d’acquisition.

### F32 — `int32_t bench_http_handle_snapshot(bench_http_t* http, bench_app_t* app, const bench_http_request_t* request)`

Valider la requête ; copier une fois l’instantané par F25, qui lit son temps d’âge après copie ; copier aussi la vue publique réseau par tentative unique, former le contexte de réponse cohérent puis sérialiser dans le buffer propre à la tâche HTTP SDK ; envoyer en-têtes fixes et nombre exact d’octets, puis fermer. Le compteur de séquence reste celui de la publication, pas celui de la requête. Une panne capteur donne HTTP 200 avec diagnostic et champs invalides/null ; elle ne doit pas être confondue avec un serveur indisponible. Un échec de copie ou de formatage donne une erreur de service bornée, sans JSON partiel annoncé comme valide. Aucune lecture I²C, aucun calcul de dérivée et aucune attente sous verrou dans ce handler.

### F33 — `int32_t bench_encode_snapshot(const bench_snapshot_t* snapshot, const bench_response_context_t* response, void* destination, uint32_t capacity, uint32_t* length)`

- Encoder exactement le schéma V1 défini par le contrat web, complété explicitement du champ `source` sous D-20 avant la première livraison HTTP, en ASCII compatible UTF-8, sans espaces superflus. Les temps/identifiants 64 bits sont des chaînes décimales pour éviter la perte de précision JavaScript.
- Former `counters` depuis les compteurs acquisition du snapshot et le contexte de réponse privé du callback : copie réseau contenant `wifi_reconnect`, et copie de `http_reject`/`json_overflow` détenus par cette même tâche HTTP. `response` reste immuable pendant l’encodage ; aucun pointeur vers `bench_network_t` vivant ni secret n’est accepté. Aucun champ réseau n’est injecté dans `bench_snapshot_t` ; l’ajout externe `source` est gouverné séparément par D-20.
- Les valeurs indisponibles sont `null` ; un champ valide égal à zéro reste le nombre `0`. `magnet_ok` est `null` si le diagnostic est inconnu/périmé. Les enums proviennent uniquement d’un ensemble fermé de textes constants.
- Ne jamais sérialiser une structure par copie mémoire ni appeler un sérialiseur dont les allocations sont inconnues. `destination` devient un pointeur explicite vers octets dans l’implémentation ; capacité inclut le NUL terminal, `length` exclut ce NUL.
- En insuffisance de capacité : `length` vaut zéro, premier octet NUL si capacité positive, compteur `json_overflow` augmenté par le handler ; aucune troncature envoyée. Les buffers source restent inchangés.
- Le schéma est fixe : champs fermés, entiers de largeur connue, dates 64 bits sur au plus 20 chiffres, IPv4 sur au plus 15 caractères et enums sur une longueur maximale connue. La fixture de borne du contrat web doit couvrir chaque largeur maximale et les alternatives `null` ; elle doit démontrer un corps compact au plus égal à **2 048 octets**. Le buffer proposé de 2 049 octets réserve cette capacité utile et un NUL. Toute évolution du schéma exige de recalculer cette borne et rejouer le test ; une estimation portant seulement sur des valeurs physiques nominales ne suffit pas.
- Appel du callback HTTP SDK, temps linéaire dans une capacité fixe. Un texte arbitraire, un SSID ou un message libre ne peut pas entrer dans ce schéma sans changer la preuve de borne et les règles d’échappement.

### F34 — `static int32_t prv_append_unsigned(void* destination, uint32_t capacity, uint32_t* offset, uint64_t value)`

Écrire un entier décimal sans allocation, avec scratch fixe de 20 chiffres et contrôle de capacité avant copie. Le zéro produit un chiffre ; la boucle a au plus 20 itérations. Ne pas modifier `offset` sur échec. Le stockage destination est celui du service ; aucun pointeur ne s’en échappe. Test : zéro, puissances de dix, maximum de `uint64_t`, espace exact et un octet trop court.

### F35 — `static int32_t prv_append_signed(void* destination, uint32_t capacity, uint32_t* offset, int32_t value)`

Former le signe et la magnitude par élargissement avant négation, puis utiliser le formatage non signé. Le minimum `int32_t` est pris en charge sans `-INT32_MIN` dans son type d’origine. Réserver simultanément signe/chiffres pour ne pas laisser un nombre partiellement accepté. Test : zéro, −1, minimum et maximum, capacité insuffisante.

### F36 — `int32_t bench_http_send_error(bench_http_t* http, int32_t error)`

Choisir une réponse constante préconstruite selon la cause conservée par le parseur : 400 requête mal formée/corps interdit, 404 route inconnue, 405 méthode non autorisée, 414 URI au-delà de 64 octets, 431 en-têtes cumulés au-delà de 512 octets, 503 copie ou service indisponible, 500 défaut interne de sérialisation. Le port traduit les statuts SDK, pas l’inverse. Ne pas renvoyer les paramètres Wi-Fi ni le détail du stockage. Compter le rejet, respecter le délai total et fermer. Le format d’erreur n’est pas interprété comme un instantané V1 par le navigateur.

### F37 — `int32_t bench_http_stop(bench_http_t* http)`

Refuser de nouvelles connexions, abandonner/fermer la connexion courante dans son délai, désenregistrer le service du port et revenir à l’état arrêté. Tous les buffers applicatifs statiques restent réservés ; le code propre n’appelle pas `free` sur eux ou sur un handle SDK. L’API de fermeture standard peut libérer ses propres objets internes dans le cadre de l’exception. Un appel répété sur service déjà arrêté réussit sans action. La fermeture réseau ne bloque jamais l’acquisition ; une impossibilité de fermeture ou une fuite après des cycles répétés est un défaut du port à qualifier.

### F38 — `int32_t bench_network_post_event(bench_network_mailbox_t* mailbox, const bench_network_event_t* event)`

Point de publication appelé par l’unique callback réseau du port. Copier l’événement dans l’une des quatre cases préexistantes d’une file producteur unique/consommateur unique. Lire l’indice consommateur avec acquisition mémoire, écrire la case libre puis publier l’indice producteur avec libération mémoire. File pleine : poser atomiquement l’état de débordement et retourner `BENCH_ERROR_BUSY`, sans attendre ni écraser une case lue. Le service F28 consomme au plus quatre événements par itération et les applique par F27. Sur débordement, il ne se fie plus à la suite partielle : interroger l’état du port avec délai borné ou repasser à `DOWN` puis reprendre la connexion. Le callback ne modifie ni l’instantané, ni l’estimateur, ni l’état STA public. Les primitives doivent être réellement sans verrou/allocation sur la cible ; sinon ce port reste indisponible.

### F39 — `int32_t bench_http_validate_request(bench_http_request_t* request)`

- **Entrée / contexte :** descripteur déjà normalisé par l’adaptateur dans la tâche HTTP SDK : méthode, URI copiée et longueur, corps/Transfer-Encoding, indicateurs de présence et cause fermée. Le parseur SDK a traité les octets ; notre callback ne prétend pas disposer du bloc HTTP brut original. L’ancienne signature de parseur brut est historisée dans D-10.
- **Traitement :** vérifier pointeur, complétude, GET, URI exacte et longueur applicative ≤ 64 octets, absence de corps et d’encodage de transfert ; définir la route ou le rejet. Aucun décodage de chemin arbitraire ni fichier ouvert. Ne pas tronquer l’URI SDK pour la faire entrer : refuser si trop longue avant copie.
- **Frontière SDK :** les erreurs de syntaxe brute, longueurs dupliquées/ambiguës et limites globales d’en-têtes relèvent du parseur SDK/configuration et de son error handler. Les fixtures de transport testent cette frontière ; un test sur le seul descripteur normalisé ne la valide pas. Vérifier le comptage exact et les statuts aux bornes, sans inventer un total d’en-têtes que l’API n’expose pas.
- **Sortie / erreurs :** route et code fermé de rejet, puis F31/F32 ou F36 ; pas de pointeur emprunté après appel. Appel borné par les champs fixes, aucun I²C ni allocation propre. Le scratch de 640 octets reste une réserve d’adaptation, pas un buffer de réception fourni au SDK. Aucune seconde requête applicative sur une session déjà servie.

### Index de traçabilité des fonctions

`C` = fonction classique à code d’erreur ; `V` = fonction `void`. « API » désigne l’interface entre modules dans les futurs en-têtes ; les fonctions `static` restent dans les sources. Les méthodes TST sont des vérifications **prévues**, pas des essais exécutés.

| Fonctions | Module prévu | Visibilité / catégorie | Exigences et vérifications du banc |
| --- | --- | --- | --- |
| F01–F03, F08 | `bench_app` | API / C | SWR035, SWR028, SWR032 ; TST029, TST031 |
| F04–F05 | `bench_app` | API de tâche / C | SWR028–SWR031, SWR037 ; TST023–TST025, TST030 |
| F06–F07 | `bench_app` | Privé `static` / V | SWR035, SWR032–SWR033 ; TST026–TST029, TST031 |
| F09–F11 | `sensor_port` | API de port / C | SWR028–SWR029, SWR035 ; TST022–TST023, TST029, TST031 |
| F12–F14 | `angle_sensor` | API / C | SWR028–SWR029 ; TST022–TST023 |
| F15 | `angle_sensor` | Privé `static` / C | SWR029 ; TST023 |
| F16, F18 | `rotation_core` | API / C | SWR030–SWR031 ; TST024–TST025 |
| F17 | `rotation_core` | API / V | SWR030–SWR031 ; TST024–TST025 |
| F19–F22 | `rotation_core` | Privé `static` / C | SWR030–SWR031 ; TST024–TST025 |
| F23–F25 | `bench_snapshot` | API / C | SWR034–SWR035, SWR037 ; TST027, TST029–TST030 |
| F26–F28, F38 | `bench_network` | API de service/port / C | SWR032, SWR035 ; TST026, TST029, TST031 |
| F29 | `bench_app` | API de service / C | SWR032, SWR037 ; TST026, TST030 |
| F30–F33, F36–F37, F39 | `bench_http` | API de service / C | SWR033–SWR035 ; TST027, TST029, TST031 |
| F34–F35 | `bench_http` | Privé `static` / C | SWR034–SWR035 ; TST027, TST029 |

## 10. Mémoire et budgets à vérifier

| Réserve applicative | Capacité proposée / propriétaire | Politique |
| --- | --- | --- |
| Historiques vitesse | `sample_times_us[33]` en `uint64_t`, `deltas[32]` en `int32_t` / acquisition | Écraser la plus ancienne ; fenêtre active bornée. Padding et état annexe en plus dans le `sizeof` réel. |
| Référence accélération | Deux vitesses et dates centrales / acquisition | Remplacer seulement sur calcul de dérivée ou réinitialisation. |
| État capteur/diagnostic | Contextes fixes et scratch transaction ≤ 4 octets / acquisition | Échec ou report si budget insuffisant. |
| Vue partagée et vue de travail | Deux objets de taille fixe / acquisition et publication | Copie courte ; abandon de publication compté si indisponible. |
| Vue HTTP | Un objet de taille fixe / tâche HTTP SDK | Une seule réponse à la fois. |
| Corps JSON | 2 049 octets / tâche HTTP SDK | Dépassement refusé, jamais realloc ou troncature. |
| En-têtes réponse | 256 octets / tâche HTTP SDK | Longueur et encodage contrôlés avant envoi. |
| Requête | Scratch d’adaptation fixe 640 octets, URI copiée ≤ 64 + NUL / tâche HTTP ; limite headers contrôlée par SDK | Refus/fermeture au-delà ; pas de corps ni chunked entrant. Aucun de ces buffers n’est implicite sur la pile d’un callback. |
| Console | Ligne fixe proposée 192 octets / service | Abandon si transport occupé. |
| Ressources web | Octets constants et tailles connues en flash | Pas de copie intégrale en RAM, pas de dépendance externe. |
| Piles/TCB/événements propres | Deux responsabilités, tailles à mesurer et borner / application | Réservation statique ; aucun objet applicatif créé à chaque connexion ou requête. Les tâches internes SDK sont comptées séparément. |

Cette table remplace le sous-ensemble applicatif du budget général pour le **profil banc**, sans supprimer ni additionner deux fois ses anciens objets. Le profil initial chiffre avant build une provision propre et SDK dans `profil-initial.md`. Le budget réel reste non qualifié tant que les ressources statiques système et les pics de tas SDK ne sont pas relevés pour la configuration retenue. Une somme des seuls buffers applicatifs ne prouve pas l’adéquation RAM de WROOM-32. Aucune PSRAM n’est requise par le cœur applicatif ; cela ne constitue pas une preuve de capacité suffisante pour l’ensemble SDK et son réseau.

### 10.1 Inventaire séparé du SDK autorisé

| Famille SDK | Cycle de vie à maîtriser | Limites et preuve requise |
| --- | --- | --- |
| Démarrage / RTOS système | Objets et tâches internes établis par la version SDK ; les deux tâches propres restent statiques | Version/`sdkconfig`, tailles de piles système, carte de liens et occupation mesurée. Ne pas confondre pile principale SDK et piles applicatives réservées. |
| I²C | Un bus et un périphérique demandés par le banc ; suppression inverse lors d’arrêt/échec | Pas de nouvelle instance par lecture ; erreurs de création/opération traitées ; allocations internes observées, durée I²C et récupération après échec testées. |
| Station / Wi-Fi / lwIP | Une interface de station ; association, DHCP, perte et reconnexion | Configuration des buffers/connexions et leur pic au démarrage, en RX et en reconnexion ; aucune liste de handles croissante à chaque tentative. |
| HTTP | Un service logique et un client admis par la politique du banc | Tâche/pile et buffers internes du backend retenu dans le budget SDK, en plus des buffers propres ; traitement de saturation, client lent, création/destruction répétée et adaptation du contexte des callbacks. |
| Diagnostic de qualification | APIs de lecture de tas et traçage supporté par la version retenue | Buffers de trace fournis statiquement lorsqu’ils appartiennent au projet, capacité et pertes connues ; surcoût de l’instrumentation distingué des mesures nominales. |

Les bornes de connexions, tailles de buffers et options SDK réduisent une consommation ; elles ne constituent pas des quotas de tas isolés par composant. Le tas peut être partagé et imposer des contraintes de capacité, de contiguïté et de propriétés mémoire (interne, DMA, externe). Aucun budget numérique complet ni isolement matériel n’est annoncé sans mesures.

Pour qualifier une configuration : relever la RAM statique par région physique ; les octets libres, leur minimum observé et le plus grand bloc libre pour les régions/capacités utilisées ; les pics lors des phases ci-dessus ; et la stabilisation après libération/reconnexion. Éviter de sommer des métriques de capacités qui se recouvrent comme si elles étaient des régions physiques disjointes. Fixer ensuite dans le profil de qualification les enveloppes acceptées et les réserves nécessaires, avec justification mesurée. La configuration seule ne prouve pas ces enveloppes.

### 10.2 Épuisement, fuite et fragmentation

- Injecter les échecs de création SDK qui peuvent être renvoyés : traduire le statut, nettoyer uniquement les ressources déjà acquises par cette tentative avec les API SDK, laisser l’état invalide/indisponible cohérent, puis appliquer la reprise bornée prévue. Aucun `malloc` propre de secours, agrandissement de JSON ou création de tâche propre supplémentaire.
- En exploitation, un échec HTTP/network doit fermer ou refuser le service/connexion concerné avec les moyens encore disponibles ; une réponse d’erreur ne peut pas être garantie si le transport SDK manque lui-même de mémoire. L’acquisition garde ses données statiques, mais sa continuité doit être vérifiée sous pression mémoire réelle, pas déduite de cette séparation.
- Effectuer des cycles répétés d’association, reconnexion, requêtes, clients lents et arrêt/redémarrage du service. Une baisse persistante de mémoire libre ou du plus grand bloc disponible demande investigation ; une valeur stable seule n’établit pas l’absence absolue de fuite. Traces, compteurs, capacité et durée de campagne sont conservés.
- Un appel allocateur direct du code propre ou un stockage applicatif obtenu dynamiquement reste un échec. Une allocation interne attendue d’un composant SDK autorisé n’est plus un échec par sa seule présence ; elle doit être attribuée et compatible avec les enveloppes/délais qualifiés.
- Un assert, abort, redémarrage ou blocage SDK observé pendant ces scénarios est un défaut à traiter ; l’exception ne garantit pas que tous les chemins internes renvoient une erreur récupérable. La qualification doit conserver le scénario et la raison de redémarrage disponibles, sans transformer l’échec en réussite automatique après reboot.

## 11. Vérifications à préparer avant le matériel

Les cas ci-dessous sont des données de test de conception ; aucun n’est présenté comme exécuté sur capteur.

| Cas | Entrée et résultat attendu |
| --- | --- |
| Passage positif de tour | Angles 4 090 puis 6 → delta +12 ; pas de saut négatif de 4 084. |
| Passage négatif de tour | Angles 6 puis 4 090 → delta −12. |
| Demi-tour | 0 puis 2 048, ou 2 048 puis 0 → erreur de domaine, dérivées invalides et nouvelle référence nécessaire. |
| Vitesse connue | Deltas +4 à 1 000 µs sur fenêtre de 8 : somme +32, durée 8 000 µs → +351 563 mdeg/s après arrondi ; même entrée négative → −351 563. Temps central au milieu des extrémités, pas au dernier tick. |
| Accélération connue | Vitesses filtrées +100 000 puis +200 000 mdeg/s, centres espacés de 100 000 µs → +1 000 000 mdeg/s² ; date au milieu des centres. |
| Accélération en sens négatif | −100 000 puis −200 000 mdeg/s sur 100 ms → accélération signée −1 000 000, phase `ACCELERATING` si le seuil calibré est franchi. |
| Décélération en sens négatif | −200 000 puis −100 000 → accélération signée positive, phase `DECELERATING`. |
| Inversion | Changement de signe sans arrêt confirmé → événement `REVERSING`, pas déduction de phase par seul signe de la dérivée. |
| Début et reprise | Première référence puis moins de 8 deltas → pas de vitesse nominale ; première vitesse sans référence d’accélération → accélération indisponible. Défaut puis nouvelle lecture : aucun delta à travers le défaut. |
| Temps | `dt = 0`, temps en recul, retard > 20 000 µs sur profil D-10, référence d’accélération ancienne et durée I²C dépassée → résultat invalide et compteurs adaptés. |
| Diagnostic | MD seul valide ; absence/ML/MH invalide ; diagnostic dépassant la fraîcheur invalide les dérivées sans afficher un faux angle zéro. |
| Octets capteur | Tourner autour de frontières de l’octet bas, dont `0x0FF/0x100` et passage de tour ; comparer captures/référence et vérifier cohérence de la lecture groupée. |
| Arithmétique | Avant somme/produit à la limite 64 bits, position cumulée près des extrêmes et conversion hors `int32_t` : refus avant opération. |
| Publication | Copie sous charge avec motif de champs liés ; aucune combinaison entre deux publications ; publication occupée → abandon compté, acquisition non retardée. |
| JSON | Toutes validités fausses, champs nuls, valeurs extrêmes, espace exact, capacité insuffisante, schéma modifié : aucun corps partiel envoyé et empreinte des sources inchangée par l’outillage documentaire. |
| Wi-Fi / HTTP | Routeur absent, mauvais identifiants locaux, DHCP absent, perte/reprise, client lent, requête trop longue et deuxième client : budgets respectés, acquisition indépendante. |
| Frontière d’allocation | Instrumenter et attribuer les allocations : zéro allocation directe/stockage dynamique applicatif ; allocations internes SDK autorisées documentées au démarrage et à l’exécution, avec configuration et enveloppes mesurées. |
| Mémoire SDK | Injecter manque de mémoire aux points récupérables, vérifier nettoyage des handles et état de repli ; cycles réseau/HTTP répétés et pression de mémoire pour relever pics, minimum libre, plus grand bloc et pertes de trace. Un abort ou dépassement de délai est un échec, pas une récupération prétendue. |
| Affichage | Plusieurs lectures du même instantané n’augmentent ni séquence ni phase ; interruption HTTP ne fabrique pas de nouvelle donnée ; compteur de phase indique une transition trop brève pour le graphique 10 Hz. |

## 12. Points restant à fermer avant codage ou qualification

1. Identifier la carte complète, son module et les broches/tensions du câblage ; confirmer la variante du module AS5600 et les résistances de tirage. Le port ne doit pas supposer que des signaux I²C sont tolérants à 5 V.
2. Figer la version et la configuration du SDK standard et son inventaire de composants autorisés selon D-09. L’exception est décidée ; les enveloppes mémoire, durées, comportements d’épuisement et reprises restent à qualifier. Aucune dérogation supplémentaire n’est nécessaire uniquement parce que ces composants allouent en interne.
3. Vérifier les contraintes temporelles réelles, la cohérence des deux octets de registre et le réglage de filtre matériel ; le mot RAW ne garantit pas une absence de filtrage interne.
4. Déclarer le domaine mécanique et calibrer les seuils sur bruit, vitesse de référence et arrêt. Aucune constante de roue/tapis n’est nécessaire pour les grandeurs angulaires de ce banc.
5. Définir les tailles réelles des types, le mécanisme de copie entre tâches et les piles propres après choix du port ; inventorier séparément les tâches/piles internes SDK. Les callbacks fournisseur devront respecter leur ABI et le transfert de propriété prévu. Le binding HTTP standard est décidé dans D-10 : callbacks propriétaires des buffers/compteurs HTTP, copies réseau/snapshot non bloquantes et console séparée. Les contrats sont fixés, leur code et leurs délais ne sont pas encore validés.
6. Après développement seulement : compilation C11 avec avertissements, formatage compatible, tests du cœur, contrôle de zéro allocation propre et qualification des allocations SDK depuis le démarrage puis en charge/reconnexion, essais physiques et navigateur. Les contrats de ce document ne remplacent aucune de ces preuves.



## Binding réalisé des contrats réseau — étapes 6 et 7

Les fonctions F26–F39 ci-dessus sont les contrats logiques de conception. Le code portable se trouve dans `bench_network` (automate, boîte quatre événements, copie de vue) et `bench_http` (classification de requête, encodage, préparation du snapshot). Le binding ESP-IDF expose `bench_network_sdk_start`, `bench_network_sdk_step` et `bench_network_sdk_stop` au seul service ; ses callbacks privés réalisent les opérations HTTP et SDK. Les noms publics ne sont donc pas une copie systématique de tous les contrats logiques.

Les contextes réseau/HTTP sont des stockages statiques distincts de l’état d’acquisition : leur absence du `bench_app_t` réalisé préserve la propriété de l’estimateur. `bench_network_deadline_start` et `bench_network_deadline_remaining` vérifient le budget de session à chaque opération. La pompe d’expiration pour client silencieux et ses limites sont décrites dans D-20 et [le binding réseau](reseau-etape06-integration.md). Les résultats de build et les contrôles réellement exécutés figurent dans les comptes rendus 6 et 7 ; ce binding ne prouve pas le délai HTTP ni la mémoire SDK sur carte.
