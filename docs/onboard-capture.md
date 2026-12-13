# Capture séquencée AS5600

L’ESP32 conserve les **256 dernières tentatives de lecture** de la grille de
10 ms. La fenêtre nominale est de 2,56 s lorsque la cadence est tenue. Chaque
tentative a un numéro, y compris si l’I²C renvoie une erreur. Les créneaux
pendant lesquels aucune lecture n’a pu commencer figurent dans le champ
`skipped` de la lecture suivante. L’anneau est en RAM interne et commence
une nouvelle session à chaque redémarrage.

L’acquisition écrit seule les cases. Les champs et leurs marqueurs de
publication sont atomiques. Le lecteur HTTP contrôle le numéro avant et
après la copie. Si une case est remplacée au cours de la copie, HTTP 503
invite à redemander le même lot. La tâche d’acquisition continue d’écrire
indépendamment des requêtes. Le tableau de bord utilise toujours son
instantané distinct. Le binaire Wi-Fi normal réserve 9 240 octets à
l’anneau et 18 104 octets au total pour le stockage statique applicatif,
sous le plafond de 20 Kio. Les lots HTTP réutilisent le tampon de réponse
existant.

## Export PC

```powershell
python tools/calibration/collect_onboard.py --host 192.168.1.22 --seconds 60 --output work/captures-001.jsonl
```

Le collecteur crée un fichier JSON Lines avec un en-tête de session et une
ligne par tentative. Il démarre à la plus ancienne capture disponible,
poursuit avec le dernier numéro écrit et reprend ce même curseur après une
réponse perdue. Un changement de session, une discontinuité de séquence,
un créneau irrécupérable dans l’anneau ou un écart de grille incohérent
arrête l’export avec une erreur explicite. Le préfixe déjà écrit reste
exploitable. Les numéros restent monotones jusqu’à la limite du uint32.
Au débit nominal, cette limite représente environ 497 jours continus.

## Contrat HTTP

`GET /api/captures` sert au plus 32 lignes, en little-endian avec un corps
de 1 180 octets au maximum. Le client fournit `X-Capture-After` en décimal
pour poursuivre. Sans cet en-tête, il commence à la plus ancienne ligne
retenue. Un lot vide permet de distinguer l’absence de nouvelle mesure
d’un curseur déjà écrasé ou situé après la capture la plus récente.

| Structure | Champs successifs |
| --- | --- |
| En-tête de 28 octets | `CAP1`, session u64, plus ancienne séquence u32, plus récente u32, première séquence du lot u32, nombre de lignes u32 |
| Ligne de 36 octets | Séquence u32, créneau ESP32 en µs u64, retard de début u32, durée I²C u32, angle brut et statut u32, code I²C i32, admission i32, créneaux sautés u32 |

Le statut occupe les bits 16 à 23 du champ combiné, l’angle les bits 0 à 15.
Les durées sont des microsecondes. Le collecteur remplace les valeurs brutes
et le statut par `null` lorsqu’une erreur native empêche leur lecture.
La récupération des données dépend de la place encore disponible au retour
du réseau. Un client déjà en retard dispose d’autant moins de marge.

## Coupure contrôlée

Un build distinct peut activer `CONFIG_ONBOARD_CAPTURE_TEST_OUTAGE=y` dans
ses defaults privés. Une fois par démarrage, une seconde après le premier
curseur de reprise confirmé par le PC, le service demande une déconnexion
réelle de la station et retarde sa tentative de reconnexion d’au moins
400 ms. La variante normale laisse cette option désactivée. Le journal
série `capture_test` marque la demande et le
retour IPv4. Le collecteur PC doit déjà avoir écrit des lignes avant la
coupure, retrouver le même identifiant de session et poursuivre sans saut
de séquence. La durée réelle de reprise inclut l’association, l’adresse
IPv4 et la disponibilité du serveur HTTP.

## Résultat sur COM3

L’essai armé après confirmation d’un premier lot a enregistré **4 018**
captures consécutives, de 451 à 4 468, dans une seule session. Le journal
série mesure **1,610 s** entre la demande de déconnexion et le retour IPv4.
Le PC a repris après **1,953 s** d’indisponibilité observée, de la capture
809 à la capture 810. La trace contient zéro créneau sauté, zéro erreur I²C
et zéro rejet d’admission. L’essai a été réalisé roue immobile.
[Fichier de mesures](../work/as5600-capture-tests/20261209T235608517Z/captures.jsonl)
et [vérification de la continuité](../work/as5600-capture-tests/20261209T235608517Z/acceptance.json).

La variante normale a ensuite été flashée avec la coupure de test désactivée.
Après démarrage, le collecteur a exporté **1 419 captures consécutives**, de
446 à 1 864, avec un intervalle de grille de **10 ms**, aucun créneau sauté
et aucune lecture invalide. [Trace du firmware normal](../work/as5600-capture-tests/normal-20261209T235812606Z/captures.jsonl).
