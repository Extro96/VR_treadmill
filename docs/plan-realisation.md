# Plan de réalisation et portes de décision

Date : 2026-11-22. Plan établi par `task_planner`, consigné par le maître. Le travail autorisé porte sur la documentation et son contrôle. Les lots futurs sont des conditions de lancement, pas une autorisation de développement ou de modification du matériel.

## Responsabilités et dépendances

| Lot | Responsable | Périmètre et livrable | Dépendances | Vérification | État initial |
| --- | --- | --- | --- | --- | --- |
| D1 — Dossier documentaire | architect | `docs/`, `requirements/`, index ; cahier des charges et spécifications | Sources historiques accessibles, preuves constructeur, outillage | tester | En cours |
| D2 — Revue indépendante | tester | `docs/validation.md` ; revue du dossier en lecture seule | D1 | Synthèse du maître | À lancer |
| F1 — Profil et qualification mémoire SDK | architect pour le profil, spécialiste embarqué pour mesures futures | Version/configuration, ressources, budgets et scénarios de refus | D-09 acceptée, revue documentaire | tester indépendant | Profil et mesures à réaliser |
| F2 — Réseau simulé sur hôte | python_developer | Simulateur, récepteur et tests ; chemins à fixer avant développement | Contrat hôte accepté et plan détaillé | tester | Non autorisé par ce lot |
| F3 — Intégration SteamVR | Spécialiste d’intégration nommé au prochain plan | Bridge/pilote et bindings de test | Contrat accepté ; données locales puis F2 pour le réseau intégré | tester | Non autorisé par ce lot |
| F4 — Qualification embarquée | embedded_c_developer pour le firmware ; tester pour les essais | Acquisition et transport sur matériel identifié ; lots séparés | F1 accepté, contrat qualifié en F2 ; F3 pour la chaîne complète | tester indépendant | Bloqué par F1 |

L’outillage documentaire appartient à `devops_engineer` : `tools/docs/`, environnement local `work/` et exclusions Git de ces fichiers temporaires. Le maître accepte cette organisation documentaire réversible. L’architecture du produit reste ouverte.

## D1 — Finaliser le dossier

- **Objectif :** une base de revue concise, traçable et exploitable. Chaque spécification renvoie à une exigence, chaque exigence possède une méthode de vérification ; les décisions, propositions et limites de récupération historique sont visibles.
- **Exclusions :** firmware, approbation implicite d’un protocole, modification des agents et du sous-module. Conserver l’archive d’origine intacte.
- **Contrôles :** validation Doorstop, publication lisible et liens cohérents ; aucune revendication d’essai non exécuté.
- **Documents :** cahier des charges, spécifications, bibliographie, historique et index.
- **Retour arrière :** retirer ou restaurer uniquement les nouveaux documents concernés, conserver les sources et les critères précédents.

## D2 — Revue indépendante

- **Objectif :** détecter contradictions, exigences invérifiables et ruptures de traçabilité ; conclure `pass`, `fail` ou `blocked`, avec les preuves et limites.
- **Exclusions :** correction des spécifications par leur validateur et validation fonctionnelle du futur produit.
- **Contrôles :** commandes Doorstop documentées ; code propre statique, périmètre exact des allocations internes SDK autorisées, budget par région/capacité, refus/saturation, neutre et séparation réseau/SteamVR. Les rapports précédents sont attachés à leur politique datée.
- **Document :** rapport daté `docs/validation.md`.
- **Retour arrière :** rouvrir D1 sans réduire les critères ; conserver les défauts constatés et leur résolution dans le rapport.

## F1 — Établir le profil et qualifier la mémoire SDK

