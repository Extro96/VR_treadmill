# Décisions techniques et points ouverts

État au 22 novembre 2026. **Politique mémoire courante : D-09, exception SDK explicitement acceptée par l’utilisateur dans U07.** Les décisions D-01 et D-08 ci-dessous conservent le raisonnement et le périmètre antérieurs ; leurs conclusions d’interdiction globale ne sont plus la règle courante. Les choix matériels, budgets et seuils non qualifiés restent proposés.

## D-01 — Zéro allocation dynamique et pile réseau

**Historique — remplacé par D-09 sur le périmètre des allocations SDK.** Les faits d’allocation restent valides ; les recommandations d’interdiction et demandes d’accord ci-dessous correspondent à la politique U02 en vigueur lors de cette décision.

**Constat.** Le besoin actuel interdit toute allocation dynamique dans l’embarqué. Le démarrage ESP-IDF crée la tâche principale dynamiquement ; les API I²C standard allouent leurs contextes ; lwIP et le Wi-Fi utilisent le tas, y compris des tampons à la réception. Le mot « statique » de certaines options Wi-Fi décrit leur durée de vie, pas une réservation par l’éditeur de liens. Ces faits sont sourcés dans [ESP-BOOT, ESP-I2C, ESP-LWIP et ESP-WIFI-54](sources/references.md).

**Conséquence.** La configuration ESP32-S3 + ESP-IDF/FreeRTOS + Wi-Fi standard ne satisfait pas le besoin zéro allocation complet. Le même conflit est documenté directement pour l’ESP32 classique signalé ensuite par l’utilisateur (ESP-WIFI-CLASSIC, démarrage commun ESP-BOOT). L’ajout de PSRAM augmente une capacité ; il ne supprime aucune allocation. Une interception qui laisse les allocations réussir dans une arène fixe reste un allocateur dynamique et ne suffit pas.

| Option | Avantage | Limite et coût | Statut |
| --- | --- | --- | --- |
| A. Auditer/remplacer les composants jusqu’à une chaîne entièrement statique sur ESP32-S3 | Respecte la cible MCU si la faisabilité est démontrée | Accès aux composants radio et maîtrise des dépendances à prouver ; coût potentiellement élevé | Étude préalable recommandée, résultat non garanti |
| B. Adapter architecture matérielle/communication avec composants dont le stockage statique est démontrable | Permet de conserver l’exigence système | Peut changer matériel et transport ; toute radio/coprocesseur embarqué reste dans l’audit | Alternative à instruire, acceptation utilisateur nécessaire |
| C. Autoriser seulement des allocations bornées à l’initialisation | Rend l’usage SDK plus simple | Viole l’exigence actuelle, ne couvre pas nécessairement les allocations RX du Wi-Fi | Non autorisé ; aucune mise en œuvre sur cette base |

**Recommandation.** Conserver l’exigence, réaliser une preuve de faisabilité de A avant tout firmware réseau, et poursuivre en parallèle le simulateur/récepteur côté PC. Si A est non démontrable, présenter B avec preuves et coût au propriétaire produit. C ne peut être envisagé qu’après instruction explicite de celui-ci.

**Autorité requise.** Utilisateur pour tout changement de périmètre mémoire, de matériel ou de transport. L’architecte recommande et documente ; il n’accorde pas de dérogation. Le lot firmware reste suspendu à cette décision.

## D-02 — RAM interne et RAM externe

**Précision matérielle U04.** L’utilisateur possède une carte identifiée uniquement comme « Esp32 Wroom-32 ». Le module ESP32-WROOM-32 documenté par Espressif repose sur un ESP32 classique, distinct du S3 ; cette indication ne suffit pas à identifier toute la carte ni sa variante. Le tableau officiel distingue WROOM-32 sans PSRAM et WROVER équipé. Ne présumer ni PSRAM présente, ni ajout direct réalisable, ni achat d’un S3.

Le terme à instruire pour une cible ESP32 supportant une extension appropriée est **PSRAM série**, raccordée à l’interface mémoire du composant/module, et non l’ajout direct d’une SDRAM parallèle générique. La référence de carte/module, les broches, la mémoire déjà intégrée et les conflits avec la flash doivent être identifiés avant sélection. Les fenêtres mémoire et contraintes de l’ESP32 classique et du S3 sont différentes ; elles doivent être lues dans leur documentation propre.

Proposition : fonctionner sans mémoire externe pour l’acquisition et le chemin de neutre. Des zones statiques de diagnostic non critiques pourraient être placées en PSRAM si le profil matériel le permet. La documentation Espressif autorise notamment un placement BSS externe ; cela ne prouve pas la conformité de son initialisation globale. Les zones nécessaires lorsque le cache est indisponible et les descripteurs DMA restent en RAM interne selon les contraintes du périphérique. L’activation de PSRAM impose une nouvelle analyse des dépendances et du temps d’accès.

Alternative : tout conserver en RAM interne et réduire la profondeur de trace. C’est l’option la plus simple tant qu’aucune mesure ne prouve un besoin supplémentaire. La capacité physique et le raccordement d’une carte encore non identifiée ne sont pas promis.

## D-03 — Modules et format d’échange

Proposition : quatre composants distincts — cœur mesure statique, transport embarqué, récepteur/simulateur hôte, adaptateur SteamVR. Le cœur traite des entiers et ne connaît ni sockets ni OpenVR. Un contrat binaire fixe garde une charge, un temps de traitement et une empreinte bornés. Alternative : JSON pour les premiers tests ; plus lisible, mais analyse et taille variables à maîtriser. Le binaire fixe est recommandé pour conserver le même contrat du simulateur au capteur.

L’interface proposée dans la spécification est en version de travail. Elle n’est pas un protocole existant déjà compatible. Toute évolution de ce contrat exige une version et une revue des tests/liaisons Doorstop.

## D-04 — Intégration SteamVR

Proposition : commencer par une application OpenVR de test qui observe une entrée issue d’un pilote virtuel minimal, puis seulement un jeu ciblé et ses bindings. Le pilote publie ses propres composants d’entrée ; il ne remplace pas automatiquement les axes d’un contrôleur physique. La fusion des commandes et la sélection de la main/du périphérique sont à vérifier.

Alternative : manette système virtuelle (`uinput` sous Linux, solution à choisir sous Windows). Elle peut convenir à une application qui accepte une manette, sans prouver une intégration à la locomotion VR du jeu. Éviter de dépendre d’un pilote d’interception tiers dès la première validation.

L’hôte PC Windows x86-64, l’hôte Linux x86-64 et l’exécution autonome ARM64 du Steam Frame sont trois cibles différentes. Pour la V1, qualifier d’abord le logiciel sur l’hôte SteamVR ; le streaming vers Frame reste un essai supplémentaire. L’installation d’un pilote hôte x86-64 dans le casque autonome n’est pas revendiquée. La version/commit OpenVR sera figée lors du POC.

## D-05 — Publication et licences

Recommandation : MIT pour le code propre au POC et CC BY 4.0 pour la documentation originale du projet, après accord du titulaire des droits. Apache-2.0 est une alternative si une concession explicite de brevets est souhaitée. Maintenir les licences/notices des dépendances, dont OpenVR, ESP-IDF et Doorstop ; leur inclusion ne les place pas sous la licence choisie pour le projet.

Aucune publication ou attribution de licence n’est faite par ce dossier. La conversation archivée est une source de besoins ; sa présence n’accorde pas de droit sur des contenus tiers référencés. Le choix de licence et l’identité du titulaire restent à confirmer avant distribution.

## D-06 — Correction d’une proposition de contrôle d’âge

Revue indépendante du 22 novembre 2026, constat T-DOC-01 : le texte initial exigeait un intervalle d’âge « entièrement compris entre 0 et 50 ms ». Exemple causal : estimation 850 µs, incertitude±1000 µs → intervalle[-150,1850]µs. L’exigence rejetait ce paquet alors que l’incertitude explique sa borne négative, ce qui pouvait empêcher le banc de fonctionner même en boucle locale.

Correction proposée : conserver incertitude≤10 ms et borne supérieure≤50 ms ; rejeter un futur démontré (borne supérieure<0) ; admettre un intervalle qui chevauche 0 si les timestamps source restent cohérents. La contrainte utilisateur de fraîcheur et le neutre ne changent pas. Autorité technique : revue architecte/maître du dossier, sans transformer ces seuils proposés en critères produit acceptés. TST008/TST011 doivent couvrir ce cas avant toute implémentation. L’ancienne formulation et le contre-exemple sont conservés ici ; aucun résultat d’essai passé n’est modifié.

## D-07 — Réouverture du choix de carte

Avant U04, REQ002 et la chaîne héritée mentionnaient « AS5600 par I²C sur ESP32-S3 ». U04 apporte seulement l’information « Esp32 Wroom-32 ». REQ002 conserve le besoin AS5600/vitesse signée, mais indique désormais « cible ESP32 confirmée » et l’ouverture du choix de carte, sans décision de remplacement. La disponibilité annoncée d’un WROOM classique ne transforme pas les preuves S3 en preuves de carte possédée. Conséquence : identification référence/flash/RAM/brochage, profil de build et possibilité d’extension à instruire avant firmware. Autorité : utilisateur pour un éventuel remplacement ; aucune dépense décidée par le dossier.

