# Diagnostic AS5600 sur le banc ESP32

Le profil de diagnostic est prévu pour la cible identifiée sur COM3, ESP32-D0WD-V3 révision 3.1, flash 4 Mio à 3,3 V. Le profil de build par défaut garde le point d’entrée inerte.

## Câblage et build

Hors tension, relier SDA à GPIO21, SCL à GPIO22, DIR à GND et les masses. DIR doit rester reliée à GND pour ce profil ; ne pas laisser cette entrée libre. Vérifier le brochage du breakout et ses tirages sur le domaine 3,3 V. Alimenter le breakout en 3,3 V si son schéma le prévoit. Suivre les repères de la carte et du breakout pour repérer les broches.

Depuis la racine du projet, construire le profil dans un répertoire dédié. Les outils et variables du SDK sont décrits dans le [guide de build](../build.md).

```powershell
$build = "$PWD/work/build-esp32-sensor-diag"
pwsh -NoProfile -File tools/build/build.ps1 firmware -Profile sensor-diag -BuildDirectory $build
```

## Sauvegarde et premier flash

Fermer le terminal série qui utilise le port, puis vérifier l’identité sur le port choisi avec `chip-id` et `flash-id` avant de sauvegarder. Les commandes ci-dessous utilisent le Python du SDK épinglé. Le mode ROM des deux lectures d’identité évite le chargement du stub en RAM.

```powershell
$py = 'C:/Espressif/tools/python/v6.1.1/venv/Scripts/python.exe'
$port = 'COM3'
& $py -m esptool --port $port --no-stub chip-id
& $py -m esptool --port $port --no-stub flash-id
& $py -m espefuse --chip esp32 --port $port summary FLASH_CRYPT_CNT ABS_DONE_0 ABS_DONE_1 UART_DOWNLOAD_DIS
```

Pour ce banc, attendre le même MAC, la même puce, le même identifiant JEDEC et 4 Mio. S’arrêter si le Secure Boot ou le chiffrement de flash est actif, si le téléchargement UART est désactivé ou si une commande échoue. Garder les contrôles esptool actifs.

Créer un répertoire neuf et privé sous `work/` pour les lectures et la restauration. La sauvegarde peut contenir des données de l’ancien firmware. Préserver son empreinte SHA-256 et l’identité de la cible dans les notes privées de la session. Le stub de lecture est chargé en RAM et esptool contrôle l’intégrité de la lecture.

```powershell
$private = "$PWD/work/sensor-hardware-private"
New-Item -ItemType Directory -Path $private -ErrorAction Stop | Out-Null
$backup = Join-Path $private 'before-sensor-diag.bin'
& $py -m esptool --chip esp32 --port $port read-flash --no-progress 0x0 0x400000 $backup
if ($LASTEXITCODE -ne 0) { throw 'La sauvegarde a échoué.' }
$hash = (Get-FileHash -Algorithm SHA256 -LiteralPath $backup).Hash
$prepared = Join-Path $private 'prepared'
& $py tools/build/prepare-sensor-rollback.py $build $backup $prepared --sha256 $hash
if ($LASTEXITCODE -ne 0) { throw 'La préparation du retour arrière a échoué.' }
```

Le manifeste associe les images du build aux secteurs de 4 Kio touchés. Vérifier les empreintes des images, de `flash_args` et des fragments de restauration avant l’écriture. Reconfirmer l’identité si le câble ou le port a changé. Relire les plages du manifeste juste avant l’écriture et comparer leurs SHA-256 aux fragments préparés. Une différence impose une nouvelle sauvegarde avant de reprendre.

```powershell
$manifest = Get-Content -Raw -LiteralPath "$prepared/manifest.json" | ConvertFrom-Json
foreach ($range in $manifest.restore) {
    $check = Join-Path $private ("check-" + $range.offset + ".bin")
    & $py -m esptool --chip esp32 --port $port read-flash --no-progress $range.offset $range.length $check
    if ($LASTEXITCODE -ne 0 -or
        (Get-FileHash -Algorithm SHA256 -LiteralPath $check).Hash -ne $range.sha256) {
        throw "Vérification des anciens octets échouée à $($range.offset)."
    }
}
```

Depuis le répertoire du build approuvé, utiliser `flash_args`, qui contient les offsets et les paramètres des images. Le flash ne doit commencer qu’après revue des contrôles et de la sauvegarde.

```powershell
Push-Location -LiteralPath $build
try {
    & $py -m esptool --chip esp32 --port $port write-flash --skip-flashed '@flash_args'
    if ($LASTEXITCODE -ne 0) { throw 'Le flash a échoué.' }
} finally {
    Pop-Location
}
```

## Lecture série et retour arrière

