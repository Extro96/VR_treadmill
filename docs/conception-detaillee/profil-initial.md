# Profil initial du banc capteur — étape 1

Date : 23 novembre 2026. Décision technique D-10, complétée par D-11. **L’étape 1 reste un profil documentaire sans build, flash ni essai physique.** L’identification postérieure sur COM3 est enregistrée dans le [rapport dédié](../suivi-poc/identification-com3.md) ; elle confirme le silicium mais ne valide pas le câblage ni le capteur. D-09 reste la politique mémoire : application statique, allocations internes SDK encadrées.

## 1. Ce qui est décidé et ce qui reste inconnu

| Sujet | Profil initial | État / condition |
| --- | --- | --- |
| MCU de compilation | `esp32`, architecture Xtensa classique | Confirmé le 23 novembre 2026 : ESP32-D0WD-V3, révision v3.1, lu sur COM3 ; pas `esp32s3` |
| Carte commerciale exacte | Non connue | L'identification du silicium ne détermine ni le module, ni les positions de connecteur, ni la flash/RAM/PSRAM |
| PSRAM | Désactivée, non requise | Aucune extension ou capacité supplémentaire présumée |
| Capteur | AS5600, I²C 7 bits `0x36` | Variante du breakout, alimentation et tirages à vérifier avant raccordement |
| Source réelle | Profil `bench_real` | Interdit de flasher avec câblage/puce non confirmés |
| Source simulée | Profil `bench_simulated` | Réutilise le contrat des mesures ; preuves marquées simulées, pas mesures physiques |
| Périmètre | Acquisition et navigateur via STA/HTTP | Aucun UDP de locomotion, moteur ou SteamVR |

L’utilisateur a précisé : « Je n'ai pas la référence exacte du module ESP32. Le brochage est à inclure dans l'analyse. » La lecture ROM COM3 ferme le choix de cible `esp32` ; le rapport associé consigne la commande, son résultat et ses limites. Les tests du cœur, les ports simulés et la page hors ligne peuvent donc avancer ; l’absence de nom commercial complet ne bloque pas ces travaux. La préparation de flash exige encore la vérification du câblage, pas une supposition fondée sur le nom du dossier.

## 2. Câblage candidat et vérifications avant alimentation

Ce tableau est une **affectation logicielle admissible pour l'ESP32 identifié**, pas le relevé de la carte possédée ni une validation du montage. Vérifier sérigraphie, continuité et disponibilité des broches sur cette carte. Les noms de broches du module ne sont pas des numéros de position du connecteur de la carte.

| Liaison | Candidat | Vérification obligatoire |
| --- | --- | --- |
| SDA | GPIO21 de l’ESP32 → SDA AS5600 | Broche réellement exposée, libre et correctement identifiée |
| SCL | GPIO22 de l’ESP32 → SCL AS5600 | Même contrôle ; pas de brochage S3 réutilisé |
| Masse | GND commun ESP32 et module capteur | Continuité hors tension |
| Alimentation module | 3,3 V seulement si le breakout autorise cette entrée | Distinguer alimentation du circuit nu et entrée VIN/régulateur du module ; ne pas deviner par couleur ou aspect |
| Tirages SDA/SCL | Vers le domaine 3,3 V | Vérifier résistances déjà présentes et destination réelle ; aucun tirage vers 5 V côté ESP32 |
| DIR | Référence de sens stable selon montage du module | Ne pas laisser flotter une entrée exigeant un niveau ; inversion logicielle documentée possible |
| Console | UART via pont USB présent sur la carte, sinon adaptateur de niveau approprié | Identifier le pont/port et la logique ; aucune liaison RS-232 directe |

GPIO21/22 sont le choix logiciel confirmé pour SDA/SCL du premier profil : l'API ESP-IDF de l'ESP32 accepte des numéros GPIO configurables pour ces deux signaux. Ils évitent les broches de flash et les straps du module standard. Cela ne prouve pas qu’un fabricant de carte ne les a pas réaffectés. Les entrées GPIO34–39 ne sont pas des sorties de remplacement ; ne pas proposer une broche de flash ni une broche de démarrage sans analyser ses contraintes. Si la carte utilise GPIO21 ou GPIO22, une autre paire compatible pourra être choisie lors du relevé physique ; ce changement devra être consigné avec la carte réelle.

