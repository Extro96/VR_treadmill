# Compte rendu — étape 1 : décisions et profil matériel

Date : 23 novembre 2026. Responsable : architecte. État : **documenté ; prêt à développer sans matériel, non compilé, non flashé et non qualifié**.

## Portée réalisée

Cette étape prépare le premier POC de banc capteur, sans firmware, site web, installation, build, flash, connexion réseau ni essai physique. Les règles C intégrales sont archivées dans `docs/regles-developpement-c.md` et référencées hors du bloc d’équipe géré dans `AGENTS.md`.

D-10 et le [profil initial](../conception-detaillee/profil-initial.md) établissent le profil documentaire de l’étape 1 : cible ESP32 classique proposée, AS5600 I²C, cadence diagnostique 100 Hz, application statique sous D-09 et HTTP ESP-IDF standard séparé de l’acquisition. L'identification COM3 postérieure est consignée séparément dans le [rapport associé](identification-com3.md) et dans D-11 ; elle ne transforme pas cette étape en essai physique.

## Décisions, preuves et limites

| Sujet | État | Suite vérifiable |
| --- | --- | --- |
| Carte | À la clôture de l'étape : WROOM-32 présumée ESP32 classique ; carte exacte inconnue | Identification ultérieure de la puce sur COM3 dans le rapport associé ; broches physiques toujours à relever avant flash |
| SDK/outils | ESP-IDF 5.4.4 et versions précises proposés | Installer/vérifier et compiler au lot 2 |
| I²C | GPIO21/22, 3,3 V, bus 400 kHz et acquisition 100 Hz proposés sous conditions | Vérifier breakout, alimentation et tirages avant mise sous tension |
| Concurrence | Acquisition, service/console et HTTP SDK séparés | Implémenter F33/F39 et leurs copies au lot 6 |
| Mémoire | Enveloppe de préparation 276 KiB, trace optionnelle 8 KiB | Mesurer aux lots 2/5/6 puis qualifier au lot 9 |
| HTTP | Descripteur SDK normalisé ; 250 ms total non qualifié | Tester limites, fermeture et client lent |

Les références consignées dans le profil et `docs/sources/references.md` établissent des API/versionnements, pas une compatibilité de la carte non identifiée.

## Entrées ouvertes

1. Référence ou identification de carte, broches disponibles et positions de connecteur. Le silicium et le port COM3 ont été identifiés après l'étape, sans identifier la carte.
2. Référence du breakout AS5600, alimentation, régulateur et tirages présents.
3. Options SDK acceptées, taille ABI, linker, piles, pics et erreurs internes.
4. Mesures I²C, cohérence des octets, bruit et seuils du montage physique.
5. Limites HTTP SDK, requêtes lentes/fragmentées et enveloppes mémoire réelles.

L’identification de la carte, du port et du câblage, puis un profil de build vérifié, conditionnent le flash. Les mesures de tas, I²C, bruit et HTTP conditionnent la qualification, non le premier flash. Aucun de ces éléments ne bloque le socle, le cœur simulé ni les fixtures de contrat.

## Lots, responsables et retour arrière

| Lot | Responsable | Dépendance | Sortie observable | Retour arrière |
| --- | --- | --- | --- | --- |
| 2 — socle | devops_engineer | D-10 | Build minimal et test hôte exécuté | Retirer le socle du lot |
| 3 — cœur | embedded_c_developer | 2 | Calcul statique testé sans I²C/HTTP | Revenir au lot 2 |
| 4 — pilote | embedded_c_developer | 2 | Réponses simulées et diagnostic | Revenir au lot 2 |
| 5 — acquisition | embedded_c_developer | 3–4 | Snapshot cohérent/source simulée | Revenir au lot 4 |
| 6 — réseau/API | embedded_c_developer | 5 | STA/HTTP simulé, mémoire caractérisée | Revenir au lot 5 |
| 7 — navigateur | javascript_typescript_developer, intégration embedded_c_developer | 6 | Page sur fixtures, sans revendication Wi-Fi | Revenir au lot 6 |
| 8–10 | tester puis spécialistes | lots précédents + banc | Essais, qualification et recette | Profil validé précédent |

`tester` valide indépendamment. Une divergence de contrat, seuil, matériel ou risque retourne à G1/G2 et à l’autorité compétente. Les relations Doorstop ne sont pas estampillées par cette étape.

## Contrôles et état de porte

- Contrôle documentaire des propriétaires, F33/F39, séparation HTTP/acquisition et enveloppe mémoire proposée.
- D-09, archives et résultats historiques préservés ; aucune dérogation générale ajoutée.
- Aucun test firmware exécutable, compilation, formatage C, mesure de tas, lecture I²C, réseau ou navigateur n’a été réalisé.

Les décisions et le plan du présent lot sont documentés. La conclusion de la revue indépendante de cette étape figure dans [le rapport de validation](etape-01-validation.md). Les lots de réalisation suivants et la qualification matérielle restent à exécuter. Cette étape ne les lance pas.

## Retour arrière documentaire

Restaurer les versions antérieures de `AGENTS.md`, `README.md`, `docs/decisions.md`, `docs/conception-detaillee/` et retirer ce compte rendu. Ne pas modifier D-09, les archives de conversation ni les résultats de validation historiques.
