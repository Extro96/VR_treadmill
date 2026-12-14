# Wi-Fi et navigateur du banc embarqué

Les incidents et mesures jusqu’au flux TCP persistant sont regroupés dans la
[synthèse du banc pour l’audit](suivi-poc/synthese-audit-banc-as5600.md).
Sa mise à jour du 14 décembre 2026 attribue les pertes à la liaison radio
entre l’ESP32 et la Livebox, et décrit le passage aux tampons Wi-Fi par
défaut d’ESP-IDF et aux trois sessions HTTP. Les sections ci-dessous qui
mentionnent une session HTTP applicative unique, 6 sockets lwIP ou 8 à 16
tampons d’émission décrivent l’état de leur date.

La [reprise de l’interface web](onboard-web-reprise.md) décrit le nouveau
découpage des ressources et sa qualification ciblée. Les essais ci-dessous
correspondent aux candidats identifiés à leur date.

## Décision et périmètre

L’utilisateur autorise explicitement la connexion de l’ESP32 à son routeur et la transmission locale des identifiants au composant. Ces identifiants restent dans un fichier ignoré et des artefacts privés : aucun secret dans le chat, les pages, les exemples, les journaux ou la livraison publique. Aucun effacement NVS, sauvegarde flash, relecture flash ou restauration automatique. Le firmware nécessaire reste installé après programmation APP-only.

G3 accepté par root sur recommandation G2 `calibration_design` ; G1 réutilise la cartographie embarquée et inspecte les dépendances réseau existantes. G4 établi par `calibration_v2_plan`. Nouveau profil STA/HTTP du projet `testbench/as5600_onboard`, sans modification de l’estimateur ni de l’acquisition. L’adaptation de toute l’ancienne pile est écartée pour limiter les dépendances à son ancien runtime.

Le service possède le cycle de vie réseau ; les callbacks déposent des événements atomiques. Le handler HTTP ne reçoit aucun accès à l’estimateur ou au cache série. Un getter fait une tentative de copie cohérente, puis projette la fraîcheur avec une horloge prise après copie. BUSY donne HTTP503, sans réutiliser un ancien état.

Au plus4Kio propres ajoutés au réseau et20Kio propres pour l’ensemble du projet. Page en flash, réponse2048octets, copie et configuration bornées. Pile HTTP4096octets et objets Wi-Fi/lwIP/HTTP SDK sont inventoriés séparément sousD-09. Aucun allocateur applicatif, PSRAM, CDN ou service Internet requis.

GET `/` sert la page ; GET `/api/onboard` sert JSON contrat1, réponse≤2048octets, Cache-Control:no-store, fermeture après réponse. Une session HTTP applicative et quatre sockets SDK. Objectif de délai absolu250ms avec budgets restants des opérations partielles et session silencieuse ; les timeouts SDK en secondes ne démontrent pas ce délai. Toute preuve manquante reste une qualification ouverte, pas un critère diminué.

L’acquisition reste cœur0/priorité1, service et tâche HTTP SDK cœur1/priorité1. La charge Wi-Fi peut perturber le budget de2ms ; les valeurs sont alors refusées et l’effet mesuré, sans relèvement implicite des seuils. Les anciens critères et échecs restent historiques.

## Contrat JSON1 figé pour C et JavaScript

Tous les champs ci-dessous sont requis, sans nombres non finis. Les temps64bits sont des chaînes décimales uint64 ; lorsque la date n’est pas disponible, null. Les nombres entiers32bits restent des nombres JSON, les booléens ne sont pas des nombres. Les champs invalides ou absents sont null, jamais un zéro inventé.

