# Évolution de la contrainte mémoire

Date : 2026-11-22. Autorité : utilisateur. Demande exacte : « Modifie la contrainte actuelle pour autoriser cette exception. » L’antécédent est la proposition d’un cœur applicatif statique et d’allocations internes SDK encadrées. Cette décision autorise une modification des exigences ; elle ne constitue pas une mesure ou une validation du firmware.

## Périmètre accepté

- Le code applicatif propre au projet reste sans allocation dynamique : contextes, acquisition, estimation, fenêtres, files, piles et objets RTOS applicatifs, snapshots, tampons JSON et diagnostics possèdent des stockages réservés.
- Les allocations internes des composants standards ESP-IDF effectivement utilisés sont autorisées, au démarrage et pendant le fonctionnement : démarrage système, objets/services RTOS du SDK, pilote I²C, Wi-Fi, lwIP et HTTP. Versions, composants, configuration et ressources doivent être inventoriés.
- Appeler une API standard pour créer ou fermer un objet interne SDK est permis ; cela n’autorise pas notre code à appeler directement `malloc`, `calloc`, `realloc`, `free` ou `heap_caps_*` pour ses propres stockages, ni à dissimuler un allocateur applicatif derrière un adaptateur.
- Les dépendances tierces ajoutées ne bénéficient pas automatiquement de cette exception. Le périmètre autorisé doit être explicite et versionné.
- Les réglages limitent les ressources documentées mais ne créent pas de quota mémoire strict par composant. Les pics observés ne constituent pas une preuve de maximum pour toutes les situations possibles.

## Critères de sortie du présent lot

1. Mettre à jour la règle normative et tous ses descendants concernés sans renuméroter les exigences.
2. Consigner ancienne règle, nouvelle règle, raison, preuve de décision utilisateur, date, autorité et essais à rejouer.
3. Retirer les blocages devenus obsolètes fondés uniquement sur l’existence d’allocations internes SDK ; conserver les jalons réels : carte, configuration, budget, comportement en défaut et qualification.
4. Distinguer allocation applicative interdite et allocation interne autorisée dans les méthodes de vérification. Prévoir mesure du minimum libre, plus grand bloc, fragmentation, traces et échecs, avec scénarios de démarrage, charge, client lent et reconnexion.
5. Préserver les archives originales et les conclusions des revues précédentes sous leur ancienne portée. Une note de contexte ne transforme aucun ancien échec en réussite.
6. Effectuer une revue indépendante des relations affectées puis contrôler et publier Doorstop sans mutation automatique des sources, liens ou approbations.

Les budgets chiffrés et la robustesse du SDK restent à établir sur la configuration cible. Les comportements en échec d’allocation doivent être examinés ; tous les composants ne sont pas présumés récupérer sans arrêt système. L’acquisition est isolée du traitement réseau applicatif, mais cette conception ne prouve pas la tolérance à tout épuisement global du SDK.

## Responsabilités et dépendances

| Lot | Responsable | Périmètre | Dépendance | Acceptation et contrôle |
| --- | --- | --- | --- | --- |
| Propagation normative | architect | Exigences Doorstop, décisions, sources, README, section projet non gérée d’AGENTS.md, cahier des charges, spécifications, index/web, anciens pilotages/plans | Accord utilisateur et cartographie des règles existantes | Texte actif cohérent, historique préservé ; revue tester |
| Conception firmware | embedded_c_developer | `docs/conception-detaillee/firmware-capteur.md` | Nouvelle règle et coordination avec architecte | Contrats autorisant les objets SDK selon périmètre, stockages applicatifs toujours statiques ; revue tester |
| Vérification indépendante | tester | `docs/validation-exception-memoire.md`, lecture seule des sources examinées | Gel des deux lots auteurs | Verdict documentaire, liens justifiés, contrôle/publication et empreintes stables |
| Coordination | master_orchestrator | Présent document et synthèse | Tous les lots | Autorité et périmètre explicites, aucun travail firmware ajouté |

## Retour arrière

Restaurer les textes et empreintes de liens de la version précédente si nécessaire, en conservant la décision et son retrait éventuel dans l’historique. Ne pas retirer silencieusement l’accord utilisateur. Aucun code firmware, outil documentaire ou définition d’agent spécialisé n’est modifié par ce lot. Seule une section projet hors du bloc géré d’AGENTS.md rappelle la nouvelle politique ; le bloc d’installation des agents reste intact.
