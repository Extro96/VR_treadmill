# Pilotage de la documentation

Date : 2026-11-22. État : rédaction, aucune implémentation firmware autorisée par ce lot.

## Objectif et périmètre (G0)

Produire en français un cahier des charges, les spécifications logicielles dérivées et leur vérification traçable dans Doorstop. Les textes doivent être lisibles par une personne technique et concis. Préserver les décisions et leur évolution issues de la conversation d’origine et des instructions actuelles. La politique actuelle D-09/U07 conserve notre code statique et autorise les allocations internes SDK au démarrage et en fonctionnement, sous configuration/budget/qualification. L’interdiction globale U02 est conservée comme historique, pas comme règle courante ; aucune autre exception implicite n’est autorisée.

Le lot couvre la documentation, l’outillage documentaire local et la revue indépendante. Il exclut le développement du POC, l’achat matériel et toute affirmation de compatibilité ou de performance non mesurée.

## Acceptation

- Cahier des charges et spécifications séparés, exigences identifiées et reliées aux sources.
- Chaîne Doorstop réelle et exécutable, exigences système vers logiciel vers vérification.
- Historique accessible archivé sans prétendre récupérer des échanges non retournés par la source.
- Répartition mémoire explicite, statique, dimensionnable à la compilation et limites des dépendances documentées.
- Distinction entre exigences utilisateur, propositions techniques, décisions acquises et décisions ouvertes.
- Réseau et SteamVR qualifiés séparément ; aucune validation matérielle inventée.
- Validation Doorstop et revue documentaire indépendante concluantes pour livrer le dossier comme base de revue. Les mesures réelles de budget SDK, refus d’allocation, carte et délais restent à réaliser ; leur absence est déclarée sans transformer la documentation en preuve matérielle.

## Responsabilités

| Lot | Responsable | Périmètre | Dépendance | Vérification |
| --- | --- | --- | --- | --- |
| Collecte historique et coordination | master_orchestrator | sources, pilotage | accès conversation | architect, tester |
| Preuves constructeur et API | documentation_scout | lecture sources officielles | G0 | architect |
| Outillage Doorstop | devops_engineer | work, tools/docs | G0 | tester |
| Cahier des charges et spécifications | architect | documentation et exigences Doorstop | preuves G1 | tester |
| Plan de suite | task_planner | lots futurs, sans implémentation | spécifications | master |
| Revue indépendante | tester | rapport de validation, lecture des autres fichiers | dossier constitué | master |

## Décisions et limites

- Autorité produit : utilisateur. Dernière instruction prioritaire U07 : autoriser l’exception « application statique, allocations internes SDK encadrées », avec portée courante D-09.
- L’orientation ESP32/AS5600/ESP-IDF constitue la base héritée ; le jalon actif U05 reste le banc capteur avec visualisation web. L’allocation interne SDK est autorisée mais les budgets et erreurs restent à qualifier avant déclaration conforme, sans autorisation de développer du firmware dans le présent lot documentaire.
- Clarification utilisateur pendant la rédaction : « J'ai uniquement l'information que c'est une Esp32 Wroom-32 ». Ce marquage désigne la famille ESP32 classique, distincte du S3 envisagé. La référence exacte de carte reste inconnue. La cible matérielle et les possibilités de mémoire externe sont donc rouvertes ; aucun remplacement ou achat n’est décidé. Les constats propres au S3 ne doivent pas devenir des preuves de conformité de cette carte.
- Le maître accepte l’organisation documentaire et l’outillage local réversible. L’évolution mémoire est explicitement acceptée par l’utilisateur dans U07, pas décidée par le maître ; aucun changement matériel implicite n’est autorisé.
- L’API historique retourne cinq échanges, sans curseur plus ancien, sans pièce jointe. La complétude de la conversation initiale n’est donc pas démontrée. L’archive est exhaustive pour la réponse accessible uniquement.
- Git est initialisé sans commit ; l’identité d’auteur n’est pas configurée. La provenance des sources et les changements documentaires sont consignés dans les fichiers ; un historique Git signé par l’auteur ne sera pas inventé.

## Retour arrière

Supprimer uniquement les nouveaux chemins documentaires et l’outillage du présent lot, après vérification de leur périmètre. Ne pas modifier les ressources canoniques des agents ni leurs copies installées.
