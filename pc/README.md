# Cœur PC du driver de tapis

Ce répertoire contient le cœur portable du futur driver PC et un outil console de surveillance. Il consomme le flux UDP `UD01` du banc AS5600 et applique les critères de fraîcheur et de reprise de la décision [D-21](../docs/decisions.md). Il ne dépend pas de SteamVR ni d’OpenVR.

## Contenu

| Chemin | Rôle |
| --- | --- |
| `core/` | Bibliothèque statique C++17 `treadmill_core` |
| `core/include/treadmill/datagram.hpp` | Décodage strict `UD01` champ par champ, classement de la ligne CAP1 |
| `core/include/treadmill/sequence_tracker.hpp` | Session et séquence : doublons et lignes anciennes ignorés, sans rattrapage |
| `core/include/treadmill/speed_estimator.hpp` | Vitesse angulaire calculée par `rotation_core` du firmware, compilé sans modification |
| `core/include/treadmill/freshness.hpp` | Estimation du décalage d’horloge ESP32 → PC et âge relatif |
| `core/include/treadmill/output_state.hpp` | Automate de sortie D-21, fonction pure des événements et du temps injecté |
| `core/include/treadmill/pipeline.hpp` | Chaîne complète datagramme → vitesse publiée |
| `core/include/treadmill/udp_receiver.hpp` | Récepteur UDP non bloquant, Winsock ou sockets POSIX |
| `tools/treadmill_monitor/` | Outil console, mode réel et mode simulé |
| `tests/` | Tests unitaires CTest, horloge simulée |

Les tampons sont préalloués dans les objets. Le chemin de réception n’alloue pas de mémoire dynamique et aucune exception ne traverse l’API, dont les fonctions sont `noexcept`.

## Construction

Chaîne vérifiée le 14 décembre 2026 : CMake 3.30.2 et llvm-mingw 20240619 (Clang 18) du cache hôte décrit dans [docs/build.md](../docs/build.md), Ninja 1.12.1. La même construction passe aussi avec MinGW-w64 GCC 8.1.0. Les avertissements sont traités comme des erreurs (`-Wall -Wextra -Werror -pedantic`). MSVC (Build Tools) est installé sur le poste de référence mais n’a pas encore été essayé.

Depuis la racine du dépôt, en PowerShell :

```powershell
$host_cache = 'C:\Users\{utilisateur}\Documents\Codex\work\treadmill-etape02\work'
$env:PATH = "$host_cache\tools\llvm-mingw-20240619-ucrt-x86_64\bin;$host_cache\idf-tools\tools\cmake\3.30.2\bin;C:\Program Files\Ninja\bin;$env:PATH"
cmake -S pc -B work/build-pc -G Ninja -DCMAKE_C_COMPILER=clang -DCMAKE_CXX_COMPILER=clang++
cmake --build work/build-pc
ctest --test-dir work/build-pc --output-on-failure
```

Avec MinGW, l’édition de liens est statique : les exécutables se lancent sans la chaîne d’outils dans le `PATH`.

## Utilisation

```powershell
# Banc réel : abonnement US01 vers l’ESP32, renouvelé chaque seconde
work/build-pc/tools/treadmill_monitor/treadmill_monitor.exe --host 192.168.1.50 --diameter-mm 50

# Sans ESP32 : scénario synthétique de 5 s
work/build-pc/tools/treadmill_monitor/treadmill_monitor.exe --simulate
```

L’adresse ci-dessus est un exemple. Options : `--host <ipv4>` (littéral IPv4, pas de résolution DNS), `--diameter-mm N`, `--duration-s N`, `--local-port N` (port local, éphémère par défaut), `--simulate`. Ctrl+C arrête le mode réel.

L’outil affiche environ dix fois par seconde l’état, la vitesse angulaire, la vitesse linéaire, la médiane, le 99e percentile et le maximum des âges relatifs, les pertes de séquence, les doublons, les lignes anciennes, les lignes invalides, le nombre de coupures de plus de 250 ms et la session. Une coupure est comptée à chaque passage en `LINK_LOST` après tout autre état, y compris pendant la rampe de reprise, critère de qualité du lien D-21. Un redémarrage confirmé de l’ESP32 compte aussi comme une coupure. Chaque transition d’état est imprimée sur sa propre ligne.

