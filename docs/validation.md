# Revue indépendante du dossier

> Contexte historique : ce rapport conserve ses résultats et critères de la politique antérieure U02 (interdiction globale). L’accord utilisateur U07 et D-09 autorisent ensuite les allocations internes SDK sous conditions. Cette note ne modifie aucun verdict passé et ne qualifie pas la nouvelle politique ; voir la nouvelle revue dédiée.

Date : 22 novembre 2026. Responsable : `tester`.

## Périmètre et état

**Conclusion : `pass` pour le dossier documentaire comme base de revue. État : `tested` et `validated` au niveau documentaire uniquement.** Les défauts relevés ont été corrigés puis vérifiés indépendamment. Cette conclusion ne qualifie ni firmware, ni matériel, ni liaison Wi-Fi, ni compatibilité SteamVR.

La faisabilité du firmware sans aucune allocation dynamique peut rester bloquée sans empêcher la livraison d’une documentation qui expose correctement ce conflit. Une validation structurelle Doorstop ne constitue ni une acceptation utilisateur des cibles proposées, ni la réussite des futurs essais `TST`.

## Contrôles de contenu

- Archive brute : cinq échanges et dix messages, aucun indicateur de troncature ; `hasMore=false` et absence de curseur plus ancien. La complétude antérieure n’est pas démontrée.
- Empreinte SHA-256 de `sources/conversation-originale.json` avant validation : `D3ABC1C68ECE822634CA535AC63BA36242596D9AD9EF2B9D5318552B1F3F504C`.
- Le cahier des charges et le registre de décisions distinguent exigences utilisateur, choix hérités, propositions techniques et faits mesurés. Les performances proposées ne sont pas annoncées comme acquises.
- La contrainte mémoire inclut démarrage, RTOS, pilotes, réseau et radio ; les allocations SDK ne sont pas masquées par une exception d’initialisation. La PSRAM est distinguée d’une SDRAM parallèle.
- La carte annoncée « Esp32 Wroom-32 » est distinguée de la cible ESP32-S3 héritée. Le choix de cible est rouvert ; ni remplacement ni extension mémoire ne sont décidés implicitement.
- Inventaire statique, propriétaires, régions, saturation, concurrence et calcul entier sont explicités. Le sous-total proposé de 17 400 octets est arithmétiquement cohérent et exclut clairement les dépendances encore inconnues ; ce n’est pas une empreinte totale mesurée.
- Les trames UDP de 64/48 octets et l’IPC local de 40 octets ont des champs et offsets cohérents. Les domaines d’horloge, la fraîcheur, les séquences, les changements de session et le réarmement sont distingués. L’adaptateur possède un watchdog propre.
- Les validations réseau, axe SteamVR, matériel et jeu sont séparées ; les 21 éléments `TST` restent des essais spécifiés, non exécutés.

## Contrôles exécutés après corrections

Commandes exécutées sur Windows avec Python 3.12 et Doorstop 3.2 :

```powershell
work/docs-venv/Scripts/python.exe tools/docs/build.py --check-only
work/docs-venv/Scripts/python.exe tools/docs/build.py
```

Les deux commandes renvoient `0`, sans erreur ni avertissement. Les contrôles de revue et de liens suspects sont conservés ; aucun drapeau ne les désactive.

| Contrôle | Résultat |
| --- | --- |
| Couverture système → logiciel → vérification | 18 REQ, 27 SWR, 21 TST ; aucun parent normatif non couvert, aucun lien inconnu ni enfant sans parent |
| Revue sémantique des relations | 69 liens relus individuellement : 38 SWR→REQ et 31 TST→SWR ; tous justifiés par les textes |
| Versions parentes des liens | 69 empreintes capturées par l’auteur seulement après accord explicite du relecteur indépendant ; aucun lien suspect au contrôle final |
| Approbation des items | Les 66 champs `reviewed` restent nuls ; autorités et statuts restent distincts. La capture des relations ne vaut pas approbation produit |
| Conservation des sources | 85 fichiers sources hachés avant/après contrôle et publication : aucun contenu modifié |
| Publication HTML | 5 pages produites ; 387 liens locaux et fragments vérifiés, aucun lien cassé. Les trois cibles `#toc` manquantes du modèle Doorstop sont ajoutées uniquement dans les vues générées |
| Titres HTML | Titres de documents `treadmill-vr-req`, `treadmill-vr-swr`, `treadmill-vr-tst` ; index et matrice de traçabilité présents |
| Liens des documents Markdown | 18 références locales de fichiers vérifiées, aucune cible absente |
| Historique lisible | Les textes intégraux des dix messages sont présents à l’identique dans la transcription ; l’archive brute n’a pas changé |

