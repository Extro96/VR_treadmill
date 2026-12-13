# Capture longue à 100 Hz — suivi

Objectif : disposer d’une trace physique suffisamment longue à 10 ms pour tester ensuite `rotation_core` avec des données à sa cadence, sans interpolation ni changement des critères du POC.

Décision : protocole 2, 2 048 mesures, environ 20,5 s d’acquisition, export série après la capture. Stockage applicatif statique mesuré : 67 720 octets sous un plafond propre au banc de 68 Kio. Les anciens plafonds 256 mesures/20 Kio et leurs résultats restent historiques. Le budget du POC ne change pas.

G1 : cartographie initiale `test_comparison` et complément ciblé `calibration_design` (capacités firmware/collecteur et contrat). G2 : recommandation de `calibration_design`, alternative 1 024 mesures comparée. G3 : acceptation technique par root sur instruction utilisateur d’étendre le stockage statique. G4 : lots de `calibration_v2_plan`, propriétaires séparés C embarqué, Python, testeur ; root tient la documentation et la livraison.

L’utilisateur a demandé de conserver le firmware de calibration sur la carte et d’arrêter les relectures et restaurations inutiles. Le déploiement a été limité à l’application, avec vérification d’intégrité intégrée à l’écriture. Aucune nouvelle lecture flash ni restauration automatique.

Le timeout proposé pour la commande longue est de 600 s : il borne l’attente de l’acquisition et de l’export, pas le mouvement demandé. L’export attendu est plus court que cette borne ; le calcul conservateur du collecteur est testé. Les journaux, données et métriques mémoire seront conservés sans identifiants Wi-Fi.

État : implémentation et tests logiciels terminés ; capture physique complète reçue. Le contrôle indépendant de la capture et le rejeu C sont terminés ; la qualification de l’arrêt final reste ouverte.

## Résultats matériels

Le firmware version 2 reste installé sur COM3. Seule l’application a été programmée, sans sauvegarde, relecture flash ou restauration supplémentaire. Son binaire fait 154 400 octets, SHA-256 `2686b055798d881cad1e2a6474be21e0e88975242d7300258dd92b26280e1509`.

| Contrôle | Résultat |
| --- | --- |
| Capture | 2 048 lectures à 10 ms, protocole 2 |
| Durée entre premier et dernier départ | Environ 20,47 s |
| Erreurs SDK / pertes / slots sautés / échéances dépassées | 0 / 0 / 0 / 0 |
| Durée SDK médiane / p99 / maximum | 710 / 711 / 724 µs |
| Intervalle réel min–max | 9 999–10 001 µs |
| Stockage applicatif statique | 67 720 octets sous 69 632 |
| DRAM du lien | 80 666 / 180 736 octets |
| IRAM du lien | 41 551 / 131 072 octets |
| Tas interne 8 bits libre avant/après | 232 828 / 232 828 octets |
| Minimum de tas observé depuis démarrage | 232 828 octets |
| Plus grand bloc interne 8 bits avant/après | 110 592 / 110 592 octets |
| Minimum de pile principale libre observé avant/après | 3 204 / 3 204 octets, sur 3 584 configurés |

Ces mesures sont nominales, sans Wi-Fi, et ne qualifient pas les allocations défaillantes, la fragmentation en endurance, les pires cas de pile ou la précision mécanique du capteur. Les compteurs de tas sont lus successivement sous le même masque de capacités, hors acquisition.

Les résultats livrés sont dans `work/calibration-v2-20261206/results/`, avec les captures `smoke`, `rotation-100hz-001` et `export-100hz-001`. L’ancien répertoire `work/calibration-20261206/` conserve ses artefacts version 1. La sauvegarde des sources avant extension se trouve dans le dossier de travail Codex `work/treadmill-etape05/work/calibration-v2-baseline/` ; elle n’implique aucune opération sur la carte.

## Rejeu réel de l’estimateur

Les 2 048 mesures ont été rejouées dans le fichier C `rotation_core.c` existant, compilé pour l’hôte, avec le profil actuel de `bench_runtime.c`. Aucune interpolation, donnée simulée ou modification des seuils. Les dates de fin et durées réelles sont utilisées ; STATUS est réellement mesuré. Les champs AGC/magnitude ne sont pas inventés et restent absents, leur qualité étant facultative pour ce cœur.