Le mode simulé enchaîne : montée en vitesse, coupure de 30 ms (HOLD), coupure de 150 ms (DECAY), coupure de 400 ms (LINK_LOST puis RESUMING), redémarrage de l’ESP32 avec nouvelle session, 100 ms de diagnostic magnétique invalide, arrêt explicite de 200 ms. Il injecte aussi des doublons et des datagrammes retardés. Les datagrammes passent par le même décodeur que le mode réel.

## États publiés

| État | Vitesse publiée |
| --- | --- |
| `ACTIVE` | Dernière mesure, reçue depuis 20 ms au plus |
| `HOLD` | Dernière valeur publiée conservée, de 20 à 50 ms sans mesure fraîche |
| `DECAY` | Décroissance linéaire de la dernière valeur publiée vers zéro entre 50 et 250 ms, sans extrapolation d’accélération |
| `LINK_LOST` | Zéro au-delà de 250 ms, au démarrage et après changement de session confirmé |
| `RESUMING` | Zéro jusqu’à trois mesures valides consécutives, puis rampe depuis zéro sur 100 ms |
| `STOPPED` | Zéro immédiat sur arrêt ou désarmement explicite, prioritaire sur tout le reste |

La limite de 50 ms est incluse dans le maintien et la perte de liaison commence strictement après 250 ms. La distinction `ACTIVE`/`HOLD` à 20 ms est une étiquette : la vitesse est identique. Après un arrêt explicite, la reprise exige de nouveau trois mesures et la rampe. Pendant la rampe, le facteur est figé à l’arrivée de la dernière mesure fraîche : sans nouvelle mesure, la valeur absolue de la vitesse ne remonte jamais, elle est maintenue puis décroît.

## Mesuré et estimé

**Mesuré sur le PC.** L’instant d’arrivée de chaque datagramme sur l’horloge monotone du PC. Toute la logique de sécurité (maintien, décroissance, perte de liaison, reprise) repose uniquement sur cet instant.

**Mesuré sur l’ESP32.** L’angle brut, le statut magnétique, l’heure planifiée de lecture, le retard et la durée I²C, transmis dans chaque ligne. L’instant de lecture vaut `scheduled_us + start_delay_us + duration_us` sur l’horloge de l’ESP32.

**Estimé.** Le firmware n’offre ni sonde d’aller-retour ni synchronisation d’horloge. Le décalage ESP32 → PC est estimé par le minimum glissant, sur dix secondes, de `arrivée PC − lecture ESP32`. L’« âge relatif » d’une ligne est le retard en plus de la ligne la plus rapide de la fenêtre. L’âge réel vaut cet âge relatif plus la latence minimale aller, inconnue. L’âge relatif est donc une borne basse : les critères D-21 de 20 ms en médiane et 50 ms au 99e percentile ne sont pas qualifiés par cet outil. Une dérive d’horloge de 100 ppm biaise l’estimation d’environ 1 ms sur la fenêtre. L’estimation sert seulement à écarter une mesure dont l’âge relatif dépasse 100 ms : elle ne peut que rendre le driver plus prudent.

**Vitesse linéaire.** Elle découle du diamètre de rouleau passé en option. Sans option, elle s’affiche « non calibré ». Aucune valeur par défaut n’est présentée comme réelle.

## Choix d’interprétation de D-21

