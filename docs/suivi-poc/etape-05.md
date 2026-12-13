# Étape 5 — acquisition, supervision et snapshots

## État courant — 30 novembre 2026

Le socle logiciel de l’étape 5 est implémenté et testé hors matériel. Les neuf tests hôtes passent ; la vérification indépendante D-18 compte 4 842 contrôles sans échec. Les profils réel et simulé compilent avec ESP-IDF 6.1.1. Le candidat final D-18 n’a pas été exécuté sur carte. Les erreurs des essais réels antérieurs restent des échecs historiques ; la cause de démarrage supposée n’est pas démontrée.

L’utilisateur demande explicitement de cesser les investigations I²C et d’avancer sur les étapes suivantes, ESP32 débranché. Il déclare le banc fabriqué et fonctionnel ; cela ne constitue pas une nouvelle mesure enregistrée. La validation physique est donc différée et ne bloque plus la livraison du socle logiciel pour les étapes 6 et 7 sur source simulée. Aucun seuil I²C, compteur ou verdict ancien n’est modifié. Aucune opération série ou flash n’est prévue dans cette reprise.

Inventaire final D-18 : snapshot 216 octets ; application 1 224 octets ; console 1 160 octets ; deux piles de 4 096 octets ; deux TCB de 100 octets ; contrôleur 40 octets ; backend réel 12 octets ou simulé 56 octets. Total propre modifiable : **10 828 octets réel / 10 872 octets simulé**. Les tableaux plus anciens ci-dessous restent des étapes historiques, remplacés pour le candidat courant par cet inventaire. Les allocations SDK et pics de pile ne sont pas qualifiés par cette somme.

Images compilées D-18 : réel `D8BFE7F9E4F3A3059209AD06894C1CFA02DB2DEF7524046B923E16CBC2443739` (175 280 octets), simulé `2C2E1F91F4802364481BC52776FE6FB974463B73DBACEE2012DE9743AD5A1D5B` (151 184 octets). Le dernier état matériel vérifié est le diagnostic Obs2 de l’étape 4, application `4E8BC0E0F6C7DFA1D519A61D3AF4C362A83DFED35E0796ED0FCB4B261BCA90F9` ; aucun état nouveau n’est inféré depuis le débranchement.

Portes : G0–G5 réalisés ; G6 logiciel indépendant passé, G6 physique différé et ancien échec conservé ; G7 limité à la livraison logicielle et à la continuation sans matériel. Aucune validation complète sur cible n’est revendiquée. [Build et restauration](etape-05-build.md), [validation](etape-05-validation.md). Promotion logicielle effectuée et vérifiée le 30 novembre 2026 : 33 fichiers, manifeste `5007808B793FF79EA2F5024EF90E1B46AA941CDA341AD9C329C0CE8B2A060A23`. Une copie figée est conservée sous `work/step05-delivery-snapshot-20261130-1640` ; la sauvegarde de restauration du dépôt est `work/apply-step05-backup-20261130-164155-599`. Aucun flash n’a été effectué.

## Historique conservé


25 novembre 2026. Périmètre : étape 5 uniquement de `docs/plan-action-poc-banc.md`. État initial G0/G1 : préparation ; aucune intégration n’est encore livrée.

## Cadre et critères de sortie G0

L’utilisateur a autorisé explicitement la poursuite de cette étape sous son seuil de quota de 35 %. Le travail reste limité aux profils réel et simulé, à l’intégration du capteur et du cœur de rotation, à la supervision, aux copies cohérentes et à la console série. Aucun HTTP, Wi-Fi, UDP, SteamVR ni changement de matériel ou dépendance PSRAM.

Classification : travail conséquent, avec ordonnancement et concurrence entre tâches, donc portes G0–G7. Application et tâches propres statiques ; seules les allocations internes SDK inventoriées relèvent de D-09. ESP-IDF 6.1.1 et cible `esp32` conservés ; GPIO21/SDA, GPIO22/SCL, DIR à GND. Les observations physiques de l’étape 4 et leurs limites restent historiques.

Critères : une seule acquisition par échéance due, sauts comptés sans rattrapage ; diagnostics limités au budget existant ; invalidation sur défaut et reprise sans dérivée traversant le défaut ; compteurs saturants et transitions de phase conservés ; publication et copie par une tentative atomique non bloquante ; cohérence des champs vérifiée sous concurrence ; âges et validités calculés sans lecture partagée non protégée. Les deux profils identifient explicitement leur source. La console montre mesures, âges, validités et erreurs avec stockage et émission bornés, hors acquisition.

