# Spécifications logicielles

Version de travail du 22 novembre 2026. Les contraintes utilisateur sont fermes ; l’architecture détaillée, le contrat binaire et les valeurs proposées demandent revue avant implémentation. Aucune fonction ci-dessous n’est déclarée réalisée.

La [conception détaillée du banc capteur](conception-detaillee/index.md) précise le nouveau jalon U05 : roue/aimant, mesure angulaire AS5600 et visualisation navigateur. Les sections UDP/SteamVR ci-dessous restent la base de travail du produit futur, pas des composants à réaliser pour ce jalon.

## 1. Architecture et responsabilités — SWR001, SWR008

```text
Source simulée PC ----------------------------+
                                             v
AS5600 -> acquisition -> estimation -> UDP -> récepteur -> adaptateur -> application VR
          cible ESP32 à confirmer              hôte PC       SteamVR
```

La politique D-09 acceptée par U07 autorise les allocations internes du SDK standard au démarrage et en fonctionnement ; le transport n’est plus bloqué par le seul fait d’allouer. La conformité exige encore configuration et budgets qualifiés. L’utilisateur identifie sa carte uniquement comme « Esp32 Wroom-32 » (U04), distincte du S3 envisagé auparavant : référence exacte et profil matériel restent à confirmer.

| Module | Entrée / sortie | Propriété et limite |
| --- | --- | --- |
| `sensor` | I²C → angle, validité, temps | Octets et contexte applicatifs fixes ; objets internes du pilote SDK sous D-09 |
| `estimator` | Échantillons → vitesse signée, position | Possède historique fixe et état de filtre ; calcul entier |
| `link` | Dernière mesure → trame UDP ; sondes → réponses | Possède deux trames fixes ; aucune file croissante ni attente de connexion dans l’acquisition |
| `supervisor` | Défauts/temps → validité et état | Une seule autorité embarquée de validité ; aucun défaut masqué par le filtre |
| `receiver` | Datagrammes → dernière commande admissible | Vérifie source, format, session, séquence et âge avant publication |
| `simulator` | Scénario → mêmes datagrammes | Profil reproductible et injection de défauts, sans carte |
| `vr_adapter` | Commande hôte → axe virtuel | Propre watchdog, sature l’axe, gère l’absence du récepteur |

Le cœur de mesure ignore les sockets et OpenVR. Les dépendances hôtes n’entrent pas dans le firmware. Les structures internes ne sont jamais envoyées par copie mémoire : encodage/décodage champ par champ, sans dépendre du padding ou de l’endianness du compilateur.

Pour le futur firmware : tâches applicatives d’acquisition, de communication et de supervision avec piles/objets statiques ; aucune tâche propre créée à la demande. Notifications/boîtes et synchronisations applicatives utilisent des stockages fournis explicitement. Les tâches et objets internes du SDK standard peuvent être alloués sous D-09 ; leurs ressources appartiennent au budget SDK et ne sont pas assimilées à des stockages applicatifs statiques.

Le transfert de dernière mesure utilise une double case statique et une copie protégée par un mécanisme borné défini pour le port multicœur. Pas de lecture concurrente non synchronisée d’un entier 64 bits. L’acquisition ne prend aucun verrou réseau. Le temps maximal de section critique sera mesuré et inclus dans le budget de 1 ms. Le placement sur un cœur sera choisi après mesures ; deux cœurs ne prouvent pas un comportement temps réel.

## 2. Acquisition et estimation — SWR002–SWR004

Proposition initiale : I²C 400 kHz, `RAW_ANGLE` sur 12 bits, 1 000 acquisitions/s. Adresses, diagnostic et temporisations doivent être confirmés sur la fiche constructeur et le composant exact avant code. Aucune programmation OTP du capteur n’est prévue.

Chaque mesure porte un angle brut entre 0 et 4 095, un horodatage monotone 64 bits en microsecondes et un état de diagnostic. L’horodatage est pris à la fin de la transaction ; la durée de lecture est mesurée séparément pour borner son incertitude. Les transactions I²C ont un timeout borné, sans boucle de reprise infinie.

