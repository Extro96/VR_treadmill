# Plan de réalisation du premier POC banc capteur

Objectif : roue et aimant → AS5600 → ESP32 → routeur Wi-Fi → navigateur affichant les mesures et diagnostics.

Donner les prompts dans l’ordre. Commencer l’étape 1 dans le chat contenant les règles C intégrales ; elle les rendra disponibles dans le dépôt pour les étapes suivantes. Chaque prompt réalise uniquement son lot, livre un compte rendu et s’arrête.

## Cadre commun

Chaque étape applique AGENTS.md, la décision D-09 dans [les décisions](decisions.md), les trois documents de [conception détaillée](conception-detaillee/index.md), puis le compte rendu de l’étape précédente.

Règles permanentes :

- Code applicatif, données et tâches propres statiques ; allocations internes SDK autorisées selon D-09, inventoriées et qualifiées. Cette exception est déjà acceptée.
- C11 et règles C intégrales du projet ; code, noms et Doxygen en anglais, explications du projet en français.
- Implémentation par le spécialiste compétent, vérification indépendante par tester, coordination par le maître. Respecter les propriétaires des fichiers et limiter les écritures parallèles à des périmètres disjoints.
- Conserver les identifiants et l’historique Doorstop. Utiliser l’outillage sécurisé de tools/docs pour ses contrôles.
- Périmètre limité au banc capteur : pas de SteamVR, pilote PC, UDP de locomotion, moteur, PSRAM présumée ou changement implicite de carte.
- Séparer code réalisé, tests sans matériel et validation physique. Une compilation ne prouve pas un fonctionnement sur carte ; un test simulé ne qualifie pas le capteur.
- Conserver les critères précédents et leurs résultats. Ne pas diminuer un critère après échec pour obtenir une réussite.
- Chaque compte rendu est enregistré dans docs/suivi-poc/etape-NN.md : fichiers, versions, commandes et résultats, décisions, contrôles impossibles, retour arrière et éléments utilisables par la suite. Ne pas inventer une identité Git ; l’absence de commit ne bloque pas les travaux disponibles.
- Une preuve physique en attente ne bloque que les essais qui en dépendent. Les tests logiciels requis par l’étape suivante doivent, eux, avoir réussi.

Les chemins d’implémentation proposés sont à confirmer à l’étape 1.

| Étape | Responsable principal | Dépendance logicielle | Résultat de sortie |
| --- | --- | --- | --- |
| 1 | architect | Dossier actuel | Choix d’intégration et entrées matérielles explicites |
| 2 | devops_engineer | 1 | Projet compilable et tests hôtes exécutables |
| 3 | embedded_c_developer | 2 | Cœur de rotation testé sans capteur |
| 4 | embedded_c_developer | 2 | Pilote AS5600 testé et diagnostic série prêt |
| 5 | embedded_c_developer | 3 et 4 | Acquisition périodique et snapshot cohérent |
| 6 | embedded_c_developer | 5 | Connexion au routeur et API sur source simulée |
| 7 | javascript_typescript_developer ; intégration par embedded_c_developer | 6 | Page de diagnostic testée sans roue |
| 8 | embedded_c_developer ; vérification par tester | 5 à 7 et banc disponible | Mesures physiques et réglages documentés |
| 9 | tester ; corrections par les spécialistes | 6 à 8 | Qualification mémoire, réseau et défauts |
| 10 | tester puis devops_engineer | 9 | Recette et livraison reproductible |

Les étapes 2 à 7 permettent d’avancer pendant la construction de la roue. Le flash, les premières lectures et la qualification réseau sur ESP nécessitent une carte identifiée et accessible. Le simulateur permet de vérifier le logiciel en attendant ; il ne remplace pas ces preuves physiques.

## 1 Préparer les décisions et le profil matériel

Prompt à donner dans le chat actuel :

~~~text
Dans le dépôt ., applique le cadre commun de docs/plan-action-poc-banc.md et réalise uniquement l’étape 1 avec l’architecte, les scouts utiles et une revue indépendante.

Vérifie les informations disponibles sur la carte annoncée WROOM-32, le module AS5600, les broches, tensions, résistances de tirage et moyens de connexion au PC. Demande uniquement les informations réellement manquantes. Leur absence ne doit pas bloquer le travail sans matériel.