## Incident d’outillage documentaire

Le premier contrôle Doorstop 3.2 a utilisé des valeurs par défaut qui estampillaient automatiquement les nouveaux items/liens comme revus et tentaient de les indexer dans Git. Ces estampilles ont été produites par l’outil, pas par un relecteur ou l’utilisateur. Elles ont été retirées pour restaurer les 66 items à leur état documentaire initial non approuvé, sans changer les exigences imposées. Le lanceur doit désactiver ces mutations automatiques et sa validation doit être vérifiée par comparaison des sources avant/après. Cet incident n’est pas une revue produit et ne doit pas être interprété comme une acceptation.

Après correction, le relecteur indépendant `tester` a examiné le 22 novembre 2026 les 69 relations : 38 liens SWR→REQ et 31 liens TST→SWR. Il a conclu que chaque relation était justifiée et qu’aucune couverture ne manquait. Sur cette base et avec accord technique du maître, seules les empreintes de versions parentes de ces relations ont été capturées. Les 66 champs `reviewed` des items restent nuls ; autorités et statuts restent inchangés. Cette capture permet de détecter un changement ultérieur de parent. Elle ne vaut ni approbation du produit, ni réussite des tests spécifiés.

## Registre de changements

| Date | Origine | Évolution | Impact de validation |
| --- | --- | --- | --- |
| Historique H01 | Ancienne proposition assistant | RP2040 + ESP32-S3, Wi-Fi UDP | Proposition initiale, pas de preuve |
| Historique H02 | Question utilisateur puis proposition assistant | MCU d’acquisition séparé remis en cause ; ESP32-S3 unique proposé | Ne pas traiter le PCNT comme un décodeur d’AS5600 |
| Historique H03 / U01 | AS5600 disponible et architecture retenue par demande U01 | AS5600 I²C + ESP32-S3 ; cibles 1 kHz/250 Hz proposées | Précision/bruit/timing à mesurer |
| Historique H04–H05 | Utilisateur | Tapis générique accessible ; banc logiciel demandé avant mécanique | Q1/Q2 prioritaires, mécanique hors lot |
| 2026-11-22 U02 | Utilisateur | Zéro allocation dynamique et mémoire maîtrisée | Réouvre faisabilité SDK, interdit une dérogation implicite |
| 2026-11-22 dossier initial | Architecte | Contrat, budgets et seuils proposés pour revue | Aucun critère n’est présenté comme déjà mesuré ou accepté |
| 2026-11-22 revue T-DOC-01 | Tester puis architecte | Correction de la proposition d’âge qui rejetait un intervalle causal chevauchant zéro ; D-06 | Ajouter cas 850±1000 µs, garder watchdog et borne de péremption |
| 2026-11-22 U04 | Utilisateur | Carte indiquée Esp32 Wroom-32 ; D-07 rouvre la cible S3 supposée | Ne pas lancer build S3 ni promettre PSRAM ; identifier carte et refaire budget |
| 2026-11-22 revue T-DOC-05 | Tester puis architecte | Verrouillage du neutre adaptateur après timeout IPC même si epoch inchangée ; désarmement puis réarmement explicites | TST014 couvre absence de reprise sur une trame armée isolée |

Lors d’un changement de critère, conserver ancienne valeur, nouvelle valeur, justification, preuves, autorité, date et essais à rejouer. Un échec enregistré reste un échec ; une nouvelle version ne le transforme pas rétroactivement en réussite.

## D-08 — Jalon capteur et visualisation navigateur

**Contexte historique :** la restriction globale mentionnée dans cette décision était en vigueur à sa rédaction. U07/D-09 autorise ensuite les allocations internes SDK ; le périmètre capteur, les grandeurs et les limites de visualisation restent inchangés.

**Origine :** U05 demande une conception détaillée fonction par fonction pour une roue/aimant libre, un AS5600 fixe et la carte ESP32 existante. L’utilisateur réalise le montage. Le logiciel doit rejoindre son routeur et présenter les mesures à l’adresse IP du banc. UDP de locomotion, récepteur PC et SteamVR sont différés pour ce jalon, sans suppression de l’historique produit.

**Recommandation documentaire acceptée par le maître :** cœur angulaire statique réutilisable, snapshot cohérent borné, adaptateur STA/HTTP et navigateur minimal en lecture seule. Ressources locales en flash, aucun CDN, une seule requête cliente en vol, polling proposé à 10 Hz et historique de 300 points côté navigateur. Grandeurs en unités angulaires ; aucun diamètre de roue supposé. Les fonctions et le contrat JSON sont dans `conception-detaillee/`.

**Alternative :** qualifier d’abord le cœur avec observation locale, réseau désactivé. Elle réduit les dépendances à examiner, mais ne remplit pas l’accès navigateur demandé et ne garantit pas à elle seule la conformité du démarrage. Elle ne devient pas le périmètre accepté sans décision explicite.

**Conflit mémoire maintenu :** le serveur HTTP standard ajoute des allocations documentées dans `httpd_create`, en plus du démarrage, I²C et Wi-Fi déjà identifiés. L’architecture logique et les contrats peuvent être rédigés et revus ; leur port SDK reste conditionnel. Aucun usage du SDK, adaptation de matériel ou allocation même bornée au démarrage n’est autorisé implicitement. Une décision utilisateur concrète sur la stratégie mémoire est à obtenir après revue du dossier avant l’implémentation réseau, sans exiger maintenant une réécriture globale du SDK.

**Complément de preuve :** la datasheet ams AS5600 v1-06 hébergée par SparkFun précise maintenant les bits MD/ML/MH et les filtres. L’ancienne lacune documentaire est fermée ; les limites expérimentales, la cohérence de lecture et le montage restent à qualifier. Aucune mesure matérielle n’est déclarée réussie.

**Revue de traçabilité du jalon :** le 22 novembre 2026, le relecteur indépendant `tester` a examiné les 25 nouveaux items et accepté leurs 43 relations (28 SWR→REQ, 15 TST→SWR). Seules les empreintes techniques des versions parentes de ces nouveaux liens sont capturées. Les 69 relations antérieures sont conservées ; tous les champs `reviewed` restent nuls. La revue des relations n’est ni une approbation produit, ni la qualification du firmware ou du réseau.

## D-09 — Application statique et allocations internes SDK encadrées

**Décision acceptée le 22 novembre 2026. Autorité : utilisateur.** À la question U06 sur la maîtrise de mémoire des composants standard, l’assistant a proposé une application propre statique et une exception explicite pour les allocations internes SDK, avec configuration, budgets et qualification. L’utilisateur a répondu U07 : « Modifie la contrainte actuelle pour autoriser cette exception. » La demande ultérieure « Reprend » poursuit ce lot après interruption, sans modifier cet accord. Sources exactes : [U06/U07 et proposition antécédente](sources/instructions-complementaires.md).

| Sujet | Ancienne règle U02 | Règle acceptée U07 |
| --- | --- | --- |
| Code applicatif propre | Aucun allocateur | Inchangé : contextes, données, fenêtres, snapshots, buffers, piles et objets de nos tâches statiques |
| SDK standard nécessaire | Allocations interdites, y compris au boot | Allocations internes admises au boot **et en fonctionnement**, sous configuration et budget qualifiés |
| Création/destruction d’objet SDK | Impossible à déclarer conforme si elle alloue | Appels SDK permis ; ses allocations internes restent identifiées et attribuées au budget SDK |
| API directes d’allocation propres | Interdites | Restent interdites : `malloc`, `calloc`, `realloc`, `free`, variantes allocatrices `heap_caps_*` et pools applicatifs équivalents |
| API de lecture de métriques | Compatibles avec une observation sans allocation | Permises, notamment les API `heap_caps_get_*` en lecture seule |
| Bibliothèque tierce ou composant optionnel non retenu | Pas d’exception | Toujours aucune exception générale ; ne pas faire entrer un allocateur propre dans le périmètre par une simple étiquette SDK |
| Verdict sur une allocation | Toute allocation impliquait échec de conformité | Échec pour allocation non autorisée, budget dépassé, fuite ou comportement non maîtrisé ; une allocation SDK admise n’est pas un échec en soi |

**Périmètre SDK autorisé :** composants standard nécessaires et inventoriés de la version ESP-IDF retenue : démarrage, RTOS et tâches système, pilotes dont I²C, services d’événements/interface réseau nécessaires, Wi-Fi/lwIP et HTTP. Une réception, une session HTTP ou une reconnexion peut donc provoquer une allocation interne autorisée. Le code propre conserve des handle/contextes statiques ; un handle peut pointer vers un objet SDK dynamique détruit par son API. Nos tâches restent créées avec piles/objets statiques ; les tâches internes SDK ont un budget distinct. Le formatage propre demeure sans allocation, sans exception implicite pour `printf` ou une bibliothèque JSON.