Le circuit AS5600 accepte des schémas d’alimentation 3,3 V ou 5 V distincts ; cela n’autorise pas une entrée ESP32 à 5 V. Sur circuit nu, appliquer la connexion et le découplage des broches VDD5V/VDD3V3 indiqués par la fiche. Sur breakout, relever son schéma/régulateur et ses résistances avant de choisir la broche d’alimentation. Une valeur de tirage candidate de 4,7 kΩ vers 3,3 V n’est pas à ajouter automatiquement en parallèle : vérifier la résistance équivalente et les temps de montée du bus court à 400 kHz.

Pas de programmation OTP ni modification permanente AS5600. Positionner l’aimant diamétralement magnétisé et observer STATUS/AGC/magnitude ; ne pas confondre niveau de champ et précision angulaire. Débrancher avant contrôle ohmique ou modification de câblage.

## 3. Versions et outils figés pour la suite

| Élément | Choix documentaire | Contrôle à l’étape 2 |
| --- | --- | --- |
| ESP-IDF | `v5.4.4`, commit `296b6eab9445fd720e71aecab961e2d3fbca9944` | Résoudre le tag vers ce commit et enregistrer l’état des sous-modules |
| Compilateur cible | `xtensa-esp-elf`, `esp-14.2.0_20260121`, GCC 14.2.0 | Outil recommandé par `tools/tools.json` du SDK figé, pas le GCC du PATH |
| CMake / Ninja | 3.30.2 / 1.12.1 du manifeste SDK | Chemins et sorties `--version` consignés |
| Python SDK | Base 3.12.14, environnement dédié | Version disponible observée ; vérifier les contraintes du tag et les paquets résolus, sans réutiliser le venv Doorstop |
| Compilateur hôte Windows | `llvm-mingw` 20240619, LLVM 18.1.8, UCRT x86-64 | Distribution autonome plutôt qu’un Clang nécessitant un `cl`/linker MSVC absent ; empreinte et version après installation |
| Formatage | `clang-format` 18.1.8 | Fichier compatible avec les règles C, version ≥ 15 ; l’outil local 3.7 n’est pas acceptable |
| Tests C hôtes | C11 + CTest, exécutable de tests propre | Pas de framework ni bibliothèque allocatrice ajoutée au firmware |
| Documentation | Doorstop 3.2 via lanceur sécurisé existant | Conserver les trois paramètres anti-approbation/mutation de l’outillage |

Choix SDK de continuité d’un POC déjà documenté en 5.4, non recommandation générale pour un nouveau produit. Cette branche est en maintenance, échéance annoncée le 5 juillet 2027 ; réexaminer ce choix avant cette échéance ou avant un produit distribué. Une migration vers 6.1.1 est une alternative crédible, mais changerait les API/preuves et n’est pas retenue pour ce premier socle. Les versions épinglées ne sont pas présentées comme installées ou testées.

## 4. Chemins et séparation des composants

Les chemins suivants sont arrêtés pour les futurs lots ; ils ne sont pas créés comme faux modules vides à l’étape 1.

| Chemin futur | Contenu / responsable |
| --- | --- |
| `firmware/CMakeLists.txt`, `firmware/sdkconfig.defaults` | Socle et configuration commune, `devops_engineer` |
| `firmware/profiles/bench_real.defaults`, `bench_simulated.defaults` | Profils explicites, aucun secret ; source choisie à la compilation |
| `firmware/main/bench_main.c` | Frontière `app_main` et instance statique d’application, spécialiste embarqué |
| `firmware/components/bench_types/` | Types/unités/codes fixes partagés, sans dépendance réseau |
| `firmware/components/rotation_core/` | Calcul C11 portable et statique |
| `firmware/components/sensor_port/` | Port ESP-IDF I²C/temps et translation d’erreurs |
| `firmware/components/angle_sensor/` | Registres et diagnostic AS5600, sur interface de port |
| `firmware/components/bench_snapshot/` | Publication/copies cohérentes statiques |
| `firmware/components/bench_app/` | Tâches propres, configuration et console bornée |
| `firmware/components/bench_network/` | STA, boîte d’événements et vue réseau publiée |
| `firmware/components/bench_http/` | Adaptateur HTTP standard, callbacks et encodage statique |
| `web/` | Source de la page autonome, spécialiste JavaScript ; intégration flash par spécialiste embarqué |
| `tests/host/` | Cœur, pilote sur faux port, snapshots, sérialisation et adaptation de requêtes ; développeur puis tester indépendant |
| `tests/web/` | Fixtures du contrat et tests navigateur hors carte |
| `work/` | Outils, builds hôte, configuration locale de secrets et preuves temporaires déjà exclus de Git |

