# Réseau et visualisation du banc

Contrat de conception, schéma JSON `1`. Évolution explicite D-20 du 30 novembre 2026 : champ obligatoire `source` ajouté avant la première livraison HTTP ; les tableaux historiques sans ce champ sont remplacés par le contrat ci-dessous. La compilation et les tests hors carte des étapes 6 et 7 restent distincts de la qualification physique. Les fonctions C de STA, HTTP, snapshot et sérialisation sont définies une seule fois dans [le contrat firmware](firmware-capteur.md). Le présent document fixe leur interface observable et les fonctions clientes.

## 1. Connexion et disponibilité

Le banc utilise le mode station (`STA`) et rejoint le routeur existant. Le SSID et le secret sont fournis par une configuration locale exclue du dépôt ; jamais dans les logs, le JSON ou les pages. Aucun portail captif, mDNS, serveur de configuration ou stockage distant de secret n’est ajouté.

L’adresse IPv4 est annoncée sur la console USB/série après `GOT_IP`. Le navigateur ouvre `http://<adresse-ip>/`. L’indication « connecté au Wi-Fi » ne remplace pas l’obtention d’une adresse : le service HTTP n’est disponible qu’après `GOT_IP`.

| État | Conséquence |
| --- | --- |
| `DOWN` | Pas d’adresse exploitable, HTTP indisponible |
| `CONNECTING` | Association en cours ; acquisition indépendante |
| `WAIT_IP` | Association obtenue, attente d’adresse |
| `READY` | Adresse valide et service initialisé avec ressources SDK admises |

Une déconnexion ou un changement d’adresse invalide les connexions précédentes. Le port réseau ferme les ressources concernées et ne redémarre le service qu’après retour à `READY`, selon un mécanisme de reconnexion borné. Le détail et ses espaces mémoire sont dans le contrat firmware. Une panne réseau ne réinitialise pas l’historique d’estimation du capteur.

**Politique mémoire acceptée :** les allocations internes du SDK standard sont autorisées au démarrage et en fonctionnement sous D-09. Notre code garde ses stockages statiques et n’appelle aucun allocateur. La version/configuration, les ressources HTTP/TCP/Wi-Fi, leurs pics et refus d’allocation restent à qualifier ; un exemple constructeur ne démontre pas ces budgets.

## 2. Interface HTTP minimale — SWR033

Port proposé : 80, LAN local. Pas d’exposition Internet, de TLS, d’authentification ou de modification de configuration via cette interface V1. Cette absence est une limite assumée du banc privé, pas une propriété de sécurité.

| Requête | Réponse normale | Origine des données |
| --- | --- | --- |
| `GET /` | HTML contenant CSS et JavaScript, `200` | Ressource unique constante en flash |
| `GET /api/snapshot` | JSON version 1, `200` | Copie d’un snapshot complet |

Routes exactes, sans paramètres de requête. Méthode autre que `GET` : `405`. Route inconnue : `404`. Requête avec corps ou `Transfer-Encoding` : `400`. URI de plus de 64 octets : `414`. En-têtes cumulés de plus de 512 octets : `431`. Un corps de réponse d’erreur est une chaîne constante courte, sans copie de l’entrée reçue.

Limites applicatives proposées : un client traité à la fois, délai de traitement/envoi de 250 ms, une requête par connexion puis fermeture. Les limites des sockets, backlog TCP, buffers, tâche HTTP et sessions SDK doivent être établies séparément ; elles ne sont pas couvertes par le seul nombre de clients applicatifs.

Au démarrage du serveur, à l’ouverture d’une session ou lors d’une reconnexion, un refus SDK conserve un état réseau indisponible et ne relance pas une création en boucle non bornée. Les créations partielles sont annulées par leurs API de destruction. Si le SDK peut encore répondre sans nouvelle allocation, il renvoie une erreur courte constante ; sinon il ferme/refuse la connexion. L’acquisition déjà initialisée continue sans verrou HTTP. Les chemins internes fatals doivent être recensés : la conception ne promet pas que toute pénurie arbitraire du SDK est récupérable. Une qualification mesure le tas libre/minimum, plus grand bloc et traces sur clients lents, rafales et cycles de reconnexion ; une allocation autorisée hors budget reste un échec.

