# Banc de calibration AS5600

Le banc enregistre des lectures brutes horodatées, puis les analyse sur le PC. Il sert à choisir une cadence d’acquisition et à mesurer la fluctuation à l’arrêt avant de modifier les filtres et seuils de l’application. Il ne programme ni les registres de configuration ni l’OTP du capteur.

## Périmètre

Firmware autonome dans `testbench/as5600_calibration/`, collecteur/analyseur dans `tools/calibration/`, vérification indépendante dans `tests/calibration/`. Le programme de référence `as5600_test` et le firmware du POC restent séparés. Aucune donnée Wi-Fi ni dépendance PSRAM.

Le profil reprend ESP-IDF 6.1.1, ESP32 classique, CPU 160 MHz, tick 100 Hz, tâche principale SDK sur cœur 0/priorité 1. I²C : adresse 0x36, SDA GPIO21, SCL GPIO22, 100 kHz, tirages internes activés, attente SDK 100 ms. Lecture combinée de STATUS et RAW : trois octets à partir de 0x0B. DIR doit être reliée à GND ; masse commune, alimentation du module et niveaux SDA/SCL compatibles 3,3 V. Les tirages internes ne constituent pas une qualification électrique du câblage.

La référence fonctionnelle attend après chaque lecture ; ici la grille temporelle est absolue, sans rattrapage en rafale. Les deux cadences ne sont pas strictement équivalentes. Le Wi-Fi est désactivé : ces résultats ne qualifient pas la charge radio ou HTTP.

## Mesure

Une commande réserve au plus 2 048 enregistrements (protocole 2) dans un stockage statique. Aucun export applicatif pendant la séquence ; le résultat est envoyé après la dernière lecture. Les journaux internes SDK restent possibles et font partie du temps d’appel mesuré. Ce temps ne mesure pas directement les fronts électriques du bus.

Chaque ligne conserve la date prévue, le début et la fin d’appel SDK, le code natif, STATUS et RAW. En cas d’échec SDK, les valeurs capteur sont nulles. Une réussite supérieure à 2 ms reste une réussite SDK et est comptée séparément comme dépassement de l’ancien budget applicatif. Les pertes, sauts d’échéance et captures incomplètes sont explicites.

Le contrat versionné et les règles de rejet sont dans [protocol.md](../testbench/as5600_calibration/protocol.md). `EXPORT` répète la capture conservée sans nouvelle lecture. Une commande reçue pendant une capture est abandonnée : attendre le marqueur de fin avant la suivante.

## Campagne courte

1. Conserver la référence du module, les tirages, la tension d’alimentation et le montage utilisés. Immobiliser mécaniquement l’aimant, centré. Ne pas changer le câblage entre séries à comparer.
2. Commencer par 128 lectures, période demandée 50 ms, déclarées immobiles. Vérifier la détection magnétique avant d’interpréter le bruit. Avec un timeout ou une échéance manquée, utiliser les périodes réellement mesurées.
3. Refaire une série à 100 ms. Si les deux séries sont saines, essayer 20 ms puis 10 ms ; arrêter la descente dès apparition d’erreurs ou de dépassements non acceptables. Le tick de 10 ms limite la précision de l’ordonnancement de ce profil.
4. Effectuer une capture distincte en rotation lente dans chaque sens, déclarée mobile. Éviter plus d’un demi-tour entre lectures : le déroulement devient sinon ambigu. Passer par zéro et arrêter. Aucun calcul de bruit stationnaire sur une capture mobile.
5. Refaire l’immobilité avec le montage stabilisé. Comparer les séries avant de proposer un nouveau jeu de paramètres.

Les séries courtes explorent une configuration ; zéro erreur sur 128 lectures ne prouve pas une fiabilité en endurance. Ne pas comparer des modules, distances d’aimant ou tirages différents comme une seule modification logicielle.

## Exploitation pour l’application

| Paramètre à préparer | Observation utile | Limite |
| --- | --- | --- |
| Période, timeout et budget d’appel | Distribution des durées, intervalles, erreurs et échéances sautées | Le timeout demandé SDK n’est pas une borne murale garantie |
| Filtrage et hystérésis de repos | Étendue, écart type et RMS centrée des fluctuations à l’arrêt | À répéter à plusieurs positions et après fixation mécanique |
| Sens et passage de tour | Traces RAW en rotation lente dans chaque sens | DIR et orientation physique à consigner |
| Fenêtre de vitesse, seuils de reprise | Captures mobiles horodatées à rejouer ensuite dans `rotation_core` | Ce banc ne reproduit pas encore l’estimateur ni sa classification |
| Seuils et dates d’accélération | Référence de rotation externe connue nécessaire | La rotation manuelle seule ne valide pas une accélération absolue |