**Maîtrise attendue :** figer version/commit, composants et configuration ; limiter les ressources configurables ; inventorier statique, piles et tas sans double comptage. Établir les budgets par région/capacité, notamment interne et DMA, en tenant compte de leurs recouvrements physiques. Les options de configuration ne garantissent pas un quota d’octets dur par composant. Les tailles inconnues restent à mesurer ; aucun budget matériel n’est inventé par cet accord.

**Qualification :** traces statiques dès le premier point instrumentable du boot avec lacunes déclarées ; mémoire libre courante/minimale, plus grand bloc libre, pics et persistants après stabilisation. Couvrir démarrage, trafic maximal prévu, client lent, connexions répétées et reconnexions Wi-Fi. Distinguer caches stables et fuite, détecter fragmentation même à total libre stable. Une trace saturée ne prouve pas l’absence de fuite. Les seuils sont arrêtés avant qualification sur la configuration retenue ; aucune nouvelle métrique JSON/interface utilisateur n’est ajoutée dans ce lot de politique, l’observation relevant des moyens de qualification et console existants à réaliser.

**Refus d’allocation :** définir chaque erreur et nettoyage d’initialisation partielle via API SDK ; si I²C ne s’initialise pas, aucune mesure valide n’est inventée. Une saturation HTTP doit refuser/fermer/dégrader le service et limiter sa reprise, sans bloquer l’acquisition déjà active. Identifier les chemins internes qui abortent/redémarrent ; ne pas promettre leur récupération ou une continuité globale non démontrée.

**Impact d’architecture :** les allocations internes de `httpd_start` sont désormais permises. Cela ne lie pas automatiquement ses callbacks aux 39 contrats logiques : la tâche interne HTTP n’est pas la tâche de service applicative. L’intégration concrète doit vérifier contextes, propriétaire unique, copie/synchronisation, API et délais ; elle reste un travail technique d’implémentation, sans décision de remplacement de backend dans ce lot. Aucun serveur HTTP personnalisé, changement de tâches ou ajout de fonction n’est décidé ici.

**Historique et impact de validation :** [archive JSON des critères modifiés](sources/historique-contraintes-memoire.json) conserve les YAML complets avant/après, motif, autorité, date et impact. Les IDs sont conservés. Les rapports de validation antérieurs restent attachés à l’ancienne politique : leurs résultats et constats de non-conformité ne sont pas convertis rétroactivement en réussites. Une nouvelle revue documentaire et la qualification future des budgets/OOM/fuite/fragmentation/reconnexions sont nécessaires. L’accord modifie la contrainte ; il ne prouve ni fonctionnement sur carte ni performance.

**Revue de cohérence de l’évolution :** le relecteur indépendant `tester` a examiné le 22 novembre 2026 les 19 items modifiés et les 29 relations dont la version parente avait changé (18 SWR→REQ, 11 TST→SWR). Ces relations ont été jugées justifiées ; seules leurs empreintes techniques ont été actualisées, dans l’ordre des niveaux, sans revue globale des items. Les 91 champs `reviewed` restent nuls. L’archive conserve les formulations antérieures et les versions avant/après cette capture ; aucune conclusion matérielle n’en découle.

## D-10 — Profil initial d’intégration du banc capteur

**Décision technique du 23 novembre 2026. Autorité : maître du dossier, dans les garde-fous acceptés par l’utilisateur (U07/D-09).** Elle prépare uniquement le développement du banc capteur ; elle ne vaut ni installation d’outil, ni firmware, ni validation de carte, de réseau ou de capteur. Le détail est dans le [profil initial](conception-detaillee/profil-initial.md).

**Faits et contraintes.** « Esp32 Wroom-32 » est le seul marquage communiqué : c’est une piste ESP32 classique, non une confirmation de carte, port de programmation, broches, PSRAM ou alimentation du breakout. D-09 impose les stockages/tâches applicatifs statiques et autorise sous contrôle les allocations internes des composants ESP-IDF inventoriés. Les mesures du jalon sont angulaires ; UDP, SteamVR et la mécanique de tapis sont exclus.

**Choix.** Préparer ESP-IDF `v5.4.4` au commit `296b6eab9445fd720e71aecab961e2d3fbca9944`, les outils du manifeste du tag (`xtensa-esp-elf` GCC 14.2.0, `esp-14.2.0_20260121`, CMake 3.30.2, Ninja 1.12.1), Python 3.12.14 en environnement SDK dédié, `llvm-mingw` 20240619/LLVM 18.1.8 UCRT x86-64 et `clang-format` 18.1.8. Ces versions ne sont pas installées ni testées. C’est un choix de continuité POC 5.4, pas une recommandation générale ; la branche annoncée en maintenance jusqu’au 5 juillet 2027 devra être réexaminée avant cette échéance ou distribution. ESP-IDF 6.1.1 est l’alternative crédible différée.

Le profil diagnostique proposé est 100 Hz (10 ms), timeout SDK I²C 1 ms avec tick FreeRTOS 1 kHz, rejet d’une transaction mesurée au-delà de 2 ms, `dt` jusqu’à 20 ms, vitesse sur huit deltas et accélération entre centres espacés d’au moins 100 ms. Le rejet post-mesure ne préempte pas une transaction SDK : il ne prouve pas une borne dure de 2 ms. La proposition historique 1 kHz/400 µs/50 ms reste non qualifiée.

GPIO21/SDA, GPIO22/SCL, masse commune et I²C 3,3 V sont candidats. Avant alimentation, identifier carte et breakout, vérifier affectations, régulateur et tirages ; 4,7 kΩ vers 3,3 V n’est qu’une valeur candidate. Aucun tirage 5 V vers ESP32, aucune programmation OTP AS5600.

Deux tâches applicatives statiques sont prévues : acquisition, puis service réseau/console. Le serveur HTTP standard et ses callbacks sont dans sa tâche SDK. L’acquisition possède I²C/estimation, le service STA/IP, et la tâche HTTP ses buffers/compteurs. Les transferts sont des copies atomiques à tentative unique, sans attente. F33 reçoit `const bench_response_context_t*`, pas un `bench_network_t` vivant ; F39 valide un descripteur normalisé SDK, pas une requête brute reconstruite. Le JSON V1 ne change pas.

L’enveloppe préparatoire est 20 KiB de stockages propres, 32 KiB de système/SDK statique, 192 KiB de pics SDK et 32 KiB de marge, soit 276 KiB, plus 8 KiB de trace optionnelle. Elle n’est ni mesure, ni quota, ni preuve de DRAM utilisable. Le délai HTTP total 250 ms reste un objectif non qualifié : 250 ms par opération socket ne le démontre pas ; le port devra imposer une échéance de session et mesurer les clients lents/fragmentés. `Connection: close` est explicite ; le keepalive TCP n’en est pas une preuve.

| Alternative | Intérêt | Limite / décision |
| --- | --- | --- |
| Observation locale sans Wi-Fi/HTTP | Réduit les composants à qualifier | Ne satisfait pas l’accès navigateur ; conservée pour isoler un défaut, non retenue comme jalon complet |
| ESP-IDF 6.1.1 | Branche plus récente | Change API/outils/preuves ; différée |
| Parser HTTP propre | Contrôle apparent des octets | Double le parser sans accès garanti au flux brut ; refusé |

**Migration, retour arrière et validation.** F33/F39 imposent une mise à jour future des seules interfaces internes et fixtures HTTP. Le retour arrière documentaire retire D-10 et les ajouts corrélés, sans modifier D-09, archives ou exigences historiques. Une divergence de puce, linker/mémoire, API SDK, callback, délai ou rollback sûr retourne à G1/G2 avant code. Changer le périmètre, matériel, budget/risque ou critères acceptés exige l’autorité utilisateur. La validation indépendante doit précéder toute empreinte Doorstop.

## D-11 — Identification de la cible COM3 et affectation I²C

**Décision technique du 23 novembre 2026. Autorité : utilisateur, par la demande de vérifier la cible puis de documenter la puce et le brochage.** La lecture ROM, sans écriture, effectuée avec `esptool v5.6.0` sur COM3, a détecté `ESP32` et identifié `ESP32-D0WD-V3`, révision v3.1. La commande `chip-id` s'est terminée avec succès ; cet ESP32 ne possède pas de chip ID et l'outil a lu l'adresse MAC à la place. Le `--no-stub` excluait le chargement d'un stub en RAM ; aucune flash ni eFuse n'a été écrite. Le reset RTS final fait partie de l'opération.

**Choix.** La cible de compilation `esp32` de D-10 est confirmée. GPIO21 est l'affectation logicielle retenue pour SDA et GPIO22 celle de SCL. L'API I²C ESP-IDF pour ESP32 configure explicitement les numéros GPIO de SDA et SCL ; ces deux GPIO sont donc valides comme choix logiciel. Masse commune et niveau I²C 3,3 V restent requis ; les tirages SDA/SCL doivent rester vers 3,3 V, jamais vers 5 V côté ESP32.

**Limites.** Cette lecture ne révèle pas la carte commerciale, le module, les positions de connecteur, la flash, la RAM, la PSRAM, les fonctions déjà câblées de GPIO21/22, ni le breakout AS5600. Elle ne teste pas le bus I²C, son alimentation, ses tirages, le capteur ou l'aimant. Avant raccordement : relever sérigraphie et continuité, vérifier que GPIO21/22 sont exposés et libres, partager GND, puis contrôler alimentation et résistances du breakout hors tension. Si la carte utilise l'une de ces broches, choisir une autre paire configurable et mettre à jour le profil ; ne pas supposer un brochage de carte à partir du silicium.