`httpd_start` et ses tâches internes sont désormais autorisés dans le budget SDK, distinct des piles de nos tâches statiques. Les 39 contrats firmware restent des contrats logiques : les callbacks du serveur standard s’exécutent dans son contexte, pas automatiquement dans la tâche de service décrite. Le binding concret doit vérifier propriétaire unique, copie/synchronisation et délais dans le lot d’intégration, sans décider ici un serveur personnalisé ou un changement de tâches. La qualification mémoire ne nécessite aucun nouveau champ JSON ou écran dans ce lot ; elle utilise les moyens de console/trace d’essai à réaliser.

Le JSON utilise `Content-Type: application/json; charset=utf-8`, `Content-Length` exact, `Cache-Control: no-store`, `Connection: close`. Pas de réponse découpée/chunked ni de WebSocket. La page HTML unique contient directement CSS et JavaScript ; elle ne provoque aucune requête parallèle de ressources au chargement. `/app.js` et `/style.css` ne sont pas des routes V1. La ressource possède une taille connue à la compilation et est envoyée sans copie intégrale en RAM. Aucun CDN, police distante ou bibliothèque de tracé externe.

Le corps JSON ne dépasse pas **2 048 octets**. Le tampon de sérialisation contient 2 049 octets pour inclure son terminateur local ; celui-ci n’est pas envoyé. Une réserve applicative d’en-têtes de 256 octets est proposée. Si le snapshot ne peut pas être copié : `503` court. S’il ne peut pas être encodé dans la capacité prévue : `500` constant et compteur de dépassement ; jamais de réponse partielle présentée comme valide. La preuve de taille doit couvrir tous les maxima, nombres négatifs, chaînes et valeurs `null` du schéma.

## 3. Snapshot JSON version 1 — SWR034

Tous les champs ci-dessous sont présents ; aucune chaîne libre ni liste variable n’est émise. Les champs indisponibles valent `null`. Les indicateurs `valid` déterminent l’usage des grandeurs ; une grandeur invalide ne devient pas zéro.

| Champ | Type JSON / domaine | Signification |
| --- | --- | --- |
| `schema` | Entier, `1` | Version du contrat |
| `source` | `REAL` ou `SIMULATED` | Source explicitement identifiée ; une simulation ne qualifie pas le capteur |
| `boot_id` | Chaîne décimale `uint64` | Identité du démarrage, change après redémarrage |
| `sequence` | Entier `uint32` | Progression des publications, pas des requêtes HTTP |
| `sample_us`, `published_us` | Chaînes décimales `uint64` | Horloge ESP monotone ; mesure et publication |
| `speed_center_us`, `acceleration_center_us` | Chaînes décimales `uint64` ou `null` | Dates propres aux dérivées |
| `sample_age_us` | Entier `uint32` ou `null` | Âge calculé sur l’ESP lors de la copie HTTP |
| `sample_dt_us` | Entier `uint32` ou `null` | Intervalle réel de la dernière acquisition |
| `i2c_duration_us` | Entier `uint32` ou `null` | Durée mesurée de la transaction capteur |
| `diagnostic_age_us` | Entier `uint32` ou `null` | Âge du dernier diagnostic I²C utilisable |
| `raw.angle` | Entier `0..4095` ou `null` | RAW_ANGLE |
| `raw.status`, `raw.agc` | Entiers `uint8` ou `null` | Registres bruts, pas une mesure en teslas |
| `raw.magnitude` | Entier `uint16` ou `null` | Mot brut de magnitude, décodage constructeur au port |
| `angle_mdeg` | Entier `uint32` ou `null` | Angle modulo un tour, en millidegrés |
| `speed_mdeg_s` | Entier `int32` ou `null` | Vitesse angulaire signée |
| `acceleration_mdeg_s2` | Entier `int32` ou `null` | Accélération angulaire signée |
| `valid.angle`, `valid.speed`, `valid.acceleration` | Booléens | Validité distincte de chaque grandeur |
| `magnet_ok` | Booléen ou `null` | Diagnostic qualifié et récent ; inconnu si absent/périmé |
| `phase` | Enumération ci-dessous | État du mouvement/défaut |
| `phase_counts` | Objet de six compteurs `uint32` | Entrées dans chaque phase comptée, saturantes |
| `last_phase_us` | Chaîne décimale `uint64` | Date ESP de dernière transition, définie à l’initialisation |
| `counters` | Objet de sept compteurs `uint32` | Erreurs et événements du banc, saturants |
| `wifi.state` | `DOWN`, `CONNECTING`, `WAIT_IP`, `READY` | État réseau au snapshot |
| `wifi.ipv4` | Chaîne de 0 à 15 caractères | Adresse IPv4 ; vide si indisponible |