```json
{
  "schema": 1,
  "source": "REAL",
  "now_us": "1000000",
  "sample_us": "999000",
  "speed_center_us": null,
  "acceleration_center_us": null,
  "age_us": 1000,
  "raw": 1925,
  "status": 103,
  "angle_mdeg": 169189,
  "speed_mdeg_s": null,
  "acceleration_mdeg_s2": null,
  "phase": 0,
  "valid": {"raw": true, "angle": true, "speed": false, "acceleration": false, "status": true},
  "errors": {"native": 0, "admission": 0},
  "counts": {"cycles": 1, "native_errors": 0, "slow_reads": 0, "magnet_errors": 0, "timing_errors": 0, "core_errors": 0, "publish_drops": 0, "skipped": 0, "phase_entries": [1,0,0,0,0,0,0]},
  "timing": {"bus_us": 710, "core_us": 20, "cycle_us": 730},
  "resources": {"heap_free_bytes": 200000, "heap_minimum_bytes": 190000, "heap_largest_bytes": 100000, "http_stack_free_bytes": 3000}
}
```

Exemple purement fictif, sans identifiants réseau. `now_us` correspond à la projection serveur ; `sample_us` à la fin de lecture. Les centres des dérivées sont présents uniquement si ces dérivées sont valides. `age_us`, bus/core/cycle sont null si la mesure n’existe pas. RAW suit sample.valid ; angle/vitesse/accélération suivent leurs propres validités ; STATUS suit status_present. Une mesure projetée périmée ne conserve pas ses valeurs valides. Les métriques SDK sont lues par le handler, pas directement dans l’état mutable du service.

Phases et indices des7compteurs :0WARMUP,1STOPPED,2STEADY,3ACCELERATING,4DECELERATING,5REVERSING,6INVALID. Utiliser les constantes réelles de bench_types.h comme autorité ; cette liste sera vérifiée avant publication, ne pas déduire les codes de leur ordre d’affichage dans une page. Les compteurs enregistrent les entrées, pas le nombre de cycles.

La page affiche angle, vitesse, accélération, phase, état magnétique, âge à la copie, validités et erreurs, avec historique local borné. Polling5Hz, une requête à la fois, abort1s, aucun cache. Après erreur, réponse incohérente ou expiration : valeurs masquées immédiatement. La vue est un aperçu d’instantanés serveur à5Hz, sans garantie de fraîcheur physique continue20ms à l’écran.

## Lots et vérifications

| Lot | Propriétaire | Fichiers |
| --- | --- | --- |
| Firmware réseau et intégration | embedded_c_developer | Projet embarqué saufpage et testsweb |
| Page | javascript_typescript_developer | `main/web/index.html` et testsweb propres |
| Validation indépendante | tester | `tests/onboard/`, `docs/onboard-validation.md` |
| Provision locale, documentation, livraison | root | Ce document, fichiers locaux ignorés et preuves |

Tests : régressions13du module portable ; JSON C→page, null/validité et temps64bits ; ressources/CAS ; client lent/session silencieuse/saturation ; connexion et API réelles puis navigateur. Les essais courts ne qualifient ni endurance ni panne SDK exhaustive. Les identifiants et SDKconfigs réels ne font jamais partie des preuves publiées.

## Essai réseau initial et candidat énergie — 7 décembre 2026

Le premier programme réseau a été installé APP-only après validation et contrôle de l’image de retour déjà archivée. Le refus initial d’approbation automatique a été résolu par preuve de cette image et d’une procédure bornée, sans relire la carte. L’API et la page sont joignables sur le LAN ; la page servie correspond exactement au fichier intégré. 20 requêtes API ont répondu200, avec des copies réelles admises, phaseSTOPPED et vitesse nulle. L’acquisition conserve zéro erreur SDK native, zéro saut et zéro erreur temporelle ; une lecture lente initiale reste refusée et comptée.

La latence PC mesurée après connexionTCP varie de19,875 à625,139ms. Une fermeture de requête partielle est observée à252,493ms après connexion. Ces observations ne sont pas déclarées conformes à250ms, ni réécrites comme succès ; leur horloge PC et leur portée bout-en-bout sont distinctes de la durée serveur entre admission et fermeture.

