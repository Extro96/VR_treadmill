# Build local du POC banc

Le firmware cible l’ESP32 identifié sur COM3. Le build hôte compile les composants C11 et exécute leurs tests sous Windows. Le profil firmware par défaut garde le point d’entrée inerte. Le profil `sensor-diag` active le diagnostic AS5600 sur le banc.

## Prérequis

| Entrée | Version épinglée |
| --- | --- |
| ESP-IDF | `v6.1.1`, commit `051e4c4eb20346e043cdd47bc388fde75ff8af63` |
| Toolchain ESP32 | `xtensa-esp-elf` `esp-15.2.0_20251204` (GCC 15.2.0) |
| CMake, Ninja, Python SDK | 4.0.3, 1.12.1, 3.11.15 |
| CMake, Ninja hôtes | 3.30.2, 1.12.1 |
| Compilateur et formatage hôtes | llvm-mingw 20240619 UCRT x86-64, Clang et clang-format 18.1.8 |

Les commandes firmware et relevé de versions fonctionnent dans un nouveau processus PowerShell sans profil. Le script prend par défaut le SDK et le cache EIM déjà installés sous `C:\esp\v6.1.1\esp-idf` et `C:\Espressif\tools`. Pour une installation ailleurs, positionner `IDF_PATH`, `IDF_TOOLS_PATH` et, si nécessaire, `IDF_PYTHON_ENV_PATH` avant de lancer le script. Le cache doit suivre la disposition EIM et le venv par défaut est `python/v6.1.1/venv` sous le cache. Git doit être accessible sur le `PATH`. Le script sélectionne les outils épinglés et vérifie le commit et leurs versions à partir de `tools/build/esp-idf-6.1.1.psd1`. Le manifeste `tools/tools.json` du SDK fournit les SHA-256 des archives d’outils. Le relevé `tools/build/requirements-sdk-py311.lock` consigne les versions Python du poste de référence. Il contient des versions de paquets uniquement et le build ne réinstalle aucun paquet.

`-ToolsRoot` pointe vers le cache hôte. Par défaut, il s’agit de `work` sous le dépôt. Le test hôte fonctionne indépendamment du profil ESP-IDF. Le cache réutilisé depuis l’étape 2 contient les chemins suivants.

- `idf-tools/tools/cmake/3.30.2/bin/`
- `idf-tools/tools/ninja/1.12.1/`
- `tools/llvm-mingw-20240619-ucrt-x86_64/bin/`