Pour deux angles successifs valides `a` et `b`, calculer `d = b - a`, puis retirer 4 096 si `d > 2 048`, ou ajouter 4 096 si `d < -2 048`. Un écart exactement égal à un demi-tour est ambigu et invalide. Le déroulement n’est valable que si le déplacement réel entre échantillons est strictement inférieur à un demi-tour. Il faut donc une vitesse mécanique maximale déclarée et un `dt_max` satisfaisant `rotation_max * dt_max < 0,5 tour`. Le simple test sur le delta replié ne détecte pas un tour entier manqué.

Un intervalle nul, supérieur au maximum configuré, un diagnostic magnétique invalide, une erreur I²C ou une vitesse physiquement impossible invalide la sortie et remet l’historique à zéro. La reprise exige une nouvelle référence d’angle, puis une paire valide ; aucun delta n’est calculé à travers le défaut. La position cumulée compte les déplacements observés valides ; elle perd sa continuité métrologique après défaut ou redémarrage, signalé par le statut/session.

La vitesse est calculée en mm/s par `d * circonference_um * 1000 / (4096 * dt_us)`, avec intermédiaires signés 64 bits, division arrondie documentée et contrôle des bornes avant produit. Le signe est inversable par un paramètre de compilation valant exclusivement `+1` ou `-1`. La circonférence est mesurée/calibrée et strictement positive ; une valeur d’exemple ne devient pas une propriété du tapis. Les bornes positives de `dt`, de circonférence, de vitesse mécanique et de fenêtre de filtre sont vérifiées à la compilation pour empêcher division nulle et débordement. Avant chaque addition de delta à la position signée 64 bits, contrôler la représentabilité : un dépassement invalide la mesure et signale un défaut, sans exécuter l’opération débordante. Saturer la commande ne doit pas cacher un dépassement de domaine : la mesure est invalidée si les limites métrologiques sont franchies.

Filtre proposé : moyenne des deltas sur une fenêtre fixe de 8 échantillons, divisée par la durée réelle couverte. Aucun flottant. Comparer bruit de repos et délai d’arrêt avant de retenir cette longueur ; aucun filtre adaptatif complexe en V1 sans besoin mesuré. La position utilise les deltas valides avant filtre.

La sortie d’arrêt utilise un seuil de vitesse et une durée de repos configurés. Le seuil numérique de repos dépendra du bruit mesuré ; il est interdit de le présenter comme validé avant essai. Toute erreur ou perte de fraîcheur force immédiatement la validité à faux, indépendamment de ce filtre. Le réglage définitif doit satisfaire la cible proposée d’arrêt sous 50 ms.

## 3. Application statique, budget SDK et profils — SWR005–SWR007, SWR025

### 3.1 Règles

Tout stockage **applicatif propre** est réservé à l’édition de liens ou dans nos piles de taille fixe. Chaque objet possède un responsable, une capacité, une région, une durée de vie et une politique de dépassement. `alloca`, les tableaux à longueur variable, la récursion et une profondeur d’appel non bornée restent interdits. Notre code n’appelle pas d’allocateur (`malloc`, `calloc`, `realloc`, `free`, variantes allocatrices `heap_caps_*` ou pool équivalent). Les API de mesure en lecture seule, dont `heap_caps_get_*`, sont permises et ne sont pas des allocations.

L’exception acceptée par U07 couvre les allocations internes des composants ESP-IDF standard nécessaires et inventoriés : démarrage, RTOS/tâches système, pilotes dont I²C, services SDK d’événements/interface réseau nécessaires, Wi-Fi/lwIP et HTTP. Elle vaut au boot et en fonctionnement, pas seulement à l’initialisation. Appeler leurs API de création/destruction est autorisé ; nos contextes et tâches propres restent statiques. Aucune bibliothèque tierce arbitraire ni allocation directe de données applicatives n’est incluse. Les fonctionnalités non utilisées sont désactivées ; les composants retenus sont figés par version/commit et configuration.