Le bruit est calculé uniquement si la série est complète, déclarée immobile, sans erreur SDK, avec MD=1, ML=0 et MH=0 à chaque lecture. Le traitement tient compte du passage de tour. Une différence exacte de demi-tour rend le bruit ambigu. Les valeurs sont des fluctuations observées, pas une précision métrologique de l’AS5600.

Aucun seuil n’est changé automatiquement. La période de 50 ms de départ dépasse le `max_gap` actuel de l’estimateur : ne pas injecter ces captures dans le POC en supposant sa configuration déjà adaptée. Les adaptations ultérieures devront être documentées et testées séparément.

## Firmware conservé sur la carte

Le firmware de calibration reste installé. Une mise à jour nécessaire programme uniquement l’application ; aucune sauvegarde, relecture flash ou restauration automatique supplémentaire. Le contrôle d’intégrité intégré à l’écriture est conservé. Les anciens binaires sont disponibles pour un retour explicitement nécessaire. Les opérations du premier essai décrites plus bas sont historiques.

## Licence

Les nouveaux composants et tests du banc sont sous [licence MIT](calibration-license.md). Les composants SDK conservent leurs licences propres.


## Cohérence des registres

Une transaction combinée réduit les échanges, mais ne prouve pas une capture simultanée de STATUS et des deux octets RAW. Aucun verrouillage matériel des registres n’est supposé par cet outil. Une valeur incohérente en mouvement peut venir de la mécanique, du champ ou de la cohérence de lecture ; elle ne devient pas automatiquement une erreur I²C native. Les passages de tour doivent être vérifiés à faible vitesse avant une qualification dynamique.


## Utilisation sous Windows

Depuis `.` :

```powershell
# Build sans accès à la carte ; outillage ESP-IDF 6.1.1 installé requis.
.\testbench\as5600_calibration\build.ps1
$cal_python = 'C:\Espressif\tools\python\v6.1.1\venv\Scripts\python.exe'
```

Le firmware de calibration reste installé sur la carte. Pour mettre à jour uniquement l’application sur le partitionnement factory déjà identifié (0x10000, 1 Mio) :

```powershell
& $cal_python -m esptool --chip esp32 --port COM3 --baud 460800 write-flash 0x10000 testbench/as5600_calibration/build/as5600_calibration.bin
```

Cette commande ne convient qu’au partitionnement vérifié. Ne pas utiliser la commande générique `idf.py flash` : elle programme aussi d’autres régions. Les artefacts de la version 2 sont conservés dans `work/calibration-v2-20261206/`, avec le manifeste et les mesures mémoire. Les anciens artefacts version 1 dans `work/calibration-20261206/` restent historiques.

Immobiliser l’aimant, puis lancer une première série :

```powershell
& $cal_python tools/calibration/calibration.py capture --port COM3 --already-ready --run-id 1 --period-ms 50 --count 128 --at-rest --timeout 60 --output work/calibration/immobile-001
& $cal_python tools/calibration/calibration.py export --port COM3 --already-ready --timeout 60 --output work/calibration/reexport-001
& $cal_python tools/calibration/calibration.py analyze work/calibration/immobile-001/raw.log --output work/calibration/analyse-001
```

`--already-ready` signifie que l’opérateur a vérifié que la carte est au repos et a terminé son démarrage. Sans ce paramètre, le collecteur attend son message `ready`. Ne pas relancer une commande après un timeout sans attendre la fin de la capture. Choisir un nouveau répertoire de sortie à chaque fois. Pour une rotation, enlever `--at-rest`. Aucun mot de passe n’est nécessaire.

Le terminal affiche un résumé. Chaque répertoire conserve `raw.log`, `dataset.json`, `samples.csv` et `analysis.json`. Ouvrir le CSV pour examiner angle, statut et dates ; le rapport JSON contient les distributions et les motifs d’absence de calcul de bruit. La [notice de l’outil PC](../tools/calibration/README.md) détaille les options et les limites.

## Vérifications reproductibles

```powershell
& $cal_python -m unittest discover -s tools/calibration -p 'test_*.py' -v
& $cal_python -m unittest discover -s tests/calibration -p 'test_*.py' -v
& $cal_python testbench/as5600_calibration/tests/test_core.py C:/Users/{utilisateur}/Documents/Codex/work/treadmill-etape02/work/tools/llvm-mingw-20240619-ucrt-x86_64/bin/clang.exe
```

