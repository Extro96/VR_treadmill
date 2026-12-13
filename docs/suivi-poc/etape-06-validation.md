# Étapes 6 et 7 — validation indépendante hors carte

30 novembre 2026. Ce rapport couvre la validation G6 disponible sans ESP32, conformément à D-19 et D-20. Il ne requalifie aucun essai I²C antérieur et ne présente pas le banc déclaré fonctionnel comme une mesure enregistrée.

## État actuel

La validation logicielle disponible est terminée hors carte. Aucun essai COM3, Wi-Fi ESP32 ou capteur n’a été effectué. Les limites matérielles et navigateur réel sont conservées ci-dessous.

| Élément | Verdict actuel | Preuve |
| --- | --- | --- |
| Schéma navigateur et historique | Passé hors navigateur | `node tests/web/test_monitor.js` : 10 025 contrôles, 0 échec ; `node tests/network/test_page_independent.js` : 10 contrôles, 0 échec |
| Cohérence temporelle JSON | Passé | Publication antérieure à l’échantillon et centres postérieurs refusés ; l’initialisation zéro cohérente est admise. |
| Stream HTTP navigateur | Passé en test de composant | Lecture bornée à 2 048 octets, fragments et dépassement avec annulation couverts par le test composant. |
| Encodeur C vers validateur de page | Passé hors SDK | Fixture réelle `REAL`, `SIMULATED`, `INITIAL`, `EXTREME` : 12 contrôles, 0 échec ; maximum 823 octets. |
| Réseau, mailbox et délai | Passé hors SDK | Test indépendant C11 : 31 contrôles, 0 échec ; quatre événements utiles, cinquième rejeté, `DOWN` conservé après débordement. |
| Régression C hôte | Passé | `tools/build/build.ps1 host` : 12 CTest, 0 échec, Clang 18.1.8 strict. |
| Lifecycle SDK | Revue de source seulement | Admission fermée avant publication `DOWN`/IP vide puis `httpd_stop`; expiration avec CAS et FD courant. Les branches SDK d’échec restent non exécutées. |
| Rendu dans un navigateur réel | Bloqué par l’environnement | La fixture locale était disponible sur `127.0.0.1:8081`, mais l’automatisation navigateur a expiré dans le navigateur intégré ; le contrôle Windows natif a été arrêté car l’URL active ne pouvait pas être déterminée avec une confiance suffisante. |
| Wi-Fi, HTTP cible, client lent réel et mémoire SDK | En attente | Carte ESP32 débranchée, conformément à la demande utilisateur. |

## Scénarios indépendants ajoutés

`tests/network/test_page_independent.js` vérifie, sans reprendre les assertions du composant, les deux valeurs autorisées de `source`, l’ordre temporel ESP pour les dates non nulles, les centres vitesse/accélération, le non-rajeunissement sur doublon, l’âge conservateur et une lacune de vitesse invalide.

Le premier oracle indépendant avait demandé le rejet de `sample_us=0`. Cette règle a été retirée avant verdict : le contrat dit que les horodatages **non nuls** sont cohérents, et la vue initiale historique de l’étape 5 a `seq=0`, `pub_us=0`. Ce faux critère n’est pas présenté comme une réussite ni comme un défaut firmware.

`tests/host/test_network_independent.c` couvre l’initialisation invalide, le cycle `DOWN → CONNECTING → WAIT_IP → READY`, la copie de vue, le débordement arithmétique des échéances sans mutation partielle, les quatre cases utiles de la mailbox et le débordement avec événement IPv4 obsolète. Le CTest `bench_network_independent` est la commande de référence ; le build hôte complet l’exécute.

```powershell
$cache = 'C:\Users\{utilisateur}\Documents\Codex\work\treadmill-etape02\work'
pwsh -NoProfile -File tools/build/build.ps1 host -ToolsRoot $cache -BuildDirectory "$PWD/work/network-host-g6"
```

`clang-format 18.1.8 --dry-run --Werror --style=file tests/host/test_network_independent.c` passe.

### Échec G6 conservé — calcul de délai, 30 novembre 2026

