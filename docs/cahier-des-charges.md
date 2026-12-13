# Cahier des charges

Version de travail du 22 novembre 2026 — base de revue, sans résultat d’essai matériel.

Le produit décrit ici conserve son périmètre général. Le jalon actif demandé ensuite par U05 est limité au [banc capteur et à sa conception fonction par fonction](conception-detaillee/index.md), sans intégration UDP/SteamVR à ce stade.

## 1. But et périmètre

Le projet transforme la rotation d’un rouleau de tapis de marche en commande de locomotion VR avant/arrière. La première réalisation sera un **banc de table**, indépendant de la mécanique : un simulateur doit permettre de qualifier la liaison et l’intégration SteamVR avant de disposer d’un tapis modifié.

La chaîne héritée est : AS5600 → I²C → ESP32-S3 → Wi-Fi UDP → récepteur PC → adaptation SteamVR. L’utilisateur identifie ensuite sa carte seulement comme « Esp32 Wroom-32 » (U04), un module classique distinct du S3 : le choix de cible et la référence exacte sont rouverts, sans achat ou remplacement décidé. ESP-IDF/FreeRTOS est l’environnement envisagé ; ses allocations internes sont désormais autorisées sous la politique [D-09](decisions.md), sans qualification matérielle acquise.

La V1 couvre une vitesse signée sur un seul axe, le diagnostic capteur, une simulation sans matériel, les mesures réseau et le retour automatique au neutre. Elle ne commande pas de moteur. La direction de déplacement dans l’espace VR dépend du jeu et de son réglage ; l’encodeur mesure seulement le sens du rouleau.

Sont exclus de la V1 : conception mécanique, pilotage moteur, locomotion omnidirectionnelle, capteurs latéraux/pression, certification de sécurité, mise à jour distante et compatibilité universelle des jeux. Les pistes SPI, quadrature et MCU secondaire restent des possibilités, sans fonction logicielle à développer par anticipation.

## 2. Sources et autorité

Les exigences `REQ` sont la source normative de ce cahier des charges. Les contraintes explicites de l’utilisateur sont imposées, en particulier REQ003 et REQ004 ; leur revue documentaire encore ouverte ne les rend pas facultatives. Les exigences déduites par l’architecte et les seuils restent proposés. Les `SWR` détaillent leur réalisation proposée et les `TST` leur vérification. Les documents narratifs expliquent ces éléments ; en cas de divergence, corriger les documents ensemble avant approbation.

| Origine | Portée |
| --- | --- |
| H01–H05, [historique accessible](sources/historique.md) | Discussions Wi-Fi, MCU unique, AS5600, tapis générique et priorité au banc |
| U01, [demande de POC](sources/instructions-complementaires.md) | Architecture retenue, Windows/Linux/Steam Frame, simulation et qualification séparée |
| U02, [demande documentaire actuelle](sources/instructions-complementaires.md) | Doorstop, clarté, maîtrise des mémoires et interdiction d’allocation dynamique |
| U04, [précision matérielle](sources/instructions-complementaires.md) | Seule information de carte : Esp32 Wroom-32 ; cible S3 à réexaminer |
| U06/U07, [question mémoire et accord](sources/instructions-complementaires.md) | Application statique et allocations SDK encadrées, exception explicitement acceptée |
| Sources constructeur/API | Faits techniques ; elles ne constituent pas une acceptation produit |

Les propositions de l’ancien assistant, telles que 1 kHz, 250 Hz ou 100 ms, ne sont pas des performances mesurées ni des critères acceptés. Elles sont conservées comme cibles proposées. Les échanges antérieurs aux cinq échanges retournés n’étant pas accessibles, les besoins initiaux plus larges restent à compléter.

## 3. Exigences système