Les vérifications requises sont les tests composants du développeur, les tests indépendants de concurrence et d’intégration du testeur, le formatage C, les compilations hôte/cible, la vérification du caractère réellement sans verrou des atomiques cible, l’inventaire des stockages/piles, la carte mémoire et le contrôle documentaire Doorstop sans mutation d’exigences. Les observations physiques et les tests simulés sont rapportés séparément. Les limites mécaniques/calibrations restent à qualifier.

## Référence et retour arrière

Copie de travail : `C:/Users/{utilisateur}/Documents/Codex/work/treadmill-etape05`. La référence initiale recense 240 fichiers, dont 94 fichiers d’exigences, avec comparaison SHA-256 entre le dépôt, le staging et `work/rollback-etape04-sources`. Empreinte de `baseline.json` : `FE98FF63B3D037088D9B5ECB9795571CE1744FCD28A5E7BAD3355953569EAC00`.

Le retour arrière logiciel restitue uniquement les fichiers modifiés de cette référence et retire les ajouts du lot. Le diagnostic `sensor-diag` de l’étape 4 est conservé. Aucun effacement global de flash n’est requis. Toute éventuelle écriture matérielle devra disposer de sa sauvegarde des secteurs affectés et de ses vérifications propres avant flash.

Le dépôt original présente actuellement `git status: operation must be run in a work tree`. Ce problème préexistant est conservé ; aucune réparation Git ni identité de commit n’est inventée.

## Portes

G0 : critères ci-dessus. G1 : référence et points d’intégration relevés ; synthèse documentaire en cours. G2/G3/G4 : en cours, aucun code de production autorisé à ce stade. G5/G6/G7 : non exécutées.

## Décision G3

G1 livré : socle, interfaces et contrats repérés, baseline et exigences préservées. G2 livré par architect dans `docs/conception-detaillee/acquisition-etape05.md`. G3 accepté par le maître dans D-14 : intégration minimale, CAS en tentative unique sous preuve cible, console SDF1 dans la réserve globale et jeton de session non cryptographique sans persistance. Les critères G0 et les paramètres D-10 ne sont pas réduits. G4 est confié à la fonction de planification ; G5 reste en attente de cette matrice.

## Plan G4