Les 85 sources comprennent les fichiers de `requirements/`, `docs/sources/`, `tools/docs/`, les narrations Markdown directement sous `docs/` et `README.md`. Ce rapport, les caches et les vues générées sont exclus de cette empreinte. Empreinte SHA-256 de leur manifeste trié (`empreinte chemin relatif`, une ligne par fichier) : `7cd96495e53919fc57032a06ad42699e01f550bec6957379baae2088e5ea6f30`.

Empreinte SHA-256 de l’archive brute après contrôle : `d3abc1c68ece822634ca535ac63ba36242596d9ad9ef2b9d5318552b1f3f504c`, identique à l’état initial.

L’absence d’avertissement au contrôle structurel ne signifie pas qu’une référence produit est approuvée : les items restent non approuvés. Un contrôle imposant l’approbation de tous les items n’est pas déclaré réussi.

## Constats transmis à l’architecte

| ID | Constat initial | Résolution |
| --- | --- | --- |
| T-DOC-01 | Une borne d’âge exigée entièrement positive peut rejeter une trame causale : RTT corrigé de 2 ms, incertitude ±1 ms et âge estimé 0,85 ms donnent un intervalle de −0,15 à 1,85 ms. Le critère proposé peut interdire les entrées en boucle locale. | Corrigé dans D-06, SWR011 et TST011 : borne supérieure limitée, incertitude bornée, futur démontré rejeté, chevauchement causal possible. Ancienne proposition et contre-exemple conservés. |
| T-DOC-02 | Le bit source de continuité perdue pouvait être effacé par un réarmement local hôte sans commande source définie. | Corrigé : bit source persistant jusqu’à nouvelle session ; suivi local hôte distinct, sans commande distante inventée. |
| T-DOC-03 | Les domaines des divisions et le comptage mémoire devaient être explicites : pleine échelle et circonférence positives, paramètres bornés, cumul sans dépassement signé et catégories de carte mémoire disjointes. | Corrigé dans la spécification : divisions protégées, limites de calcul et position explicites ; piles/TCB présents dans BSS/data comptés une seule fois. |
| T-DOC-04 | `build.py --check-only` renvoyait `0` mais Doorstop 3.2 marquait automatiquement les nouveaux items comme revus et tentait leur ajout à l’index Git, malgré `--no-reformat`. Les valeurs par défaut `REVIEW_NEW_ITEMS=True` et `ADDREMOVE_FILES=True` expliquent cet effet de bord. | Corrigé par `doorstop_cli.py` : mutations automatiques désactivées, contrôles conservés. Les empreintes accidentelles ont été retirées par l’auteur ; revue des relations distincte et réelle ensuite. Recontrôle final : 85 sources inchangées, 66 items toujours non approuvés. |
| T-DOC-05 | Une reprise IPC dans la même epoch pouvait laisser réactiver un axe armé après timeout du pilote. | Corrigé dans SWR018, TST014 et le registre : timeout/invalidité verrouillent le neutre ; observation désarmée puis nouvel armement local requis avant reprise. |

Un contrôle explicite du débordement de position cumulée a également été demandé pour compléter les bornes arithmétiques déjà prévues. Ces observations concernent des propositions détaillées de la première version, pas une modification des contraintes utilisateur.

La revue sémantique et l’accord de capture des seules relations parentes ont été transmis à l’architecte le 22 novembre 2026. Aucun `review all`, `clear all`, estampillage initial automatique ou suppression de contrôle n’a servi à produire le verdict final.

## Limites de couverture

L’outillage est exécuté sur Windows/Python 3.12. Aucun verdict Linux, matériel ou runtime VR n’en découle. Aucun code C n’est livré dans ce lot : compilation et tests firmware ne sont donc pas revendiqués.

Restent ouverts : complétude historique antérieure, identification exacte de la carte, faisabilité sans allocation de toute la chaîne embarquée, choix mémoire et licences à confirmer, acceptation des solutions et seuils proposés. Le firmware Wi-Fi standard ne devient pas conforme par cette revue. Le verdict `pass` vaut pour la documentation explicite de ces limites et sa traçabilité, pas pour leur résolution technique.