| ID | Exigence synthétique | Observation attendue |
| --- | --- | --- |
| REQ001 | Qualifier un banc avant intégration mécanique | Une entrée simulée produit une commande observable |
| REQ002 | Mesurer l’angle AS5600 et dériver vitesse/sens sur la cible ESP32 confirmée | Rotation positive/négative, passage de tour et arrêt distingués ; S3/WROOM à trancher |
| REQ003 | Application statique et allocations internes SDK encadrées | Aucun allocateur dans notre code ; SDK autorisé au boot et en fonctionnement sous configuration/budget qualifiés |
| REQ004 | Maîtriser la taille, le placement et la propriété des mémoires | Inventaire, carte de liens et bornes de chaque objet |
| REQ005 | Permettre l’adaptation mémoire et matérielle | Profils compilés, fonctionnement nominal sans RAM externe obligatoire |
| REQ006 | Échanger les mesures par une interface réseau ouverte | Encodeur et simulateur utilisent le même contrat versionné |
| REQ007 | Revenir au neutre sur défaut ou perte de liaison | Aucune ancienne commande ne persiste indéfiniment |
| REQ008 | Séparer la validation réseau de la validation SteamVR | Deux rapports et deux verdicts indépendants |
| REQ009 | Mesurer RTT, variation temporelle et pertes avec leurs limites | Résultats reproductibles et horloges documentées |
| REQ010 | Qualifier explicitement les environnements hôtes | Windows et Linux x86-64 évalués séparément ; Frame distingué |
| REQ011 | Conserver un comportement borné sous charge | Files saturées et paquets invalides ne retardent pas le neutre |
| REQ012 | Protéger le temps d’acquisition | Délais et défauts détectés, absence de travail réseau bloquant dans l’acquisition |
| REQ013 | Fournir un diagnostic exploitable | Causes de défaut, pertes et débordements observables |
| REQ014 | Permettre un usage local maîtrisé | Source réseau configurée, commandes de test explicites |
| REQ015 | Rendre le travail reproductible et publiable en open source | Versions, licences et procédure documentées avant distribution |
| REQ016 | Conserver besoins, décisions et liens de vérification | Historique de changement et traçabilité Doorstop |
| REQ017 | Préserver les règles de développement embarqué C | C11, types fixes, calcul entier et règles utilisateur |
| REQ018 | Rendre les critères de qualification mesurables | Conditions, seuils, durée et verdict enregistrés |

## 4. Contrainte mémoire prioritaire

**Politique courante acceptée par U07 : application statique, allocations internes SDK encadrées.** Notre code n’appelle pas `malloc`, `calloc`, `realloc`, `free`, les variantes allocatrices `heap_caps_*`, un allocateur de pool ou un mécanisme équivalent. Les API de métriques en lecture seule, dont `heap_caps_get_*`, restent permises. Les objets applicatifs, fenêtres de mesure, snapshots, sérialisation et piles de nos tâches restent statiques. Un appel à une API SDK qui crée ou détruit un objet interne est autorisé ; il ne devient pas une allocation applicative directe pour cette raison.

L’exception porte sur les allocations internes des composants standard ESP-IDF nécessaires et inventoriés : démarrage, RTOS et tâches système, pilotes dont I²C, services d’événements/interface réseau nécessaires, Wi-Fi/lwIP et HTTP. Elle vaut **au démarrage et en fonctionnement**, y compris réception, gestion des clients et reconnexions. Elle n’autorise pas toutes les bibliothèques tierces, les composants optionnels non retenus ou les allocations propres ajoutées sous prétexte d’appeler le SDK. Les tâches applicatives utilisent leurs piles et objets statiques ; les tâches internes SDK sont comptées dans son budget.

Les variables automatiques de taille constante restent permises dans une pile de taille statiquement réservée et analysée. La réutilisation de cases d’un tampon circulaire statique est permise : les cases existent dès la définition du système, sans allocation/libération d’objets. `alloca`, tableaux de taille variable, récursion, profondeur d’appel non bornée et croissance automatique de tampon sont interdits. Les limites doivent être modifiables à la compilation, sans redimensionnement pendant l’exécution.

Chaque profil fige version/commit du SDK, composants actifs et ressources configurables : tâches, sockets, sessions, handlers, buffers réseau et limites de clients. **Une configuration ne garantit pas à elle seule un quota dur par composant.** La consommation variable, les pics et la fragmentation doivent être mesurés sur démarrage, charge prévue, client lent et reconnexions. Un composant ou chemin opaque reste une incertitude à caractériser, pas une allocation interdite par principe si son origine appartient au périmètre autorisé.

Les essais surveillent mémoire libre courante/minimale, plus grand bloc libre, consommation par capacité/région et traces d’allocation ; ils recherchent fuite et fragmentation après cycles stabilisés. Les refus d’allocation doivent avoir une issue définie : arrêt d’initialisation propre, service réseau refusé/dégradé, ressources libérées via API SDK, reprise limitée. Une saturation HTTP ne doit pas bloquer l’acquisition déjà opérationnelle. Les chemins SDK qui abortent ou redémarrent au lieu de retourner une erreur doivent être identifiés et empêchent de revendiquer une continuité non démontrée. Aucun seuil ou budget inconnu n’est réputé validé.

