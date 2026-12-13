# Reprise de l’interface web du banc AS5600

Le firmware installé lors du diagnostic a annoncé 15 020 octets pour trois
chargements de `/`. Deux réponses HTTP 200 se sont arrêtées à 11 474 et
12 914 octets. L’API a renvoyé trois corps complets en alternance.
L’ancien script de supervision se terminait à l’octet 14 994, après ces deux
coupures. Le navigateur a signalé `ERR_CONTENT_LENGTH_MISMATCH`. Ce résultat
localise la panne observée dans la livraison de la réponse HTTP. La cause
de la fermeture reste à distinguer d’un dépassement du budget d’émission,
d’une erreur socket et d’une coupure du lien.

## Interface et qualification ciblée

- `/` sert un document HTML autonome qui indique l’indisponibilité des
  mesures si l’initialisation échoue.
- `/dashboard.js` sert le script différé. Le serveur HTTP reste à une session,
  avec un troisième descripteur de route alloué par le SDK au démarrage.
  Les deux ressources sont en flash. Le build borne les réponses à 2 Kio
  pour le HTML, 4 Kio pour le script gzip et 10 Kio pour le script brut.
  Chrome reçoit la version précompressée s’il annonce `gzip` sans pondération
  dans `Accept-Encoding`. Le serveur indique `Vary: Accept-Encoding` et garde
  la version brute disponible pour les autres clients. Ces limites de taille
  ne constituent pas une garantie de temps d’émission.
- `/api/onboard` conserve le contrat JSON1. Le client effectue une requête à la
  fois, masque les mesures expirées, distingue les réponses HTTP, les
  erreurs de transport et les données invalides, puis réessaie. Le graphique
  est un aperçu de 60 points reçus au maximum. La trace à 100 Hz requiert
  encore le stockage embarqué et un export par séquences.

Après déploiement d’un candidat sur le banc, vérifier les types MIME et les
octets effectivement reçus sur les trois routes lors de rechargements en
série, roue immobile. Vérifier ensuite une coupure et une reprise du Wi-Fi,
la fermeture serveur à 250 ms et les compteurs d’acquisition avec un client
lent. En cas de troncature persistante, relever côté ESP32 la route, la
longueur prévue, les octets transmis, le budget restant et le motif de
fermeture. Garder les horloges PC et ESP32 distinctes.

Le candidat compilé avec la configuration Wi-Fi du banc fait 825 680 octets
pour une partition d’application de 1 Mio. Les symboles de l’ELF confirment
1 516 octets d’HTML et 9 679 octets de JavaScript hors terminateurs.
Les 23 tests hôtes du banc et les 4 tests du tableau de bord passent.
Un navigateur a également affiché un instantané archivé servi en local.
Avec une réponse HTTP 503 à la requête de script, la page a affiché
« Mesures indisponibles » et laissé toutes les valeurs vides. Le candidat
reste à qualifier en endurance sur la carte.

## Flash et contrôle sur COM3

Le 10 décembre 2026, le wrapper a programmé la partition `factory` à
`0x10000` et esptool a validé l’intégrité après écriture. Après redémarrage,
les 30 requêtes directes espacées ont reçu des corps complets. Les fichiers
HTML et JavaScript reçus étaient identiques aux sources du build et l’API a
fourni 10 instantanés réels valides. Une deuxième série directe enchaînée
sans délai a également reçu 30 réponses complètes.

Le contrôle de la page dans Chrome a toutefois échoué avec
`GET /dashboard.js net::ERR_CONTENT_LENGTH_MISMATCH 200 (OK)`.
Le défaut de troncature est donc reproductible sur le script de 9 679 octets
dans un navigateur, tandis que le document de 1 516 octets affiche l’état de
repli prévu. Les réponses directes ne suffisent pas à qualifier l’interface.
Le nouveau firmware est resté installé après le contrôle.

## Correction gzip et contrôle dans Chrome

Le 10 décembre 2026, le wrapper a programmé et vérifié la nouvelle
application sur COM3. La réponse gzip de `/dashboard.js` transmise par la
carte fait 3 016 octets et se décompresse à l’identique en 9 679 octets.
Le test HTTP a aussi vérifié le retour au script brut quand le client
n’annonce pas `gzip` ou l’interdit avec `gzip;q=0`.

Chrome a créé dix nouveaux documents lors de cinq rafraîchissements normaux
et cinq forcés. L’état « Connecté » et l’angle « 145,635 ° » sont reparus
sur chacun, roue à l’arrêt. Cette série ne couvre ni l’endurance Wi-Fi
ni les coupures pendant une rotation. L’image installée est identifiée dans
[le plan de flash](../work/as5600-flash/20261209T233105071Z-62f81805e58d4dccb9fb69259f010f18/delivery/flash-plan.json).

## Audit ciblé de l’acquisition I²C

Le chemin actif est dans `testbench/as5600_onboard/main/onboard_sdk.c`.
L’acquisition possède le périphérique et effectue une transaction combinée
à 100 kHz depuis `0x0B` qui lit le statut et les deux octets de l’angle brut.
Elle mesure l’intervalle autour de l’appel SDK, reconstruit l’angle 12 bits,
et ne soumet à l’estimateur que les lectures admises. Les créneaux sautés,
les erreurs SDK, les lectures lentes et la qualité de l’aimant sont suivis
séparément. En cas de faute, l’estimateur repart d’une nouvelle référence.
L’accès HTTP passe par une tentative de copie cohérente du dernier
instantané. Le cas de contention peut faire perdre une publication
d’instantané, même si la transaction I²C a réussi.

Le seuil d’admission de 2 ms s’applique après le retour de l’appel SDK.
Le délai demandé à ce dernier est de 100 ms. Un défaut électrique peut donc
faire manquer des créneaux avant que l’acquisition reprenne. L’isolement
logiciel vis-à-vis du HTTP n’est pas une preuve d’absence d’interférences
de la charge du SDK sur les échéances physiques.

La [capture de calibration](calibration-100hz.md) a enregistré 2 048
lectures sans perte avec le Wi-Fi coupé. Le [suivi Wi-Fi](onboard-wifi.md)
documente les lectures nominales et une lecture lente déjà observée.
Ces relevés et les tests hôtes justifient de garder le chemin I²C actuel
pour ce lot. Les mesures électriques, la reprise sur bus en défaut et la
continuité sous charge web restent des contrôles sur cible. Le
[contrat matériel](hardware/README.md) précise les preuves et inconnues.
