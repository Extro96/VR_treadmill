# hub_core / hub_features

Base commune du hub de configuration (REQ024-029, SWR038-053, D-24/D-25).

- `hub_profile.h` : profil tapis (direction, diamètre, pleine échelle, max injection, sprint)
  et identifiants Wi-Fi ; validation et blob NVS versionné (host-testable).
  Stockage NVS dans `hub_profile_store_nvs.c` (namespace `hub`).
- `hub_state.h` : les 18 états de la conception §8 ; chaque module ne pose que des **faits** (`HUB_FLAG_*`) ;
  l'état global est dérivé par `hub_state_compute()` et publié via `HUB_EVT_STATE_CHANGED`.
- `hub_event.h` : bus pub/sub synchrone, handlers non bloquants, jamais depuis une ISR.

## Règles pour les branches de feature

1. Implémenter dans `firmware/components/hub_features/<feature>.c` et l'ajouter à
   `SRCS` dans `hub_features/CMakeLists.txt` (ajouter ses `PRIV_REQUIRES`).
2. Garder la partie pure (classification, mapping, FSM) séparée du code SDK pour
   l'ajouter aux tests hôtes (`tests/host/CMakeLists.txt`, cible `hub_core`).
3. Ne pas modifier les en-têtes `hub_core` sans le signaler : ajouter un événement
   ou un flag en fin d'énumération uniquement.
4. Build firmware : `idf.py -D SDKCONFIG_DEFAULTS="sdkconfig.defaults;profiles/hub_real.defaults" build`
   (ou `hub_simulated.defaults`). `CONFIG_BENCH_HUB` enregistre les composants hub ;
   la colle est dans `firmware/main/hub_app.c`.

## Code tiers

- `hub_features/web/vendor/jsqr` : jsQR 1.4.0, licence Apache 2.0 (texte dans ce dossier),
  minifié et servi en `/qr.js` (≈ 47 Ko gzip, chargé seulement au scan d'un QR code Wi-Fi).
