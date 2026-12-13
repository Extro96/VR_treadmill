# Build et restauration des étapes 6–7

1er décembre 2026. Ce rapport couvre la préparation reproductible et les builds
locaux de la chaîne STA, HTTP et page de diagnostic. Aucun essai COM3, Wi-Fi ou
capteur n’est inclus.

## Profils et secrets locaux

Les profils versionnés sont `network_simulated` et `network_real`. Le premier
est le seul profil prévu pour les essais logiciels avant le retour de la carte.
Le second est compilable, mais ne constitue pas une autorisation de flash ou de
connexion au routeur. Les deux restent distincts dans leur configuration et dans
les messages produits par le firmware.

La configuration réseau locale part de
`firmware/profiles/wifi.local.defaults.example`. Une copie locale, non suivie,
contient le SSID et le mot de passe. Aucun identifiant réel ne figure dans ce
dépôt, les exemples ou les journaux. Avant un build qui utilise cette copie,
vérifier qu’elle est bien ignorée par Git et ne pas l’ajouter au manifeste de
livraison.

## Commandes de reproduction

Depuis la racine du dépôt, avec PowerShell sans profil et les outils ESP-IDF
épinglés par le projet :

```powershell
$host_cache = 'C:/Users/{utilisateur}/Documents/Codex/work/treadmill-etape02/work'
pwsh -NoProfile -File tools/build/build.ps1 host -ToolsRoot $host_cache -BuildDirectory "$PWD/work/g6-component-host"
pwsh -NoProfile -File tools/build/build.ps1 firmware -Profile network_simulated -BuildDirectory "$PWD/work/build-esp32-network_simulated"
pwsh -NoProfile -File tools/build/build.ps1 firmware -Profile network_real -BuildDirectory "$PWD/work/build-esp32-network_real"
node tests/web/test_monitor.js
```

Les quatre commandes ne lisent aucun secret si le fichier local est absent. Le
build simulé est la preuve logicielle de la sélection du port simulé ; il ne
qualifie ni l’association STA ni le serveur HTTP sur ESP32. Les builds et tests
ne déclenchent aucune écriture sur carte.

## Résultats locaux

Les deux profils ont été construits avec ESP-IDF `v6.1.1`, commit
`051e4c4eb20346e043cdd47bc388fde75ff8af63`, Python `3.11.15`, CMake `4.0.3`,
Ninja `1.12.1` et GCC Xtensa `15.2.0` (`esp-15.2.0_20251204`). Les builds ne
signalent aucun avertissement C du projet. Les avis de dépréciation Kconfig
proviennent des fichiers ESP-IDF ; aucune configuration SDK n’a été modifiée
pour les masquer.

| Profil | Binaire | SHA-256 | DRAM / libre | IRAM / libre |
| --- | ---: | --- | ---: | ---: |
| `network_simulated` | 585 104 octets | `0C8233B5AE95E667BF297E378BFBAF864D40B92310C15B30FE65DE0DED9A6FE1` | 46 895 / 133 841 octets | 64 759 / 66 313 octets |
| `network_real` | 609 312 octets | `6E07F6FECA74B6171A1863F028D362649E7E7317A4B14B98C2740A774155A1E0` | 47 071 / 133 665 octets | 66 715 / 64 357 octets |

Les applications tiennent dans la partition de 1 MiB : 44 % libre pour le
profil simulé et 42 % libre pour le profil réel. Ces chiffres proviennent des
cartes de liens et mesurent les images statiques, pas les allocations, pics de
pile, fragmentation ou refus de ressources SDK pendant un essai Wi-Fi/HTTP.
Ils ne constituent donc pas une qualification mémoire D-09. Les symboles
applicatifs propres modifiables occupent respectivement 14 464 et 14 420 octets
; l’inventaire des objets SDK réseau s’élève à 3 592 octets, sans compter les
allocations internes effectives.

Un troisième build privé avec une configuration Wi-Fi synthétique non vide
préserve le chemin d’initialisation qui serait sinon éliminé lorsque les secrets
sont absents : 811 472 octets, SHA-256
`DF4D03D17706DD9069B592BB9327445827074DF4022A0FD0D8F67F27E6BA7C9D`,
DRAM 51 727 octets, IRAM 87 667 octets et 14 668 octets propres modifiables.
Ses objets supplémentaires connus sont la station (184 octets) et l’événement
(20 octets). Cette configuration est privée et ne contient aucune valeur à
promouvoir. Elle ne qualifie pas les pics, les allocations ni le comportement
du SDK en présence d’un routeur.

Les trois configurations désactivent `HTTPD_ENABLE_EVENTS`, car aucun
abonné applicatif n’utilise la file d’événements du serveur. Aucune autre
fonction HTTP de l’API V1 ne dépend de cette option.

Le build hôte complet produit 12 tests CTest réussis. Les preuves de contrat
complètent ce résultat : cœur réseau 5 440 contrôles, composant page 10 025,
validateur indépendant de page 10, et encodeur C vers validateur JavaScript 12.
Les résultats détaillés et leurs limites sont dans `etape-06-validation.md`.

Pour examiner la fixture de page locale après les tests :

```powershell
node tests/web/fixture-server.js
```

Ouvrir `http://127.0.0.1:8081/` uniquement pour cette fixture, dont toutes les
réponses sont marquées `SIMULATED`. Cette commande ne représente pas le serveur
embarqué ni le Wi-Fi.

## Promotion et retour arrière

Le garde `work/apply-step06.ps1` compare le dépôt original à l’état exact de
l’étape 5 promue, soit 263 chemins et 95 fichiers protégés. Il n’autorise que la
liste fermée des fichiers des étapes 6–7 et prépare un manifeste avec leurs
empreintes. La promotion reste bloquée sans manifeste final approuvé par le
maître. Avant toute copie, il sauvegarde les fichiers originaux concernés ; en
cas d’échec, il restaure uniquement ces fichiers et retire les nouveaux chemins
créés par l’opération.

Le retour arrière des sources redonne donc l’état promu de l’étape 5. La
restauration de firmware sur cible reste la procédure Obs2 de l’étape 4 ; elle
n’est pas exécutée dans ce lot logiciel.

## État

Le manifeste provisoire du 30 novembre contient 36 chemins, empreinte
`657655D6ED418D3772AEC3B36EB467E690760E549B923B330C4731856184796C`.
Il est une photographie de travail, antérieure au présent rapport, et sera
régénéré après le gel final des sources. Aucun binaire n’est promu avec les
sources. La future écriture d’une image réseau demanderait une sauvegarde APP
plus étendue que l’union de 176 128 octets de l’étape 5 ; aucune écriture n’est
autorisée par ce rapport.