Ouvrir la console UART à 115200 bauds, 8N1. Relever d’abord l’état au repos, en notant la présence ou l’absence de l’aimant. Lorsque l’aimant est aligné, vérifier la présence magnétique puis relever de courtes traces dans les deux sens, avec passage de `4095` à `0` et de `0` à `4095`. Une valeur brute relevée avec MD absent ne constitue pas un angle validé. La lecture I²C groupée réduit le risque d’incohérence des octets. Les franchissements de tours et des frontières d’octet restent à observer.


Pour obtenir des instantanés complets et garder les journaux SDK dans la trace brute, utiliser le décodeur avec le profil Obs2.

```powershell
& $py tools/build/sensor-serial.py capture --port $port --seconds 10 "$private/uart.bin"
& $py tools/build/sensor-serial.py decode "$private/uart.bin"
```

Pour préparer la restauration ciblée après le flash, fermer la console et relire chaque plage `offset` et `length` de `images` dans `manifest.json` avec `read-flash`. Enregistrer les fichiers sous les noms `after-0x1000.bin`, `after-0x8000.bin` et `after-0x10000.bin` dans le répertoire privé.

```powershell
$changed = Join-Path $private 'changed'
& $py tools/build/prepare-sensor-rollback.py $build $backup $changed --sha256 $hash --readback $private
if ($LASTEXITCODE -ne 0) { throw 'La préparation des seules plages changées a échoué.' }
```

Pour restaurer, vérifier de nouveau la cible et les SHA-256 du manifeste. Former les paires `offset`, chemin du fragment à partir de la liste `restore` du manifeste réduit. Après une écriture interrompue, si une relecture ne permet pas de réduire la liste avec certitude, utiliser les plages du manifeste préparé avant flash. Appliquer les paires à `esptool write-flash --flash-mode keep --flash-freq keep --flash-size keep`. Les options `keep` préservent l’en-tête sauvegardé. Une liste vide dispense d’écriture. Relire les plages restaurées et comparer les empreintes avant de contrôler le redémarrage de l’ancien firmware.

Sous PowerShell, préparer les arguments et vérifier les fragments avant de lancer la restauration autorisée.

```powershell
$restoreDir = $changed
$manifest = Get-Content -Raw -LiteralPath "$restoreDir/manifest.json" | ConvertFrom-Json
$restoreArgs = foreach ($range in $manifest.restore) {
    $fragment = Join-Path $restoreDir $range.file
    if ((Get-Item -LiteralPath $fragment).Length -ne $range.length -or
        (Get-FileHash -Algorithm SHA256 -LiteralPath $fragment).Hash -ne $range.sha256) {
        throw "Fragment de restauration invalide à $($range.offset)."
    }
    $range.offset
    $fragment
}
if ($restoreArgs.Count -gt 0) {
    & $py -m esptool --chip esp32 --port $port write-flash --skip-flashed --flash-mode keep --flash-freq keep --flash-size keep @restoreArgs
    if ($LASTEXITCODE -ne 0) { throw 'La restauration a échoué.' }
}
```

## Contrôle court avec aimant fixe — 25 novembre 2026

L’utilisateur a placé l’aimant fixe au-dessus du capteur et ne dispose pas encore de roue. Une capture passive de dix secondes sur COM3, sans flash ni changement de configuration, est conservée dans le répertoire privé du staging sous `work/etape04-hardware-private/magnet-fixed-20261125-194432.bin` (14 976 octets).

Le décodeur restitue neuf instantanés complets, aucun saut de séquence et un instantané partiel en fin de capture. Les neuf STATUS indiquent `MD=1`, `ML=0`, `MH=0` : l’aimant est détecté. Les lectures RAW publiées alternent entre 1124 et 2972, soit environ 98,79° et 261,21°. La stabilité de l’angle fixe est donc en échec sur ce relevé. Le dernier instantané expose AGC=96 et magnitude=2059 ; les huit précédents ne disposent pas de la paire qualité au moment du relevé.

Des messages SDK de timeout I²C sont présents. Entre le premier et le dernier instantané, `raw_fail` passe de 56 à 72, `diag_fail` de 28 à 36 et `missed` de 56 à 72 ; `emit_drops` reste nul. Ces résultats n’annulent pas le succès de la précédente fenêtre sans aimant, mais empêchent de conclure à une liaison stable dans ce nouvel état.