`phase` vaut `WARMUP`, `STOPPED`, `STEADY`, `ACCELERATING`, `DECELERATING`, `REVERSING` ou `INVALID`.

Les clés exactes de `phase_counts` sont `stopped`, `steady`, `accelerating`, `decelerating`, `reversing`, `invalid`. Ces compteurs enregistrent les entrées de phase, pas le nombre d’échantillons passés dans la phase. La saturation ne reboucle pas.

Les clés exactes de `counters` sont `i2c_error`, `diagnostic_error`, `missed_deadline`, `publish_drop`, `http_reject`, `json_overflow`, `wifi_reconnect`. Leur sémantique, leur propriétaire unique et leur saturation sont définis dans le contrat firmware. Tous les compteurs repartent avec un nouveau `boot_id`.

Exemple d’état d’affichage : `valid.speed=false` implique `speed_mdeg_s=null`, et la courbe comporte une interruption. `speed_mdeg_s=0` avec `valid.speed=true` signifie une vitesse effectivement déterminée comme nulle.

Le navigateur ne soustrait jamais `performance.now()` à `sample_us`. Les dates 64 bits restent des chaînes ou `BigInt` ; elles ne passent pas sans contrôle dans un nombre JavaScript. Pour une publication admise, il conserve le début de requête et la fin de réception du corps sur son horloge locale. La borne d’âge affichée vaut `sample_age_us / 1000 + RTT_requete_ms + temps_local_depuis_reception_ms`. Elle est conservatrice : le RTT entier couvre aussi les délais précédant la copie du snapshot. Elle ne prétend pas mesurer un délai aller exact. Une borne supérieure à 500 ms proposés marque la mesure périmée. Un doublon de séquence ne réinitialise jamais la date de réception ni la borne d’âge de la dernière publication admise.

## 4. Conception des fonctions navigateur — SWR036

Ce sont des contrats JavaScript à implémenter plus tard, pas des sources exécutables. Le navigateur n’est pas dans le périmètre mémoire embarqué ; ses historiques et requêtes restent néanmoins bornés. Un état client unique possède le timer de lecture, une chaîne locale de rafraîchissement visuel, l’`AbortController` courant, la session et le tableau circulaire de 300 cases. Aucun autre module ne crée de boucle de lecture réseau.

### `start_monitoring(view, configuration)`

- **But / contexte :** après chargement de la page, initialise l’état, les références d’affichage et 300 cases d’historique.
- **Entrées :** vue présente, période proposée 100 ms, timeout proposé 500 ms ; configuration vérifiée et immuable pour la session.
- **Sortie / état :** passe à l’état `CONNECTING`, appelle une seule fois `schedule_poll` et initialise `refresh_view` ; lancement répété ne crée pas de second timer ou chaîne de rendu.
- **Erreur :** vue/configuration incohérente → message local et arrêt. Aucun appel réseau avant validation.
- **Mémoire / test :** réserve unique du tableau ; TST028 vérifie le double lancement et la borne de 300 cases.

### `schedule_poll(state, now)`

- **But :** programme la prochaine lecture sur une échéance locale monotone.
- **Précondition :** surveillance active, aucune requête en vol et aucun timer concurrent.
- **Effet :** échéance nominale 100 ms ; une échéance dépassée est sautée, jamais rattrapée en rafale. Après erreur réseau, délai croissant borné à 2 s ; première réussite rétablit la période nominale.
- **Erreur / limite :** aucune planification après arrêt ; aucun backlog. Le débit réel peut être inférieur à 10 Hz si une réponse est lente.

### `poll_snapshot(state)`