Chaque composant C expose son seul en-tête public dans `include/`, garde ses helpers dans son `.c` et respecte les règles C archivées. Les tests ne compilent pas les pilotes SDK sur l’hôte : ils substituent un port testable aux appels matériels. Aucun secret réel dans le chat, les sources, les fixtures ou les rapports. Une image intégrant les identifiants locaux n’est pas un artefact public.

## 5. Profil temporel initial réaliste

| Paramètre | Valeur initiale | Portée |
| --- | --- | --- |
| Bus | 400 kHz, un bus/un périphérique | Câblage et forme des signaux à vérifier |
| Tick FreeRTOS | 1 000 Hz | Évite de convertir 1 ms en zéro tick ; ne garantit pas le réveil à l’instant exact |
| Période acquisition | 10 000 µs, soit 100 Hz | Première caractérisation de roue libre, pas cible produit à 1 kHz |
| Timeout passé au SDK I²C | 1 ms, sans attente infinie | Valeur API, pas borne murale totale de la transaction |
| Lecture admissible | Durée mesurée ≤ 2 000 µs | Dépassement : résultat rejeté et compteur/rebasage ; pas interruption forcée de l’API à 2 ms |
| Intervalle accepté | `0 < dt ≤ 20 000 µs` | Au-delà : dérivées invalides, nouvelle référence |
| Vitesse | Fenêtre active 8 deltas, capacité 32 | En régime nominal, fenêtre de 80 ms ; temps central réel |
| Accélération | Centres séparés d’au moins 100 ms, âge maximal 250 ms | Même définition de dérivée, aucun calcul à chaque requête HTTP |
| Diagnostic | STATUS puis AGC puis magnitude répartis, cycle 100 ms ; âge maximal 250 ms | Au plus une transaction diagnostic dans un créneau restant suffisant |
| Service / publication réseau | Pas de travail réseau dans acquisition ; service toutes les 10 ms | Réaction réseau bornée par son ordonnanceur, pas garantie radio |
| Domaine de test logiciel | `|vitesse| ≤ 3 600 000 mdeg/s` (10 tours/s) | Domaine choisi pour les fixtures, pas vitesse physique certifiée ; déplacement < demi-tour sur 20 ms |
| Sensibilité initiale | Repos/reprise 3 000 / 6 000 mdeg/s ; phase entrée/sortie 60 000 / 30 000 mdeg/s² | Valeurs de démarrage non calibrées ; arrêt confirmé 200 ms, phase 100 ms |

L’API `i2c_master_transmit_receive` prend des millisecondes et le pilote convertit en ticks pour certaines attentes, parfois distinctes. Arrondir 400 µs en zéro donne une attente nulle ; choisir 1 ms ne prouve ni 400 µs ni un total mural ≤ 1 ms. Le précontrôle d’un créneau et le rejet après mesure limitent l’usage des données, sans préempter une opération SDK déjà engagée. Un bus défaillant peut manquer plusieurs échéances : compter, invalider, sauter au prochain instant futur, ne pas rejouer les échantillons en rafale.

L’ancienne proposition 1 kHz / 400 µs / intervalle 2 ms est conservée comme cible antérieure non qualifiée, à réexaminer si nécessaire après mesure ou avec un port plus spécialisé. Les cibles de délai d’arrêt 50 ms du produit futur ne sont pas démontrées par ce profil à fenêtre 80 ms et confirmation 200 ms. Ce choix initial ne transforme aucun échec passé en réussite et ne diminue aucun critère utilisateur approuvé. Les tests d’arithmétique peuvent toujours utiliser des traces à 1 kHz indépendamment de la cadence du banc.