**Alternative et retour arrière.** Conserver GPIO21/22 évite une modification d'architecture et est suffisant tant que le relevé physique ne les contredit pas. Une autre paire de GPIO est l'alternative si la carte impose un conflit ; elle dépend de la carte réellement observée et ne peut être décidée ici. Le retour arrière documentaire retire D-11 et le [rapport COM3](suivi-poc/identification-com3.md), puis rétablit l'état « cible proposée » de D-10. D-11 ne modifie aucune exigence Doorstop ni D-09.

## D-12 — Contrat du cœur de rotation et outillage de l’étape 3

**Décision technique acceptée le 23 novembre 2026 par le maître du dossier à G3.** L’étape 3 applique [le contrat portable F16–F22 précisé](conception-detaillee/rotation-core-etape03.md) sous REQ002, REQ003/D-09, REQ020 et le profil de calcul D-10. Les seules sorties du cœur sont celles de F18. Le contexte typé et statique appartient à l’acquisition, la configuration immuable est empruntée pour la session et F04 demeure propriétaire des compteurs de transitions à l’étape 5. L’âge d’une accélération part de son centre, toute preuve neuve est consommée une seule fois et une inversion conserve son état jusqu’à la requalification prévue par le détail de F22. La borne de delta est arrondie vers le haut avec slack initial nul pour les essais synthétiques.

Un singleton privé empêcherait les instances indépendantes et masquerait l’enveloppe de stockage. Des compteurs dans le cœur rendraient les essais de saturation possibles dès cette étape, mais déplaceraient la propriété de F04 et imposeraient une politique de persistance des compteurs lors des coupures. Le contexte fourni et les instantanés de résultat suffisent pour vérifier les transitions sans verrou ni second écrivain. L’intégration des compteurs et la calibration physique demandent leurs validations dédiées.

Le maître du dossier a également accepté l’adaptation du build de cette étape à l’ESP-IDF local `v6.1.1` (`051e4c4eb20346e043cdd47bc388fde75ff8af63`). L’inventaire G1 relève GCC `15.2.0` (`esp-15.2.0_20251204`), Python `3.11.15`, CMake SDK `4.0.3`, Ninja `1.12.1` et LLVM hôte `18.1.8`. D-10 et les preuves de l’étape 2 sous 5.4.4 restent historiques ; l’étape 3 requiert de nouvelles preuves de compilation. L’API de rotation reste indépendante du SDK.

Les critères SWR/TST restent en vigueur et leurs résultats antérieurs gardent leur portée. Le retour arrière est limité aux fichiers et raccordements de l’étape 3, sans migration de données. Un dépassement d’enveloppe, une contradiction de propriété, une défaillance inter-composants ou un retour arrière devenu dangereux exige de rouvrir G1/G2. Toute modification de périmètre, seuil ou risque accepté au-delà des garde-fous requiert l’autorité utilisateur.

## D-13 — Port I²C et diagnostic série de l’étape 4

**Décision technique acceptée à G3 le 24 novembre 2026 par le maître du dossier.** L’étape 4 applique [F09–F15 précisés](conception-detaillee/capteur-etape04.md) au profil D-10, au SDK v6.1.1 épinglé dans D-12 et à la cible COM3 confirmée. Le port ESP-IDF HP synchrone et le capteur ont des contextes statiques distincts, possédés par la même tâche. Un backend substituable couvre les transferts courts et les erreurs injectées. Le profil de diagnostic série est explicite et suit des échéances angle réelles, avec un seul transfert diagnostic par créneau et une publication dépendant de la cohérence du cycle.

**Choix et limite.** Garder le SDK standard sans patch, le code natif, un motif d’erreur vérifiable et la durée mesurée. F10 proposait des causes physiques séparées pour NACK, bus bloqué, transfert court et timeout. Sur le SDK épinglé, la réponse d’échec peut être ambiguë et le décompte réel n’est pas exposé. La recommandation maintient toutes les injections distinctes, les validités et seuils, et exige d’expliquer l’ambiguïté de terrain. Un pilote spécialisé pourrait améliorer la preuve embarquée, au prix d’une qualification et d’une maintenance supplémentaires. Le dossier ne revendique aucune identification physique à partir du seul code SDK.

**Autorité et validation.** Le maître du dossier a accepté les interfaces internes et cette clarification documentaire sous les garde-fous D-09/D-10. Une obligation produit de distinction physique, une réduction de la couverture ou un changement de seuil demande l’autorité utilisateur et l’historique correspondant. SWR028, SWR029, TST022 et TST023 conservent leurs textes. Vérifier sur cible le profil et les mesures disponibles, puis qualifier avec aimant les passages de tour et la cohérence haute/basse. Le retour arrière se prépare avant flash sur les seuls secteurs concernés par le profil diagnostic. Toute incertitude sur leur sauvegarde ou la durée de vie des objets SDK en erreur rouvre G1/G2.

## D-14 — Acquisition, supervision et snapshots de l’étape 5

**Décision technique acceptée à G3 le 25 novembre 2026 par le maître du dossier**, dans le périmètre et les garde-fous de l’étape 5 autorisée par l’utilisateur. Appliquer [le contrat d’intégration](conception-detaillee/acquisition-etape05.md), D-09, les paramètres D-10 et les composants D-12/D-13. Les valeurs proposées restent non calibrées physiquement. Les exigences et leurs résultats historiques sont conservés.

L’acquisition possède seule le port, le capteur, l’estimateur, les compteurs et la publication. Le service possède sa copie et la console ; aucun réseau n’est développé dans ce lot. Deux tâches, piles et TCB propres statiques ; contextes, snapshots et buffers propres statiques. Garder `default` inerte et `sensor-diag`, ajouter les profils explicites `bench_real` et `bench_simulated`. La simulation passe par le même contrat de port, sans ouvrir le périphérique physique, avec source annoncée dans chaque trace.

Conserver F01–F08, F23–F25 et F29 avec les précisions du contrat. Accepter `BENCH_ERROR_BUSY = -12` après contrôle d’unicité, le layout à valeurs sans pointeur des snapshots, la prise CAS 32 bits unique acquire/release et l’arrêt acquitté par le propriétaire. L’échec d’une prise abandonne immédiatement la copie/publication, sans attente ni relecture concurrente de champs. La preuve de compilation, d’alignement, de caractère réellement sans verrou et de désassemblage cible est obligatoire avant de présenter ce mécanisme comme utilisable. Une file RTOS ou un seqlock à lecture non atomique ne constitue pas un repli autorisé.

L’identifiant de session de 64 bits est fourni une fois au démarrage à partir de deux lectures `esp_random`, après audit de cette API SDK sans radio. Sa sémantique est un jeton de session au mieux : sans radio ni source supplémentaire d’entropie qualifiée, ni unicité absolue, ni sécurité cryptographique, ni compteur persistant ne sont garantis. Il ne contient ni adresse MAC ni secret. Aucune écriture NVS n’est ajoutée.

Accepter le réemploi SDF1 avec le préfixe compatible `SENSOR bus=` et `source=real|simulated`, un enregistrement de 767 octets maximum, une trame de 64 octets maximum, sous la réserve globale propre D-10 de 20 KiB. L’évolution de la réserve console initiale de 192 octets doit apparaître dans l’inventaire ; elle n’autorise pas de dépassement du budget global. Publication nominale au plus une fois par seconde côté console, émission depuis le service uniquement, abandon explicite en cas d’erreur ou saturation. Ni formatage ni attente de console dans l’acquisition.

G6 doit vérifier indépendamment motifs liés et contention sur hôte, les bornes, défauts, reprises, âges, compteurs et échéances, puis rapprocher ces preuves du code atomique compilé pour ESP32. Les premières observations sur les deux cœurs avec console sont distinctes d’une campagne prolongée de contention et de qualification matérielle, qui ne sera pas déclarée effectuée par ces seuls tests. Ne pas étendre implicitement cette étape à une campagne mécanique ou réseau. Toute incohérence, primitive non conforme, dépassement d’enveloppe ou retour arrière incertain rouvre G1/G2.

Retour arrière : restaurer les sources de l’étape 4 et son diagnostic `sensor-diag`. Avant une écriture cible, sauvegarder et vérifier les seuls secteurs affectés, leur identité et la configuration de sécurité, puis préparer la restauration vers le firmware réellement présent. Aucun effacement global ni changement permanent du capteur n’est requis.

## D-15 — Synchroniser les transferts I²C réels sur le tick

**Candidat accepté à G3 par le maître le 26 novembre 2026 après retour G1/G2 ; validation G6 requise avant livraison.** Le rejeu de l’image réelle normale reproduit 129 erreurs bus, 11 erreurs de diagnostic et 39 échéances manquées. Les deux sondes A/B ne reproduisent pas ce défaut ; elles montrent des durées backend différentes selon la phase, sans démontrer sa cause interne. Les résultats antérieurs en échec sont conservés.

