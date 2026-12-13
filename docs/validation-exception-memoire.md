# Revue indépendante de l’exception mémoire

Date : 22 novembre 2026. Responsable : `tester`.

**Conclusion : `pass` documentaire. État : `tested` et `validated` pour la propagation de la politique mémoire uniquement.** Aucun défaut bloquant n’a été relevé sur les sources finales.

## Périmètre et autorité

L’utilisateur a explicitement demandé de modifier la contrainte pour autoriser l’exception précédemment proposée. La revue contrôle la propagation documentaire de cette décision : stockage du code applicatif propre statique, allocations internes des composants ESP-IDF standards autorisées au démarrage et en fonctionnement dans une configuration figée, limitée et qualifiée.

Ce lot ne contient aucune implémentation firmware. Il ne qualifie ni consommation RAM, ni fragmentation, ni reprise après erreur d’allocation sur matériel.

La décision U07 est effective : aucune permission supplémentaire n’est requise au seul motif qu’une API d’un composant SDK autorisé alloue en interne. Les limites de carte, configuration, temps et budget restent à établir et qualifier avant de revendiquer la conformité d’un firmware.

## Points de contrôle

- Préserver les objets applicatifs statiques : contextes, fenêtres, piles/TCB propres, files, instantanés et buffers JSON. Interdire les allocations applicatives directes ou déguisées par un appel SDK servant de stockage libre.
- Autoriser réellement les allocations internes SDK concernées, y compris en réception, reconnexion et service HTTP ; ne pas conserver l’ancien blocage global sous un nouveau titre.
- Distinguer ressources SDK limitées par configuration, budget empirique de qualification et garantie de borne dure. Ne pas inventer de quota par composant ni de mesures réalisées.
- Prévoir observation des tas et capacités pertinentes, minimum libre, plus grand bloc, traces, fragmentation, pénurie mémoire et cycles de reconnexion/clients lents ; documenter les erreurs non récupérables possibles des dépendances.
- Conserver U02, l’archive originale et les anciens verdicts comme historiques, avec ancienne/nouvelle formulation, autorité, date, justification et impact sur les vérifications.
- Relire les exigences modifiées et les relations affectées avant capture de leurs nouvelles versions parentes. Tous les champs `reviewed` restent distincts de la revue technique des liens.
- Contrôler et publier avec l’outillage Doorstop non mutateur, puis vérifier les empreintes des sources et les cibles des liens locaux.

## Résultat de la revue ciblée

| Sujet | Constat final |
| --- | --- |
| Autorité et changement de critère | U06, la proposition antécédente et l’acceptation exacte U07 sont consignés ; D-09 précise ancienne/nouvelle règle, date, autorité, justification et validations à rejouer |
| Code propre | Contextes, données, fenêtres, files, snapshots, sérialisation et piles/TCB propres restent statiques ; aucun allocateur direct, pool équivalent ou usage du SDK comme tas de données applicatives n’est autorisé |
| SDK | Démarrage, RTOS/tâches système, pilotes dont I²C, services nécessaires, Wi-Fi/lwIP et HTTP autorisés au boot **et en fonctionnement**, selon composants/version/configuration inventoriés ; pas d’exception générale pour les bibliothèques tierces |
| Contrats firmware | Les API standard de création/destruction ne sont plus refusées uniquement parce qu’elles allouent. Handles SDK et stockage propre sont distingués ; nettoyage partiel via API, erreur mémoire et reprise bornée sont décrits |
| Mesure et budgets | RAM statique et tas SDK comptés séparément, régions/capacités et recouvrements distingués ; minimum libre, plus grand bloc, pics, persistants, traces et fragmentation prévus. Aucun quota dur par composant ni budget matériel mesuré n’est inventé |
| Épuisement | Scénarios démarrage, RX, clients lents, reconnexions et refus d’allocation prévus ; SDK fatal/abort/reset explicitement possible, sans garantie universelle de récupération ou de continuité de l’acquisition |
| Périmètre préservé | Algorithmes, unités, 39 signatures firmware et contrat JSON ne sont pas modifiés par la politique. Le binding des callbacks de la tâche HTTP SDK reste un travail d’intégration, sans choix implicite d’un autre serveur |
| Ancienne interdiction globale | Présente seulement comme citation, ancien critère ou contexte historique. Aucun blocage actif n’est fondé sur la seule existence d’allocations internes SDK autorisées |