Un profil de compilation fixe les capacités applicatives, le matériel et les options de ressources SDK. Changer ce profil produit un nouvel artefact avec nouvelle carte mémoire et nouveaux essais. Les capacités ne sont pas des paramètres réseau modifiables à chaud. Les buffers circulaires propres réutilisent des cases déjà réservées ; aucun pool applicatif ne distribue/libère dynamiquement des objets. Les nombres de sockets, handlers, sessions, buffers et tâches SDK sont configurés lorsqu’une option existe, sans prétendre qu’ils constituent des quotas d’octets durs ou couvrent à eux seuls toute consommation variable.

### 3.2 Inventaire de départ proposé

Les octets ci-dessous sont une **enveloppe de travail de la partie statique du produit futur**, pas une mesure ni le budget total du banc courant. Les tailles ABI et consommations SDK doivent être établies sur version/configuration/carte identifiées. Leur allocation interne est autorisée, leur empreinte n’est pas encore qualifiée.

| Objet | Quantité / capacité proposée | Région | Propriétaire | Saturation |
| --- | --- | --- | --- | --- |
| Piles de trois tâches applicatives | 3 × 4 096 octets | RAM interne | Chaque tâche | Débordement = faute ; pas d’agrandissement |
| TCB des tâches | 3 × taille ABI du TCB | RAM interne | Port RTOS | Échec de build si non réservé |
| Historique mesure | 16 × 24 octets = 384 | RAM interne | estimateur | Fenêtre circulaire fixe |
| Mesures partagées | 2 × 32 octets = 64 | RAM interne | acquisition/transport | Remplacement par dernière valeur |
| Trames de données | 2 × 64 octets = 128 | RAM interne | transport | Ne pas attendre une place ; compteur d’écrasement |
| Réponse de sonde | 48 octets | RAM interne | transport | Une seule réponse en attente |
| Scratch I²C | 8 octets | RAM interne, contraintes périphérique | capteur | Taille de transaction fixe |
| Trace optionnelle | 256 × 16 octets = 4 096 | Interne par défaut, PSRAM possible | diagnostic | Écraser la plus ancienne et compter |
| Configuration immuable | 256 octets réservés | Interne/RO selon données | supervision | Échec de build si profil dépasse |
| Compteurs et états | 128 octets réservés | RAM interne | supervision | Compteurs saturants explicitement signalés |
| Piles d’interruption, noyau, timers, pilotes, radio | Statique et pics de tas SDK à déterminer | Selon capacités requises, critique interne | Port/BSP/SDK | Inconnu = budget non qualifié |

Sous-total chiffré proposé : **17 400 octets**, hors TCB, alignement, piles système et dépendances. Sans trace : 13 304 octets. Ces réserves seront remplacées par les `sizeof` et sections de l’artefact réel ; ce sous-total n’est pas l’empreinte totale du firmware.

Pour chaque région `r`, réserver un budget tel que `statique_hors_tas_r + piles_statiques_r + systeme_hors_tas_r + reserve_tas_SDK_r + alignement_r + marge_r <= capacite_utilisable_r`. Catégories disjointes : les piles/TCB présents en `.bss`/`.data` sont extraits avant ventilation ; les piles/contextes SDK alloués dans le tas sont comptés dans son pic, pas une seconde fois dans les piles statiques. La réserve doit couvrir le pic qualifié de consommation SDK avec marge et exigences de plus grand bloc libre ; le total libre seul ne garantit pas une allocation contiguë.

La capacité utilisable exclut les réserves du composant et régions non accessibles à l’usage. Budgéter séparément mémoire interne, mémoire DMA et éventuelle externe ; des capacités qui se recouvrent dans les mêmes régions physiques ne s’additionnent pas. Une marge interne d’au moins 20 % est proposée, à confirmer avec les pics et besoins réels, sans absorber des objets inconnus. Les contraintes statiques incompatibles peuvent faire échouer le build ; la consommation SDK variable exige aussi des contrôles et essais d’exécution.