- **But / contexte :** unique tâche asynchrone issue du timer ; lit `/api/snapshot` avec `cache: no-store` et même origine.
- **Entrées / propriété :** prend exclusivement le marqueur « requête en vol » et son contrôleur d’annulation.
- **Traitement :** enregistre le début local de requête et la fin locale de réception du corps ; timeout local 500 ms ; lit au plus 2 048 octets via lecture bornée du corps ; rejette réponse non `200`, mauvais type, corps trop long ou JSON mal formé ; appelle `validate_snapshot` avant toute publication.
- **Sortie :** donnée validée et RTT local vers `apply_snapshot`, sinon état réseau dégradé et aucun ajout de valeur fictive. Dans les deux cas le rendu de l’âge et de la validité est rafraîchi.
- **Postcondition :** libère toujours le marqueur et le contrôleur, puis reprogramme au plus une lecture si actif. Un retour tardif après arrêt est ignoré.
- **Tests :** réponse interminable, corps trop grand, échec parse et annulation dans TST027/TST028.

### `validate_snapshot(value)`

- **But :** contrôle du schéma 1, clés et types attendus, tailles des chaînes, enumérations et bornes entières.
- **Contraintes :** `uint64` sous forme décimale de 1 à 20 chiffres, valeur ≤ `18446744073709551615` ; compteurs `0..4294967295`, mesures signées `-2147483648..2147483647`, angle brut `0..4095`.
- **Cohérence :** validité fausse → grandeur correspondante `null` ; validité vraie → valeur dans son domaine. Vitesse valide exige angle valide et `magnet_ok=true` ; accélération valide exige vitesse valide. Dates de dérivées requises quand elles sont valides. Les horodatages non nuls doivent être cohérents dans le domaine ESP ; aucune comparaison avec l’horloge du navigateur.
- **Sortie :** résultat validé ou erreur explicite de format/version/domaine ; pas de modification de l’état global.
- **Tests :** TST027 inclut limites signées, `uint64` maximal, champ manquant, valeur non entière et `null` incohérent.

### `apply_snapshot(state, snapshot, receive_time)`

- **But :** admet une publication nouvelle et déclenche les seuls changements de vue.
- **État :** si `boot_id` change, appelle `reset_session` avant utilisation ; dans une même session, n’accepte une nouvelle séquence que si l’écart modulo `2^32` est strictement compris entre 0 et `2^31`.
- **Effets :** séquence identique → pas de nouveau point ni de date de mesure rafraîchie ; séquence ancienne → rejet. Une réponse HTTP valide peut confirmer le réseau tout en montrant une mesure capteur figée. Ces deux chemins appellent néanmoins le rendu de validité/âge ; ils ne doivent pas figer le dernier affichage vert.
- **Transitions :** compare les compteurs saturants, signale événements survenus entre lectures et leur nombre ; ne fabrique pas leurs dates ni leur ordre.
- **Sortie :** dernière mesure admissible, `append_history`, puis fonctions de rendu. Aucun calcul de dérivée de remplacement.
- **Tests :** TST030 couvre doublon, wrap de séquence, reset des compteurs et redémarrage.

### `append_history(state, snapshot, receive_time)`

- **But :** écrit une case du tableau circulaire pour une publication admise, puis avance l’index modulo 300.
- **Données :** temps local relatif, angle/vitesse/accélération avec validité, phase. Une grandeur invalide devient une lacune graphique, jamais un zéro.
- **Date des dérivées :** conserve aussi leurs centres temporels. L’identification d’une estimation utilise le couple `boot_id` / centre temporel et sa propre validité. Une nouvelle publication portant le même `acceleration_center_us` dans le même démarrage contient la dernière estimation maintenue, pas une nouvelle estimation d’accélération. Ce maintien reste identifiable dans la case d’historique ; une validité devenue fausse impose une lacune, même si le centre est inchangé.
- **Borne :** écrase la plus ancienne case ; aucune insertion de points intermédiaires supposés. Les 300 points représentent environ 30 s seulement à 10 Hz effectifs.
- **Test :** après 10 000 réponses, toujours 300 cases et ordre chronologique correct ; TST028.

### `refresh_view(state, now)`

