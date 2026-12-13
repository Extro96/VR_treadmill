# Estimation embarquée à 100 Hz — suivi

## Périmètre autorisé

Exécuter sur l’ESP32 le `rotation_core` existant, alimenté par l’AS5600 réel à 100 Hz. Publier des snapshots cohérents (angle, vitesse, accélération, phase, validités, dates et erreurs), et un diagnostic série borné. Vérifier défauts, invalidation et reprise rebasée. Le périmètre initial sans réseau a ensuite été étendu, sur demande explicite de l’utilisateur, au [Wi-Fi et au navigateur](onboard-wifi.md). UDP, SteamVR, moteur, allocation applicative dynamique et dépendance PSRAM restent hors de ce lot.

Les paramètres de l’estimateur restent ceux rejoués : fenêtre de 8 deltas, séparation d’accélération 100 ms, seuils de repos/reprise 3/6 °/s, phases 60/30 °/s², confirmation repos 200 ms et phase 100 ms. Le profil de bus fonctionnel du banc est 100 kHz, SDA21/SCL22, tirages internes activés, lecture combinée STATUS+RAW. Le budget temporel du POC et les résultats antérieurs ne sont pas modifiés implicitement par son intégration.

## Critères observables G0

- Grille nominale de 10 ms ; mesures et calculs à dates monotones ; aucune rafale de rattrapage après retard.
- Angle brut, dérivées et phases cohérents dans une même copie. Les lectures ne possèdent jamais l’état de l’estimateur.
- Rapportage borné hors acquisition, avec validités, âges, erreurs et compteurs ; aucune sortie applicative par lecture.
- Durée réelle d’appel SDK distincte du timeout demandé et des erreurs natives ; tout dépassement conserve sa preuve. Une valeur périmée ou issue d’un défaut ne reste pas présentée comme une mesure valide.
- Défauts de lecture, état magnétique malsain, retard et reprise vérifiés par tests déterministes ; première lecture saine après rupture utilisée comme référence, dérivées requalifiées.
- Stockages, objets et piles propres statiques ; ressources SDK inventoriées sous D-09. Carte mémoire, marges de pile et tas observés sur cible. Le seul contexte ne constitue pas un budget du système complet.
- Source réelle et source simulée explicitement distinguées dans les preuves. Une simulation n’est pas une qualification du bus physique.
- Compilation ESP-IDF 6.1.1, contrôles C11/formatage et validation indépendante avant programmation de l’application ; capteur et configuration OTP inchangés.

L’utilisateur a demandé d’arrêter les sauvegardes, relectures flash et restaurations inutiles. Le déploiement nécessaire reste APP-only sur le partitionnement déjà identifié et laisse le nouveau firmware installé. L’intégrité contrôlée pendant l’écriture est conservée ; les binaires antérieurs restent archivés. Aucune restauration automatique ni effacement global.

## État

Conception et implémentation terminées ; tests logiciels et premières observations physiques enregistrés dans [le rapport indépendant](onboard-validation.md). L’extension Wi-Fi est en qualification finale. Les mesures réelles montrent l’acquisition et l’estimation actives avec HTTP ; elles ne constituent pas une qualification d’endurance. Les anciens critères et échecs restent historiques.

## Décision G3 et lots G4

Accepté par root sur recommandation `calibration_design`, après cartographie `test_comparison` et `onboard_docs`, dans le périmètre explicitement demandé par l’utilisateur. Plan G4 établi par `calibration_v2_plan`.

Créer un projet autonome `testbench/as5600_onboard/`, lié au `rotation_core`, aux types portables et à l’encodeur `bench_sensor_diag_frame` existants, sans modification fonctionnelle de ces sources, de l’application historique ou du banc de calibration. L’alternative d’adapter l’application historique est écartée pour cette étape : ses hypothèses 400 kHz/1 ms et ses diagnostics séparés imposeraient un changement plus large.

### Acquisition et calcul

Conserver ESP-IDF 6.1.1, CPU 160 MHz, tick 100 Hz, pile principale SDK 3 584 octets et acquisition dans la tâche principale SDK, cœur 0/priorité 1. Bus 100 kHz, SDA21/SCL22, tirages internes activés, adresse0x36, filtre7 et lecture combinée de trois octets à partir de0x0B. Aucun changement de registre de configuration ou OTP. STATUS est disponible dans la même lecture ; AGC et magnitude ne sont pas inventés et restent absents.

Le timeout demandé au SDK reste100ms pour ce profil. Ce choix ne garantit pas une durée murale100ms et ne change pas l’admission : toute durée mesurée supérieure à2 000µs est refusée, y compris si le SDK renvoie ESP_OK. Préserver séparément le code natif, la durée et la cause d’admission. Après rejet, état magnétique malsain, rupture de grille, recul d’horloge ou écart de temps, couper l’historique ; la première lecture saine suivante sert de référence. Pas de rattrapage en rafale. Les dérivées et phases se requalifient avec les paramètres G0 inchangés.