Les profils prévus sont `internal_min` (sans PSRAM, trace réduite) et, seulement après confirmation du module, `external_trace` (même chemin critique interne, trace externe). Ils définissent explicitement toutes les tailles. La compilation doit échouer pour profil incohérent, dépassement de région, paramètres arithmétiques hors domaine ou mémoire externe requise mais absente.

### 3.3 PSRAM et limites

La RAM externe envisageable doit être supportée par le composant et le module exacts. La carte signalée WROOM-32 n’est pas l’ESP32-S3 de l’architecture initiale et ne doit être présumée ni équipée de PSRAM ni extensible simplement. Les possibilités S3/PSRAM décrites ci-dessous sont conditionnelles au choix d’une cible appropriée, pas une instruction de remplacement de la carte. Une SDRAM parallèle générique n’est pas présumée raccordable. Un espace d’adressage virtuel annoncé ne garantit pas une capacité physique disponible.

Les piles critiques propres, mesures, état de neutre et objets nécessaires cache désactivé restent internes. Les contraintes DMA s’appliquent par périphérique ; les descripteurs DMA sont internes. Une section BSS externe statique peut servir à la trace si démarrage et linker sont validés. L’ajout de PSRAM ne remplace ni le budget interne/DMA ni la qualification de fragmentation ; son usage SDK doit être explicite dans le profil. La trace externe n’est jamais indispensable au retour au neutre.

### 3.4 Preuves obligatoires

Produire carte de liens par région, inventaire de symboles/objets avec tailles/alignements, nomenclature des composants SDK autorisés et configuration figée. Auditer démarrage, connexion, reconnexion, RX, client lent, erreur et arrêt. Vérifier l’absence d’allocateur dans le code propre et attribuer les allocations internes observées aux chemins SDK autorisés ; une simple recherche textuelle ne démontre pas la conformité.

Les traces d’allocation utilisent un stockage statique et couvrent le démarrage dès le premier point techniquement instrumentable, puis fonctionnement, connexions répétées, reconnexions et charge maximale prévue. Si une portion du boot ne peut pas être tracée, la documenter et compléter par carte de liens, sources et mesures avant/après ; aucune couverture complète n’est inventée. Une allocation propre ou hors périmètre SDK est un échec ; une allocation SDK autorisée n’est pas un échec par son seul caractère dynamique.

Mesurer par région/capacité tas libre, minimum historique, plus grand bloc, pics et allocations persistantes après cycles stabilisés. Un recul du plus grand bloc peut révéler une fragmentation même si le total libre reste stable. Distinguer caches SDK attendus et fuite par comparaison à un régime stable, sans réclamer artificiellement un retour strict au niveau du boot. Les budgets et seuils numériques sont fixés avant qualification sur la version retenue ; ils restent inconnus tant que cette campagne n’a pas été menée. Les traces tronquées ou saturées invalident les conclusions qui exigent une couverture complète.

Injecter un refus à chaque création/chemin accessible : initialisation partielle annulée via API SDK, I²C non initialisé → mesure indisponible, démarrage ou session HTTP refusés → acquisition déjà active poursuivie, reconnexions limitées et absence de fuite. Les opérations SDK qui peuvent aborter/redémarrer doivent être identifiées ; sans maîtrise de ce chemin, ne pas garantir la continuité sous toute pénurie. Aucun essai de ressources stables ne remplace cette analyse. Mesurer également piles propres et SDK accessibles, délais d’acquisition et effet de l’instrumentation.

## 4. Contrat UDP proposé — SWR009–SWR011

### 4.1 Principes

UDP unicast sur LAN privé, adresse et port configurés ; port de travail proposé `42420`. Pas de découverte, de fragmentation applicative, de retransmission des mesures ou de backlog d’historique. Une trame représente la dernière mesure. Les sondes sont limitées à 2/s et leur traitement ne bloque pas l’acquisition.