Archive fidèlement les règles C intégrales fournies dans ce chat dans docs/regles-developpement-c.md, puis référence-les dans la partie projet d’AGENTS.md sans modifier son bloc géré. D-09 reste prioritaire sur l’ancien recours générique à malloc.

Fige les chemins des modules, le SDK et les outils proposés, ainsi que l’intégration HTTP standard : tâches, callbacks, propriétaires et synchronisations. Analyse la compatibilité du budget I²C proposé de 400 µs avec les API à timeout en millisecondes. Documente un profil initial réaliste et ses critères de vérification, sans présenter les valeurs proposées comme déjà qualifiées.

Établis l’inventaire mémoire initial : stockages propres statiques, piles et objets de nos tâches, ressources SDK configurées et réserve SDK prévisionnelle explicitement non qualifiée. Cette estimation doit précéder le premier build ; les mesures réelles viendront aux étapes 5 et 6, puis la qualification à l’étape 9. Ne présente pas cette réserve comme un quota strict par composant.

Livre une décision technique, la liste des entrées encore ouvertes, les lots, leurs propriétaires et les critères de sortie. Distingue ce qui est prêt à développer, à flasher et à qualifier. Aucun firmware dans cette étape. Préserve les formulations antérieures et fournis le retour arrière documentaire. Enregistre le compte rendu puis arrête-toi.
~~~

## 2 Créer le socle de build reproductible

~~~text
Dans ., applique le cadre commun de docs/plan-action-poc-banc.md et réalise uniquement l’étape 2 après lecture du résultat de l’étape 1.

Confie à devops_engineer le socle ESP-IDF dans firmware/, la configuration versionnée, les commandes de build et l’exécution des futurs tests C sans matériel. Prévois tests/host/ et un formatage compatible avec nos règles C, avec clang-format 15 ou ultérieur si un fichier compatible est utilisé. Le développement C éventuel appartient au spécialiste embarqué. N’ajoute ni pilote capteur ni réseau.

Prévois les identifiants Wi-Fi dans un fichier local exclu du dépôt ; aucune valeur réelle dans les exemples ou journaux, aucun mot de passe demandé dans le chat. N’ajoute pas de dépendance à la PSRAM.

Compile le projet minimal pour la cible retenue et exécute un test hôte minimal. Si la cible physique n’est pas confirmée, distingue clairement le profil de compilation provisoire de ce qui peut être flashé.

Livre versions exactes, commandes, résultats, limites et procédure de restauration du socle précédent. Fais vérifier indépendamment la reproductibilité, actualise la documentation et le compte rendu puis arrête-toi.
~~~

## 3 Implémenter le cœur de rotation sans matériel

~~~text
Dans ., applique le cadre commun de docs/plan-action-poc-banc.md et réalise uniquement l’étape 3 sur le socle de l’étape 2.

Confie à embedded_c_developer les types et fonctions de rotation_core, indépendants d’ESP-IDF et du réseau, avec stockage fourni statiquement. Implémente angle, déroulement, vitesse filtrée, accélération datée, repos, phases et inversion selon la conception.

Le développeur fournit ses tests de composant ; tester vérifie indépendamment les références numériques, les deux sens, le passage de tour, le demi-tour ambigu, les temps irréguliers, le rebasage, les dépassements et le remplissage des fenêtres. Vérifie qu’une accélération maintenue n’est pas redatée et que la classification utilise la variation du module de vitesse.

Compile pour l’hôte et la cible, contrôle avertissements, formatage et règles C. Ne modifie ni I²C ni HTTP.

Livre les résultats, la couverture SWR/TST et les paramètres à calibrer physiquement. Retour arrière limité aux modules et tests de ce lot. Enregistre le compte rendu et arrête-toi.
~~~

## 4 Réaliser le pilote et la première lecture capteur

~~~text
Dans ., applique le cadre commun de docs/plan-action-poc-banc.md et réalise uniquement l’étape 4 après le socle de l’étape 2.

Confie à embedded_c_developer le port I²C/temps et angle_sensor. Utilise le SDK retenu selon D-09. Implémente les transactions bornées, angle brut, STATUS, AGC, magnitude, traduction des erreurs et nettoyage des créations partielles. Aucune programmation OTP ni modification permanente du capteur.