Le dernier chemin désigne le compilateur hôte installé sur cette machine ; adapter son chemin sur une autre machine. Les tests indépendants utilisent ce compilateur natif connu ; pour une autre installation, définir `CALIBRATION_TEST_CC` vers un compilateur hôte Windows capable de produire une DLL. Le compilateur croisé du SDK ne convient pas à ces tests hôtes. Le [rapport indépendant](calibration-validation.md) conserve les scénarios, les résultats et les limites. La [notice firmware](../testbench/as5600_calibration/README.md) donne les contrôles de format et l’inventaire SDK.


## Capture longue à 100 Hz — version 2

Le protocole 2 augmente le buffer statique de 256 à 2 048 mesures. À 10 ms, la capture couvre environ 20,5 s ; l’export USB série intervient ensuite. Le collecteur accepte aussi les anciens relevés de protocole 1, sans modifier leurs fichiers.

```powershell
& $cal_python tools/calibration/calibration.py capture --port COM3 --already-ready --run-id 6 --period-ms 10 --count 2048 --timeout 600 --output work/calibration/rotation-100hz-001
```

Ne pas ajouter `--at-rest` pour une séquence de mouvement. Attendre le signal de début avant de tourner : repos 2 s, accélération et rotation 7 s, ralentissement 3 s, puis arrêt maintenu jusqu’à la fin des 20,5 s. Le message final du collecteur arrive après l’export ; ce délai supplémentaire ne prolonge pas le mouvement demandé.

Le timeout de 600 s borne la commande entière, pas la durée de rotation. Le calcul conservateur du collecteur utilise la taille maximale des lignes et le débit série ; il refuse une attente manifestement insuffisante avant d’ouvrir le port et n’envoie pas de RUN. Le défaut passe de 30 à 60 s pour les petites captures. Les durées réelles de la séquence et de l’export seront conservées dans le compte rendu.

Les lignes `CALMEM` du journal donnent le tas interne 8 bits libre/minimum/plus grand bloc, et la marge minimale de pile principale observée, en octets, avant et après l’acquisition. Elles sont mesurées hors de la boucle temporelle. Ce sont des observations SDK, pas des quotas par composant ; le minimum de tas couvre le démarrage entier.

La décision, les mesures et la validation de cette extension sont dans [calibration-100hz.md](calibration-100hz.md) et [calibration-v2-validation.md](calibration-v2-validation.md). Les résultats de la version 1 ci-dessous gardent leur portée initiale.

## Résultat initial du 6 décembre 2026

Essai d’intégration sur COM3 : 64 lectures à 50 ms, sans déclaration d’immobilité. Aucun mouvement n’a été demandé ; le calcul de bruit reste volontairement indisponible faute de condition stationnaire confirmée.

| Mesure | Résultat |
| --- | --- |
| Erreurs SDK natives | 0 / 64 |
| Durée SDK min / médiane / p95 / p99 / max | 706 / 706 / 707 / 1 079 / 1 079 µs |
| Réussites supérieures à 2 ms | 0 |
| Période réelle min / médiane / max | 49 988 / 50 000 / 50 000 µs |
| Retard maximum par rapport à la grille | 15 µs |
| Échéances dépassées / slots sautés / mesures perdues | 0 / 0 / 0 |
| EXPORT | Dataset identique à la capture, sans nouvelle acquisition |

Ces chiffres qualifient cette courte exécution du banc, sans Wi-Fi ; pas une endurance, ni les performances du POC réseau. Captures dans `work/calibration-20261206/results/`. Firmware testé : 153 888 octets, SHA-256 `6d62d4bfb049284714e3357f8efc2792a754a00d04f87feda305d69e98246b99`.

Stockage applicatif statique : 10 376 octets, dont 8 192 pour les 256 enregistrements et 2 184 pour le reste du contexte. Pile principale SDK : 3 584 octets séparés. Les pics et la fragmentation du tas SDK ainsi que les marges de pile ne sont pas qualifiés par ce seul essai.

## Retour arrière effectivement vérifié

La sauvegarde fraîche privée se trouve dans `C:\Users\{utilisateur}\Documents\Codex\work\treadmill-etape05\work\calibration-private-20261206\`. Elle peut contenir des données de configuration : ne pas la publier. La flash complète de 4 Mio a été sauvegardée et vérifiée contre la cible avant programmation. Seule la partition application factory, à 0x10000, taille 0x100000, a été modifiée pendant l’essai. Bootloader, table et données n’ont pas été programmés.

Le programme `as5600_test` d’origine a ensuite été restauré depuis `current-app-region.bin`. Sa relecture complète a été comparée à cette même sauvegarde. Ne pas effacer globalement la flash pour revenir en arrière. Après un changement futur de firmware ou de partitionnement, créer une nouvelle sauvegarde avant de réutiliser cette procédure.