Le propriétaire acquisition du profil `bench_real` utilisera un adaptateur de transfert : attendre une frontière de tick par `vTaskDelay(1)`, puis appeler exactement une fois le callback réel d’origine avec les mêmes paramètres, sorties et statut natif. L’attente est à l’intérieur de l’intervalle chronométré F10, donc la durée admissible de 2 000 µs ne change pas. La table de callbacks est préparée avant l’ouverture, empruntée en lecture seule pendant toute la session et conservée statiquement. Aucun SDK, port de décodage ni estimateur n’est remplacé. Ce choix vise une fenêtre d’attente cohérente avec les primitives SDK quantifiées en ticks ; il ne garantit pas la durée d’une préemption ou d’un appel SDK bloqué.

Le timeout demandé au SDK reste 1 ms, les périodes RAW/diagnostic 10/100 ms et la réserve F14 3 ms. Les diagnostics initiaux et périodiques passent par le même adaptateur. Aucune augmentation de seuil, nouvelle tentative, suppression de logs ou modification de câblage n’est autorisée. Le profil simulé et le diagnostic de l’étape 4 restent inchangés. L’alternative consistant à déplacer seulement l’estimation après F14 laisserait les lectures RAW exposées et dépendrait du temps de calcul ; elle n’est pas retenue pour ce candidat.

G4 : le spécialiste embarqué possède l’adaptation minimale dans `bench_runtime.c` et les tests composants de port relatifs à cette attente. Un helper portable minuscule est admis seulement s’il est nécessaire à une vérification directe sans faux SDK complet, avec ses fichiers annoncés avant édition. Le testeur indépendant vérifie l’appel unique, la conservation des paramètres/résultats, l’attente incluse dans l’admission à 2 000/2 001 µs, puis le code cible réel, les ressources statiques et les gardes de flash. Deux démarrages distincts du candidat normal, avec une capture courte chacun, doivent quitter le réchauffement et retrouver la cadence nominale sans nouvelle erreur de bus, de diagnostic ni échéance manquée. Aucun instrument de la sonde A/B ne doit être compilé dans ce candidat.

Un échec d’un de ces essais impose l’arrêt et la restauration vérifiée d’Obs2, puis le retour à G2. Une réussite ne prouve pas la cause électrique ou interne des timeouts historiques ni une stabilité de longue durée. Le retour arrière reste la référence de l’étape 4, et la copie de l’ancien runtime est conservée dans l’archive pré-sonde. Les ressources modifiables restent sous la réserve propre de 20 Kio.

## D-16 — Conserver les erreurs et durées de lecture RAW dans le snapshot

**Accepté à G3 par le maître le 26 novembre 2026 après l’échec cible D-15.** D-15 maintient la cadence mais invalide les RAW ; la trace ne peut pas en identifier la cause car F13 n’exporte la durée dans l’échantillon qu’en cas de réussite. Aucun relèvement de limite ni nouveau réglage empirique n’est accepté à ce stade.

Étendre la vue interne par `raw_attempt` (`sensor_port_attempt_t`) et `raw_error` (`int32_t`). Le propriétaire acquisition efface l’ancienne observation de port avant F13, puis capture la tentative et son retour immédiatement après cet appel et avant F14. Une publication sans tentative doit présenter un constat vide, jamais recycler une tentative de diagnostic. Tous ces champs sont copiés sous le même mot de publication. Le port, le capteur et le cœur angulaire conservent leur code et leur contrat ; aucune sonde ISR ni prolongation de vie de la tâche SDK principale n’est ajoutée.

La console exprime `read_us` depuis la durée observée de cette tentative, même lorsque l’angle est rejeté. `rt` indique la présence de cette durée, `rc` le motif transport dans son domaine enum connu et `e` le retour F13 signé. Le code natif et le détail de timing restent dans le snapshot. Aucune valeur manquante ne devient une mesure nulle déclarée valide. Le maximum conservateur de ces trois champs ajoute 25 octets aux 742 octets du pire cas existant : la capacité de 767 et la trame physique LF de 64 octets sont inchangées et seront vérifiées. Le snapshot doit rester sous 320 octets et les stockages propres sous 20 Kio. Aucun HTTP ni changement du schéma JSON externe n’est implémenté.

G4 : le spécialiste embarqué possède les modifications de `bench_app.c`, `bench_console.c`, `bench_snapshot.c` et des en-têtes nécessaires, ainsi que son test composant. Le testeur indépendant possède ses nouveaux cas et le rapport de validation. Vérifier les bornes 2 000/2 001 µs, erreur native avec durée présente, absence de durée, diagnostic qui écrase `port.last`, publication sans tentative, copie concurrente, pire cas d’encodage, tailles et primitive cible. Les lectures 64 bits restent protégées et le service ne lit jamais directement le port mutable.

Après revue hors ligne, un seul relevé court du candidat D-15 doté de cette observabilité est autorisable pour connaître le motif réel, puis restauration Obs2 si l’échec persiste. Ce relevé n’est pas un nouveau correctif de timing et ne transforme pas le résultat D-15 en réussite. Retour G2/G3 avec la cause observée avant toute nouvelle adaptation.

## D-17 — Planifier l’attente avant les lectures, hors du backend de transfert

**Candidat accepté à G3 par le maître le 29 novembre 2026, après R7 et revue G2.** D-15 reste en échec : huit vues R7 indiquent `rt=1`, `rc=8`, `e=-4`, `read_us=2081`. Le backend a réussi, puis F10 a rejeté la durée supérieure à 2 000 µs, attente D-15 incluse. Cette donnée ne décompose pas la durée et n’établit pas la cause des anciens timeouts. Aucun échec antérieur n’est reclassé.

Retirer l’adaptateur D-15 du backend réel. F10 retrouve le callback SDK direct et conserve intégralement son code, ses points de mesure, son timeout demandé de 1 ms et le seuil d’admission de 2 000 µs. L’attente de préparation devient une opération explicite d’ordonnancement, visible dans les horloges et les échéances du cycle ; elle n’est ni une transaction fictive ni une nouvelle tentative. Le temps du transfert et le temps global de cycle ne sont pas assimilés.

Pour RAW réel, si un cycle est dû, attendre un tick dans le runtime, relire l’horloge et vérifier recul et arrêt avant de fournir cette date à F04. F04 choisit alors le créneau le plus récent, compte les sauts une seule fois et conserve la grille de 10 ms sans rattrapage. Pour le STATUS initial, attendre après la création du port et juste avant l’initialisation du capteur. Le profil simulé n’attend pas sur ce port matériel.

F14 reçoit une variante à callback optionnel de préparation. L’ancienne entrée reste disponible et passe `NULL`, ce qui préserve le diagnostic de l’étape 4 et la simulation. Dans la variante, vérifier qu’une opération est due et que la réserve existante de 3 ms est disponible avant le callback. Après l’attente, relire le temps monotone et revérifier réserve et échéance avant de sélectionner/consommer l’étape de diagnostic. Un report conserve la phase et les données en cache, en projetant leur fraîcheur à la nouvelle heure, et ne compte pas une erreur de bus. Ne pas dupliquer la machine F14 dans l’application ni promettre implicitement un budget de 4 ms. L’estimation conserve le STATUS antérieur à l’angle ; D-16 conserve sa tentative RAW avant F14.

Les attentes de préparation consomment le budget du cycle et peuvent imposer un report ou un saut ; elles ne sont pas retranchées de la grille pour faire passer un test. Les seuils SDK/F10, les périodes RAW/diagnostic, les logs et les ressources restent inchangés. La proposition G2 est un changement de composition entre ordonnanceur et transfert, pas une nouvelle définition rétroactive du résultat D-15.

G4 : le spécialiste embarqué possède `bench_runtime.c`, `bench_app.c` et leurs en-têtes si nécessaire, ainsi que la variante optionnelle dans `angle_sensor.c`/`angle_sensor.h` et son test composant. Le port F10, l’adaptateur ESP-IDF et le cœur de rotation restent en lecture seule. Le testeur indépendant possède ses tests et la validation : 2 000/2 001 µs autour du callback direct, expiration pendant préparation, report sans phase/cache perdu, heure en recul, arrêt, tentatives uniques et échéances franchies par l’attente. Conserver les maxima 767/64 octets et le budget propre de 20 Kio. Vérifier les configurations et les binaires sans sonde, puis deux démarrages normaux avec captures courtes. Au premier échec de timing/communication, restaurer Obs2 et revenir à G2. Un STATUS malsain impose des dérivées invalides ; il ne qualifie pas le mouvement et ne constitue pas par lui-même une erreur I²C.

Les données physiques R7 ont aussi signalé `ML=1`. Après deux ajustements de l’utilisateur, le contrôle passif Obs2 conserve `MD=1, ML=1`, AGC 128 et magnitude proche de 1612. Le défaut magnétique reste distinct et connu. Sa résolution ou une fenêtre saine sera nécessaire pour une preuve physique de mouvement ; les tests logiciels et la vérification du transport restent réalisables indépendamment.

## D-18 — Armer le premier rapport console après sa période nominale

