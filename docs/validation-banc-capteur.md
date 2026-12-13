# Revue indépendante de la conception du banc capteur

> Contexte historique : ce rapport conserve ses résultats et critères de la politique antérieure U02 (interdiction globale). L’accord utilisateur U07 et D-09 autorisent ensuite les allocations internes SDK sous conditions. Cette note ne modifie aucun verdict passé et ne qualifie pas la nouvelle politique ; voir la nouvelle revue dédiée.

Date : 22 novembre 2026. Responsable : `tester`.

**Conclusion : `pass` documentaire ; état `tested` et `validated` pour la conception seulement.** Aucun défaut bloquant ne subsiste dans le dossier relu. Les limites de réalisation et de qualification restent ouvertes explicitement.

## Périmètre

Cette revue porte sur la conception fonction par fonction du banc AS5600, roue libre/aimant, ESP32 indiqué WROOM-32, connexion au routeur et visualisation par navigateur. Elle ne développe ni ne teste un firmware, une page déployée, un matériel ou une liaison Wi-Fi réelle.

L’interdiction d’allocation dynamique reste une contrainte de tout le système embarqué. Un résultat documentaire favorable n’autorise pas les allocations du démarrage, du SDK, du RTOS, des pilotes ou du serveur HTTP standard. La faisabilité de leur remplacement reste un jalon distinct.

## Critères de revue

- Contrats des fonctions : signature, catégorie, entrées/sorties, unités, propriété, états, erreurs, contexte d’appel, synchronisation et bornes.
- Acquisition : diagnostic magnétique, transactions bornées, angle brut, déroulement, limites de vitesse et reprise après défaut.
- Traitement : temps réels et centres des fenêtres, échauffement des dérivées, accélération/décélération dans les deux sens, hystérésis et événements entre rafraîchissements.
- Mémoire et ordonnancement : stockage statique complet, piles et contextes, instantané cohérent, saturation et indépendance de l’acquisition vis-à-vis du réseau.
- HTTP/JSON/navigateur : taille maximale démontrée, valeurs invalides distinctes de zéro, entiers 64 bits représentables, requête unique, historique borné et traitement des pertes de liaison.
- Traçabilité : nouveaux besoins, fonctions et vérifications reliés dans Doorstop ; historique et identifiants antérieurs conservés.
- Outillage : contrôle et publication sans mutation des sources, des approbations ou des liens ; revue sémantique des nouvelles relations avant capture technique de leurs versions parentes.

## État des vérifications

Les **39 contrats firmware F01 à F39** et les **12 contrats navigateur** ont été relus. Leurs rôles, catégories, propriétaires, entrées/sorties, unités, états, erreurs, capacités et contextes sont couverts par les conventions communes, leurs descriptions et l’index de vérification. Les types de stockage publics fournis par l’appelant sont explicites ; les helpers privés restent `static`.

Les tâches, les transactions I²C, la boîte d’événements, la copie d’instantané, le parsing HTTP et la sérialisation ont des limites définies. Les dépendances SDK et les tailles ABI non encore démontrées ne sont pas présentées comme conformes. Le statut d’une lecture brute, la qualification magnétique, la validité des dérivées et l’état réseau restent distincts.

Les résultats maintenus conservent leur centre temporel ; ils ne constituent pas de nouvelles estimations ni de nouvelles preuves de phase. Le navigateur distingue cette tenue d’une invalidité, qui provoque une lacune. Les compteurs rendent visibles des transitions détectées entre lectures HTTP sans promettre de détecter tous les transitoires physiques.

## Constats de revue et suivi

| ID | Constat initial | État |
| --- | --- | --- |
| BC-01 | Une réponse HTTP retardée pouvait sous-estimer l’âge ; un doublon ou une absence de publication risquait de figer un indicateur de fraîcheur. | Corrigé : borne d’âge avec RTT complet, rendu local indépendant et scénario 50 + 490 = 540 ms dans TST028. Le temps navigateur n’est pas soustrait à celui de l’ESP. |
| BC-02 | Trois ressources initiales concurrentes étaient incohérentes avec un client applicatif unique ; les statuts de dépassement HTTP devaient correspondre entre documents. | Corrigé : deux routes, page HTML unique avec CSS/JS intégrés ; F36/F39 définissent notamment 414 et 431. |
| BC-03 | Le remplacement de référence d’accélération avant classification pouvait rendre la variation du module nulle ; les valeurs maintenues ne doivent pas être redatées ni présentées comme de nouvelles estimations. | Corrigé : F21 conserve la variation du module avant remplacement, recopie le résultat maintenu avec sa date et signale une preuve nouvelle ; F22 n’utilise cette preuve qu’une fois. `WARMUP` remplace une stabilité non démontrée. Les graphes distinguent résultat tenu, nouvelle estimation et invalidité. |
| BC-04 | Un temps lu avant la copie concurrente d’un instantané pouvait être antérieur à la publication copiée sans recul réel d’horloge. | Corrigé : F25 copie puis lit le compteur. Publication et copie font une tentative atomique unique, sans attente de l’acquisition sur HTTP. Les compteurs capteur restent dans la copie ; les compteurs service sont joints par F33 lors de l’encodage. |
| BC-05 | Le retour d’initialisation en défaut capteur récupérable, les responsabilités des callbacks et le diagnostic échelonné nécessitaient des états et bornes explicites. | Corrigé : initialisation structurelle réussie avec `SENSOR_FAULT` distinguée d’un port indisponible ; callback limité à une boîte statique, état STA écrit par le service ; diagnostic à une transaction par appel avec STATUS prioritaire et groupe AGC/magnitude optionnel. La péremption ne reste pas invisible. |
| BC-06 | Types publics de stockage, champs logiques, noms C, statuts et borne JSON devaient être cohérents et assez précis pour le prochain développement. | Corrigé : champs/capacités publics appelant, requête et événement définis, buffers inventoriés, noms C sans chiffres et mapping JSON explicite. La promesse de retour d’erreur est réservée aux fonctions classiques, distincte des fonctions `void`. Borne JSON conservative vérifiée. |