## 6. Intégration HTTP standard et propriétaires

Deux tâches propres, créées statiquement : acquisition (pile initiale 4 096 octets, priorité proposée 10, cœur 1 du profil classique dual-core), service réseau/console (4 096 octets, priorité proposée 5, cœur 0). Une tâche HTTP interne est créée par le SDK avec pile configurée 6 144 octets ; elle appartient au budget SDK, pas aux deux piles propres. Priorités/affinités sont des paramètres à qualifier et à adapter si l’identification du silicium contredit le profil dual-core.

| Contexte | Écritures exclusives | Transferts permis |
| --- | --- | --- |
| Acquisition | Capteur, estimation, compteurs capteur/phases, publication | Snapshot capteur sous tentative atomique unique |
| Callback Wi-Fi/IP du SDK | Indice producteur et cases libres d’une boîte de 4 événements | Aucune mutation de l’état STA public, I²C, JSON ou reconnexion bloquante |
| Service réseau | État STA/IP, reconnect, cycle de vie du serveur, console | Consomme au plus 4 événements ; publie une vue réseau sans secrets |
| Tâche HTTP SDK | Buffers HTTP propres et compteurs `http_reject`/`json_overflow` | Copie capteur + vue réseau ; formatage/envoi hors verrous ; publie un résumé de ses compteurs |

Les vues réseau et résumés HTTP utilisent chacun un stockage fixe et un mot atomique 32 bits libre/occupé ; producteur et lecteur tentent une seule prise, sans attente ni boucle. Chaque consommateur possède sa copie de travail statique. Une copie occupée entraîne abandon/report de publication ou réponse `503`, jamais attente de l’acquisition. La console peut lire le capteur et le résumé HTTP par ses propres copies ; l’ancienne hypothèse d’un seul lecteur de snapshot est remplacée par lecteurs sérialisés par la même prise unique, chacun sans attente.

F33 reçoit un `bench_response_context_t` **local à la tâche HTTP**, contenant la copie publique réseau et les compteurs HTTP de leur propriétaire. Il ne lit pas le `bench_network_t` vivant du service. Les champs JSON et leurs clés restent identiques ; les compteurs fusionnés ne prétendent pas avoir tous été mesurés exactement au `sample_us` capteur. Aucun secret n’entre dans cette vue.

Le service appelle `httpd_start`, enregistre les deux routes, puis ne traite aucune requête lui-même. Les callbacks SDK appellent F31/F32/F36 dans la tâche HTTP ; celle-ci sérialise les handlers ordinaires. Le service ne tient aucun verrou pendant `httpd_start/stop` ; il ne ferme pas le serveur depuis son propre callback HTTP. À l’arrêt, laisser terminer/fermer les sessions et attendre le SDK avant toute réinitialisation des buffers HTTP. Un échec d’enregistrement nettoie la tentative par API SDK. Console et service n’utilisent jamais le buffer JSON de la tâche HTTP.

Le port conserve des contextes statiques via `uri.user_ctx`. Si `global_user_ctx` ou `sess_ctx` désigne un stockage propre, fournir un destructeur explicite sans libération ; un callback `NULL` peut demander au SDK de faire `free` et est donc interdit pour ces adresses statiques. Le contexte de session propre n’est pas alloué à chaque client.

### Requêtes et limites effectives

Le parseur SDK traite les octets HTTP et applique ses limites configurées. F39 devient `bench_http_validate_request` sur descripteur normalisé : méthode, URI copiée, présence de corps/Transfer-Encoding, longueur et cause fermée de rejet. Il ne reconstruit pas une requête brute fictive. Les callbacks valident le descripteur, copient les données, encodent et envoient la réponse. Le scratch 640 octets est une réserve propre de copies/adaptation, pas un buffer de réception fourni au parseur SDK.

Limites initiales : deux handlers, `max_open_sockets = 1`, backlog proposé 1, pas de handler asynchrone. Réserver aussi les trois sockets internes annoncés par le SDK et les besoins des autres services : limite globale lwIP proposée 10, pas 1. Les limites URI applicative de 64 octets et headers de 512 octets demeurent ; la capacité de parseur URI proposée 128 inclut une marge de terminaison. Vérifier aux étapes 2/6 les bornes SDK et le statut des requêtes à 63/64/65 octets et 511/512/513 octets, selon le comptage réel du parseur, sans affirmer une convention de NUL non vérifiée.

