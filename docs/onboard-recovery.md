# Retour possible avant mise à jour Wi-Fi

## Flash de développement du banc

Depuis la racine du projet, viser le répertoire du build Wi-Fi du banc.
La première commande produit un plan hors ligne. Exécuter la seconde
avec la roue libre à l’arrêt et COM3 disponible.

```powershell
./testbench/as5600_onboard/flash.ps1 -BuildDirectory work/onboard-dashboard-private/build
./testbench/as5600_onboard/flash.ps1 -BuildDirectory work/onboard-dashboard-private/build -Port COM3 -Execute -ConfirmSafeState
```

Le wrapper vérifie le manifeste du build et l’image de retour avant
d’appeler le moteur des agents. Sur COM3, il contrôle l’identité du
silicium et les indicateurs de sécurité. Le moteur compare uniquement le
secteur de table avec le layout approuvé, puis écrit l’application
`factory` à `0x10000`. Le plan, le journal et les fichiers intermédiaires
restent dans le dossier privé `work/as5600-flash/`.
Le [registre des cartes](hardware/README.md) lie cette procédure au contrat
du banc.

## Image de retour

Le firmware de calibration qui précédait l’intégration réseau est archivé dans `work/calibration-v2-20261206/as5600_calibration.bin`, 154400octets, SHA256 `2686b055798d881cad1e2a6474be21e0e88975242d7300258dd92b26280e1509`. Cette image avait été programmée puis qualifiée sur cette carte ; les captures et le journal d’écriture vérifié sont conservés. Son empreinte locale a été vérifiée avant la mise à jour, sans lecture de la carte. Le nouveau programme réseau est conservé sur la carte après installation.

La table déjà identifiée réserve factory à0x10000, taille0x100000. Chaque nouveau programme est contrôlé à1Mio maximum avant écriture dans cette seule partition ; la taille et l’empreinte finales sont consignées dans l’inventaire public nettoyé. Aucune écriture du bootloader, de la table, d’eFuse ou d’OTP ; aucun effacement global. Le téléchargement série ROM sur COM3 reste la voie de récupération utilisée avec succès auparavant.

En cas de besoin démontré, le retour APP-only consiste à utiliser le même outil ROM pour programmer l’image archivée à0x10000 :

```powershell
& C:/Espressif/tools/python/v6.1.1/venv/Scripts/python.exe -m esptool --chip esp32 --port COM3 --baud 460800 write-flash 0x10000 work/calibration-v2-20261206/as5600_calibration.bin
```

Cette commande est une procédure disponible, pas une action automatique. L’utilisateur a explicitement demandé de poursuivre l’intégration Wi-Fi et de conserver le nouveau firmware installé, et d’arrêter les sauvegardes/relectures/restaurations inutiles. Le contrôle automatique a d’abord refusé la programmation faute de preuve de retour ; la preuve ci-dessus documente le binaire fonctionnel déjà conservé et le périmètre borné. Aucun contournement par un autre outil de programmation n’est utilisé.