Les deux angles étant complémentaires sur 4096 pas, le raccordement de DIR est à vérifier. C’est une hypothèse, pas une cause établie des angles ni des timeouts. La fiche ams définit DIR à GND pour le sens horaire croissant et à VDD pour le sens antihoraire croissant : [fiche AS5600, section Direction, page 30](https://cdn.sparkfun.com/assets/f/a/b/b/a/AS5600_Datasheet.pdf). Aucun changement de câblage n’a été effectué par le logiciel. Les passages de tour et les deux sens restent en attente de moyens mécaniques.

## Contrôle court avec DIR à GND — 25 novembre 2026

L’utilisateur a confirmé que DIR était initialement libre, puis l’a reliée à GND hors tension et a rebranché l’ESP32. L’aimant reste fixe ; aucune roue n’est disponible. Le firmware et les résistances I²C conservent leur configuration précédente.

Une unique capture passive de dix secondes sur COM3 restitue dix instantanés complets, sans saut de séquence, fragment incomplet ni journal SDK de timeout. Tous les relevés donnent RAW=2973, soit 261,298828125°, MD=1, ML=0 et MH=0. AGC vaut 106 et la magnitude varie de 2112 à 2114. Les compteurs `raw_fail`, `diag_fail`, `missed` et `emit_drops` restent à zéro. Les lectures RAW durent 1086 µs et les STATUS 1058 µs sur ces instantanés.

Le contrôle de détection et de stabilité sur les dix instantanés est réussi. L’alternance complémentaire observée avec DIR libre n’est plus présente après son raccordement à GND. Aucun timeout n’est observé dans cette fenêtre ; cet essai avec remise sous tension ne démontre pas à lui seul la cause de tous les timeouts historiques. Les essais précédents restent conservés. Les passages de tour, les deux sens et la stabilité longue durée restent à qualifier.

Trace privée : `C:/Users/{utilisateur}/Documents/Codex/work/treadmill-etape04/work/etape04-hardware-private/magnet-dir-gnd-20261125-194805.bin`, 10 400 octets. Aucun flash ni changement de logiciel n’a été nécessaire. COM3 est libéré après la capture.

## Rotation manuelle — 25 novembre 2026

L’utilisateur a proposé une rotation à la main, avec déplacements parasites possibles sur tous les axes. Aucun firmware n’a été modifié. DIR reste à GND. Une capture passive de 45 secondes sur COM3 a inclus l’attente du signal et la manipulation. Elle contient 45 instantanés complets, sans saut de séquence, message SDK de timeout ni instantané partiel. `raw_fail`, `diag_fail`, `missed` et `emit_drops` restent à zéro du premier au dernier relevé. Les durées publiées sont de 1086 µs pour RAW et 1058 µs pour STATUS.

L’angle initial reste entre 1050 et 1051 pas pendant environ 19 secondes. Le mouvement est ensuite visible. Deux franchissements de la frontière de tour sont observés entre instantanés consécutifs, avec `MD=1`, `ML=0` et `MH=0` aux deux extrémités :

| Temps relatif dans les relevés | Angle avant | Angle après | Observation |
| --- | --- | --- | --- |
| 23,23 à 24,24 s | 347 | 4041 | Franchissement en sens décroissant, variation modulo 4096 de −402 pas. |
| 31,31 à 32,32 s | 3785 | 149 | Franchissement en sens croissant, variation modulo 4096 de +460 pas. |

Précision apportée par l’utilisateur après la capture : il a tourné d’abord dans le sens antihoraire, puis dans le sens horaire. Dans son repère d’observation, la première séquence correspond donc à un angle décroissant (347→4041 au passage de tour), puis la seconde à un angle croissant (3785→149). Cette correspondance est cohérente avec DIR reliée à GND. Le diagnostic publie environ un instantané par seconde : il ne capture pas tous les échantillons d’acquisition à 100 Hz. Il ne démontre ni la paire exacte 4095/0 sur deux acquisitions adjacentes, ni l’absence de lectures incohérentes près des frontières d’octets. Les déplacements hors axe ne sont pas mesurés par ce dispositif et aucune compensation géométrique n’a été réalisée.

Sur les 45 instantanés, 33 STATUS indiquent un état magnétique correct, six indiquent `MD=1, ML=1, MH=0` et six `MD=0, ML=1, MH=0`. Les alertes se concentrent en fin de manipulation. L’utilisateur précise qu’au moment de l’arrêt, l’aimant est parti de sa position et qu’il a ensuite eu du mal à le recentrer. Cet événement physique rapporté explique de façon cohérente les alertes de champ faible ou d’aimant absent en fin de trace. La position et les déplacements hors axe de l’aimant ne sont pas mesurés ; les horodatages exacts du départ et du recentrage ne sont pas disponibles. Les angles associés à un champ déclaré insuffisant ou à une absence d’aimant ne valident pas la position physique, même lorsque la lecture I²C réussit. Aucune erreur de transport n’est observée pendant ces alertes.

Le contrôle manuel apporte la première observation des deux sens et des deux franchissements de tour. Il permet de poursuivre l’intégration logicielle de l’étape 5 sans roue, en conservant les limites ci-dessus. La stabilité prolongée, la cohérence fine des frontières d’octets et la mesure du mouvement sur un axe mécanique contraint restent à qualifier. Aucun développement de l’étape 5 n’a été commencé.

Trace privée : `C:/Users/{utilisateur}/Documents/Codex/work/treadmill-etape04/work/etape04-hardware-private/magnet-manual-20261125-195642.bin`, 48 116 octets, SHA-256 `0408fffba7616edd9310c051bc5fd0300cf67f61bbca50ef6d1015a9fb44cb9f`. COM3 a été libéré à la fin de la capture.