Tous les entiers multioctets sont en **big-endian**. Les signés sont en complément à deux, avec validation avant conversion interne. Une taille différente de celle du type, un champ réservé non nul, une version inconnue, un type inconnu ou des bits de statut inconnus entraînent un rejet sans rafraîchir le watchdog.

### 4.2 Donnée, type 1 — exactement 64 octets

| Offset | Octets | Champ | Sens |
| --- | --- | --- | --- |
| 0 | 4 | magic | ASCII `TVR1` |
| 4 | 1 | version | `1` pour cette proposition |
| 5 | 1 | type | `1` = donnée |
| 6 | 2 | length | `64` |
| 8 | 8 | session | Identifiant de démarrage unique dans la campagne |
| 16 | 4 | sequence | Incrément à chaque tentative d’émission, modulo 2^32 |
| 20 | 4 | flags | Bit 0 : mesure valide ; bit 1 : simulation ; bit 2 : continuité position perdue ; autres = 0 |
| 24 | 8 | sample_us | Horloge monotone source, fin de lecture/production |
| 32 | 8 | tx_us | Même horloge, juste avant remise au transport |
| 40 | 8 | position_counts | Comptage signé observé, non une distance garantie après défaut |
| 48 | 4 | speed_mm_s | Vitesse filtrée signée ; zéro si non valide |
| 52 | 2 | angle_raw | `0..4095` ; zéro si source simulée sans angle |
| 54 | 2 | reserved | Zéro |
| 56 | 4 | overruns | Échéances/écrasements source cumulés, saturants |
| 60 | 4 | errors | Erreurs capteur/transport source cumulées, saturantes |

La session doit changer à chaque redémarrage ; son traitement propre reste statique et ses éventuels appels SDK respectent D-09. Le simulateur utilise un identifiant de campagne configuré. Une collision de session n’est pas un mécanisme de sécurité et doit être détectable dans les campagnes de test.

Le bit de continuité perdue est maintenu par la source jusqu’au changement de session ; le flux V1 ne comporte pas de remise à zéro distante du capteur. Un acquittement local remet seulement à zéro le suivi de position côté hôte. Le déplacement est fondé sur la vitesse valide, pas sur une position réputée absolue.

### 4.3 Sonde/écho, types 2 et 3 — exactement 48 octets

En-tête identique sur 8 octets, longueur `48`, type `2` pour requête et `3` pour réponse. Offsets : session source à 8 (8 octets), nonce de sonde à 16 (8), `t1` hôte à 24 (8), `t2` source à 32 (8), `t3` source à 40 (8). Dans une requête, `t2=t3=0`. La réponse recopie session/nonce/`t1`, prend `t2` à réception et `t3` avant émission. `t4` est mesuré à la réception côté hôte, hors trame. L’hôte n’accepte qu’une réponse attendue, issue de l’adresse configurée et de la session candidate.

Le RTT corrigé du traitement source est `(t4-t1)-(t3-t2)`. Les horloges sont dans le même format microsecondes mais ont des origines différentes : **on ne soustrait jamais directement l’horloge PC à `sample_us`**. Une estimation de décalage source−hôte peut utiliser `((t2-t1)+(t3-t4))/2`, avec incertitude conservatrice `RTT/2` augmentée de la dérive depuis la sonde. L’asymétrie du réseau interdit d’en déduire une latence aller exacte.

L’hôte établit une correspondance d’horloges avec au moins cinq sondes valides et conserve la meilleure incertitude observée, sans réduire artificiellement cette borne par moyenne. Domaine initial proposé : dérive majorée à 200 ppm par horloge et sonde âgée au plus de 2 s ; ces limites doivent être confirmées sur la plateforme. Si cette borne n’est pas établie, aucune commande non nulle n’est admissible et aucune mesure « aller simple » n’est publiée comme fiable.

### 4.4 Admission et fraîcheur