Le serveur renvoie `Connection: close` et demande la fermeture par l’API de session SDK ; un marqueur de session servie empêche une deuxième requête applicative sur la même connexion. L’option de TCP keepalive n’est pas utilisée comme preuve de fermeture HTTP.

`recv_wait_timeout` / `send_wait_timeout` du SDK sont en secondes. Le port `open_fn` applique ensuite `SO_RCVTIMEO` / `SO_SNDTIMEO` à 250 ms via `timeval`, sans acquisition de verrou capteur. Le critère proposé de **250 ms au total par requête** est conservé, pas remplacé par « 250 ms par appel socket ». Le port mémorise une échéance absolue à l’acceptation, vérifie le temps avant chaque opération et utilise les hooks recv/send du SDK pour limiter l’attente au reste disponible et refuser après échéance. Les boucles internes et la préemption peuvent encore dépasser cette cible : essais de requêtes fragmentées/client lent nécessaires, aucune borne dure acquise ici. En cas de dépassement : fermer, compter et préserver l’acquisition.

## 7. Inventaire mémoire avant le premier build

Enveloppes en octets proposées pour préparer le code ; les `sizeof`, alignements et cartes de liens viendront au premier build. Les buffers sont statiques, jamais des allocations de secours. Si une taille réelle dépasse sa réserve, le build de contrôle doit l’indiquer et le profil est revu explicitement avant qualification.

| Groupe propre disjoint | Réserve initiale | Contenu / propriétaire |
| --- | ---: | --- |
| Cœur rotation | 768 | Inclut 33 temps 64 bits + 32 deltas 32 bits = 392 octets, références/phase et autres champs |
| Port/capteur/configuration | 512 | Scratch I²C, mesure/diagnostic, configuration et handles propres ; objets SDK hors de ce poste |
| Quatre vues capteur | 1 280 | 320 chacune : publication, travail acquisition, travail HTTP, travail console |
| États et vues réseau/HTTP | 512 | État service, vue publique, travail HTTP et résumé de compteurs, sans doubles buffers JSON |
| Boîte réseau | 160 | 4 cases réservées de 32 octets + indices/débordement |
| JSON | 2 049 | Corps maximal 2 048 + NUL local, propriété HTTP |
| En-têtes propres | 256 | Réponse, séparés du parseur SDK |
| Scratch requête | 640 | Copies/adaptation du descripteur, pas réception SDK |
| Requête normalisée | 128 | URI et champs fermés copiés |
| Console | 192 | Ligne propre, pas le buffer HTTP |
| Mots de synchronisation | 32 | Hors structures déjà comptées, au plus l’enveloppe dédiée |
| TCB propres | 1 024 | 2 × réserve de 512 ; vérifier taille ABI avant usage |
| Piles propres | 8 192 | 2 × 4 096, hors tâche HTTP SDK |
| **Sous-total détaillé** | **15 745** | Réserves logiques, pas `sizeof` mesurés |

Réserve globale propre nominale : **20 KiB (20 480 octets)**, qui contient le sous-total et sa place d’alignement/ajustement. Profil d’instrumentation optionnel : **8 KiB supplémentaires** de trace statique, capacité et taille réelle des enregistrements vérifiées avant build. Pas de compteur/écran JSON supplémentaire pour la mémoire. Ressources web et identifiants constants de taille fixe restent en flash selon la carte de liens ; toute copie SDK est dans son budget.

| Enveloppe de planification DRAM interne | Valeur proposée | Nature |
| --- | ---: | --- |
| Stockages propres nominaux | 20 KiB | Comprend les réserves détaillées précédentes |
| Système/SDK statique hors tas | 32 KiB | Hypothèse initiale à remplacer par la carte de liens |
| Réserve de consommation dynamique SDK | 192 KiB | Provision de pics boot, I²C, tâches système, Wi-Fi/lwIP, HTTP et reconnexions ; pas quota isolé |
| Marge libre visée | 32 KiB | Valeur de départ pour caractérisation, non qualifiée |
| **Total de planification** | **276 KiB** | **282 624 octets**, plus 8 KiB si trace activée |

