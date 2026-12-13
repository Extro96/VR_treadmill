# Treadmill VR — dossier de définition

État au 1er décembre 2026 : le pilote AS5600, le socle d’acquisition avec snapshots réel/simulé, l’API Wi-Fi/HTTP et la page de diagnostic sont implémentés. Les tests hôtes passent ; les essais Wi-Fi sur carte, la qualification mémoire SDK et le rendu dans un navigateur réel restent ouverts. Les résultats et limites sont suivis dans les comptes rendus ci-dessous. Aucun pilote SteamVR n’est implémenté.

- [Acquisition et snapshots — étape 5](docs/suivi-poc/etape-05.md).
- [Connexion au routeur et API — étape 6](docs/suivi-poc/etape-06.md).
- [Page autonome et simulation locale — étape 7](docs/suivi-poc/etape-07.md).
- [Vérifications indépendantes et essais encore ouverts](docs/suivi-poc/etape-06-validation.md).
- [Commandes de build](docs/build.md).
- [Registre des cartes et contrat matériel des agents](docs/hardware/README.md).

L’ESP32 est débranché pendant ces développements : aucune mesure nouvelle sur carte n’est déduite des tests hôtes. Le banc est déclaré fabriqué et fonctionnel par l’utilisateur. Les identifiants Wi-Fi restent locaux et exclus du dépôt.

**Jalon actif : [conception détaillée du banc capteur](docs/conception-detaillee/index.md).** Il couvre AS5600, roue/aimant libre, ESP32 et observation dans un navigateur par le routeur Wi-Fi. La lecture seule des grandeurs angulaires est prioritaire ; UDP/SteamVR ne sont pas implémentés dans ce jalon. La politique mémoire désormais acceptée est : **application statique, allocations internes du SDK ESP-IDF encadrées** ; voir [D-09](docs/decisions.md). Le [profil initial de l’étape 1](docs/conception-detaillee/profil-initial.md) fixe les hypothèses à vérifier avant le premier build ; elles ne sont pas encore des résultats.

Pour passer à la réalisation du banc, suivre le [plan en dix prompts successifs](docs/plan-action-poc-banc.md). Le premier s’utilise dans le chat contenant les règles C intégrales ; aucun développement n’est lancé par la rédaction du plan.

Lire dans cet ordre :

1. [Cahier des charges](docs/cahier-des-charges.md) : objectif, périmètre et exigences système.
2. [Spécifications logicielles](docs/specifications-logicielles.md) : modules, mémoire, états et interfaces proposés.
3. [Décisions et points ouverts](docs/decisions.md) : exception SDK acceptée et qualification mémoire encore à réaliser.
4. [Règles de développement C](docs/regles-developpement-c.md) : règles intégrales applicables aux futurs fichiers C.
5. [Historique et provenance](docs/sources/historique.md), [sources techniques](docs/sources/references.md).
6. [Pilotage](docs/pilotage.md), [validation documentaire](docs/validation.md) et [plan de réalisation](docs/plan-realisation.md).

Les exigences traçables sont dans `requirements/` : `REQ` (besoin système) → `SWR` (exigence logicielle) → `TST` (vérification à réaliser). Les contraintes explicites de l’utilisateur sont **imposées**, notamment le stockage statique du code propre et la maîtrise des mémoires, avec l’exception SDK acceptée dans U07. Les solutions et seuils dérivés sont **proposés pour revue** ; le dossier n’est pas encore une baseline produit qualifiée. Doorstop vérifie la structure et les liens ; cette vérification ne vaut ni réussite des essais ni validation matérielle.

L’historique récupéré contient cinq échanges, sans accès aux échanges plus anciens. Il est archivé intégralement pour cette portion accessible. La complétude de la discussion d’origine n’est pas démontrée.

Le code applicatif propre conserve des stockages statiques et n’appelle aucun allocateur. L’utilisateur autorise les allocations **internes** du SDK standard au démarrage et en fonctionnement : RTOS, pilotes, Wi-Fi/lwIP et HTTP. Versions, ressources, budgets et traitement des refus d’allocation restent à définir et qualifier. Cette exception ne couvre pas une bibliothèque tierce quelconque ni une allocation directe dans notre code. Elle ne démontre aucune capacité ou performance réelle de la carte.

Le silicium identifié sur COM3 est un ESP32-D0WD-V3 r3.1 avec flash JEDEC de 4 Mio : la cible de compilation est `esp32`. La référence commerciale exacte de la carte reste inconnue ; aucune dépendance à la PSRAM n’est ajoutée.

Pour installer Doorstop et publier les exigences, consulter [l’outillage documentaire](tools/docs/README.md).