- **Objectif :** appliquer D-09, déjà acceptée : code propre sans allocateur, allocations internes SDK admises et maîtrisées.
- **Acceptation :** identifier carte/module ; figer SDK/composants/configuration, inventorier ressources et définir budget prévisionnel/scénarios ; qualifier pics, fragmentation, fuites et refus pendant le développement/les essais futurs. Distinguer statique, piles propres et tas SDK, capacités interne/DMA/externe, sans double comptage.
- **Exclusions :** allocation directe propre, extension arbitraire aux bibliothèques tierces, quota dur par composant présumé, achat de mémoire.
- **Contrôles :** boot dès point instrumentable, RX, client lent, connexions répétées, reconnexions et OOM ; libre/minimum/plus grand bloc et traces statiques, nettoyage SDK et acquisition indépendante des saturations HTTP.
- **Documents :** profil versionné, budgets mesurés, rapport d’erreurs/fragmentation et lacunes de preuve.
- **Retour arrière :** marquer l’option abandonnée et conserver les preuves et le raisonnement.
- **Verrou :** aucune conformité matérielle n’est acquise avant ces preuves. L’accord utilisateur sur l’exception existe dans U07 ; ne pas redemander cette même autorisation. Le présent lot reste documentaire et ne lance aucun développement firmware.

## F2 — Qualifier le réseau sans matériel

- **Objectif :** éprouver le contrat et les mesures sans capteur ni casque.
- **Acceptation :** vitesse signée, arrêt, doublons, désordre, pertes, redémarrage, rupture et neutre ; mesures de latence et de jitter correctement définies.
- **Exclusions :** firmware, injection SteamVR et performance Wi-Fi déduite de la boucle locale.
- **Contrôles :** scénarios déterministes puis réseau réel. Ne publier l’aller simple qu’avec erreur de synchronisation bornée.
- **Documents :** contrat versionné et rapports de mesure. Les fichiers applicatifs seront affectés lors d’un prochain plan accepté.
- **Retour arrière :** désactiver le banc et revenir au contrat précédent avec ses tests.

## F3 — Qualifier SteamVR séparément

- **Objectif :** distinguer publication d’un axe et consommation réelle par une application identifiée.
- **Acceptation :** consigner OS, architecture, SteamVR, application et bindings ; vérifier mouvement, neutre, arrêt du récepteur et coexistence des contrôleurs.
- **Exclusions :** compatibilité universelle et assimilation d’un pilote détecté à une locomotion fonctionnelle.
- **Contrôles :** données locales connues avant réseau F2 ; résultats distincts pour Windows, Linux hôte et Frame autonome. Le spécialiste d’intégration possède le code ; `tester` possède les scénarios et preuves.
- **Documents :** matrice des configurations effectivement essayées.
- **Retour arrière :** désenregistrer le pilote de test et restaurer les bindings sauvegardés.

## F4 — Qualifier l’embarqué réel

- **Objectif :** remplacer la simulation par l’AS5600 et le module retenu après clarification matérielle, sans modifier les critères acquis. Le matériel déclaré disponible est un « Esp32 Wroom-32 » ; le S3 reste une cible antérieure à réexaminer. Séparer les lots de développement et de validation.
- **Acceptation :** prouver la conformité mémoire sur toute la durée de vie ; contrôler angle, sens et vitesse, défauts I²C et aimant, pertes réseau et neutre ; comparer au banc simulé.
- **Exclusions :** validation mécanique, compatibilité mémoire supposée et assouplissement des seuils après échec.
- **Contrôles :** audit du binaire et de la carte mémoire, piles, instrumentation des allocations, défauts et saturation. Une configuration avec PSRAM possède sa propre campagne. La chaîne complète dépend aussi de F3.
- **Documents :** rapport matériel, budgets mesurés et matrice de qualification.
- **Retour arrière :** revenir au banc simulé et au firmware précédemment identifié ; suspendre l’intégration mécanique si les preuves échouent.

Toute modification d’un critère conserve son texte précédent, la justification, les preuves, l’autorité, la date et l’impact sur les validations déjà réalisées. Aucun critère proposé dans le dossier n’est réputé accepté par sa seule présence dans Doorstop.