Retour G1/G2 réseau : `calibration_design` a vérifié dans le SDK local6.1.1 que WIFI_PS_MIN_MODEM est le défaut et peut retarder la réception jusqu’au DTIM. G3 accepte un seul candidat : appel contrôlé `esp_wifi_set_ps(WIFI_PS_NONE)` après initialisation et avant démarrage Wi-Fi. Le compromis de consommation est accepté pour ce banc alimenté ; la consommation n’est pas mesurée. Aucun autre réglage simultané, aucune hausse des limites2ms/20ms/250ms, aucun changement de l’estimateur.

Lot embarqué : modification limitée du binding et rebuild privé. Validation indépendante : mêmes20requêtes et sondes TCP, mêmes compteurs, ressources et poste, navigateur fermé pendant ces mesures. Le premier relevé reste conservé. Une expiration anticipée éventuelle nécessite un constat et une décision séparés. Le binaire actuellement joignable est conservé dans le dossier privé avant recompilation ; aucune restauration automatique ni nouvelle sauvegarde de la carte.

## Correction du budget socket et observabilité — G3 complémentaire

La comparaison PS_NONE conserve19réponses valides sur20tentatives, entre25,680 et40,873ms après connexion. L’autre tentative a produit une erreur de décodage JSON ; le statut et le corps n’avaient pas été conservés par le premier collecteur et ne sont donc pas déduits. L’erreur initiale Windows10053 est un événement séparé. Les nouvelles fermetures distantes270/541/1665ms restent en échec ; aucun résultat n’est réécrit.

G1/G2 a établi un défaut concret dans le SDK local : `sockets.c:243` tronque les microsecondes vers les millisecondes ; un reste de1à999µs produit0ms. `api_lib.c:618` et `sys_arch.c:320–322` traitent0comme attente infinie. Une expiration mise en file dans la même tâche HTTP ne peut alors interrompre ce recv. Ce défaut est confirmé ; il n’est pas présenté comme cause prouvée de chaque latence observée.

G3 accepte le lot borné recommandé par `calibration_design` : refuser émission/réception lorsque le budget restant est inférieur à1000µs avant toute configuration/appel socket ; aucun arrondi supérieur ni renouvellement de l’échéance250000µs. Ajouter les âges dernier/maximum admission→retour réussi de close(), en atomiques32bits saturés, et un compteur de fermeture en erreur. Ces observations indépendantes sont lues par le service et incluses dans SDF1 sous767octets, sans nouvel écrivain UART, allocation ou modification de l’acquisition. Elles distinguent l’horloge serveur de l’EOF reçu sur le PC.

Tests : restes0/1/999µs refusés sans I/O,1000/1001µs convertis vers une durée non nulle ; échéance conservée après progression partielle ; fermeture en erreur et saturation ; lecture concurrente des observations. Ensuite mêmes sondes physiques avec statut HTTP et corps brut conservés avant décodage. Aucun réglage d’expiration anticipée n’est ajouté simultanément. Les anciennes preuves restent conservées, les binaires courants sont archivés localement avant rebuild, sans lecture de la carte.

## Réserve de fermeture — 8 décembre 2026

Le candidat corrigé `4c7655b9` a fourni20/20réponses200 et JSON valides. Pendant les25rapports série complets, les compteurs d’erreur native, de retard et de sauts n’ont pas augmenté ; la lecture lente initiale reste comptée. Les lectures observées durent732–765µs et les cycles746–782µs. Les EOF distants sont observés à281/250/250ms. L’observation serveur indépendante indique toutefois un maximum admission→retour de fermeture de263863µs, sans erreur de fermeture : le critère250000µs reste en échec.

Retour G2 ciblé à `calibration_design`, puis G3 accepté par root dans le plafond existant : réserver30000µs à la terminaison, soit trois ticks de10ms. L’admission conserve son échéance originale250000µs ; les émissions, réceptions et contrôles d’expiration utilisent un arrêt d’activité à220000µs. Le reste est diminué de la réserve avant conversion en millisecondes non nulles ; les mesures de fermeture restent calculées depuis l’admission originale. Aucun renouvellement sur progression partielle, aucun changement de l’acquisition, du schéma ou du plafond de session.