Ces constats portent sur la conception proposée. Ils ne changent ni l’interdiction d’allocation ni une performance produit déjà acceptée.

## Calculs de référence exécutés

- Corps JSON compact : borne conservative **1 041 octets**, obtenue en maximisant indépendamment chaque largeur de champ et l’alternative `null`. Elle reste inférieure à 2 048 octets utiles, avec un tampon de 2 049 octets incluant NUL. Les chaînes autorisées utilisent des alphabets fixes sans échappement ; l’ajout d’une chaîne libre impose une nouvelle preuve.
- Calcul angulaire : passages de tour ±12 et ±1 compte, demi-tour refusé, arrondi signé ±351 563 mdeg/s pour 32 comptes sur 8 ms, temps centraux et durée irrégulière vérifiés par calcul rationnel.
- Phases : augmentation/diminution du module dans les deux sens distinguées du signe de l’accélération ; inversion distincte.
- Diagnostic : MD présent et ML/MH absents acceptés ; combinaisons d’absence/champ trop faible/fort refusées, bits réservés sans signification ajoutée.

Ces calculs vérifient les formules et la capacité du schéma documentaire. Ils ne testent ni un sérialiseur embarqué, ni l’estimateur à développer, ni le capteur physique.

## Traçabilité et contrôles exécutés

Les 25 nouveaux items ont été lus, ainsi que leurs parents et relations. Les **43 nouvelles relations** sont justifiées : **28 SWR→REQ et 15 TST→SWR**. Leur capture technique a été autorisée après cette revue, sans modifier les 69 relations antérieures ni approuver les items produit.

Commandes exécutées sur les sources figées, Windows/Python 3.12 et Doorstop 3.2 :

```powershell
work/docs-venv/Scripts/python.exe tools/docs/build.py --check-only
work/docs-venv/Scripts/python.exe tools/docs/build.py
```

| Contrôle | Résultat |
| --- | --- |
| Contrôle et publication | Deux retours `0`, aucune erreur ni avertissement ; contrôles de revue/liens suspects conservés |
| Dossier complet | 23 REQ, 37 SWR, 31 TST ; 112 relations, aucun lien inconnu ni parent normatif sans couverture |
| Ajouts du banc | 5 REQ, 10 SWR, 10 TST ; IDs antérieurs conservés et phase `banc_capteur` identifiée |
| Approbations | Les 91 champs `reviewed` restent nuls. Les 112 relations disposent d’empreintes de parents après leurs revues sémantiques respectives ; ce n’est pas une acceptation produit |
| Contrats firmware | F01 à F39 présents sans trou ; index SWR/TST pour toutes les fonctions, catégories et visibilité précisées |
| Conservation des sources | 115 fichiers hachés avant/après contrôle et publication : aucun contenu modifié |
| Publication HTML | 5 pages ; 630 liens et fragments locaux contrôlés, aucune cible cassée |
| Documents Markdown | 30 références locales de fichiers contrôlées, aucune cible absente |
| Archive originale | Empreinte inchangée : `d3abc1c68ece822634ca535ac63ba36242596d9ad9ef2b9d5318552b1f3f504c` |

Les 115 sources comprennent `requirements/`, `docs/`, `tools/docs/` et `README.md`, hors vues générées, caches et présent rapport. Empreinte SHA-256 du manifeste trié (`empreinte chemin relatif`, une ligne par fichier) : `15526bace27280b6885d76ab1210eaaa14f7c82c39d8d6a7242434a2d540bc8d`.

## Limites conservées

L’implémentation réseau conforme reste bloquée par la maîtrise complète du démarrage et des dépendances I²C, RTOS, Wi-Fi/IP et HTTP. Aucune allocation n’a été autorisée par cette revue. Identifier la carte et ses broches, qualifier les lectures, le bruit, les seuils et les budgets réels reste nécessaire.

Aucun firmware, parseur, sérialiseur ou navigateur applicatif n’a été compilé, déployé ou exécuté sur la carte. Les méthodes `TST` restent spécifiées, non exécutées sur le produit. Les calculs de référence, la revue des contrats et les contrôles Doorstop constituent uniquement les preuves documentaires du présent verdict. Aucune référence produit approuvée, compatibilité réseau ou performance matérielle n’est déclarée acquise.