- **Mesure valide.** Une ligne compte comme absente si le code I²C est non nul, si l’admission ESP32 est en erreur, si le statut AS5600 n’a pas MD seul parmi MD, ML et MH, ou si l’angle sort de 12 bits. Une ligne absente n’est pas transmise à l’estimateur.
- **Trois mesures consécutives.** Ce sont trois vitesses publiées par `rotation_core`, sans ligne invalide ou périmée entre elles et à moins de 50 ms d’écart. Chaque vitesse suppose déjà une fenêtre complète de neuf lignes valides. Reprise observée en simulation : environ 110 ms avant le début de la rampe, 210 ms avant la pleine vitesse, sous la limite de 500 ms.
- **Validé par l’utilisateur.** Les choix « âge mesuré à la réception pour la règle des 100 ms » et « requalification après relâchement de l’arrêt » sont validés et consignés dans `docs/decisions.md`.
- **Mesure de plus de 100 ms.** L’âge est celui défini par D-21, de la lecture à la réception. Une mesure reçue trop vieille est écartée. La décroissance entre 100 et 250 ms reste celle prescrite par la règle de durée sans mesure fraîche.
- **Continuité de l’estimateur.** Le profil PC reprend le profil embarqué, sauf l’intervalle maximal entre lignes porté de 20 à 40 ms. Jusqu’à trois lignes manquantes ou invalides consécutives ne relancent donc pas la fenêtre de huit écarts. Au-delà, la fenêtre se reconstruit en environ 80 ms : une coupure de 40 ms produit ainsi environ 130 ms sans vitesse fraîche et passe en `DECAY`. 40 ms reste sous l’ambiguïté d’un demi-tour à la vitesse maximale de 3 600 °/s.
- **Changement de session.** Un nouvel identifiant de session n’est adopté qu’après trois datagrammes consécutifs de cet identifiant, à séquences strictement croissantes. Jusque-là, la session courante reste acceptée et les lignes candidates ne servent pas à la sortie. Un datagramme isolé ou corrompu ne peut donc ni prendre la main ni bloquer le flux vivant, et aucun identifiant n’est exclu définitivement. Un recul de séquence de plus de 1 000 lignes (plus de 10 s), confirmé de la même façon, est traité comme un redémarrage réutilisant le même identifiant : réinitialisation complète et requalification. Les petits réordonnancements restent ignorés comme anciens. La confirmation coûte deux lignes, soit 20 ms : en simulation, après un redémarrage, la rampe commence environ 140 ms et la pleine vitesse revient environ 240 ms après le retour du lien.
- **Pertes affichées.** Les trous de séquence incluent les lignes non envoyées par l’ESP32, qui n’émet que la ligne la plus récente, et les pertes réseau. Le taux n’est pas seulement une perte réseau.

## Contrat de concurrence

Le driver SteamVR appellera `ingest` depuis un thread de réception et `output` depuis le thread d’image. `set_stop` et `stop_requested` sont sans verrou et utilisables depuis n’importe quel thread : `output` lit l’indicateur d’arrêt en premier, donc un arrêt impose zéro sans prendre de verrou. Tout le reste (`ingest`, `output`, `init`, `age_summary`, statistiques) partage un état mutable et doit être appelé par un seul thread propriétaire ou sous un mutex unique fourni par l’appelant. Le travail sous ce mutex est borné et n’alloue rien. Un arrêt ou un relâchement venu d’un autre thread est appliqué par le propriétaire à son prochain événement ; d’ici là, `output` publie déjà zéro.

## Points ouverts

- Driver SteamVR/OpenVR : code et tests hors SteamVR dans `steamvr_driver/` (voir son README), pas encore compilé avec MSVC ni chargé dans SteamVR.
- Synchronisation d’horloge réelle : une sonde d’aller-retour ou un horodatage côté firmware est nécessaire pour qualifier l’âge absolu D-21.
- Diamètre du rouleau : non mesuré, la vitesse linéaire n’est pas calibrée.
- Qualification physique, étape 8 : reportée. Ni la qualité du lien D-21 (moins de 1 % de pertes, au plus une coupure de plus de 250 ms par 10 min) ni la reprise sur le banc réel ne sont qualifiées.
- Le récepteur UDP a été vérifié seulement en boucle locale contre un émetteur de test, sans ESP32.
- La commande d’arrêt ou de désarmement est une entrée de l’API. Le moniteur ne l’expose qu’en simulation.
- Numéro de séquence 32 bits : un rebouclage, après environ 497 jours à 100 Hz, serait traité comme un redémarrage confirmé.
- Aucun test multithread réel : la chaîne MinGW GCC 8.1 « win32 » ne fournit pas `std::thread`. Le contrat d’arrêt est vérifié par des tests séquentiels qui simulent un arrêt et un relâchement sans événement du propriétaire.
