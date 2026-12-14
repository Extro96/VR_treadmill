# Étape 8 — validation du banc physique

14 décembre 2026. **Étape reportée par décision de l’utilisateur.**

## État courant

Les essais de l’étape 8 du [plan](../plan-action-poc-banc.md) seront réalisés sur le prototype de tapis final ou sur une évolution motorisée du banc de test. Le banc actuel, un axe sur roulement à fort frottement manipulé à la main, ne sert plus à ces essais.

Restent donc à réaliser sur ce futur montage : repos, rotation dans les deux sens, passage de tour, accélération, décélération, inversion, éloignement de l’aimant et défaut I²C contrôlé, puis la mesure du bruit et des délais et la proposition des seuils et fenêtres.

## Acquis conservés

Les résultats déjà obtenus sur le banc actuel restent valables dans leur périmètre :

- capture à 100 Hz sans créneau sauté et retour au repos confirmé 260 ms après la dernière variation brute ([suivi](../calibration-100hz.md)) ;
- acquisition et estimation actives avec le Wi-Fi et HTTP ([validation embarquée](../onboard-validation.md)) ;
- rotation manuelle visible en direct sur la page et dans le flux UDP le 14 décembre 2026, sans erreur de lecture I²C.

Ces observations ne qualifient ni les deux sens de rotation, ni la précision angulaire ou d’accélération, ni les défauts provoqués.