Pour une session établie, accepter une séquence seulement si la différence non signée modulo 2^32 à la dernière acceptée est strictement entre 0 et 2^31. Le cas zéro est un doublon ; le demi-espace supérieur est ancien/ambigu. Les compteurs distinguent doublons et désordre ; une interruption couvrant un demi-espace impose une nouvelle session.

Le `sample_us` doit progresser, ne pas dépasser `tx_us`, et sa traduction dans l’horloge hôte doit fournir un intervalle d’âge dont la borne supérieure est comprise entre 0 et la limite proposée de 50 ms. Une borne inférieure légèrement négative est admise si elle résulte de l’incertitude de correspondance : l’intervalle reste compatible avec un paquet causal. Un futur démontré (borne supérieure négative), une borne supérieure trop ancienne ou une incertitude supérieure à10 ms entraînent le rejet. Le délai interne `tx_us-sample_us` reste également sous sa limite configurée. Aucun timestamp incohérent dans le domaine source n’est accepté. Cette correction de la proposition initiale est enregistrée sous D-06.

Une nouvelle session ou une reprise après timeout remet le récepteur au neutre ; les anciennes trames, même reçues maintenant, ne réarment rien. La fenêtre de socket est drainée avec un budget fixe ; le mode d’armement attend ensuite des données récentes admises et une confirmation locale.

Le checksum UDP/IP protège seulement les erreurs de transport détectables, pas l’authenticité. Aucun CRC maison n’est substitué à une authentification. La V1 est limitée au LAN maîtrisé et au couple IP/port configuré ; réseau hostile et chiffrement applicatif nécessitent une nouvelle décision d’architecture et de mémoire.

## 5. États et retour au neutre — SWR012, SWR018

### 5.1 Embarqué

`BOOT` → `NO_REFERENCE` → `MEASURING` ; toute erreur donne `FAULT`. `NO_REFERENCE` et `FAULT` publient une mesure invalide, vitesse nulle si le transport est disponible. Pour sortir d’un défaut, obtenir un diagnostic sain et une nouvelle référence puis une paire d’échantillons cohérente. Un redémarrage change de session. Aucun lissage ou tentative réseau ne maintient artificiellement une ancienne mesure valide.

### 5.2 Hôte

| État | Sortie | Transition |
| --- | --- | --- |
| `DISARMED` | Axe zéro | L’utilisateur demande la préparation locale |
| `SYNCING` | Axe zéro | Session/configuration vérifiées, horloges bornées, trois données fraîches consécutives valides |
| `READY` | Axe zéro | Confirmation locale explicite → `ARMED` |
| `ARMED` | Axe issu de la dernière donnée fraîche | Toute invalidité/expiration/session nouvelle/commande d’arrêt → `FAULT` |
| `FAULT` | Axe zéro, cause mémorisée | Acquittement local → `DISARMED`, sans réarmement automatique |

Un datagramme mal formé ou hors ordre ne prolonge jamais la durée de vie de la commande. Une donnée capteur valide arrivée dans l’ordre mais explicitement marquée invalide provoque le neutre et le défaut. Les rejets du réseau non attribuables à la source attendue sont comptés ; ils ne permettent pas à un tiers de prolonger ou réarmer un mouvement.

Le watchdog hôte utilise uniquement l’horloge monotone locale et la dernière donnée nouvelle acceptée ; cible proposée 100 ms, tâche de contrôle au plus toutes les 10 ms. Le contrôle d’âge peut neutraliser plus tôt. À la fermeture normale, publier le neutre avant arrêt.

L’adaptateur SteamVR possède **son propre watchdog**, indépendant du processus récepteur. Si ce dernier s’arrête ou si son IPC ne progresse plus, l’adaptateur publie zéro sous 110 ms proposés. L’IPC local transporte une séquence et une date monotone hôte ; seules des mises à jour réellement nouvelles prolongent la commande. Le récepteur ne répète pas une ancienne vitesse en la datant de l’instant courant. Lorsqu’un runtime/OS suspend l’exécution du pilote lui-même, on ne garantit pas un délai mural strict : ce cas doit être observé et signalé, sans revendiquer une fonction de sécurité mécanique.