Les 19 items modifiés ont été relus avec leurs parents et descendants concernés. Les **29 relations dont le parent a changé** sont toujours justifiées : **18 SWR→REQ et 11 TST→SWR**. Leur actualisation technique a été autorisée après cette revue, uniquement pour ces 29 relations et dans l’ordre des niveaux. Les autres relations restent inchangées. Cet accord porte sur la cohérence de traçabilité, pas sur une exécution de leurs essais.

## Préservation de l’historique

- Les 19 champs `before_yaml` de `sources/historique-contraintes-memoire.json` sont identiques aux originaux sauvegardés pour la revue. Ils n’ont pas été reconstruits à partir des nouvelles exigences.
- Les 19 champs `after_yaml` correspondent aux fichiers finaux ; la version avant revue des liens et le détail de l’actualisation des 29 empreintes sont conservés.
- `sources/conversation-originale.json` et `sources/historique.md` sont inchangés. L’empreinte de l’archive brute reste `d3abc1c68ece822634ca535ac63ba36242596d9ad9ef2b9d5318552b1f3f504c`.
- Les corps complets des deux anciens rapports sont conservés dans leur ordre initial. Seules des notes de contexte historique ont été ajoutées ; aucun ancien résultat, défaut ou critère n’est réinterprété comme une réussite du nouveau périmètre.
- U02 est conservée comme demande historique ; U07/D-09 définit désormais la règle courante.

## Contrôles exécutés

Sur Windows/Python 3.12 et Doorstop 3.2, après gel et actualisation contrôlée des liens :

```powershell
work/docs-venv/Scripts/python.exe tools/docs/build.py --check-only
work/docs-venv/Scripts/python.exe tools/docs/build.py
```

| Contrôle | Résultat |
| --- | --- |
| Validation et publication | Deux retours `0`, aucune erreur ni avertissement ; aucun contrôle de revue ou de liens suspects désactivé |
| Structure | 23 REQ, 37 SWR, 31 TST, 112 relations ; aucun lien inconnu ni parent normatif non couvert |
| Marques Doorstop | Les 91 champs `reviewed` restent nuls ; 112 empreintes parentes présentes après leurs revues techniques. Ces marques sont distinctes de l’accord utilisateur U07 et d’une qualification produit |
| Sources | 119 fichiers hachés avant/après contrôle et publication : aucun contenu modifié |
| HTML | 5 pages, 630 liens et fragments locaux vérifiés ; aucune cible cassée |
| Markdown | 34 références locales de fichiers vérifiées ; aucune cible absente |
| Instructions projet | Section mémoire ajoutée hors bloc d’équipe géré ; bloc géré identique au modèle. `check_sync.py` réussit en version 2.0.1 et le sous-module des agents ne comporte aucune modification |

Les 119 sources comprennent `requirements/`, `docs/`, `tools/docs/`, `README.md` et `AGENTS.md`, hors caches, vues générées et présent rapport. Empreinte SHA-256 du manifeste trié (`empreinte chemin relatif`, une ligne par fichier) : `b19eb37dcc47735d7df7173959a9efd3c3955121a5192ac270f54f25235065cc`.

## Limites du verdict

L’autorisation modifie la règle, pas les résultats matériels. Aucun firmware, SDK configuré, serveur ou banc physique n’a été compilé, déployé ou qualifié dans ce lot. Les budgets, seuils, effets de fragmentation, refus et chemins fatals restent à mesurer sur la configuration cible. Aucun essai antérieur n’est converti en réussite nouvelle, aucune borne mémoire absolue n’est déduite d’un pic observé et aucune compatibilité matérielle n’est annoncée.