Teste les réponses simulées, NACK, transferts courts, timeouts et états magnétiques. Prépare un diagnostic série simple, sans estimation ni Wi-Fi, et une procédure de câblage et de flash pour la carte confirmée.

Si le matériel est accessible et identifié, accompagne le flash puis relève les premières valeurs et les passages de tour dans les deux sens. Sinon termine le code et les tests disponibles, puis marque uniquement la validation physique en attente.

Fais relire le pilote par tester, conserve les captures utiles et les limites de cohérence des deux octets. Fournis la restauration du firmware précédent sans effacement global inutile. Enregistre le compte rendu et arrête-toi.
~~~

## 5 Intégrer acquisition supervision et snapshots

~~~text
Dans ., applique le cadre commun de docs/plan-action-poc-banc.md et réalise uniquement l’étape 5 après les modules logiciels des étapes 3 et 4.

Confie à embedded_c_developer l’intégration applicative : configuration, tâches propres statiques, ordonnancement, diagnostics échelonnés, calcul et publication d’un snapshot cohérent. Fournis deux profils explicites, source réelle et source simulée, sans confondre leurs résultats.

Vérifie les échéances manquées sans rattrapage en rafale, les diagnostics répartis dans le budget, l’invalidation après défaut, la reprise rebasée, les compteurs saturants et la copie non bloquante. Le réseau futur ne doit pas posséder l’état de l’estimateur.

Fais tester indépendamment la concurrence et les motifs de données liés. Compile et produis une sortie série bornée montrant mesures, validités, âges et erreurs. Ne développe pas encore HTTP. L’absence du capteur ne bloque pas les vérifications sur source simulée.

Livre l’inventaire des stockages et piles, la carte mémoire et les résultats obtenus. Retour arrière : diagnostic de l’étape 4. Enregistre le compte rendu et arrête-toi.
~~~

## 6 Connecter le routeur et exposer les mesures

~~~text
Dans ., applique le cadre commun de docs/plan-action-poc-banc.md et réalise uniquement l’étape 6.

Confie à embedded_c_developer l’intégration STA et HTTP standard décidée à l’étape 1. Commence avec la source simulée de l’étape 5 pour ne pas attendre la roue. Identifie ce profil dans les preuves, la console et la future page, sans modifier silencieusement le contrat JSON.

Implémente obtention de l’IP, annonce série, reconnexions bornées et /api/snapshot. Respecte le schéma, les valeurs nulles, les dates 64 bits en chaînes et les buffers propres statiques. Traite correctement la tâche HTTP du SDK, les copies et les propriétaires des compteurs.

Fais vérifier indépendamment tailles extrêmes, client lent, requêtes invalides, arrêt/reprise réseau et continuité d’acquisition. Relève une première caractérisation mémoire, sans la présenter comme un budget déjà qualifié. Sans carte accessible, exécute les tests possibles et distingue les essais réseau restant en attente.

Livre les commandes d’accès, la configuration locale des secrets, les captures et le rollback vers l’étape 5. Enregistre le compte rendu et arrête-toi après l’API.
~~~

## 7 Réaliser la page de diagnostic

~~~text
Dans ., applique le cadre commun de docs/plan-action-poc-banc.md et réalise uniquement l’étape 7.

Confie à javascript_typescript_developer les ressources web et à embedded_c_developer leur intégration en flash, avec des fichiers et responsabilités distincts. Implémente les fonctions clientes de docs/conception-detaillee/reseau-visualisation.md, sans CDN ni service externe. La page initiale doit être autonome.

Affiche angle, vitesse, accélération, phases, sens, validités, âge, diagnostic magnétique et compteurs. Respecte une requête en vol, l’historique borné et le vieillissement visuel indépendant des réponses. Une dérivée conservée au même centre reste une estimation maintenue ; une valeur invalide crée une lacune.

Fais tester par tester les données simulées, doublons, redémarrages, délais, coupures, entiers extrêmes et réponses mal formées. Vérifie le rendu dans un vrai navigateur. Sans carte, utilise une source de réponses locale reproduisant le contrat, sans revendiquer une validation Wi-Fi.

Livre captures, résultats et intégration compilable. Aucun résultat simulé ne doit être présenté comme mesure réelle. Retour arrière : API seule de l’étape 6. Enregistre le compte rendu et arrête-toi.
~~~