**Candidat accepté à G3 par le maître le 29 novembre 2026, après retour G2 sur l’incident de démarrage D-17.** Les erreurs cumulées D-17 restent en échec : deux erreurs bus, une erreur de diagnostic et une échéance manquée. Dans la capture, le premier fragment de la vue initiale non mesurée précède le retour de `app_main` à 259 ms ; un timeout SDK est journalisé à 261 ms. Les huit vues suivantes sont stables à 279 µs et les compteurs n’augmentent plus. Cette chronologie suggère une concurrence console au lancement, sans prouver la cause.

Avant de libérer la tâche de service, le contrôleur armera son premier rapport à l’heure monotone courante plus la période console existante d’une seconde. Une petite API console valide la liaison, le domaine d’horloge, le débordement et l’état d’armement sans mutation sur rejet. Les champs existants sont réutilisés autant que possible et la tâche de service en devient ensuite l’unique écrivain. Les autres utilisateurs de la console conservent leur comportement initial sans cet armement explicite.

Le rythme nominal reste au plus un rapport par seconde. Les mesures, diagnostics et compteurs tournent depuis le démarrage ; aucun compteur n’est effacé, aucun log SDK supprimé et aucune portion des erreurs n’est exclue de l’acceptation matérielle. Les captures de neuf secondes incluront les compteurs cumulatifs du démarrage. La visibilité série initiale est décalée d’une période, pas le fonctionnement de l’acquisition. Le timeout SDK, la borne F10 de 2 ms, le budget F14 de 3 ms, la grille RAW et le protocole 767/64 restent inchangés. L’alternative d’une première RAW décalée de 10 ms modifierait aussi la phase d’acquisition sans preuve aussi ciblée ; elle n’est pas retenue.

G4 : le spécialiste embarqué possède uniquement `bench_runtime.c`, `bench_console.c/.h` et son test composant pour cet armement. Le testeur indépendant couvre échéance moins une/exacte, cadence ultérieure, double armement, recul et débordement sans mutation, préservation des compteurs, arrêt et liaisons. L’API F14 D-17, le port, le SDK et le cœur sont hors de ce lot. Après validation hors ligne, tester deux démarrages réels du même binaire, sans sonde ni autre variante : zéro erreur bus/diagnostic/échéance manquée et données RAW admissibles restent exigés depuis le démarrage. Un premier échec impose restauration Obs2 et retour G2 ; aucune tolérance de démarrage ne pourra alors être introduite sans autorité utilisateur et historique du critère.


## D-19 — Poursuite logicielle sans nouvelle investigation I²C

**Autorité utilisateur, 30 novembre 2026.** L’utilisateur indique que le banc est fabriqué et fonctionnel, demande d’arrêter les investigations sur les erreurs I²C sporadiques et d’avancer sur les étapes suivantes ; l’ESP32 est débranché.

Décision prospective : livrer le socle logiciel testé de l’étape 5 pour poursuivre les étapes 6 et 7 sur source simulée. Les essais matériels D-18 et les essais Wi-Fi/capteur sont différés jusqu’au prochain accès à la carte. Le critère historique zéro défaut des essais nominaux réels n’est pas déclaré satisfait et les échecs antérieurs ne sont pas reclassés. Cette décision change la condition de poursuite, auparavant bloquée par les deux nouveaux démarrages réels, pas les seuils du pilote ni la qualification physique. Aucun taux de perte arbitrairement toléré n’est introduit.

Les nouvelles interfaces doivent afficher explicitement la source simulée, conserver validités, âges et compteurs, et rester indépendantes de l’acquisition. Pas de nouveau flash, mesure COM3, réglage matériel, timeout ou retry I²C dans cette reprise. La prochaine étape matérielle est la procédure du banc complet après API et page. Les captures et le diagnostic Obs2 de retour arrière sont conservés.


## D-20 — Contrat réseau et page de diagnostic des étapes 6 et 7

**Accepté à G3 par le maître, 30 novembre 2026**, sur recommandation de l’architecte, dans le périmètre demandé par l’utilisateur. Référence : [intégration réseau](conception-detaillee/reseau-etape06-integration.md). ESP-IDF 6.1.1 standard STA/netif/event/httpd ; acquisition inchangée et indépendante, réseau détenu par le service existant, tampons de réponse détenus par la tâche HTTP SDK. Stockages propres statiques et allocations internes SDK inventoriées selon D-09. Aucun serveur personnalisé, bibliothèque externe ou PSRAM.

Le schéma JSON `1`, encore jamais publié par un serveur livré, reçoit explicitement le champ obligatoire `source`, enumération `REAL` ou `SIMULATED`. C’est une évolution prospective documentée du contrat ; les anciens tableaux sans ce champ sont historiques. L’API et le navigateur sont livrés ensemble avec ce champ, sans prétendre qu’un résultat simulé provient du capteur. L’alternative version `2` a été écartée faute de client déployé à migrer. Le corps reste limité à 2 048 octets, les temps 64 bits restent des chaînes et les validités commandent les `null`.

Les délais réseau et HTTP du contrat restent des critères, à vérifier par tests disponibles puis sur cible. Les timeouts SDK en secondes ne démontrent pas à eux seuls le délai total HTTP de 250 ms ; aucune substitution par une seconde n’est autorisée. Une vérification logicielle des hooks de transport et des abandons reste distincte de la qualification physique. L’indisponibilité de la carte diffère uniquement ces essais dépendants du matériel.

Lots G4 : spécialiste embarqué propriétaire de `bench_network`, `bench_http`, du binding SDK et service, profils/configurations/build C et tests composants ; spécialiste JavaScript propriétaire de la page HTML autonome dans `firmware/main/web/` et de ses tests composants ; testeur propriétaire des scénarios indépendants et preuves navigateur. Le maître tient les décisions et synthèses. Fichiers partagés CMake/runtime intégrés uniquement par l’embarqué. Retour arrière : socle étape 5 archivé avant le premier changement réseau, retrait limité aux nouveaux modules/profils/page de ces lots. Pas de nouvelle campagne I²C ni flash.


### D-20 — Découpage d’implémentation G4

Pour terminer les lots sans élargir les responsabilités, le 30 novembre 2026 : `network_firmware` (spécialiste embarqué) possède uniquement les composants portables `bench_network` et `bench_http`, leurs en-têtes et `test_network_component.c`. `network_sdk` (spécialiste embarqué d’intégration) possède le binding SDK, le raccordement runtime, CMake/Kconfig, profils et commandes de build ; il est l’unique propriétaire du code d’intégration. `diagnostic_page` possède la ressource web et ses tests de composant ; `network_validation` possède les tests indépendants et le rapport G6. Leurs écritures sont disjointes ; pas de sous-délégation. Aucun changement de critère ni de contrat dans cette répartition.


### D-20 — Frontière ABI du SDK

Les callbacks HTTP/événements et les structures POSIX conservent les signatures exigées par ESP-IDF 6.1.1, conformément à l’isolement des signatures fournisseur prévu en D-10. Cela inclut les pointeurs `char*` / `const char*` et les types natifs imposés aux seuls paramètres d’interface et membres SDK. Les stockages et calculs applicatifs restent à largeur fixe ; les octets propres sont des `uint8_t`. Aucune conversion de pointeur de fonction incompatible n’est admise pour masquer une différence d’ABI. Cette précision ne permet ni tampon applicatif natif, ni allocation propre, ni assouplissement général des règles C.

G4, reprise après interruption de quota : le propriétaire du seul lot C portable est transféré à `network_core_finish`, qui reprend les fichiers incomplets de `network_firmware`. Le périmètre et les interfaces restent identiques ; `network_sdk` reste propriétaire unique de l’intégration. Les tests passés et les éléments encore incomplets ne sont pas reclassés.


### D-20 — Correction d’oracle des dates initiales

Le testeur a identifié que sa première demande de rejeter inconditionnellement `sample_us=0` dépassait SWR034 : la cohérence temporelle y porte sur les dates non nulles, et l’étape 5 possède une vue initiale non mesurée `seq=0,published_us=0`. Le maître accepte la correction de cet oracle et le retour au contrat écrit ; le contrôle zéro interdit ajouté à la page est retiré. La preuve précédente de ce cas reste historique comme erreur d’oracle, pas comme protection requise réussie. Les contrôles d’ordre temporel sur données datées et de validité/null restent exigés. Aucun changement de schéma ni seuil d’acceptation matériel n’est introduit.


### D-20 — Fermeture d’une session HTTP sans premier octet

Retour G2 après lecture du SDK épinglé : `httpd_main.c` attend dans `select` sans timeout lorsqu’une session acceptée ne transmet aucun octet ; les overrides de réception ne sont alors pas appelés. Leur timeout seul ne ferme pas ce client. Le maître accepte la recommandation indépendante `http_idle_review` à G3/G4, sans changer l’objectif de 250 ms.

