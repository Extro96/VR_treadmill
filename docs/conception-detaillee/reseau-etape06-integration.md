# Intégration STA, HTTP et page — recommandation G2/G4

## Décision acceptée à G3 — D-20, 30 novembre 2026

Le lot réseau reste séparé de l'acquisition. L'intégration utilise les composants
standards ESP-IDF `esp_netif`, `esp_event`, `esp_wifi` et `esp_http_server` de
la version épinglée 6.1.1. Les allocations internes de ces composants sont
autorisées par D-09, mais celles du code applicatif restent interdites.

Le profil `bench_simulated` est le seul profil exécuté avant le retour de la
carte. Il est affiché explicitement comme simulé. Aucun résultat de ce profil
ne qualifie le Wi-Fi, HTTP sur cible ni le capteur.

Le schéma JSON publié porte actuellement la version `1` et ne contient pas la
source. Puisque l'identification réelle/simulée est une exigence observable,
la recommandation est une addition explicite au schéma `1` : champ obligatoire
`source`, avec les seules chaînes `REAL` et `SIMULATED`. Aucun client HTTP
n'ayant encore été livré, cette addition est compatible avec le périmètre
actuel si elle est acceptée à G3, documentée dans le contrat et appliquée à la
page en même temps. Elle ne doit pas être dissimulée dans une valeur existante.

## Propriété et concurrence

L'acquisition garde la propriété exclusive du port I2C, du capteur, de
l'estimateur et de ses compteurs. Elle ne fait aucun appel Wi-Fi ou HTTP.
Chaque handler ESP-IDF copie seulement les données d'événement vers la boîte
statique de quatre événements définie par le contrat. La tâche de service,
déjà propriétaire de la supervision, vide cette boîte et possède
`bench_network_t`, les reconnexions et le handle HTTP.

Les handlers HTTP s'exécutent dans la tâche interne `httpd`. Ils ne touchent
ni le port ni les données mutables de l'acquisition : ils prennent une seule
copie `bench_snapshot_copy`, puis formatent la réponse dans le `bench_http_t`
statique passé comme contexte utilisateur. Une admission atomique propre à
HTTP garantit une seule requête applicative ; une seconde requête reçoit une
réponse courte. La réponse doit fermer la connexion. Aucun contexte de session
HTTP n'est affecté, ce qui éviterait une libération implicite par le SDK.

Le service ferme l’admission applicative avant de traiter les événements réseau,
puis applique et publie leur résultat. Sur `DOWN` ou changement d’IP, il arrête
le serveur existant avant toute réouverture de l’admission, autorisée seulement
en `READY` stable ou après démarrage réussi. Les requêtes déjà admises peuvent
se terminer et copier pendant la transition ; `wifi.state` représente le dernier
événement traité par le service, sans simultanéité absolue avec le lien radio. Il ne détruit pas le Wi-Fi à chaque
perte de liaison. La reconnexion est une échéance bornée gérée hors callback ;
elle ne redémarre pas l'acquisition. L'arrêt final suit l'ordre : refuser les
nouveaux traitements, arrêter HTTP, désenregistrer les handlers, arrêter puis
désinitialiser Wi-Fi, et détruire l'interface STA. Les créations partielles
sont nettoyées dans l'ordre inverse.

`httpd_stop` peut attendre le traitement de son canal interne. Il est donc
appelé par le service, jamais par un callback Wi-Fi ni l'acquisition. Les
champs `recv_wait_timeout` et `send_wait_timeout` de `httpd_config_t` sont des
secondes entières dans ESP-IDF 6.1.1 : ils ne suffisent pas au délai applicatif
de 250 ms. Le port installe donc, par `open_fn`, une limite socket de 250 ms et
des overrides `httpd_sess_set_recv_override`/
`httpd_sess_set_send_override`. Ceux-ci calculent le temps restant jusqu'à la
date limite de session avant chaque opération, limitent le socket au restant et
échouent/ferment lorsque la limite globale est atteinte. La date limite et les
éventuels contextes sont des cases statiques indexées par le nombre de sessions
admis ; ils ne sont jamais placés dans un champ que le SDK libère. Les essais
hôte injectent des lectures et envois partiels ; la mesure d'une limite murale
sur cible reste à réaliser.

## Configuration proposée

Le serveur standard a deux routes GET : `/` et `/api/snapshot`, deux handlers,
une connexion applicative, pas de WebSocket et pas de chunking. Ses valeurs
configurées sont : port 80, deux handlers, URI maximale 64, en-têtes de
requête maximaux 512, aucune purge LRU et au plus un client. ESP-IDF réserve
trois sockets de contrôle en plus de `max_open_sockets`; la configuration doit
donc être contrôlée contre le réglage lwIP final. Les réponses portent
`Content-Length`, `Cache-Control: no-store` et `Connection: close`.