L’interdiction totale initiale U02 est conservée comme historique dans [D-01 et D-08](decisions.md) ; elle est remplacée par D-09 pour les documents courants. Les constats d’allocations SDK restent vrais, mais ne constituent plus à eux seuls un échec de conformité. Les anciens verdicts ne deviennent pas rétroactivement des réussites de la politique nouvelle. L’OS hôte, Doorstop et le navigateur restent hors du périmètre embarqué ; leurs ressources bornées conservent leur intérêt.

## 5. Qualification par étapes

| Étape | Objet qualifié | Preuve de sortie |
| --- | --- | --- |
| Q0 | Qualification mémoire de la politique D-09 | Application sans allocateur, SDK/configuration figés, budgets et OOM/reconnexions mesurés ; preuve absente = qualification bloquée |
| Q1 | Simulateur ↔ récepteur, hors SteamVR | Trames, injection de défauts, compteurs, neutre et métriques réseau |
| Q2 | Récepteur ↔ application/pilote SteamVR de test | Axe publié et lu dans une application de test avec binding explicite |
| Q3 | AS5600 ↔ firmware ↔ réseau | Mesure comparée à une référence, timing et mémoire sur carte identifiée |
| Q4 | Jeu/casque ciblé | Mouvement, arrêt, coexistence contrôleurs et versions exactes du jeu/runtime |

Q1/Q2 peuvent avancer avec simulation côté PC pendant que Q0 est ouvert. Q3 ne peut pas être déclaré conforme tant que Q0 n’est pas résolu. La réussite d’un contrôleur virtuel OpenVR ne garantit pas le déplacement dans un jeu existant.

## 6. Cibles de départ proposées

Ces cibles sont proposées pour préparer les essais, et doivent être acceptées avant de juger le POC. Elles ne modifient pas une exigence déjà approuvée.

| Paramètre | Proposition | Conditions et méthode |
| --- | --- | --- |
| Acquisition | 1 000 Hz ; intervalle maximal valide 2 ms | Mesure matérielle/trace sur carte ; toute échéance manquée est comptée |
| Émission | 250 Hz, sans rattrapage en rafale | Horloge réelle enregistrée ; charge réseau définie |
| Watchdog hôte | 100 ms depuis la dernière donnée acceptée | Sortie neutre au plus tard 110 ms, hors suspension OS non bornable |
| Arrêt mesuré | Sortie nulle sous 50 ms après arrêt de référence | Banc capteur ; seuil de repos à régler selon bruit mesuré |
| Réseau nominal | RTT p95 ≤ 20 ms ; variation d’arrivée p95 ≤ 8 ms ; pertes finales ≤ 0,1 % | 10 min à 250 Hz sur LAN local, PC Ethernet et ESP Wi-Fi 2,4 GHz, configuration AP décrite |
| Défauts | Neutre respecté avec silence, corruption et saturation | Perte injectée 1 %, 10 %, coupure 500 ms, duplications et désordre |
| Endurance | 2 h sans blocage ni croissance de ressource | Compteurs et états suivis ; audit mémoire distinct d’un simple test |
| Mémoire | Statique et budget SDK établis, marge interne proposée ≥ 20 % | Carte de liens, piles, pics de tas, bloc libre maximal, traces et scénarios OOM ; marge seule insuffisante |

Le budget de latence de bout en bout, les tolérances d’erreur de vitesse, le diamètre réel du rouleau et la vitesse mécanique maximale restent à fixer après les premiers essais. La vitesse cible de 3 m/s et le diamètre de 40 mm cités dans l’historique sont des exemples, pas des caractéristiques du tapis.

## 7. Livraison attendue et limites

Le futur POC devra livrer des sources, un simulateur, un récepteur, un adaptateur SteamVR si nécessaire, une procédure de build/test, la nomenclature des dépendances et les rapports des étapes effectivement réalisées. Le présent lot livre uniquement le dossier de définition et son outillage documentaire.

Les licences logicielles recommandées sont discutées dans [D-05](decisions.md). Aucune licence n’est attribuée rétroactivement à la conversation ou aux dépendances. Toute compatibilité annoncée doit nommer le système, l’architecture CPU, les versions, le matériel et les essais réellement passés.
