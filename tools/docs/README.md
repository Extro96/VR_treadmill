# Documentation avec Doorstop

L'outil fonctionne sur le poste de développement ; il ne fait pas partie du
firmware. Doorstop est un outil tiers sous LGPLv3. Les sources normatives sont
les fichiers YAML de `requirements/`. Les pages HTML sont une vue générée.

## Installation

Utiliser Python 3.12 et un environnement local au dépôt :

```powershell
python -m venv work/docs-venv
work/docs-venv/Scripts/python.exe -m pip install -r tools/docs/requirements-lock.txt
New-Item -ItemType File -Force work/.doorstop.skip-all
```

Sous Linux, remplacer `Scripts/python.exe` par `bin/python` et créer le marqueur
avec `touch work/.doorstop.skip-all`. Ce marqueur évite de parcourir l'environnement
temporaire pendant la recherche des documents. Le fichier verrouillé
fixe aussi les dépendances transitives. Il a été résolu sous Windows avec Python
3.12 ; il ne fournit pas de contrôle d'intégrité des paquets par empreintes.

## Contrôle et publication locale

Depuis la racine du dépôt :

```powershell
work/docs-venv/Scripts/python.exe tools/docs/build.py --check-only
work/docs-venv/Scripts/python.exe tools/docs/build.py
```

Le second appel contrôle les sources puis produit `docs/generated/index.html`.
Après publication, une adaptation locale ajoute l'ancre `toc` au bloc principal
de chaque document HTML : Doorstop 3.2 génère un lien vers cette ancre sans sa
cible. Seuls les fichiers HTML générés sont concernés ; cette correction de
navigation ne modifie ni les exigences ni les relations de traçabilité.
Le lanceur `doorstop_cli.py` désactive les automatismes Doorstop d'ajout à l'index
Git, de revue initiale et d'estampillage des nouveaux liens. Ces automatismes sont
activés par défaut dans Doorstop 3.2 ; ne pas remplacer le lanceur par le programme
brut pour contrôler une référence non approuvée.
La commande conserve les contrôles de revue et de liens suspects : elle ne
marque aucun élément comme revu et ne modifie pas les exigences. Les avertissements
signalent notamment une revue documentaire restant à faire ; un contrôle structurel
réussi ne signifie pas que le produit ou ses performances ont été validés.

Pour rendre les avertissements bloquants lors d'une future référence approuvée :

```powershell
work/docs-venv/Scripts/python.exe tools/docs/doorstop_cli.py -j . --no-reformat --warn-all --error-all
```

Ne pas utiliser `review all`, `clear all`, `--no-review-check` ou
`--no-suspect-check` pour masquer une revue manquante. Une revue doit correspondre
à un examen réel ; son auteur et sa date restent consignés dans l'historique du
projet. Le statut fonctionnel de chaque exigence reste distinct de la revue
documentaire Doorstop.

## Modification des sources

```powershell
work/docs-venv/Scripts/python.exe tools/docs/doorstop_cli.py add REQ -j .
work/docs-venv/Scripts/python.exe tools/docs/doorstop_cli.py add SWR -j .
work/docs-venv/Scripts/python.exe tools/docs/doorstop_cli.py link SWR001 REQ001 -j .
```

La hiérarchie utilisée est `REQ` (besoin) → `SWR` (spécification logicielle) →
`TST` (vérification prévue). Un élément `TST` décrit une vérification à effectuer ;
sa présence n'est pas une preuve d'exécution. Les attributs personnalisés servent
à conserver source, décision et état sans changer la sémantique des liens.

## Références

- [Doorstop 3.2 sur PyPI](https://pypi.org/project/doorstop/3.2/)
- [Guide officiel de démarrage](https://doorstop.readthedocs.io/en/stable/getting-started/quickstart.html)
- [API de scripting](https://doorstop.readthedocs.io/en/stable/api/scripting.html)

Pour retirer l'outillage sans toucher aux exigences, supprimer uniquement
`work/docs-venv` et `tools/docs`. Conserver `requirements/` et les documents du
projet. Aucune publication distante n'est réalisée par ces commandes.