Référence de contrat : [D-14](../decisions.md#d-14---acquisition-supervision-et-snapshots-de-létape-5) et [conception de l'étape 5](../conception-detaillee/acquisition-etape05.md). Le maître valide les lots et consigne G5/G6 séparément. Les exigences et verdicts historiques restent inchangés. Sont exclus Wi-Fi, HTTP, UDP, SteamVR, PSRAM, NVS et les changements de matériel, de `angle_sensor`, du port I²C ou de `rotation_core` sans retour approuvé à G1/G2.

| Lot | Responsable | Périmètre | Interface commune | Dépend de | Vérificateur indépendant | État initial |
| --- | --- | --- | --- | --- | --- | --- |
| L1 Intégration embarquée | `embedded_c_developer` | Orchestration, snapshot, simulation, console, tests composants | F01–F08, F23–F25, F29, F14 existante, SDF1 | D-14 | `tester` | À démarrer après G4 |
| L2 Intégration build et livraison | `devops_engineer` | Profils, CMake, scripts, preuves binaires, mémoire et restauration | Sélection de source au build, cibles CTest, binaire ESP32 | D-14, chemins et symboles annoncés par L1. Preuves finales après L1 | `tester` | À démarrer après G4 |
| L3 Validation indépendante | `tester` | Scénarios, tests et preuves hôte/cible | Contrat D-14, binaires L2, observations cible | D-14 pour préparation, L1/L2 pour verdict | Le maître contrôle l'indépendance et les preuves | Préparation après G4 |

### L1 — Intégration embarquée

- Périmètre d'écriture : `firmware/main/bench_main.c`, `firmware/main/{bench_app,bench_runtime,bench_console}.c`, leurs en-têtes nécessaires dans `firmware/main/include/`, `firmware/components/bench_snapshot/{bench_snapshot.c,include/bench_snapshot.h}`, `firmware/components/sensor_port/{sensor_port_simulated.c,include/sensor_port_simulated.h}`, `firmware/components/bench_types/include/bench_types.h` pour les seuls codes nécessaires, et `tests/host/test_bench_acquisition_component.c`. Aucun changement du codec SDF1 ni des implémentations capteur, I²C ou rotation existantes. Annoncer à L2 les unités et symboles de sélection et à L3 les points d'injection existants. Tout crochet cible nécessaire reste dans les fichiers L1, strictement conditionné au build de test et coordonné avec L2/L3.
- Acceptation : deux tâches statiques, durée de vie et nettoyage acquittés, mêmes unités et API pour réel/simulé. Une acquisition par échéance due, diagnostics dans le budget F14, rebasage après faute, compteurs saturants, snapshot à valeurs et CAS unique, sortie console SDF1 bornée et étiquetée. Jeton `boot_id` selon D-14.
- Contrôles et remise : tests composants des bornes, du cycle de vie, de la cadence, de l'invalidation et de la reprise, conformité C11 et formatage. Remettre fichiers, commandes, résultats et limites pour revue G6. Retour arrière par retrait des ajouts L1 et restauration de ses fichiers modifiés depuis la référence étape 4.

### L2 — Build, preuve cible et restauration

- Périmètre d'écriture : `firmware/CMakeLists.txt`, `firmware/main/{CMakeLists.txt,Kconfig.projbuild}`, `firmware/components/{bench_snapshot,sensor_port}/CMakeLists.txt`, `firmware/sdkconfig.defaults`, `firmware/profiles/{bench_real,bench_simulated}.defaults`, `tests/host/CMakeLists.txt`, `tests/target/CMakeLists.txt` si nécessaire et `tools/build/{build.ps1,prepare-sensor-rollback.py}` si adaptation nécessaire. Livrer commandes et preuves dans `docs/suivi-poc/etape-05-build.md`. Aucun fichier C, parseur série, secret ou exigence modifié.
- Acceptation : builds reproductibles et séparés pour `bench_real`, `bench_simulated`, `default` inerte et `sensor-diag`. Vérifier cible `esp32`, SDK épinglé, source de chaque image, absence de réseau/PSRAM, inventaire statique D-09/D-10 (stockages, piles, TCB, traces éventuelles, carte mémoire et budget propre nominal de 20 KiB). Auditer `esp_random` sans radio pour la sémantique D-14. Compiler le contrôle d'alignement et du caractère sans verrou, et joindre `nm` et le désassemblage F24/F25 prouvant CAS matériel unique sans attente, boucle ni verrou indirect. Consigner le contrôle `atomic_is_lock_free` sur le mot cible avec L3.
- Contrôles et remise : CTest, builds des quatre profils, extraits des cartes et du désassemblage, offsets et vérification de la sauvegarde des seuls secteurs concernés avant toute écriture cible autorisée. Restauration vers l'image initialement présente, avec redémarrage et vérification des secteurs. Aucun effacement global. Retour G1/G2 si atomique incompatible, budget dépassé ou restauration incertaine.

### L3 — Vérification indépendante

- Périmètre d'écriture : `tests/host/test_bench_acquisition_independent.c`, `tests/target/test_bench_acquisition_multicore.c` si nécessaire, et `docs/suivi-poc/etape-05-validation.md`. Le raccordement CMake revient à L2. Le code de production reste en lecture seule.
- Acceptation et contrôles hôte : motifs de champs liés à une séquence, dates de 64 bits, lecteur suspendu, copie BUSY à destination intacte, publication perdue et reprise, wrap, péremption, compteur saturant et transition entre observations. Scénarios retard, recul, diagnostic hors budget, STATUS défaillant, reprise rebasée et défaillances partielles de démarrage/arrêt. Confirmer la compatibilité du parseur et les bornes d'émission sans bloquer l'acquisition.
- Contrôles cible et remise : confronter la preuve atomique L2 aux premières observations entre les deux cœurs avec console chargée. Relever temps de copie et cadence, marge de pile, minimum/libre et plus grand bloc internes. Identifier séparément source simulée et lecture réelle. Rendre verdict, procédure, résultats, limites et preuves par critère. Distinguer la campagne prolongée de contention et la qualification mécanique de ces observations initiales. Retirer les seules fixtures L3 au retour arrière. Appliquer la procédure L2 à tout flash d'essai.

G4 soumis à la validation du maître. G5 et G6 restent en attente de leurs preuves respectives.

### Approbation G4 et démarrage G5

Le maître approuve la matrice G4 ci-dessus le 25 novembre 2026. L1 appartient au spécialiste embarqué, L2 au DevOps et L3 au testeur indépendant. Les écritures sont limitées au staging et aux périmètres disjoints indiqués ; le dépôt original et ses exigences restent protégés jusqu’à G7. Les deux images d’intégration et les profils antérieurs seront compilés une seule fois après stabilisation des interfaces, puis seulement les contrôles affectés par une correction seront rejoués. L’inventaire et les preuves réelles, et non les estimations de conception, détermineront les états G5/G6/G7.

### Complément G1 — scripts source de build

Le filtre initial de copie avait exclu le répertoire source `tools/build` par homonymie avec les caches de compilation. Avant intégration, DevOps a ajouté ses sept scripts/manifestes, comparés entre original, staging et sauvegarde. Les 240 entrées antérieures restent inchangées et l’ancienne baseline est conservée dans `work/baseline-g1-240.json` avec son empreinte initiale. La référence complète compte désormais 247 entrées, SHA-256 `55994E2F14A58A74FFACC7F10A9915922A660996C5E4B47CD8B2175A93B6184E`. Les 94 fichiers d’exigences restent protégés. Ce complément corrige la couverture de copie, sans modifier les critères ni convertir un ancien résultat.

## Résultat logiciel G5 et revue hors ligne G6

L1 est `implemented` et `tested` : acquisition, supervision, profils de source, publication et lecture par copie, console et contrôle d’arrêt. Les neuf tests hôte passent sous Clang 18.1.8 en C11 strict. Le testeur a vérifié indépendamment les motifs liés avec deux lecteurs, la contention forcée, les âges, la saturation, les échéances et les reprises. Les quatre profils `default`, `sensor-diag`, `bench_real` et `bench_simulated` compilent pour ESP32 sous ESP-IDF 6.1.1. Les avertissements propres restent bloquants ; les inclusions SDK externes concernées sont traitées comme système aux seuls endroits nécessaires. [Builds et commandes](etape-05-build.md), [validation indépendante](etape-05-validation.md)

La première configuration des deux nouveaux profils produisait un CR supplémentaire à chaque LF : les trames de 64 octets applicatifs devenaient 65 octets physiques. Ce constat n’est pas reclassé comme réussite. Les deux profils ont été corrigés avec LF explicite, puis leurs images, configurations résolues et valeurs initiales du VFS UART ont été revérifiées indépendamment. La borne de 64 octets et le protocole SDF1 restent inchangés ; `default` et le diagnostic historique conservent leur configuration. Les captures matérielles vérifieront la borne sur les octets réellement reçus.

Les binaires LF revus sont :

| Profil | SHA-256 de l’application |
| --- | --- |
| `bench_real` | `BC0A52ABFB95D554A63F6B2E38DCF1C39E3BB022D2EF4A7084CDC45EC158EA4D` |
| `bench_simulated` | `6BFFCCFCF92A0C1F8E0E23DF0DD7E4F970C3913B1AB04704EB28B7E76ACC62EE` |

La preuve cible F24/F25 montre une seule tentative matérielle S32C1I par prise, sans boucle de reprise ni verrou allocateur. La primitive porte l’ordre acquire selon la référence ISA ; la libération précède la lecture d’horloge F25. Les accès 64 bits de la vue sont sous protection. Le mot se trouve à l’offset 1100, aligné sur quatre octets. La revue indépendante hors ligne est `pass` ; les observations matérielles et la vérification de restauration restent à joindre avant G7.

### Inventaire statique cible

Valeurs issues du DWARF et de l’ELF des profils livrables, et non somme théorique des champs. Les objets SDK restent séparés.

| Objet propre | Réel, octets | Simulé, octets |
| --- | ---: | ---: |
| Application, incluant état estimateur, deux vues et coordination | 1120 | 1120 |
| Console, incluant sa copie et ses tampons | 1112 | 1112 |
| Deux piles applicatives | 8192 | 8192 |
| Deux TCB applicatifs | 200 | 200 |
| Contrôleur des tâches | 40 | 40 |
| Backend de port | 12 | 56 |
| Total des symboles propres modifiables | 10676 | 10720 |
| Profil constant en flash, hors total modifiable | 80 | 80 |

Chaque vue fait 168 octets ; les deux piles font 4096 octets chacune et les deux TCB 100 octets chacun. Les trois vues sont déjà incluses dans les deux premières lignes et ne sont pas ajoutées une seconde fois. Le total propre reste sous la réserve de 20 Kio. Les régions mémoire globales, alignements, éventuel padding inter-symboles et cartes de liens sont précisés dans le rapport de build. Ces tailles statiques ne qualifient ni les pics de pile ni les allocations internes SDK ; les métriques courtes et leurs capacités mémoire doivent être rapportées séparément.

### Traçabilité de l’intégration

| Exigences / vérifications | Couverture de cette étape |
| --- | --- |
| SWR028–SWR029 / TST023 | Cadence et diagnostics dans le budget, erreurs et données conservées avec validités ; pilote de l’étape 4 réutilisé. |
| SWR030 / TST024 | Cœur de rotation réutilisé, dates réelles, coupure de continuité et reprise rebasée ; référence numérique logicielle et non étalonnage physique. |
| SWR031 / TST025 | Compteurs saturants de phases et transitions visibles entre copies, défaut persistant et rétablissement. |
| Aspects snapshot de SWR034, SWR035, SWR037 / TST027, TST029, TST030 | Cohérence de la copie, BUSY, séquence, âges, cases statiques et console bornée. Aucun HTTP testé ni implémenté. |
| D-09 / SWR025, volet applicable TST004 et TST031 | Inventaire propre/SDK, preuve binaire et refus de ressources du port simulés ; les campagnes prolongées et les injections internes FreeRTOS non réalisées restent distinctes. |

L’API UART VFS peut attendre sous son verrou ou pendant l’émission. Les bornes d’enregistrement, de trame et de fréquence bornent le travail applicatif, pas une durée murale absolue d’un appel SDK bloqué. `console_us` inclut l’encodage et toute l’émission ; il ne représente pas une mesure isolée d’encodage. Les journaux d’erreur I²C internes au SDK peuvent aussi utiliser cette console. Aucune indépendance temporelle absolue sous défaillance de ce chemin SDK n’est revendiquée.

## Échec du premier essai réel et reprise de l’analyse — 26 novembre 2026

G6 matériel réel est en échec ; G7 reste fermé et aucun fichier de l’étape 5 n’a été promu dans le dépôt original. Le candidat réel LF `BC0A52ABFB95D554A63F6B2E38DCF1C39E3BB022D2EF4A7084CDC45EC158EA4D` est actuellement installé sur COM3. Son écriture et sa relecture sont conformes ; ce résultat ne vaut pas validation du fonctionnement applicatif.

Le script privé a capturé neuf secondes par profil (`Capture-Trace sim 9` et `Capture-Trace real 9`). Les mentions antérieures arrondies à dix secondes désignaient la limite de test et ne constituent pas la durée exacte de ces acquisitions. Le retour physique au diagnostic de l’étape 4 a été vérifié entre les deux essais, avec relecture des 176 128 octets et redémarrage conforme. La sauvegarde reste disponible, SHA-256 `C031CB26C5F511B30EBE6FE4202187312672603D8008FBDAA9CD786D435DAC26`, et le manifeste privé `work/g6-etape05-hardware-private/rollback-real-to-obs2.json` prépare le retour depuis le candidat réel.

La trace réelle fournit neuf enregistrements complets et 116 trames LF de 64 octets au maximum, sans trou de séquence ni abandon de publication/émission. L’angle brut reste à 3056 et le STATUS à 39 avec aimant détecté. Pourtant, les compteurs passent de 0 à 129 erreurs de bus, de 0 à 11 erreurs de diagnostic et de 0 à 39 échéances manquées. La phase reste en réchauffement ; le calcul ne conserve pas suffisamment sa continuité. La capture comporte 398 lignes hors SDF1. Les mesures visibles dans les instantanés réussis ne masquent pas ces défauts entre publications.

La comparaison est nette avec le profil simulé sur la même carte, sans erreurs ni échéances manquées observées. Le SDK, le port réel et les timings de référence sont conservés pour l’analyse. L’acquisition des preuves existantes et la revue G1/G2 sont rouvertes avant tout correctif. Aucun timeout, filtre, retry, niveau de logs, critère ou cadence n’est modifié pour obtenir artificiellement une réussite. Le périmètre reste l’étape 5 ; aucun réseau n’a été développé.

## G3/G4 — essai discriminant de phase, après l’échec réel

Le maître accepte l’essai comparatif proposé par l’architecte, sans modifier D-10/D-14 ni les critères : SDK 1 ms, admissibilité mesurée 2 ms, période RAW 10 ms, diagnostic 100 ms, console et logs conservés. L’hypothèse de variation du temps disponible jusqu’au tick doit être mesurée ; elle n’est pas encore une cause démontrée. Obs2 utilise bien `vTaskDelay`, pas `xTaskDelayUntil`. La cadence des erreurs et la phase des transferts diagnostiques sont des indices, pas une justification de correctif.

| Lot de reprise | Propriétaire | Périmètre et dépendance | Acceptation et preuve | Retour arrière |
| --- | --- | --- | --- | --- |
| R1 Instrumentation temporaire A/B | `embedded_c_developer` | Runtime de test et proxy de backend réel, activés uniquement dans les builds privés de l’essai ; aucun SDK ni algorithme capteur/rotation modifié | Deux variantes identiques sauf décalage de lancement B de 500 µs par rapport à A ; enregistrer par tentative registre, début/fin ou durée, résultat natif, ticks/phase réellement mesurés. Stockage fixe, sans sortie UART depuis l’acquisition, enveloppe propre totale inférieure à 20 Kio, export après arrêt acquitté du propriétaire. Aucun timeout/retry/masquage de logs/cadence modifié. | Conserver les fichiers sources précédant l’essai ; instrumentation et images privées non promues, retrait après expérience. |
| R2 Exécution et validation de l’expérience | `tester`, rôle de livraison strictement limité aux commandes existantes et aux gardes de flash | Images R1 compilées, relecture indépendante et sauvegarde physique/manifestes existants vérifiés avant écriture APP seule | Deux captures courtes identifiées A/B, même instrumentation et même condition physique ; rapprocher les erreurs, registres, durées et phases. Maintenir les contrôles identité/sécurité, readback et restauration. Aucun changement de production par le testeur. | Restaurer l’image ou les secteurs vérifiés de l’étape 4 si l’essai ne permet pas de poursuivre ; conserver les observations en échec. |

L’instrumentation doit rester minimale et peut utiliser les callbacks et données de dernière tentative existants. Le relevé ne doit pas déduire une phase exacte du tick d’un simple modulo de l’horloge si cette relation n’est pas établie. Les 500 µs sont un paramètre de discrimination de l’expérience, pas un correctif de production accepté. Après résultat A/B, retour G2/G3 avant tout correctif final. Une expérience non concluante ne justifie pas une série de variations empiriques.

## G2/G3/G4 — rejeu unique de l’image réelle non instrumentée

L’A/B a réussi 1 172 transactions par variante, sans erreur ni échéance manquée, mais n’a reproduit l’échec initial dans aucune des deux variantes. Il démontre une variation de durée selon le lancement, pas la cause des timeouts. Le hook de tick, les lectures additionnelles du proxy et le maintien temporaire de `main_task` distinguent ces variantes de l’image normale. Les 12 sources de production ont été restaurées à leurs empreintes antérieures à la sonde ; les expériences restent privées sous `work/`.

Sur recommandation G2, le maître accepte à G3 un seul rejeu de l’image réelle initiale, SHA-256 `BC0A52ABFB95D554A63F6B2E38DCF1C39E3BB022D2EF4A7084CDC45EC158EA4D`, sans recompilation ni instrumentation. G4 : le testeur R2 effectue les gardes habituelles, une écriture APP seule et une capture de neuf secondes à partir du redémarrage, puis restaure le diagnostic Obs2 avec relecture exacte. Aucun changement de paramètre, critère ou câblage n’est introduit. Un essai propre ne sera qualifié que de non-reproduction ponctuelle ; un nouvel échec établira la reproductibilité du défaut sur l’image de livraison. Le verdict G6 réel antérieur reste en échec dans les deux cas tant que son explication ou sa résolution n’est pas établie.

## G3/G4 — candidat de synchronisation par transfert

Le maître accepte D-15 et les deux lots : R3, spécialiste embarqué, adaptateur minimal et test composant de l’attente incluse ; R4, testeur indépendant, contrôle de la délégation, des limites, des binaires et de deux démarrages cibles. Les fichiers de la sonde expérimentale ont été retirés du runtime normal et ses 12 sources vérifiées contre le manifeste pré-sonde. Le candidat ne modifie ni les seuils de validation, ni le SDK, ni la cadence, ni le protocole ; sa validation reste à faire. L’original du dépôt reste à l’étape 4 jusqu’à G7.

## G3/G4 — observabilité du rejet RAW

Le premier démarrage D-15 échoue : RAW invalide dans les neuf copies, bus 1→801, diagnostic 1→1, sans échéance manquée ni log SDK de timeout. Le champ `read_us=0` est une absence de donnée de F13, pas une mesure du transfert rejeté. Le second démarrage a été annulé et Obs2 restauré. D-16 est accepté pour publier la tentative RAW et son erreur avant le diagnostic, sous la même copie cohérente et dans les bornes mémoire/série inchangées. Les lots embarqué et test indépendant sont seuls autorisés pour cette évolution ; aucune hausse de timeout ni retouche empirique de phase n’est acceptée. La validation cible D-15 reste en échec.

## D-16 R7 et décision G3/G4 D-17 — 29 novembre 2026

R7 confirme les huit rejets RAW mesurés à 2081 µs, motif 8, retour -4 ; la cadence proche de 100 Hz ne qualifie pas ces mesures invalides. Obs2 a été restauré et vérifié après le relevé. Les contrôles passifs après recentrage puis rapprochement sont conservés dans `work/d16-validation/magnet-recenter-confirm-20261129-230600.bin` et `magnet-gap-confirm-20261129-230655.bin` : angle stable et zéro nouveau défaut du transport visible, mais `ML=1` persiste. Le champ magnétique reste à qualifier séparément.

Le maître accepte D-17 et les lots embarqué/testeur : retirer l’attente injectée dans le backend et la planifier explicitement avant RAW, STATUS initial et diagnostic admissible. La mesure SDK F10 et sa borne de 2 ms restent inchangées, et les dates post-attente pilotent les décisions de saut et d’admission. Le dépôt original n’est toujours pas modifié. Aucun HTTP, réseau ou étape suivante n’est développé.

### Précondition magnétique et lecture des deux essais D-17

Clarification avant tout essai D-17 : le champ `ML=1` est connu sur le montage après ajustement. Le testeur séparera le verdict transport/ordonnancement et celui des dérivées physiques. Deux démarrages de transport restent autorisés si RAW est valide et les erreurs/pertes nulles ; un STATUS malsain doit rendre les dérivées invalides, ce qui vérifie alors la protection sur défaut magnétique. La qualification d’un mouvement sain reste non exécutée tant que `MD=1, ML=0, MH=0` n’est pas obtenu, sans être déclarée réussie. Le cadre commun prévoit qu’une preuve physique manquante bloque seulement les essais qui en dépendent. Aucun ancien échec de timing n’est reclassé, et aucun seuil magnétique ou logiciel n’est modifié. Le maître décidera G7 après les deux verdicts séparés.

### Correction gouvernée de deux diagnostics de l’analyseur R9 — 29 novembre 2026

Le maître accepte la correction de l’oracle, sans modification de firmware ni assouplissement des seuils transport. Le masque de rotation `1` indique seulement la disponibilité de la conversion d’angle ; les dérivées sont les bits vitesse et accélération. Sous `ML=1`, `mask=1` et `phase=INVALID` ne constituent donc pas une qualification abusive des dérivées. L’ancien libellé de protection en échec est conservé comme faux positif de l’analyseur, pas comme défaut effacé du firmware.

La vue initiale `seq=0, pub_us=0`, sans mesure ni tentative, n’est pas une publication chronométrée. Elle doit être exclue du calcul de cadence, tout en restant dans les preuves et les contrôles de démarrage. Les vues mesurées 100→800 donnent 100,028 publications/s. Ces corrections ne modifient pas le verdict G6 transport : les deux erreurs bus, l’erreur de diagnostic et l’échéance manquée observées restent un échec.

## G3/G4 D-18 — premier rapport console

Le maître accepte la recommandation G2 de décaler seulement le premier rapport d’une période console existante, avant libération du service, pour tester la concurrence console observée au lancement. L’acquisition et les compteurs cumulatifs ne sont ni retardés ni réinitialisés. Le lot est limité au runtime/console et aux tests associés. Le seuil matériel zéro défaut reste inchangé ; D-17/R9 reste en échec. La correction d’indentation seule du port simulé a également été effectuée, avec tokens identiques et preuves de format conservées sous `work/d17-validation/d17-simulated-format-only.*`.