La tâche de service existante réserve par CAS une unique vérification d’expiration en attente et l’envoie par `httpd_queue_work`. Le callback s’exécute chez le propriétaire HTTP, lit son descripteur et sa date limite courants, puis appelle `shutdown(SHUT_RDWR)` si la session a expiré. Aucun descripteur n’est capturé au moment de la mise en file ; le SDK reste responsable de la suppression de session et le hook de fermeture libère son socket puis efface la case statique. Échec d’envoi : réservation relâchée, compteur saturant et nouvel essai seulement à la prochaine itération normale. Réussite : seul le callback relâche la réservation après son contrôle.

Avant `httpd_stop`, le service interdit l’admission et la mise en file ; aucune réinitialisation de la case, du flag ou du serveur n’est possible avant le retour réussi de l’arrêt. Un arrêt échoué conserve les ressources et interdit le redémarrage. Pas de nouvelle tâche, timer applicatif, génération complexe ou patch SDK. L’alternative timer ESP SDK ajouterait un producteur et des courses d’arrêt sans prouver le délai ; elle est écartée.

`CONFIG_HTTPD_QUEUE_WORK_BLOCKING=n` rend l’admission de file sans attente, mais le SDK appelle encore `sendto(..., 0)` : le temps total de cette API n’est pas démontré non bloquant. La cadence de service de 10 ms, la disponibilité de la tâche HTTP et les granularités socket peuvent dépasser 250 ms. Le mécanisme supprime l’attente inactive indéfinie dans le cas nominal ; il ne valide pas le critère temporel, qui reste strict et en attente de qualification. Aucun seuil de 260 ms n’est créé. Tester indépendamment session inactive, transferts partiels, refus de file, callback en attente lors de l’arrêt, arrêt échoué, réutilisation de socket et continuité d’acquisition. Retour arrière : lot réseau complet vers le socle étape 5 ; retirer seulement ce mécanisme réintroduirait le défaut connu.


### D-20 — Admission HTTP pendant une transition réseau

Après revue indépendante G2 `http_idle_review`, le maître accepte la séquence suivante à G3 : fermer l’admission applicative avant de traiter les événements, appliquer et publier l’état réseau, puis arrêter le serveur existant sur `DOWN` ou changement d’IP avant toute réouverture. Réouvrir seulement en `READY` stable ou après démarrage réussi du nouveau serveur. Les requêtes déjà admises peuvent se terminer pendant cette transition ; une requête ayant franchi l’admission juste avant sa fermeture peut encore copier ensuite. La cohérence du snapshot reste exigée, sans simultanéité absolue avec le lien radio.

La formulation initiale « arrêter HTTP avant de publier DOWN » est conservée ici comme historique : le cœur portable publie l’état avant le binding SDK, et imposer littéralement cette séquence demanderait une nouvelle interface pré-événement sans besoin observable supplémentaire identifié. L’obligation fonctionnelle porte sur l’absence de nouvelle admission et l’arrêt avant reprise ; aucune exigence autonome ne demande une fermeture socket atomique avec la publication. La vue `wifi.state` reste le dernier événement traité par le service. Aucun ancien essai d’ordre n’est reclassé en réussite et aucune modification du cœur ou du seuil temporel n’est requise.


### Finalisation logicielle — 1er décembre 2026

La finalisation reste sans COM3 ni nouvelle investigation I²C. Les notifications HTTPD du SDK, sans abonné applicatif, sont désactivées dans les profils réseau : elles ne sont pas nécessaires aux callbacks HTTP et leur publication pouvait attendre deux secondes dans la file SDK. Les événements STA/IP nécessaires sont conservés. Le garde de profil doit refuser un ancien `sdkconfig` réactivant cette option ; cette configuration retire un service inutilisé sans modifier le délai cible de 250 ms, qui reste non qualifié.

Les builds livrables sans identifiants sont distingués d’un unique build de contrôle simulé à paramètres réseau fictifs, gardés dans `work/` et non flashés. Ce contrôle conserve le code de connexion et ses objets statiques que le compilateur peut éliminer avec SSID vide. Son inventaire n’est ni une mesure de tas SDK ni une preuve radio ; aucun identifiant réel n’est demandé ou introduit dans les exemples.


### Portée de la synthèse logicielle G7

Au 1er décembre 2026, la remise concerne les sources implémentées et les contrôles exécutés hors carte : 12 tests CTest, contrat réel encodeur C → validateur de page et contrôles de composant. La revue indépendante de source du binding ne remplace pas l’exécution SDK des branches d’échec. La recette complète des étapes 6 et 7 reste ouverte pour les points matériels et le rendu navigateur bloqué par l’outil ; le POC n’est pas déclaré qualifié ni prêt à distribuer. La copie des sources dans le dépôt de travail, réversible et vérifiée par manifeste, permet la poursuite selon D-19. Les critères non exécutés restent dans les rapports et ne sont ni supprimés ni considérés réussis.

## D-21 — Critères de fraîcheur et de reprise du futur driver

**Autorité utilisateur, 14 décembre 2026.** Proposition faite après les essais réseau du jour, validée par l’utilisateur : « Je valide ces seuils ». Ces critères s’appliquent au récepteur PC et au driver qui consomment le flux UDP du banc ; ils ne sont pas encore implémentés ni qualifiés.

**Fraîcheur.** L’âge d’une mesure, de sa lecture sur l’ESP32 à sa réception sur le PC avec horloges recalées, vaut au plus 20 ms en médiane et au plus 50 ms au 99e percentile. Une mesure âgée de plus de 100 ms ne fait jamais avancer le joueur.

**Durée sans mesure fraîche.** Jusqu’à 50 ms, soit cinq trames, le driver conserve la dernière vitesse. De 50 à 250 ms, la vitesse décroît progressivement vers zéro, sans extrapoler d’accélération. Au-delà de 250 ms, le driver publie une vitesse nulle et l’état « liaison perdue ». Une mesure marquée invalide, par erreur I²C ou diagnostic magnétique, compte comme absente.

**Qualité du lien, à qualifier sur le lien du produit final.** Moins de 1 % de trames perdues sur 10 min, et au plus une interruption de plus de 250 ms par tranche de 10 min.

**Reprise après coupure.** Le PC renouvelle l’abonnement UDP chaque seconde ; l’ESP32 l’oublie après 3 s de silence. La reprise ne demande aucune action de l’utilisateur. Les trames en double ou plus anciennes que la dernière reçue sont ignorées d’après leur numéro de séquence, sans rattrapage : seule la mesure la plus récente compte. Après une coupure de plus de 250 ms, le mouvement repart seulement après trois mesures valides consécutives, et la vitesse remonte depuis zéro en environ 100 ms. Un changement d’identifiant de session dans l’en-tête UDP signale un redémarrage de l’ESP32 et réinitialise l’état du driver. Le mouvement doit reprendre moins de 500 ms après le retour du lien.

**Sécurité.** Aucun mouvement sans mesure fraîche ; l’arrêt est toujours prioritaire.

Justification : acquisition à 100 Hz, flux UDP mesuré le 14 décembre à 99 trames par seconde sans intervalle supérieur à 66–88 ms sur un lien propre, et retour au repos de l’estimateur confirmé environ 260 ms après la dernière variation brute. Toute modification de ces seuils suit la même autorité et conserve cet historique.

### D-21 — Précisions d’interprétation validées

**Autorité utilisateur, 14 décembre 2026** (« ok »), sans changer les seuils ci-dessus. La règle « une mesure âgée de plus de 100 ms ne fait jamais avancer le joueur » s’applique à l’âge estimé au moment de la réception : une mesure arrivée trop vieille est ignorée. Pendant la décroissance de 50 à 250 ms, c’est la durée sans mesure fraîche, mesurée sur l’horloge de réception du PC, qui gouverne. Après le relâchement d’un arrêt, le mouvement exige à nouveau trois mesures valides consécutives puis la rampe d’environ 100 ms, comme après une coupure. L’âge reste une estimation tant qu’aucune sonde d’horloge n’existe dans le firmware ; les objectifs de fraîcheur 20 ms / 50 ms restent donc non qualifiables à ce stade.

## D-22 — Architecture du driver PC : injection dans le stick gauche, récepteur intégré

**Autorité utilisateur, 14 décembre 2026** : « Je confirme car ces jeux seront ma référence de validation in-game ».

**Cible.** Steam Frame alimenté en streaming par un PC Windows x86-64 sous SteamVR. Les jeux lancés en autonome sur le casque restent hors V1 (D-04). Jeux de référence pour la validation en jeu : Boneworks, Bonelab et Arizona Sunshine Remake.

**Injection.** Le driver SteamVR injecte la vitesse du tapis dans l’axe du stick gauche de la manette réelle, en s’ajoutant à l’entrée physique ; l’arrêt D-21 reste prioritaire. Raison : ces jeux lient le déplacement au stick de la manette, et un appareil « tapis » séparé ne peut pas, selon toute vraisemblance, s’y lier par les bindings SteamVR. Ce point est déduit du fonctionnement des jeux et d’outils comparables, pas testé. Un périphérique virtuel « tapis » ne sert qu’au débogage. Risque accepté : une mise à jour de SteamVR peut casser le mécanisme d’interposition.