### 5.3 IPC récepteur vers adaptateur proposé

UDP local uniquement, destination `127.0.0.1:42421`, adresse configurable localement avant lancement. Un seul producteur choisi, aucun socket lié aux interfaces externes, aucune découverte. L’absence d’authentification protège seulement contre le réseau distant ; un processus local hostile est hors périmètre V1.

Trame fixe 40 octets big-endian : magic `TVRC` à 0 sur 4 octets ; version 1 à 4 sur 1 ; flags à 5 sur 1 (bit 0 armé, autres 0) ; longueur 40 à 6 sur 2 ; epoch récepteur à 8 sur 8 ; séquence à 16 sur 4 ; vitesse signée mm/s à 20 sur 4 ; `host_sample_us` à 24 sur 8 ; réservé 0 à 32 sur 8. L’epoch change à chaque lancement du récepteur. La date représente l’admission de la donnée source correspondante dans l’horloge monotone hôte commune, pas la réémission IPC. La séquence ne progresse que pour une nouvelle donnée source admise ou un événement de neutre ; répéter le même état ne rafraîchit rien.

Une trame désarmée exige vitesse 0. Toute nouvelle epoch force d’abord le neutre et exige observation d’une trame désarmée puis un armement local réalisé par la machine hôte ; une epoch ne transporte pas implicitement le mouvement précédent. L’adaptateur vérifie version/taille/réserves, séquence nouvelle, date non future et âge≤100 ms, puis applique son watchdog local 100 ms contrôlé au plus toutes les 10 ms. La date commune repose sur le même compteur monotone système (QPC Windows ou CLOCK_MONOTONIC Linux), avec unité/arrondi spécifiés au port ; sinon l’IPC reste un jalon d’intégration ouvert. Il n’existe qu’une commande courante, sans file de reprise.

Après timeout ou défaut de validité IPC, l’adaptateur verrouille le neutre **même si l’epoch ne change pas**. Une nouvelle trame armée ne suffit pas à reprendre : il faut d’abord une trame désarmée observée, puis une nouvelle transition d’armement local. L’utilisateur doit donc désarmer puis réarmer le récepteur si celui-ci était resté armé pendant la coupure IPC. Les séquences, dates et limites de fraîcheur restent vérifiées à chaque transition. Ce verrou empêche qu’une reprise locale de communication réactive seule la locomotion.

## 6. Récepteur, simulateur et métriques — SWR013–SWR016, SWR020–SWR021

Le récepteur dispose d’une seule commande courante, d’un budget de lecture par cycle, de compteurs fixes et d’une file de journal bornée. Sous saturation, il jette les anciennes données et compte les rejets ; il doit exécuter son watchdog avant tout nouveau lot de paquets. Le socket du pilote est local uniquement. Une entrée ne sélectionne pas une adresse de commande arbitraire.

Le simulateur reproduit le contrat ci-dessus et expose vitesse constante signée, rampe, sinusoïde, arrêt, défaut capteur et redémarrage/session. Il fournit une graine et un scénario enregistrés pour injection de perte, retard, jitter, duplication, désordre, corruption de champs et interruption. Il peut envoyer à distance pour tester un vrai réseau ; un essai loopback ne valide pas le Wi-Fi.

Les résultats rapportent séparément :

- RTT brut et corrigé, p50/p95/p99/max, avec nombre de sondes et timeouts ;
- intervalle d’arrivée des paquets nouveaux admis et variation absolue par rapport à la période nominale, avec percentiles (c’est la définition locale du jitter retenue) ;
- estimation de délai aller et borne d’erreur uniquement lorsque les horloges sont bornées ; sinon champ « non disponible » ;
- reçus bruts, reçus admis, doublons, désordre, invalides, trous de séquence provisoires et pertes finales rapprochées du journal d’émission du simulateur ;
- délais arrêt/neutre, durée des défauts, nombre de réarmements et débordements ;
- échéances acquisition/émission et écarts `tx_us-sample_us`, distincts du réseau.