La provision dynamique comprend une hypothèse de 32 KiB pour tâches/contrôle SDK, 8 KiB pour pilotes/init, 112 KiB pour Wi-Fi/lwIP, 16 KiB pour HTTP/sessions et 24 KiB de variation. Ce découpage justifie l’estimation de 192 KiB ; **ce ne sont pas des quotas garantis ni des consommations mesurées**. Le défaut d’une hypothèse rouvre le budget, pas le droit d’allouer dans notre code.

La condition à vérifier au premier build puis à l’exécution est `statique_propre + statique_systeme_hors_tas + pic_tas_SDK + marge <= DRAM_utilisable`. Les piles système allouées dans le tas ne sont pas additionnées une seconde fois. La SRAM physique annoncée du composant n’est pas la DRAM utilisable ; régions IRAM, réserves du SDK et contraintes du linker doivent être relevées séparément. Si le linker révèle moins que cette enveloppe disponible, l’estimation est corrigée ouvertement avant qualification, sans acheter de RAM ou réduire un critère après essai pour obtenir une réussite.

La capacité DMA est une partie de la mémoire interne, pas une réserve physique à additionner au total. Prévoir à l’intérieur du budget SDK une enveloppe initiale de 40 KiB de demandes DMA, à vérifier selon les buffers du profil ; suivre séparément minimum libre et plus grand bloc DMA. Pour préparer les observations : blocs contigus libres visés de 16 KiB internes et 4 KiB DMA, valeurs initiales à confronter aux plus grandes demandes réelles. Un total libre suffisant ne suffit pas. Aucun objectif ici n’est présenté comme recette réussie.

### Ressources SDK configurées initialement

| Ressource | Cible de configuration pour l’étape 2 |
| --- | --- |
| I²C | 1 bus, 1 device ; pas de contexte recréé par lecture |
| Réseau | 1 STA, DHCP IPv4, pas d’AP/mDNS/TLS/Bluetooth au banc |
| Wi-Fi | RX statiques 6 ; RX dynamiques max 16 ; TX statiques 8, si acceptés par le tag et le profil de puissance |
| HTTP | 1 serveur, 2 handlers, 1 client ouvert, backlog 1, pile SDK 6 144 octets |
| lwIP | 10 sockets globales proposées, inclut sockets internes du serveur ; besoins TCP et services vérifiés au build |
| Tâches propres | 2 statiques ; aucune création par client ou reconnexion |
| Événements propres | 4 cases fixes ; débordement détecté, état réinterrogé ou reprise contrôlée |

Les noms exacts d’options Kconfig, dépendances et valeurs effectivement acceptées sont consignés avec le `sdkconfig` à l’étape 2 ; une option absente ne peut être ignorée silencieusement. Limiter ces ressources ne prouve ni pic absolu ni absence de fragmentation. Premières cartes/tailles : étape 2 ; stockages/piles et mesures de tâche : étape 5 ; première caractérisation réseau : étape 6 ; enveloppes et défauts qualifiés : étape 9.

## 8. Aptitudes et preuves attendues

| État | Conclusion de l’étape 1 |
| --- | --- |
| Prêt à développer sans matériel | Oui : socle, types, calcul, faux port capteur, snapshots, encodeur, descripteur HTTP et navigateur sur fixtures |
| Prêt à compiler | Profil et versions choisis ; installation/vérification et premier build relèvent de l’étape 2, non réalisés ici |
| Prêt à flasher | Non : confirmer puce/carte, port de liaison et broches/tensions avant écriture |
| Prêt à qualifier le capteur | Non : module/câblage/montage et référence de mesure nécessaires |
| Budget mémoire qualifié | Non : estimation initiale concrète disponible ; mesures encore à réaliser |

L’identification future par outil de lecture de puce sans flash, sérigraphie et contrôle des broches peut fermer la cible même sans référence commerciale complète. Les secrets du routeur restent locaux. Les étapes 2–7 peuvent avancer dans leurs limites logicielles sans la roue ; seules les preuves physiques correspondantes restent en attente.