| Observation du cœur C | Résultat |
| --- | --- |
| Mesures admises / erreurs du cœur | 2 048 / 0 |
| Vitesses valides / accélérations valides | 2 040 / 2 019 |
| Points classés ACCELERATING / DECELERATING | 84 / 103 |
| Points classés STOPPED / STEADY / WARMUP | 894 / 253 / 714 |
| Module maximal de vitesse estimée | 166,994 °/s |
| Module maximal d’accélération estimée | 659,190 °/s² |
| Dernière phase / vitesse | STEADY / −10,986 °/s |

Les accélérations et décélérations sont donc assez marquées pour que le profil actuel les reconnaisse. Ce résultat valide un comportement fonctionnel sur cette trace ; il ne fournit pas une référence métrologique de vitesse ou d’accélération.

L’arrêt initial est reconnu. L’arrêt final ne l’est pas : sur les dernières 200 ms, RAW passe de 2 577 à 2 550 ; la vitesse finale reste au-dessus du seuil de repos de 3 °/s. Aucune valeur ni seuil n’a été changé pour forcer un résultat. Ce point est une limite de la séquence physique capturée, pas un échec du protocole ou du stockage.

L’outil de diagnostic ponctuel et ses sorties sont conservés dans `work/calibration-v2-20261206/replay_check.py`, `replay.csv` et `replay.json`. Le rapport JSON détaille les paramètres, empreintes et vérifications d’ABI du compilateur natif. Exemple de rejeu depuis la racine du dépôt :

```powershell
& C:/Espressif/tools/python/v6.1.1/venv/Scripts/python.exe work/calibration-v2-20261206/replay_check.py --input work/calibration-v2-20261206/results/rotation-100hz-001/raw.log
```

Le rejeu exécute seulement l’algorithme portable. Les paramètres de bus du profil restent ceux du POC ; ils ne changent pas le bus à 100 kHz utilisé lors de la capture et ne valident pas le pilote réseau ou sa charge.

## Livraison et suite

Sources du banc, collecteur compatible versions 1/2, tests, protocole, rapport indépendant et preuves sont livrés dans le dépôt. Le firmware version 2 reste sur la carte. Les anciens résultats ne sont pas reclassés.

La prochaine séquence physique devra inclure un arrêt effectivement maintenu avant la fin de l’acquisition. Le filtrage et les seuils restent inchangés jusqu’à cette vérification ; les données présentes suffisent déjà à constater les deux phases accélération/décélération.

## Essai ciblé du retour au repos — run 2003

Nouvelle capture : `work/calibration-v2-20261206/results/retour-repos-001/`, 2 048 lectures à 10 ms. Aucun changement de firmware ni de paramètres. Toutes les mesures sont admises par le même cœur C et le même profil ; aucune erreur SDK/cœur, perte, échéance dépassée ou slot sauté. Champ magnétique sain durant toute la trace.

La dernière variation RAW est à 8,079987 s. La vitesse filtrée passe durablement sous le seuil de 3 °/s à 8,139986 s (−2,197 °/s). La phase STOPPED est confirmée à 8,339987 s, après 200,001 ms sous le seuil, soit 260 ms après la dernière variation RAW. Le délai est référencé à la mesure d’angle, pas à l’instant physique exact où la main arrête la roue.

L’angle reste ensuite constant pendant 12,39 s ; STOPPED reste actif jusqu’à la fin, sans faux redémarrage, avec vitesse et accélération finales nulles. Durée SDK p99 711 µs, maximum 724 µs ; 2 048 admissions et zéro erreur du cœur.

Le rejeu et ses résultats sont conservés séparément dans `work/calibration-v2-retour-repos-001/` (`replay_check.py`, `replay.csv`, `replay.json`, manifeste). Le premier essai et son absence d’arrêt final restent inchangés. Cette nouvelle séquence vérifie le retour au repos nominal sur ce montage ; elle ne qualifie pas encore l’endurance, la charge Wi-Fi/HTTP ou les défauts de liaison.
