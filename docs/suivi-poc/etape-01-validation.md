# Revue indépendante — étape 1

Date : 23 novembre 2026. Responsable : `tester`. Conclusion : **PASS documentaire indépendant (G6)**.

## Périmètre

Cette revue porte uniquement sur la préparation documentaire du POC : règles C archivées, profil initial, interfaces et contextes SDK, chemins de modules/tests, inventaire et réserves mémoire prévisionnels, responsabilités et portes de validation. Aucun code, installation d’outils, build ou flash ne fait partie de cette étape.

La référence commerciale de la carte n’est pas connue. Le brochage doit être analysé comme proposition conditionnelle pour ESP32 classique, puis confirmé sur la carte réellement disponible. Une identification fonctionnelle suffisante peut être obtenue ultérieurement par marquages, schéma fiable et lecture non destructive ; une référence commerciale exacte n’est pas rendue arbitrairement obligatoire.

## Critères de revue

- Archive fidèle des règles C intégrales, sections et exemples compris ; priorité actuelle D-09 explicite sans altération de la citation d’origine.
- Cible provisoire ESP32 classique, version SDK et outils précisément proposés, chemins et propriétaires définis. Aucun S3, brochage, alimentation, liaison USB ou PSRAM présumé confirmé.
- Propriété concrète des données entre tâche applicative de service et callbacks de la tâche HTTP SDK définie avant code ; pas de simple renvoi de ce choix à l’implémentation.
- Différence entre timeout SDK en millisecondes et budget applicatif en microsecondes traitée honnêtement. Le rejet d’une lecture tardive ne constitue pas une borne dure de durée de l’appel SDK.
- Nouveau profil diagnostic proposé et ancien profil conservés avec raison, autorité et impact de test ; aucune performance passée ni métrologie matérielle inventée.
- Inventaire statique complet, espaces de travail et piles inclus, sans double comptage ; réserve SDK numérique d’ingénierie clairement provisoire, à mesurer puis qualifier.
- Développement sans matériel possible ; flash et essais physiques conditionnés seulement par les entrées réellement nécessaires.
- Lots futurs bornés, responsables, dépendances, acceptation observable et retour arrière ; aucune étape suivante implémentée.
- Traçabilité, liens et instructions projet cohérents, bloc d’équipe géré préservé ; contrôle et publication Doorstop sans mutation automatique des sources.

## Contrôles exécutés

| Contrôle | Résultat | Preuve concise |
| --- | --- | --- |
| Intégrité de l’archive C | PASS | Les sections, contraintes et exemples structurants de la règle C complète sont présents. La note de priorité D-09 est séparée du texte archivé : elle interdit toujours l’allocation applicative propre et ne réécrit pas la règle historique `malloc`/`free`. |
| Politique et hypothèses matérielles | PASS | Le profil retient provisoirement `esp32` classique, GPIO21/GPIO22 et I²C 3,3 V comme candidats conditionnels. Il ne revendique ni carte, ni breakout, ni PSRAM, ni liaison USB confirmés. |
| Temps et acquisition | PASS | Le profil distingue timeout SDK I²C de 1 ms et rejet post-mesure supérieur à 2 ms ; ce dernier n’est pas présenté comme préemption ou borne murale. Le profil 100 Hz coexiste avec la proposition historique 1 kHz/400 µs/50 ms, explicitement non qualifiée. |
| Concurrence HTTP | PASS | L’acquisition, le service STA et la tâche HTTP SDK ont des propriétaires distincts. F33 reçoit une copie `bench_response_context_t`; F39 valide un descripteur normalisé. La copie est bornée et sans attente ; aucun JSON V1 supplémentaire n’est annoncé. |
| Mémoire | PASS | L’arithmétique est cohérente : 20 + 32 + 192 + 32 KiB = 276 KiB (282 624 octets), plus trace optionnelle de 8 KiB. Elle est bien une enveloppe d’ingénierie, non une mesure, quota SDK ou preuve d’adéquation DRAM. |
| Historique et critères | PASS | D-10 ajoute une décision de préparation sans modifier les exigences Doorstop ni leurs empreintes. Les résultats historiques et D-09 restent distincts ; aucune baisse de seuil ou réussite rétroactive n’est déclarée. |
| Liens et cohérence documentaire | PASS | `tools/docs/build.py --check-only` s’exécute avec succès sur la copie gelée. Le lien vers l’archive C est hors du bloc d’équipe géré dans `AGENTS.md`. |
| Périmètre | PASS | Aucun fichier firmware, C/C++, installation, build, flash, test matériel ou test réseau n’a été ajouté ou revendiqué par cette étape. |

## Éléments non testés et portes suivantes

Cette conclusion valide seulement la préparation documentaire. Elle ne valide pas le firmware, la compilation C11, le formatage, les API ESP-IDF sur la version proposée, la carte WROOM-32 réellement disponible, le câblage AS5600, le Wi-Fi, HTTP, les délais, les budgets mémoire ou le navigateur.

Les prérequis bloquant le flash et la qualification restent : identification non destructive de la puce/carte et du port, vérification des GPIO et du domaine électrique du breakout, installation contrôlée des outils, carte de liens/`sizeof`, puis mesures des pics SDK, des défauts I²C, des clients HTTP lents et des reprises réseau. Une divergence d’API, de mémoire, de matériel ou de budget doit retourner à G1/G2 avant code.

## État de validation

- Étape 1 : `tested` (contrôles documentaires) et `validated` (PASS G6 documentaire).
- Développement et qualification du POC : non démarrés ; non validés.
- `ready_for_delivery` : non applicable et non revendiqué.