Un trou constaté immédiatement est provisoire ; un paquet tardif peut combler la statistique de perte sans devenir une commande admissible. Le taux de perte final utilise la plage effectivement émise et une fenêtre de clôture enregistrée. Les compteurs d’erreurs source ne sont pas confondus avec pertes réseau. En session matérielle sans journal émetteur complet, qualifier le taux calculé d’estimation fondée sur les séquences.

Les journaux de test sont bornés en taille/durée ; les percentiles de qualification côté PC sont calculés sur des données explicitement délimitées. Les valeurs négatives impossibles du RTT, un changement de fréquence d’horloge ou une incertitude excessive invalident l’observation au lieu de la ramener artificiellement à zéro.

## 7. SteamVR et plateformes — SWR017–SWR019

Le premier essai SteamVR utilise un périphérique virtuel explicitement identifié et une application de test choisie pour lire son axe. Le pilote OpenVR pourra publier un composant scalaire via les API documentées de création/mise à jour d’entrée et un profil de binding explicite. La classe de périphérique, les rôles et les chemins d’entrée doivent être validés ensemble, sans usurper un contrôleur réel ou casser ses bindings.

La commande proposée est `y = clamp(speed_mm_s / full_scale_mm_s, -1, 1)`, avec axe `x=0`, saturation signalée et sens calibré. `full_scale_mm_s` est strictement positif, vérifié avant toute division, et explicitement consigné ; il n’affirme pas une équivalence physique en m/s dans le jeu. Aucun déplacement de pose HMD, injection clavier ou mouvement forcé d’un contrôleur physique n’est une solution implicite.

Une application qui lit l’axe confirme la chaîne d’entrée. Pour confirmer la locomotion d’un jeu, il faut encore vérifier bindings, main/périphérique sélectionné, direction de locomotion et coexistence avec les contrôleurs existants. Documenter les versions exactes et les limites ; une réussite ne s’étend pas aux autres jeux.

Matrice initiale : Windows x86-64 hôte SteamVR à qualifier ; Linux x86-64 hôte SteamVR à qualifier ; streaming PC vers Steam Frame à qualifier séparément ; autonome Steam Frame ARM64 hors promesse V1, étude ultérieure. Le récepteur portable ne rend pas un pilote compilé pour x86-64 compatible ARM64. Les API SDK seront figées par commit/version au build, indépendamment de la référence documentaire `master`.

## 8. Configuration, builds et traçabilité — SWR022–SWR027

Le firmware futur utilise C11, types fixes, calcul en virgule fixe et l’intégralité des règles C utilisateur. Les paramètres numériques portent des noms de configuration, une unité, une borne, un profil et une justification. Les erreurs ont un code explicite et une action de neutre documentée. Les buffers des messages de diagnostic sont fixes et leur formatage doit être audité sans allocation.

Les éléments suivants seront figés pour chaque build : référence carte/module et capteur, versions/commits SDK et dépendances, compilateur, configuration RTOS, tailles des objets et piles, région mémoire de chaque objet, fréquence acquisition/émission, domaine mécanique, timeouts, fenêtre du filtre et format réseau.

Pour chaque exigence, Doorstop conserve ID stable, origine, statut d’autorité, formulation et méthode de vérification ; chaque SWR est reliée à au moins une REQ et chaque TST à au moins une SWR. Les tests sont **spécifiés, non exécutés** dans ce dossier. Les empreintes de revue éditoriale ne remplacent pas l’acceptation produit.

Tout changement conserve la justification et les critères antérieurs, leurs preuves et les essais à rejouer. Les choix non résolus sont dans le registre de décisions. Une licence recommandée n’autorise aucune redistribution sans vérification des titulaires et dépendances.
