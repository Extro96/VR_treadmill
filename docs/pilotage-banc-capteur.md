# Pilotage du banc capteur

Date : 2026-11-22. Lot documentaire suivant le dossier de définition ; aucune implémentation firmware n’est livrée par ce lot.

## Demande et critères de sortie

L’utilisateur construit une roue libre portant un aimant, un AS5600 fixe et une carte ESP32. La seule référence de module disponible est « Esp32 Wroom-32 » ; le S3 précédemment envisagé n’est pas la carte confirmée. Le logiciel à concevoir doit mesurer la rotation, rejoindre le routeur Wi-Fi et présenter un diagnostic dans un navigateur à l’adresse IP de l’ESP32. La demande est archivée sous U05 dans les instructions complémentaires.

La conception détaillée doit préciser, fonction par fonction : signature, rôle, données et unités, propriétaire du stockage, préconditions, étapes, sorties et validité, erreurs, état modifié, contexte d’appel, synchronisation, borne de traitement et vérifications. Nos tailles sont déterminées à la compilation ; les ressources/configurations SDK sont fixées et leur consommation dynamique qualifiée. Les documents restent lisibles et évitent de répéter les conventions communes à chaque fonction.

Critères documentaires :

- Acquisition AS5600 avec lecture bornée, diagnostic, traitement des erreurs et reprise définis.
- Angle et grandeurs **angulaires** : vitesse et accélération sans diamètre supposé ; déroulement, filtrage, dérivées, repos et inversion explicités.
- Phases accélération/décélération définies sur la variation du module de la vitesse, avec validité et limites de bruit. Les événements brefs manqués par la visualisation sont identifiables par des compteurs bornés.
- Modules, appels de démarrage, tâches, contextes statiques, propriété des données et copie cohérente vers le réseau définis.
- Connexion au routeur en station, découverte de l’IP par console, comportement sur déconnexion et changement d’IP définis.
- Contrat HTTP/JSON borné, ressources web locales, affichage des données invalides/périmées, historique navigateur borné et une requête en vol au maximum.
- Couverture Doorstop des nouveaux besoins et cas de vérification ; anciennes exigences et historique conservés.
- Revue indépendante et validation/publication Doorstop sans mutation automatique des exigences ou approbations. La réussite documentaire ne vaut pas réussite matérielle.

## Décisions et limites

Le maître accepte pour rédaction la séparation entre cœur de mesure statique et adaptateurs I²C/réseau, conformément à la recommandation de l’architecte. L’acquisition reste indépendante du service web. La page lit un instantané ; aucun historique serveur ou commande distante n’est nécessaire à ce stade. Le navigateur conserve un historique borné. Les fréquences et seuils proposés restent à qualifier.

U07 autorise maintenant l’exception D-09 : notre application reste statique, mais les allocations internes standard ESP-IDF (boot, RTOS/tâches système, pilotes I²C, services requis, Wi-Fi/lwIP et HTTP) sont admises au démarrage et en fonctionnement. Les constatations de tas restent valides mais ne bloquent plus le SDK par principe. Configuration, ressources, budgets par capacité, fuite/fragmentation, refus et délais doivent être qualifiés ; aucune taille réelle n’est inventée par cette autorisation.

Une observation locale sans réseau reste une étape possible, mais ne satisfait pas à elle seule la demande Wi-Fi/navigateur. Aucun changement matériel ni achat n’est décidé. L’exception mémoire est acceptée explicitement par l’utilisateur ; toute allocation propre ou bibliothèque tierce arbitraire reste hors périmètre. Les contrats logiques ne prouvent pas le binding direct aux callbacks de la tâche interne HTTP ; ce point appartient à l’intégration technique future.

Sont hors de ce jalon : UDP de locomotion, récepteur PC, pilote SteamVR, commande moteur, mécanique, programmation OTP du capteur et développement du firmware. Les ressources HTML/JavaScript sont conçues ici, pas déployées sur une carte.

## Responsabilités et dépendances

| Lot | Responsable | Fichiers autorisés | Dépendance | Vérification |
| --- | --- | --- | --- | --- |
| Preuves constructeur | documentation_scout | Lecture seule des sources | Demande U05 | Architecte et spécialiste embarqué |
| Architecture et intégration documentaire | architect | Index de conception, réseau/visualisation, exigences Doorstop, sources, décisions, pointeurs README | Preuves et décision documentaire ci-dessus | Tester indépendant |
| Conception des fonctions firmware | embedded_c_developer | `docs/conception-detaillee/firmware-capteur.md` | Contrats partagés avec architecte | Tester indépendant |
| Revue indépendante | tester | `docs/validation-banc-capteur.md`, lecture seule des autres sources | Sources figées | Synthèse du maître |
| Coordination | master_orchestrator | Présent document | Tous les lots | Rapport final |

Les contrats partagés snapshot/JSON et les routes sont convenus entre leurs propriétaires avant rédaction. Les nouveaux éléments Doorstop conservent les identifiants existants et ajoutent la phase `banc_capteur`. Les empreintes de relations ne sont capturées qu’après leur revue sémantique, sans transformer cette capture en approbation produit.

## Retour arrière

Retirer uniquement les nouveaux fichiers de ce lot ou restaurer leurs versions précédentes. Conserver l’archive historique, les critères antérieurs et les décisions avec leur justification. Ne pas toucher aux agents installés ni au sous-module. L’interruption précédente pour limite d’usage n’a laissé aucun document de conception détaillée ; la reprise repart des recommandations déjà obtenues, sans réécrire le dossier initial.