Cette réserve dépasse l’excès observé de13863µs, mais constitue une marge d’ingénierie à mesurer, sans preuve de borne absolue du SDK. Un seul candidat est autorisé ; un nouvel échec impose une nouvelle décision, pas une augmentation successive de réserve. Les résultats des candidats précédents restent en échec historique. Les tests doivent couvrir les deux usages de la réserve, ses bornes et la conservation de l’âge original, puis répéter les mêmes sondes et la capture série.

G4 a été confirmé par `calibration_v2_plan` : propriétaire `onboard_wifi_fw`, vérificateur indépendant `calibration_validation`, mêmes périmètres et procédure de retour que ci-dessus. L’alternative d’une supervision indépendante de fermeture a été écartée pour ce candidat : elle introduirait concurrence sur les sockets et protection contre leur réutilisation, nécessitant une nouvelle architecture. La réserve n’ajoute ni tâche, ni objet statique, ni interface publique.

## Diagnostic des interruptions de collecte

Une collecte au repos a reproduit trois plages de 18 à 20 secondes sans
réponse TCP. Les échecs ont affecté les deux interfaces du PC lorsqu’elles
étaient sélectionnées explicitement. Les 67 pings du routeur ont répondu.
Un second relevé sans export HTTP a encore observé 8 pings expirés vers
l’ESP32 alors que le routeur répondait.

L’image temporaire `CONFIG_ONBOARD_WIFI_DIAGNOSTICS=y` a relevé sur COM3
l’association Wi-Fi, le RSSI, le canal, les événements de désassociation et
l’état IPv4. Dans ce troisième relevé, le RSSI de la station était compris
entre −61 et −54 dBm sur le canal 11, et entre −61 et −55 dBm pendant les
plages sans réponse TCP. Après l’établissement initial, aucune
désassociation ni perte IPv4 n’a été observée. Le PC a vu une seule adresse
MAC pour l’adresse du banc. Sur 173 requêtes, 85 ont abouti et 88 ont expiré
avant l’établissement de TCP, dont 6 pendant le démarrage. Aucun échec
HTTP n’a suivi une connexion TCP établie dans ce relevé.

Les pertes ICMP et les échecs d’établissement de TCP empêchent d’attribuer
ces interruptions au traitement HTTP ou au tampon d’acquisition. Le
signal mesuré reste stable pendant les pertes. Les mesures ne distinguent
pas à elles seules des pertes radio avec association maintenue, un problème
de transfert sur le point d’accès ou un défaut de chemin côté PC.
[Résumé du relevé instrumenté](../work/as5600-network-diagnosis/rssitest-20261210T212924471Z/summary.json).

## Comparaison avec le point d’accès direct

Le profil de diagnostic `CONFIG_ONBOARD_WIFI_DIRECT_AP=y` utilise le
même serveur, un seul client WPA2 sur le canal 11 et l’adresse locale
`192.168.4.1`. Le DHCP ne fournit aucune passerelle par défaut au PC.
Windows utilise `Wi-Fi 2` pour le sous-réseau direct et `Ethernet 3`
pour Internet. La configuration privée fournit le nom du réseau et le
mot de passe du test.

Sur un relevé de 66 s, l’ESP32 a répondu à 67 pings sur 67 et les
498 tentatives TCP ont toutes établi une connexion. L’API a fourni
497 lots complets et répondu une fois HTTP 503. Le journal indépendant
sur COM3 montre zéro créneau sauté et zéro erreur I²C. Sur le trajet
précédent via la Livebox, l’ESP32 avait répondu à 51 pings sur 62 et
75 tentatives TCP sur 201 avaient expiré avant d’établir une connexion.
La comparaison met en cause le trajet via la Livebox ou le fonctionnement
en mode station, sans départager les deux.
[Relevé comparatif](../work/as5600-network-diagnosis/direct-20261210T214812934Z/comparison.json).