### Publication et service

Un nouveau conteneur de valeur ne contient aucun pointeur vers l’état mutable de l’estimateur. Écrivain unique ; copie protégée par un mot atomique32bits aligné, une seule tentative CAS acquire/release, sans spin ou reprise. Publication abandonnée sous contention et compteur saturant. Le lecteur ne prend jamais possession du bus ou du cœur de calcul.

Une unique tâche applicative statique, cœur1/priorité1, pile4 096octets et TCB statique inventorié, assure le service. Sa lecture de l’horloge est indépendante du port bloqué. Chaque copie est projetée à son instant de lecture : au-delà de20ms d’âge, validités effacées et phase invalide, même pendant un appel SDK en cours. Une copie précédente après BUSY est réévaluée en âge ; elle ne devient pas fraîche par sa réutilisation.

Le service est le seul écrivain série applicatif. Au plus un rapport par seconde, au plus767octets de corps et64octets par trame SDF1. Un enregistrement reste immutable durant son émission. Au plus une soumission FIFO `uart_tx_chars` par activation, sans attente ni boucle FIFO ; abandon et comptage lors d’écriture partielle, erreur ou nouvelle échéance avant fin du rapport. Les validités sont celles de l’instant de copie indiqué, pas une garantie de fraîcheur à la réception PC.

SDF1 est réutilisé sans changement et ne possède pas de CRC. Le décodeur strict utilise séquence, ordre et longueurs pour rejeter les interférences usuelles ; aucune protection générale contre une corruption arbitraire des octets n’est revendiquée. Le canal reste un diagnostic, pas une commande de locomotion.

### Ressources et critères conservés

Plafond applicatif propre20Kio incluant contextes, snapshots, tampons, pile et TCB de service. La pile principale SDK et les ressources internes SDK sont séparées sousD-09. Aucune allocation applicative, PSRAM, tâche supplémentaire ou dépendance réseau. Mesurer ELF complet, temps de cycle/copie/encodage/émission, instruction CAS cible et minima de pile/tas sous INTERNAL|8BIT, hors acquisition.

Cette décision crée un nouveau profil d’intégration ; elle ne requalifie ni ne modifie les échecs D-15–18 et leurs critères historiques. Le plafond de68Kio du banc de calibration à2 048mesures n’est pas transféré à ce projet. Traçabilité : SWR005–008, SWR020, SWR023–025, SWR028–031, SWR035/037 et scénarios TST004,016,019–021,023–025,029–031 selon leur portée. Les défauts simulés restent explicitement distincts des observations REAL.

| Lot | Propriétaire | Périmètre | Validation |
| --- | --- | --- | --- |
| Contrat et suivi | root | Ce document, décisions et livraison | Revue indépendante |
| Intégration C et SDK | embedded_c_developer | Tous les nouveaux fichiers de `testbench/as5600_onboard/`, build, README et tests composants | C11, formatage, hôte, cible, mémoire et CAS |
| Vérification | tester | `tests/onboard/`, `docs/onboard-validation.md` | Défauts, bornes, concurrence, série et preuves physiques |

Tests requis : durées1 999/2 000/2 001µs ; âges19 999/20 000/20 001µs ; copies liées cohérentes et BUSY ; port bloqué avec lecteur autonome ; sauts sans rafale, compteurs saturants et reprise rebasée ; série partielle, limite d’encodage et séparation des logs SDK. Les injections SDK non exécutées sur matériel et les marges non qualifiées restent des limites explicites. Une compilation ou simulation n’équivaut pas à une qualification réelle.

Après validation logicielle, programmation APP-only et conservation sur carte. Ancien binaire de calibration archivé ; aucune sauvegarde/relecture flash/restauration automatique. Retour G1/G2 si budget dépassé, copie non bornée, perte d’indépendance du service ou défaut systémique imposant de changer bus, cœur ou protocole.

### Clarification des compteurs de phases

La revue G6 a identifié avant livraison l’absence de compteurs d’entrée dans chaque phase dans la première interface portable. SWR031/037 restent requis : compter les transitions effectives, y compris les phases brèves entre deux rapports et les événements antérieurs à une publication abandonnée. Chaque compteur sature ; la première phase observée est comptée une fois. Le propriétaire acquisition met à jour ces compteurs avant publication, jamais à chaque cycle inchangé. La projection de péremption d’un lecteur ne modifie pas les compteurs d’acquisition. Cette précision ne diminue aucun critère ; son implémentation et ses tests spécifiques restent à vérifier, dans les plafonds de20Kio/767octets déjà acceptés.