L’extension du test indépendant au délai de session a produit **30 contrôles, 1 échec** : `bench_network_deadline_remaining(-1, INT64_MIN, ...)` ne retourne pas `BENCH_ERROR_ARGUMENT`. Cette frontière permettait aussi une soustraction signée non sûre avant validation des deux dates. Le spécialiste SDK a reçu la reproduction. Ce résultat ne sera pas réinterprété comme une réussite ; le verdict reste en attente de correction et de rejeu.

Après correction, le même test C11 strict produit **31 contrôles, 0 échec**. Il couvre aussi la mailbox à quatre événements utiles, avec rejet du cinquième événement et maintien de l’état `DOWN` lorsque la séquence devient incertaine. Le test web indépendant accepte désormais la vue initiale cohérente à zéro, avec validités fausses et phase `WARMUP`; il reste à **10 contrôles, 0 échec**. Le test composant page reste à **10 025 contrôles, 0 échec**.

### Contrat réel encodeur C vers validateur de page

La fixture indépendante `tests/network/encoder_fixture.c` appelle directement `bench_encode_snapshot`, sans reproduire son formatage. Elle émet les sorties réelles `REAL`, `SIMULATED`, `INITIAL` et `EXTREME`. `tests/network/test_encoder_page_contract.js` les parse puis les fournit au vrai `benchMonitor.validateSnapshot` extrait de la page embarquée. Résultat : **12 contrôles, 0 échec**. Les sorties réelles mesurent au plus 823 octets, sous la limite de 2 048 octets. La fixture couvre notamment `uint64` maximal, `uint32` maximal, `int32` minimal/maximal, valeurs `null`, validités et source simulée/réelle.

Rejeu exact après intégration CMake :

```powershell
$cache = 'C:\Users\{utilisateur}\Documents\Codex\work\treadmill-etape02\work'
$build = "$PWD/work/network-host-g6"
pwsh -NoProfile -File tools/build/build.ps1 host -ToolsRoot $cache -BuildDirectory $build
& "$build/encoder_fixture.exe" | Set-Content -Encoding utf8 work/encoder-fixture.txt
node tests/network/test_encoder_page_contract.js
```

Après revue des règles C, la fixture a reçu uniquement des corrections de conformité : documentation de `main`, initialisations désignées, constantes nommées et conversion explicite du buffer `uint8_t` à la frontière `printf`. Le build ciblé `encoder_fixture` et le rejeu C→page restent à **12 contrôles, 0 échec**.

Le build hôte complet exécuté par `tools/build/build.ps1 host` produit **12 tests CTest, 0 échec** avec Clang 18.1.8 et les avertissements stricts. Ces preuves qualifient les composants et leur contrat commun hors SDK/carte ; elles ne mesurent pas le délai mural HTTP, Wi-Fi, mémoire SDK, client lent réel ni navigateur réel.

### Revue limitée du lifecycle SDK

Lecture statique du binding ESP-IDF 6.1.1 : une unique case de session garde le descripteur et la date limite ; les overrides `recv`/`send` recalculent le budget restant avant chaque fragment. L’ouverture en échec est suivie par `httpd_sess_delete`, qui appelle le callback `close` ESP-IDF ; celui-ci efface la case statique. La tâche de service ferme l’admission avant l’étape pure qui publie `DOWN`/IP vide, puis appelle `httpd_stop` avant une éventuelle réouverture. Une requête déjà admise peut achever sa copie : aucune atomicité absolue de l’état réseau n’est revendiquée. Le travail d’expiration ne capture pas de descripteur : une seule demande CAS est publiée, et le callback HTTP lit la case courante puis utilise `shutdown`. Un échec d’enfilement libère ce CAS ; un échec de `httpd_stop` conserve les contextes et interdit le redémarrage. Cette revue ne constitue pas un essai runtime : zéro trafic, refus de `httpd_queue_work`, arrêt `httpd_stop` en échec et réemploi après échec restent à vérifier sur cible ou par environnement SDK adapté. La limite murale de 250 ms reste non qualifiée sur carte.

## Limites et suite requise

Les mesures de délai de 250 ms, les allocations SDK, la saturation HTTP, zéro trafic HTTP, les refus de `httpd_queue_work`, les échecs de `httpd_stop`, le réemploi après échec, le rendu réel et les essais Wi-Fi/capteur restent ouverts. Aucune preuve hôte ne les remplace.

Retour arrière : retirer uniquement les tests et ce rapport ; les fichiers de production restent sous la responsabilité de leur propriétaire.