L’archive hôte utilisée à l’étape 2 est `llvm-mingw-20240619-ucrt-x86_64.zip`, SHA-256 `810703594A7E3EEA03385B5329C7EA3BD65F5E496B44CF1B68C17FF436D265E7`. [Archive llvm-mingw](https://github.com/mstorsjo/llvm-mingw/releases/download/20240619/llvm-mingw-20240619-ucrt-x86_64.zip)

## Commandes

Depuis la racine du dépôt.

```powershell
$host_cache = 'C:\Users\{utilisateur}\Documents\Codex\work\treadmill-etape02\work'
pwsh -NoProfile -File tools/build/capture-versions.ps1 -ToolsRoot $host_cache
pwsh -NoProfile -File tools/build/build.ps1 firmware -BuildDirectory "$PWD/work/build-esp32-idf611"
pwsh -NoProfile -File tools/build/build.ps1 firmware -Profile sensor-diag -BuildDirectory "$PWD/work/build-esp32-sensor-diag"
pwsh -NoProfile -File tools/build/build.ps1 host -ToolsRoot $host_cache -BuildDirectory "$PWD/work/build-host"
$formatter = "$host_cache/tools/llvm-mingw-20240619-ucrt-x86_64/bin/clang-format.exe"
$c_files = Get-ChildItem -Recurse -File -Path firmware/main,firmware/components,tests/host -Include *.c,*.h
& $formatter --dry-run --Werror $c_files.FullName
```

Le script firmware utilise un `sdkconfig` généré dans le répertoire du build. Utiliser un répertoire neuf pour reproduire la configuration à partir de `firmware/sdkconfig.defaults` avec `CONFIG_APP_REPRODUCIBLE_BUILD=y`. Sous sandbox Windows, les exécutables GCC Xtensa et Git/MSYS peuvent échouer à démarrer. Le contrôle firmware doit alors s’exécuter avec le même SDK et le même cache dans un runner Windows autorisé. Le script hôte lance CTest avec les détails des échecs. Le contrôle complet attend les sept tests `bench_host_smoke`, `rotation_core_component`, `rotation_core_independent`, `angle_sensor_component`, `angle_sensor_independent`, `sensor_port_sdk` et `sensor_frame_independent`.

Le profil explicite charge aussi `firmware/profiles/sensor-diag.defaults`. Il fixe un tick FreeRTOS de 1 ms, une flash de 4 Mio et le VFS UART0 à 115 200 bauds. Son répertoire de build est distinct de celui du profil par défaut. Le script refuse un `sdkconfig` existant incompatible avec le profil demandé. Voir la [procédure matérielle](suivi-poc/etape-04-materiel.md) pour la sauvegarde, le flash et la restauration.

Les futurs identifiants Wi-Fi appartiennent à `firmware/profiles/wifi.local.defaults`, ignoré par Git. Les commandes ci-dessus produisent des artefacts de compilation sans flash.

## Historique et retour arrière

Le build de l’étape 2 était épinglé à ESP-IDF `v5.4.4`, commit `296b6eab9445fd720e71aecab961e2d3fbca9944`. Le relevé Python correspondant reste dans `tools/build/requirements-sdk-py312.lock`. Voir le [compte rendu de l’étape 2](suivi-poc/etape-02.md).

Pour retirer l’étape 3, restaurer les scripts, les listes CMake existantes, la configuration de clang-format et ce guide à partir du socle de l’étape 2. Retirer `firmware/components/rotation_core`, `firmware/components/bench_types`, `tests/host/test_rotation_component.c`, `tests/host/test_rotation_independent.c`, le manifeste SDK, le relevé Python 3.11 et le compte rendu de l’étape 3. Les caches d’outils et les répertoires de build restent indépendants du code versionné.


## Profils réseau et page — étapes 6 et 7

`network_simulated` utilise le modèle de registres sans accès AS5600 ; `network_real` utilise le capteur. Tous deux ajoutent STA et HTTP. Le profil de source apparaît dans la console et le JSON (`source`). Les anciens profils `bench_real`, `bench_simulated`, `sensor-diag` et `default` restent distincts et sans réseau.

Pour préparer localement les identifiants, copier le fichier exemple **seulement si le fichier local n’existe pas**, puis modifier ses deux champs vides dans un éditeur local :

```powershell
if (-not (Test-Path -LiteralPath firmware/profiles/wifi.local.defaults))
{
    Copy-Item -LiteralPath firmware/profiles/wifi.local.defaults.example -Destination firmware/profiles/wifi.local.defaults
}
```

Ne pas fournir ces valeurs dans le chat. Ce fichier ignoré ne contient que `CONFIG_BENCH_WIFI_SSID` et `CONFIG_BENCH_WIFI_PASSWORD`. Une compilation sans identifiants reste possible ; elle ne permet pas la connexion au routeur. Après modification des identifiants, utiliser un nouveau répertoire de build : un `sdkconfig` déjà généré peut conserver les anciennes valeurs. Les sorties de build et l’image résultante contiennent potentiellement les secrets ; les conserver localement.

```powershell
pwsh -NoProfile -File tools/build/build.ps1 firmware -Profile network_simulated -BuildDirectory "$PWD/work/build-network-simulated-local"
pwsh -NoProfile -File tools/build/build.ps1 firmware -Profile network_real -BuildDirectory "$PWD/work/build-network-real-local"
pwsh -NoProfile -File tools/build/build.ps1 host -ToolsRoot 'C:/Users/{utilisateur}/Documents/Codex/work/treadmill-etape02/work' -BuildDirectory "$PWD/work/build-host-network-local"
node tests/web/test_monitor.js
node tests/network/test_page_independent.js
```

Pour essayer la page avec une **fixture locale simulée**, indépendante du firmware et du Wi-Fi ESP32 :

```powershell
node tests/web/fixture-server.js
```

Ouvrir `http://127.0.0.1:8081/`, puis arrêter le serveur avec Ctrl+C. La page affiche `SIMULATED`. Si ce port est occupé, fixer un autre port local avant la commande (`$env:PORT='8083'`) et ouvrir l’adresse correspondante. Sur la future carte connectée au routeur, l’adresse IPv4 annoncée par la console donnera `http://<IP>/` et `http://<IP>/api/snapshot` ; cette connexion reste à tester sur cible.

Aucun flash n’est exécuté par ces commandes. Avant un futur flash réseau, lire et sauvegarder **tous** les secteurs affectés par la nouvelle taille d’application arrondie à 4 Kio, pas seulement les 176 128 octets du diagnostic historique. Les images réseau sont plus grandes. Ne pas effacer globalement la flash ; conserver le chargeur, la table de partitions et NVS. Le compte rendu [étape 6](suivi-poc/etape-06.md) et le [rapport de build](suivi-poc/etape-06-build.md) fixent les empreintes, régions mémoire et limites des résultats disponibles.