## 8 Valider le banc physique et régler la mesure

~~~text
Dans ., applique le cadre commun de docs/plan-action-poc-banc.md et réalise uniquement l’étape 8 quand le banc physique est disponible.

Sous responsabilité embedded_c_developer, raccorde le profil de source réelle à la chaîne complète ; tester pilote les critères de vérification. Confirme carte, câblage, alimentation, binaire et paramètres avant les essais.

Prépare puis accompagne les manipulations que je réaliserai : repos, rotation dans les deux sens, passage de tour, accélération, décélération, inversion, éloignement de l’aimant et défaut I²C contrôlé. Vérifie dates, validités, erreurs et reprises dans la page et les traces.

Mesure bruit et délais, puis propose des seuils et fenêtres justifiés. Ne considère pas une rotation manuelle comme une référence métrologique d’accélération : précise ce qui est vérifiable avec ce banc et les moyens supplémentaires nécessaires pour mesurer une précision.

Sans accès au matériel, livre la procédure et attends les observations nécessaires sans inventer un résultat. Archive le profil précédent pour rollback. Enregistre les observations, réglages, critères à rejouer et limites, puis arrête-toi.
~~~

## 9 Qualifier mémoire réseau et défauts

~~~text
Dans ., applique le cadre commun de docs/plan-action-poc-banc.md et réalise uniquement l’étape 9 sur la chaîne issue de l’étape 8.

Confie à tester la qualification indépendante et aux spécialistes les corrections éventuelles. Ne modifie pas les critères pour faire passer un échec.

À partir de la caractérisation obtenue, arrête avant campagne les charges, durées, marges et enveloppes mémoire justifiées, dans les décisions déjà acceptées. Tout changement matériel de critère doit suivre son autorité et conserver l’historique. Vérifie absence d’allocateur applicatif, allocations SDK inventoriées, minimum libre, plus grand bloc, fragmentation, stabilisation après cycles et échecs de création accessibles.

Teste routeur absent, reconnexions répétées, client lent, saturation HTTP, capteur défaillant et vieillissement de l’interface. Vérifie l’acquisition active et conserve tout abort ou redémarrage comme défaut. Une mesure de tas stable ne prouve pas une borne absolue.

Livre procédures reproductibles, traces, configuration et verdicts. Si un moyen manque, déclare le cas en attente. Retour arrière : profil validé de l’étape 8. Enregistre le compte rendu et arrête-toi.
~~~

## 10 Effectuer la recette et livrer le POC

~~~text
Dans ., applique le cadre commun de docs/plan-action-poc-banc.md et réalise uniquement la recette finale du premier POC.

Confie à tester une recette de bout en bout sur la carte et le banc identifiés : démarrage à froid, lecture physique, connexion au routeur, affichage, défauts et reprise. Réutilise les preuves valides de l’étape 9 ; ne répète une campagne longue que si un changement, un échec ou une couverture manquante le justifie. Réalise l’endurance une seule fois sur le binaire final, selon les conditions arrêtées avant campagne.

Après les résultats, confie à devops_engineer la livraison reproductible : sources, versions, configuration sans secrets, binaire identifié, empreintes, procédure de build/flash, utilisation et restauration du précédent binaire. Vérifie licences et notices avant redistribution ; aucune publication externe n’est demandée.

Actualise Doorstop, les rapports et la matrice des exigences réalisées, testées, validées ou ouvertes. Ne déclare aucune compatibilité SteamVR ni performance hors essais.

Livre une synthèse des critères satisfaits, défauts et limites. Si un critère requis échoue, fournis sa reproduction et le lot correctif plutôt que déclarer le POC validé. Enregistre le bilan final et arrête-toi.
~~~

## Entrées physiques à confirmer

- Référence complète de la carte, liaison série et brochage réellement retenu.
- Variante du module AS5600, alimentation et résistances de tirage.
- Réseau du routeur compatible avec la carte ; identifiants conservés localement.
- Disponibilité du banc et, pour une mesure de précision, moyen de référence adapté.

Ces entrées conditionnent les profils matériels, le flash et les essais physiques. Elles n’empêchent pas le développement du calcul ni les tests logiciels et navigateur sur données simulées.
