# Conception détaillée — banc capteur

Version de travail du 23 novembre 2026. **Documentation uniquement : aucun firmware ni site web n’est implémenté par ce lot.** L'identification postérieure sur COM3 confirme le silicium ESP32-D0WD-V3 ; elle ne vaut pas relevé des connecteurs ni validation physique du bus I²C.

## Objectif du jalon

Valider une roue libre portant un aimant, un AS5600 fixe en face et l’ESP32 relié au capteur. L’utilisateur réalise le montage physique. Le logiciel doit lire le capteur et rendre observables angle, vitesse angulaire, accélération/décélération, inversion et défauts depuis un navigateur, par l’adresse IP obtenue sur le routeur Wi-Fi.

La puce lue sur COM3 est un ESP32-D0WD-V3, révision v3.1. Elle ne doit pas être assimilée au S3 initialement envisagé. La carte et le module commerciaux restent inconnus : connecteurs, flash, RAM et PSRAM ne sont donc pas inférés. Ce banc ne nécessite ni diamètre de roue, ni conversion en vitesse linéaire, ni PSRAM présumée. UDP de locomotion, récepteur PC, pilote et SteamVR restent hors de ce jalon ; leurs exigences historiques sont conservées pour la suite du produit.

## Lecture du dossier

1. [Profil initial de l’étape 1](profil-initial.md) : cible `esp32`, outils, mémoire et conditions de portage.
2. [Fonctions firmware et capteur](firmware-capteur.md) : contrats C envisagés, acquisition, estimation, supervision, snapshots et frontières SDK.
3. [Réseau et visualisation](reseau-visualisation.md) : routes, schéma JSON et fonctions du navigateur.
4. [Hub de configuration, point d’accès et répartition des réglages](hub-configuration.md) : mise en service sans réseau, portail captif, provisionnement BLE, test d’aimant et canal de configuration vers le driver (proposition du 14 décembre 2026).
5. [Identification COM3](../suivi-poc/identification-com3.md), [décisions](../decisions.md), [pilotage du jalon](../pilotage-banc-capteur.md) et [revue indépendante](../validation-banc-capteur.md).

Les contrats sont des propositions de conception sous les contraintes utilisateur imposées. Les valeurs temporelles proposées doivent être qualifiées avant d’être considérées comme des performances acquises.

## Architecture retenue pour la documentation

```text
AS5600 -> acquisition I²C -> estimation angulaire -> snapshot statique cohérent
                                                        |
                              adaptateur STA/HTTP sous budget SDK
                                                        |
                                  navigateur à l’adresse IP du banc
```

| Composant | Propriétaire des données | Interface et limite |
| --- | --- | --- |
| Port capteur | Acquisition seule | Lectures bornées ; pas de lecture I²C depuis HTTP |
| Cœur angulaire | Tâche de mesure | État et fenêtres statiques ; calcul entier, temps réel mesuré |
| Snapshot | Producteur mesure, lecteurs par copie | Une dernière valeur cohérente, pas de file de mesures |
| Adaptateur STA/HTTP | Contexte réseau distinct | Copie courte puis sérialisation/envoi hors verrou capteur |
| Navigateur | Mémoire du poste utilisateur | Historique borné de 300 points ; pas d’historique sur l’ESP |

Le cœur de mesure est indépendant du transport et réutilisable pour le futur POC. L’affichage n’est pas la source de vérité des dérivées : il présente les résultats et leur validité calculés par le firmware.

## Porte de faisabilité mémoire

**Politique actuelle acceptée par U07 : application statique, allocations internes SDK encadrées.** ESP-IDF standard peut allouer au démarrage et en fonctionnement pour le RTOS, les pilotes, Wi-Fi/lwIP et HTTP. Nos contextes, fenêtres, snapshots, buffers de sérialisation et tâches propres restent statiques ; aucun appel direct à un allocateur n’est autorisé dans notre code. Les appels aux API SDK créant leurs objets internes sont permis dans le périmètre inventorié de D-09.

L’adaptateur standard n’est plus bloqué par le seul fait d’allouer. Ses portes sont maintenant version/configuration figées, ressources configurées, budgets mesurés par région/capacité, comportement sur refus d’allocation, fragmentation et délais qualifiés sur la carte exacte. Les tailles SDK restent inconnues tant que ces mesures ne sont pas faites. Une saturation HTTP doit refuser ou dégrader le service sans bloquer l’acquisition déjà active. Aucun quota dur par composant n’est déduit d’une simple option de configuration.

L’interdiction totale antérieure est historisée dans D-01/D-08 et remplacée par D-09 ; les résultats documentaires précédents restent attachés à cette ancienne politique. Aucun matériel supplémentaire ni code d’implémentation n’est autorisé par cette évolution documentaire. L’alternative d’une observation locale sans réseau reste possible comme étape, sans satisfaire à elle seule l’accès navigateur.

## Valeurs et temps à ne pas confondre

| Donnée | Sens |
| --- | --- |
| Angle brut | Valeur AS5600 de 0 à 4 095, modulo un tour |
| Angle en millidegrés | Conversion du brut, sans position physique de référence imposée |
| Vitesse en mdeg/s | Dérivée sur une fenêtre ; datée au centre de cette fenêtre |
| Accélération en mdeg/s² | Variation de vitesse entre deux fenêtres, avec leur durée réelle |
| Phase | Repos, régime stable, accélération, décélération, inversion ou défaut |
| Âge | Durée depuis la mesure ; le navigateur ne mélange pas son horloge avec celle de l’ESP |

Une vitesse négative n’est pas une décélération. La phase d’accélération/décélération concerne l’évolution de la valeur absolue de la vitesse. Une inversion est traitée séparément, avec remise en condition des dérivées selon le contrat firmware. Les données de démarrage, défaut ou historique insuffisant sont indisponibles, pas artificiellement nulles.

Les compteurs de transitions de phase rendent visibles les événements brefs survenus entre deux lectures HTTP. Ils ne permettent pas de reconstituer leur chronologie complète. La fréquence HTTP proposée de 10 Hz ne limite pas la fréquence de mesure interne et ne prouve pas la capture de chaque événement.

## Périmètre traçable ajouté

Les nouveaux IDs prolongent les IDs existants sans les renuméroter. Leur attribut `phase` vaut `banc_capteur`.

| Besoin ajouté | Spécifications | Vérifications prévues |
| --- | --- | --- |
| REQ019 Banc physique capteur | SWR028, SWR029 | TST022, TST023 |
| REQ020 Grandeurs angulaires et phases | SWR030, SWR031 | TST024, TST025 |
| REQ021 Routeur Wi-Fi et navigateur | SWR032, SWR033, SWR034 | TST026, TST027, TST028 |
| REQ022 Conception fonction par fonction | SWR035 | TST029 |
| REQ023 Observabilité bornée | SWR036, SWR037 | TST030, TST031 |

Les liens vers REQ003/004/005/011/012/013/016/017/018 héritées préservent les contraintes mémoire, temps, développement et traçabilité. Les méthodes `TST` de ce jalon sont spécifiées, non exécutées sur matériel.