- **But / contexte :** chaîne locale unique de `requestAnimationFrame`, sans requête réseau ; exécute les mises à jour de métriques au plus toutes les 100 ms.
- **Effets :** appelle `render_metrics` même sans nouveau snapshot, pendant une requête lente, après erreur et sur séquence répétée ; utilise uniquement la dernière publication admise et les horloges locales enregistrées.
- **Borne / arrêt :** une seule demande de rafraîchissement visuel en attente ; arrête la chaîne si la surveillance est inactive. Un onglet suspendu n’a pas de garantie de délai mural ; au retour, l’âge réel local est recalculé avant affichage.
- **Test :** TST028/TST030 vérifient la péremption sans nouvelle réponse et sans progression de séquence.

### `render_metrics(view, state, now)`

- **But :** affiche brut, degrés, degrés/s, degrés/s², phase, compteurs et qualité ; les conversions d’unité sont uniquement des formats d’affichage.
- **Validité :** inconnue/invalide → tiret et cause disponible. Diagnostic brut conservé, aucune conversion d’AGC/magnitude en teslas. L’âge et les indicateurs réseau/capteur sont séparés.
- **Délai :** absence de réponse validée pendant 500 ms proposés → vue réseau périmée. Une acquisition est périmée si sa borne d’âge conservatrice définie au §3 dépasse 500 ms, même si HTTP répond. Ce contrôle est exécuté par `refresh_view`, y compris sans publication nouvelle.
- **Sécurité de rendu :** valeurs insérées comme texte, jamais comme HTML. Mot de passe jamais présent.
- **Tests :** TST027/TST028/TST030 contrôlent invalidité, vieillissement sans paquet et unités.

### `render_history(canvas, history)`

- **But :** dessine au plus 300 points par série avec API locale Canvas, sans dépendance externe.
- **Traitement :** respecte les lacunes, légende les unités, n’effectue ni filtrage métrologique ni dérivation. Le retour modulo de l’angle est explicite ; pas de fausse continuité à `359°→0°`.
- **Accélération maintenue :** des points partageant le même centre d’accélération sont représentés par une tenue en escalier explicitement indiquée, ou une lacune annotée. Aucune interpolation ne doit les présenter comme des estimations indépendantes à chaque publication.
- **Contexte :** une demande de rendu coalescée par rafraîchissement visuel ; les événements resize ne déclenchent pas de requête réseau.
- **Test :** TST028 vérifie point invalide, angle traversant zéro et séries positives/négatives.

### `set_connection_state(state, connection, reason)`

- **But :** gère `CONNECTING`, `ONLINE`, `STALE`, `OFFLINE` côté navigateur ; ces états ne remplacent pas les états STA fournis par l’ESP.
- **Effet :** affichage d’erreur courte et bornée, pas d’empilement de notifications. Une erreur réseau ne transforme pas la vitesse affichée en mesure nulle.
- **Test :** routeur coupé/revenu, HTTP disponible mais séquence figée ; TST026/TST028.

### `reset_session(state, boot_id)` et `stop_monitoring(state)`

- **`reset_session` :** efface dernière séquence, compteurs comparatifs et historique, garde une seule boucle de lecture ; signale « redémarrage du banc ». L’ancien et le nouveau domaine de temps ne sont jamais reliés.
- **`stop_monitoring` :** marque inactif, annule timer réseau, rafraîchissement visuel et requête courante, ignore toute résolution tardive ; fonction répétable sans effet supplémentaire.
- **Tests :** TST028/TST030 vérifient arrêt pendant lecture, relance et changement d’identité.

## 5. Conditions de qualification

Une page qui charge prouve seulement le service web. La validation capteur exige en plus une rotation physique de référence, le passage de tour, les deux sens, arrêt, accélération, décélération, inversion, éloignement de l’aimant et défaut I²C. Les états et horodatages doivent être observables sans dépendre du graphe.

Les essais réseau incluent routeur indisponible, perte d’adresse, reprise, client lent, pénurie mémoire injectée et requêtes mal formées. Les essais documentaires de schéma et de taille peuvent être menés avant le matériel ; ils ne remplacent ni la qualification des budgets SDK ni celle de la précision du capteur.