**Récepteur.** La réception UDP, la machine d’états D-21 et l’estimation de vitesse vivent dans un cœur C++17 portable, embarqué directement dans le driver et réutilisé par un outil console de test. Cela remplace l’IPC `TVRC` et le récepteur séparé proposés en spécification §5.3, conservés comme historique. Le chien de garde D-21 s’exécute là où la vitesse est publiée. Le cœur pourra être sorti dans un process séparé si un autre runtime (OpenXR) devient nécessaire.

**Outillage.** Visual Studio Build Tools (MSVC) accepté par l’utilisateur pour compiler le driver OpenVR.

## D-23 — Driver SteamVR validé en jeu et réglages retenus

**Autorité utilisateur, 14 décembre 2026** : « Je valide le fonctionnement sur Arizona aussi. Documente, pousse et merge ». Bonelab avait été validé plus tôt le même jour.

**Constats sur le PC d’Extro**, Steam Frame en streaming sous SteamVR, driver compilé avec MSVC 19.44 en Release, 10 suites CTest réussies.
- Le driver `00treadmill` se charge dans vrserver.
- Le driver des manettes du Frame crée `/input/thumbstick/x` et `/y` par `IVRDriverInput`, dans vrserver. L’interposition de D-22 fonctionne donc avec ces manettes.
- La manette gauche publie environ 540 mises à jour par seconde ; le driver republie environ 250 fois par seconde, sans erreur. Le flux UDP arrive à environ 100 mesures par seconde, sans perte.
- Dans « Test du contrôleur » de SteamVR, l’axe injecté ne s’affiche que si le pouce touche le stick. En jeu, il n’en a pas besoin : `force_thumbstick_touch` reste faux par défaut.

**Validation en jeu.** Validés : Bonelab et Arizona Sunshine Remake. Boneworks n’a pas été testé.

**Réglages retenus**, dans `steamvr.vrsettings` d’Extro et non dans les valeurs par défaut du dépôt :
- `direction` 1 ;
- `stick_full_scale_deg_per_s` 120, pour un rythme manuel d’environ 100 °/s ;
- `max_injection` 1.0 ;
- `sprint_enabled` vrai, `sprint_threshold_deg_per_s` 110, `sprint_mode` `pulse`. Avec l’hystérésis par défaut de 10 %, le sprint se relâche sous 99 °/s.

Les valeurs par défaut du dépôt restent inertes : gain et seuil à 0, sprint désactivé. Aucune valeur n’y est présentée comme une calibration.

**Limites connues.**
- Les réglages viennent d’une roue tournée à la main, pas du tapis. Les pics de 120 à 145 °/s déclenchent de courts sprints ; Extro garde ce réglage, à revoir sur le vrai tapis.
- Le diamètre du rouleau n’est toujours pas mesuré.
- Le point d’accès Wi-Fi du PC utilisé pendant l’essai est un mode dégradé, pas une topologie retenue.

## D-24 — Répartition des réglages entre l’ESP32 et le driver

**Premier jet validé par l’utilisateur le 14 décembre 2026 (U10)** :
« Très bon premier jet », avec une demande de lien TCP pour garantir l’envoi
et la réception. Le détail reste une proposition à valider. Détail dans
[hub de configuration](conception-detaillee/hub-configuration.md), §6, et
dans REQ028, SWR048 à SWR051.

**Répartition.** Ce qui décrit le tapis (direction de montage, diamètre du
rouleau) et les préférences de jeu (pleine échelle du stick, injection
maximale, sprint) sont stockés dans l’ESP32 et réglés depuis le hub. Ce qui
dépend du PC, de SteamVR ou de la manette reste dans `steamvr.vrsettings` :
adresse de l’ESP32, interrupteur `injection_enabled`, main et axes ciblés,
cadence, débogage. Les seuils D-21 restent des constantes du driver.

**Canal.** TCP 8083 sur l’ESP32, **validé par l’utilisateur (U12)** après
chiffrage de son coût ; la non-dégradation demandée en U11 reste un critère
de vérification (TST038). Le driver ouvre la connexion
et la garde ; l’ESP32 y pousse le profil (`PROF`) à la connexion et après
chaque modification ; le driver acquitte l’application (`PACK`). La vie du
lien passe par l’abonnement `US01` existant : aucun trafic TCP en régime
établi. Une connexion ouverte par l’ESP32 vers le PC est possible
mais écartée : le driver devrait écouter en serveur et le pare-feu Windows
bloque par défaut les connexions entrantes. Le flux `UD01` reste en UDP et
inchangé. Le premier jet sur UDP (`UD02`, `UP01`, `UA01`) est remplacé.

**Garde-fous.** Le driver borne et peut refuser un profil, ne l’applique
qu’à l’arrêt, garde ses valeurs locales tant qu’aucun profil valide n’est
reçu, et l’ESP32 ne peut pas activer l’injection. L’arrêt D-21 reste
prioritaire.

**Autorité requise.** Utilisateur pour le détail. Rien n’est implémenté
avant sa validation.

## D-25 — Mise en service sans application ni Bluetooth, AS5600 en 3,3 V

**Autorité utilisateur, 14 décembre 2026 (U10 à U12)** : « On garde le
3.3V. On passe sur ta proposition pour le TCP et on abandonne le Bluetooth
pour rester sur ta proposition. »

- Mise en service par point d’accès **ouvert** et portail captif, plus WPS
  par appui court sur le bouton. Aucune application, aucune pile Bluetooth
  (REQ029, SWR052, SWR053). Raison : le Bluetooth sans application ne
  couvre pas l’iPhone et demande une partition plus grande et environ
  90 Ko de RAM pendant la mise en service.
- Bouton maintenu 10 s : retour en point d’accès ; LED RGB adressable
  d’état (REQ030, REQ031).
- AS5600 alimenté en **3,3 V** : AGC de 0 à 128 ; le 5 V n’apporte pas de
  précision et imposerait un adaptateur de niveau I²C.

Restent ouverts : délais de repli, broches et modèle de la LED et du
bouton, séquences de la LED, compatibilité WPS avec la box. Rien n’est
implémenté par cette décision.

## D-26 — Hub intégré : bus I²C, envoi UD01 et console, validés sur carte

**Autorité utilisateur, 14 décembre 2026** : essais d’Extro sur la carte avec
la branche `feature/hub-integration` ; envoi « à créneau » plutôt qu’en
rattrapage, console silencieuse et fusion demandés par Extro.

- **Bus I²C du profil hub** : 100 kHz, attente 10 ms, durée maximale 5 ms,
  pull-ups internes ; Wi-Fi, lwIP, httpd et DNS sur le cœur 0. Mesure :
  0 erreur I²C en rotation avec le hub ouvert.
- **Envoi UD01** : tâche dédiée réveillée à chaque créneau, envoi immédiat,
  2 lignes de retard au plus, ligne de plus de 50 ms rejetée et comptée.
  Mesure en station : 990/990 trames, âge médian 0,3 ms, p99 6,7 ms. En
  point d’accès : environ 15 % de pertes, accepté pour la mise en service.
- **Console silencieuse** : journal au niveau WARN et rapport console
  désactivé par défaut dans les profils hub.
- **HTTP** : en-têtes jusqu’à 1024 octets.
- **Taille** : application de 886 Ko sur 1 Mio, sans changer la table de
  partitions. Le scan de QR code reste écarté (SWR057).

Restent ouverts : AGC lu à 128 (maximum en 3,3 V) à vérifier avec plusieurs
aimants (TST037), canal TCP TC01 non mesuré (TST038), procédures TST032 à
TST042 non exécutées en entier. Détail : `hub-configuration.md` §11.

## D-27 — Réglage de la vitesse et du sprint relatif à la marche

**Proposition du 14 décembre 2026, en réponse à U13, à valider par
l’utilisateur.** Détail : [hub de configuration](conception-detaillee/hub-configuration.md),
§12 ; REQ032, SWR058, SWR059, TST043, TST044.

- **Référence** : la vitesse de marche de l’utilisateur, en °/s au rouleau,
  correspond au joystick à fond (100 %, précision d’Extro du 15 décembre
  2026). Le début du sprint, toujours au-dessus de 100 %, et son hystérésis
  sont des pourcentages de cette vitesse (défauts 110 % et 10 %). Le
  diamètre du rouleau n’intervient plus dans le gain.
- **Mesure** : détection de stabilisation plutôt qu’une fenêtre fixe de
  10 s. Fenêtre glissante de 3 s, coefficient de variation sous 12 %
  pendant 3 s de plus, 30 s au plus, fenêtre la plus régulière proposée en
  cas d’échec. Enregistrement sur action de l’utilisateur seulement.
- **Sprint** : mode « un clic par sprint » ou « maintenu », durée du clic
  réglable ; le début est toujours au-dessus de la pleine échelle (101 à
  200 %), un début à 100 % ou moins est refusé.
- **Chaîne** : profil NVS de schéma 2 (schéma 1 migré), TC01 inchangé dans
  son format, client TC01 dans le driver ; profil appliqué à l’arrêt,
  `injection_enabled` local, retour à `steamvr.vrsettings` sans profil.

Restent à valider : les seuils de la mesure sur le tapis (TST043) et la
chaîne complète en jeu (TST044). Rien n’est fusionné ni flashé sans
l’accord de l’utilisateur.