La page est une ressource constante unique en flash. Elle est autonome, sans
CDN, police distante, route annexe ni allocation embarquée. Son client accepte
seulement le schéma 1 avec `source`, garde une requête en vol et un historique
de 300 cases.

## Lots G4

| Lot | Propriétaire | Périmètre | Acceptation sans carte | Retour arrière |
| --- | --- | --- | --- | --- |
| STA/HTTP | embedded_c_developer | `bench_network`, `bench_http`, intégration CMake/Kconfig/profils, test C de contrat | JSON exhaustif borné à 2 048 octets, routes et erreurs, copies, événements et réessais simulés, build cible | Retirer les composants réseau et restaurer les profils étape 5. |
| Page | javascript_typescript_developer | ressource HTML/JS/CSS et tests navigateur/fixtures | validation schéma 1 complété de `source`, doublons, redémarrage, erreur, vieillissement et historique borné dans navigateur local | Retirer la ressource ; API seule demeure. |
| Intégration flash | embedded_c_developer | inclusion de la ressource constante et raccordement des deux routes | build cible, taille en flash, aucune route annexe | Retirer le raccordement, sans modifier acquisition. |
| Vérification | tester | scénarios indépendants et rapport | limites JSON/URI/en-têtes, client lent simulé, concurrence, réseau absent/reprise simulés et non-régression hôte | Aucun changement de production. |

## Faits, risques et limites

- Fait : `httpd_start` crée une tâche et des ressources SDK ; `httpd_stop` les
  détruit. D-09 les autorise, mais leurs pics et fragmentation restent à
  qualifier sur carte à l'étape 9.
- Fait : `httpd_config_t` réserve trois sockets internes et ses délais de
  réception/envoi sont exprimés en secondes.
- Risque : l'arrêt HTTP et une émission lente peuvent attendre dans le SDK.
  L'acquisition est isolée par absence de verrou et de possession partagée,
  mais la limite temporelle doit être mesurée sur cible.
- Alternative écartée : serveur HTTP personnalisé. Il rendrait possible un
  délai sous-seconde plus direct, mais ajoute pile, sockets, parser et surface
  de validation sans besoin démontré.
- Alternative écartée : démarrer HTTP dans les callbacks Wi-Fi. Cela mélange
  propriété et cycle de vie, et expose le callback à des opérations pouvant
  attendre.

## État des portes

G0 est couvert par le plan d'action et la demande utilisateur du 30 novembre
2026 : avancer hors matériel, sans prolonger l'analyse I2C. G1 a confirmé les
interfaces de l'étape 5 et les API épinglées. G2 recommande le design ci-dessus.
G3 a accepté explicitement l'ajout `source` au schéma 1 et ses conséquences
sur la page, dans D-20. G4 autorise les lots décrits ci-dessus. Les essais Wi-Fi, HTTP sur
cible, mémoire SDK, client lent réel et banc réel restent différés, pas échoués.

Précision SDK épinglé : `max_open_sockets=1` réserve une session cliente ; le budget lwIP doit aussi couvrir les trois sockets internes du serveur (au moins quatre au total). Source : `httpd_main.c` contrôle `max_open_sockets + 3`, et `httpd_sess.c` limite les sessions à `max_open_sockets`.


## Complément G2/G3 : client accepté sans octet

Le SDK attend sans timeout dans `select` avant la première réception : les seuls hooks recv/send ne ferment pas un client silencieux. D-20 complète leur mécanisme par une vérification d’expiration dans la tâche HTTP, mise en file par le service existant, avec une seule réservation atomique en attente. Le callback lit uniquement son socket courant ; il ne capture ni ancien fd ni handle service. La fermeture emploie `shutdown`, puis le hook SDK de fermeture nettoie la case statique.

L’admission/pompe est désactivée avant arrêt ; le contexte reste réservé jusqu’au succès de `httpd_stop`. Échec d’arrêt : pas de redémarrage ni réutilisation. Échec de mise en file : compté et réessayé à la cadence existante. `CONFIG_HTTPD_QUEUE_WORK_BLOCKING=n` borne l’admission, pas nécessairement l’appel SDK complet (`sendto` interne avec flags nuls). L’objectif total de 250 ms reste non qualifié ; le polling 10 ms ne constitue ni une preuve de ce délai ni une autorisation de le dépasser. Aucune nouvelle tâche, aucun timer ni allocateur propre.
