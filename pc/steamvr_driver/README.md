# Driver SteamVR du tapis

Driver OpenVR qui ajoute la vitesse du tapis au stick gauche de la manette réelle, selon la décision [D-22](../../docs/decisions.md). Il embarque le cœur `pc/core` : réception UDP `UD01`, abonnement `US01` et machine d’états D-21. L’arrêt reste prioritaire.

État au 14 décembre 2026 : **validé en jeu** dans Bonelab et Arizona Sunshine Remake, avec le Steam Frame en streaming. Boneworks n’a pas été testé. Le driver a été compilé avec MSVC 19.44 et les 10 suites passent. Constats et réglages retenus : [D-23](../../docs/decisions.md).

| Mesure de l’essai | Valeur |
| --- | --- |
| Axes interceptés sur la manette gauche du Frame | `/input/thumbstick/x`, `/input/thumbstick/y` |
| Mises à jour physiques de la manette | environ 540/s |
| Republications du driver | environ 250/s, sans erreur |
| Flux UDP | environ 100 mesures/s, sans perte |
| Touch du stick | nécessaire seulement pour l’affichage dans « Test du contrôleur », pas en jeu |

Réglages d’Extro (`steamvr.vrsettings`, pas les valeurs par défaut) :
- `direction` 1 ;
- `stick_full_scale_deg_per_s` 120 ;
- `max_injection` 1.0 ;
- `sprint_enabled` vrai, seuil 110 °/s, mode `pulse`, relâchement sous 99 °/s.

Ils ont été obtenus avec une roue tournée à la main : à revoir sur le tapis.

## Contenu

| Chemin | Rôle |
| --- | --- |
| `injection/` | Bibliothèque portable `treadmill_injection`, sans OpenVR : `StickInjector`, réglages, patch de vtable |
| `src/input_hook.*` | Interposition sur `vr::IVRDriverInput` et republication à cadence propre |
| `src/driver_main.cpp` | `HmdDriverFactory`, fournisseur, threads, périphérique tapis de débogage |
| `src/platform_thread.hpp` | Threads OS et minuterie haute résolution, sans allocation de notre part |
| `package/00treadmill/` | Manifeste, réglages par défaut, profil d’entrée du périphérique de débogage |
| `third_party/openvr/` | `openvr_driver.h` épinglé, v2.18.4, voir `PINNED.md` |
| `tests/` | Cinq suites CTest hors SteamVR |

## Fonctionnement

**Interposition.** À l’initialisation, le driver demande au runtime les interfaces `IVRDriverInput_001` à `_005`. Il remplace ensuite, dans chaque table virtuelle distincte, les emplacements 0 à 3 : `Create/UpdateBooleanComponent` et `Create/UpdateScalarComponent`. Tous les drivers chargés dans vrserver appellent ces tables, y compris celui des manettes.

**Cibles.** Seuls les composants dont le nom correspond à un axe visé, ou à son touch, sont suivis ; les autres composants de tous les drivers ne peuvent donc pas remplir la table de 64 entrées. Un composant est ciblé si son nom figure dans `stick_axis_paths` et si son conteneur a le rôle `Prop_ControllerRoleHint_Int32` de `target_hand`. Les rôles sont lus hors verrou : toutes les 100 ms tant qu’ils sont inconnus, puis chaque seconde pour suivre un échange de mains.

**Touch du stick.** Essai du 14 décembre 2026 avec le Steam Frame : l’axe injecté n’apparaît dans « Test du contrôleur » que si le pouce est détecté. Avec `force_thumbstick_touch`, le booléen `<stick>/touch` de la main cible vaut donc `physique OU (injection ≠ 0)`. Son chemin est déduit de chaque axe visé, par exemple `/input/thumbstick/y` donne `/input/thumbstick/touch`. Il est republié à la même cadence que l’axe, revient à sa valeur physique dès l’arrêt et bénéficie de la même fenêtre de neutralisation. En jeu, l’injection fonctionne pourtant sans touch (essai d’Extro du même jour) : le réglage est donc **faux par défaut**. Dans Boneworks, le touch change la pose de la main.

**Sprint automatique.** Option désactivée par défaut, demandée par Extro le 14 décembre 2026. Au-delà d’un seuil de vitesse de roue vers l’avant, le driver simule le clic du stick visé (`<stick>/click`, déduit des axes comme le touch). L’appui se combine en OU avec ton clic physique. Il retombe sous `seuil − hystérésis`, l’hystérésis valant 10 % du seuil par défaut. Deux modes :
- `pulse`, par défaut : un seul clic de `sprint_pulse_ms` à chaque franchissement, pour un jeu qui bascule le sprint au clic ;
- `hold` : appui maintenu tant que la vitesse reste au-dessus du seuil.

Aucune source fiable ne dit si Bonelab bascule le sprint au clic ou exige un maintien. Des joueurs de Boneworks décrivent un clic qui suffit sur les manettes Touch, ainsi qu’une double poussée du stick. Le mode reste donc réglable, et c’est l’essai en jeu qui tranchera.

Le sprint n’agit que si l’injection est non nulle. Il est évalué par le thread de republication et publié avec un horodatage : sans évaluation depuis 50 ms, l’appui tombe. Le clic revient à sa valeur physique dès l’arrêt, la perte de lien ou le déchargement, avec la même fenêtre de neutralisation que l’axe. Aucun seuil n’est fourni : à 0, le sprint reste inactif. Limites connues :
- en mode `pulse`, une coupure brève du lien suivie d’un retour au-dessus du seuil redonne un clic, ce qui peut couper le sprint dans un jeu qui le bascule au clic ;
- la durée du clic est arrondie à la période de republication : garder `sprint_pulse_ms` au moins égal à deux périodes ;
- le clic est déduit de chaque chemin de `stick_axis_paths` : un axe de trackpad configuré entraînerait aussi `/input/trackpad/click`.

**Calcul.** La valeur transmise vaut `clamp(physique + injection, -1, 1)`. L’injection se calcule à chaque appel : `sens × vitesse angulaire D-21 / stick_full_scale_deg_per_s`, bornée par `max_injection`. La valeur physique du joueur est toujours conservée.

**Cadence propre.** Un thread republie les cibles à `republish_hz`, 250 Hz par défaut, tant que l’injection n’est pas nulle. Il sert aussi de chien de garde D-21 : sans mesure fraîche, la vitesse publiée décroît puis s’annule. Une fois l’injection revenue à zéro, il réécrit la valeur physique à chaque tick pendant 125 ticks, soit 0,5 s à 250 Hz.

**Arrêt.** `Pipeline::set_stop` fonctionne sans verrou :
- la source d’injection lit l’arrêt avant la vitesse et le relit après ;
- le hook et la republication le relisent juste avant de transmettre ;
- Cleanup et la mise en veille de SteamVR imposent l’arrêt ;
- une écriture injectée qui arriverait en retard depuis un autre thread est écrasée au tick suivant, grâce à la fenêtre de 0,5 s.

**Déchargement.** Dans l’ordre : arrêt, arrêt des threads, restauration des tables, attente des appels en cours (500 ms au plus), puis republication de la valeur physique seule.

**Verrous.** Un mutex protège l’injecteur, un autre le pipeline ; ils ne sont jamais imbriqués. Aucun verrou n’est tenu pendant un appel vers SteamVR.

**Réentrance.** Un compteur par thread laisse passer tels quels les appels imbriqués, par exemple un adaptateur d’ancienne version qui rappelle la version `_005`, ainsi que nos propres republications. L’injection n’est donc jamais ajoutée deux fois.

## Réglages

Ils se trouvent dans la section `driver_00treadmill` de `steamvr.vrsettings`. Les valeurs par défaut sont dans `package/00treadmill/resources/settings/default.vrsettings`. Le journal SteamVR (`vrserver.txt`, préfixe `[tapis]`) signale chaque valeur invalide ; le driver retient alors le choix sûr.

**Profil du hub (D-27).** Quand l’ESP32 fournit un profil par le canal TC01 (TCP 8083, ouvert par le driver dès que le flux UD01 a une session confirmée), ce profil remplace `stick_full_scale_deg_per_s`, `max_injection` et les réglages `sprint_*`. Il n’est appliqué qu’à l’arrêt et chaque génération est journalisée (« profil ESP32 N en vigueur … »). `injection_enabled`, `direction`, la main et les axes restent ceux de `steamvr.vrsettings`. Sans profil pour la session (firmware sans TC01, ESP32 redémarré), les valeurs ci-dessous s’appliquent. Le suivi du clic du stick est activé dès que le récepteur l’est, pour qu’un sprint activé depuis le hub agisse sans relancer SteamVR.

| Clé | Défaut | Rôle |
| --- | --- | --- |
| `esp32_host` | `""` | Adresse IPv4 littérale de l’ESP32. Vide : récepteur fermé, vitesse nulle |
| `local_udp_port` | `0` | Port local, éphémère à 0 |
| `roller_diameter_mm` | `0.0` | Information du journal seulement, non calibré |
| `injection_enabled` | `false` | Interrupteur général |
| `stick_full_scale_deg_per_s` | `0.0` | Vitesse angulaire qui donne un stick à 1,0. **0 : pas d’injection.** Aucune valeur n’est fournie |
| `max_injection` | `1.0` | Borne de l’injection, dans ]0, 1] |
| `direction` | `1` | `-1` si le rouleau tourne à l’envers |
| `target_hand` | `"left"` | `left` ou `right`. Toute autre valeur désactive l’injection |
| `stick_axis_paths` | `/input/joystick/y,/input/thumbstick/y` | Axes visés, quatre au plus. Les chemins réels des manettes Steam Frame sont inconnus, voir ci-dessous |
| `republish_hz` | `250` | Cadence propre, dans [50, 1000] |
| `sprint_enabled` | `false` | Sprint automatique par clic simulé du stick visé |
| `sprint_threshold_deg_per_s` | `0.0` | Vitesse de roue vers l’avant qui déclenche le sprint. **0 : inactif.** Aucune valeur n’est fournie |
| `sprint_hysteresis_deg_per_s` | `0.0` | Retombée sous `seuil − hystérésis`. 0 : 10 % du seuil |
| `sprint_mode` | `"pulse"` | `pulse` (un clic par franchissement) ou `hold` (maintien) |
| `sprint_pulse_ms` | `100` | Durée du clic en mode `pulse`, dans [20, 1000] |
| `force_thumbstick_touch` | `false` | Touch du stick forcé à vrai pendant l’injection, OU avec la valeur physique |
| `debug_treadmill_device` | `false` | Ajoute un périphérique `TrackedControllerRole_Treadmill` qui publie l’injection seule |
| `log_scalar_components` | `true` | Journalise chaque composant scalaire ou booléen créé par n’importe quel driver |
| `loadPriority` | `1000` | Clé réservée de SteamVR : charge ce driver avant les drivers fournis, qui sont à 0 |

**Choisir le gain sans inventer de valeur.** Lancer `treadmill_monitor` et marcher à l’allure la plus rapide voulue. Relever la vitesse angulaire affichée, puis la reporter dans `stick_full_scale_deg_per_s`, avec un peu de marge. Une fois le diamètre `D` du rouleau mesuré, la formule devient `pleine_échelle = v_max / (π × D) × 360`, avec `v_max` en m/s et `D` en m.

## Construction et tests

Hors SteamVR, sur toute plateforme :

```sh
cmake -S pc -B work/build-pc -G Ninja
cmake --build work/build-pc
ctest --test-dir work/build-pc --output-on-failure
```

Les suites du cœur (dont `test_config_interop` et `test_config_link`, ce dernier sur sockets locales, hors Windows) passent, ainsi que `test_stick_injector`, `test_driver_settings`, `test_vtable_patch`, `test_sprint` et `test_input_hook` pour le driver. Le dossier prêt à enregistrer est créé dans `work/build-pc/steamvr_driver/00treadmill/`.

Pour la DLL Windows, utiliser MSVC x64. Vérifié le 14 décembre 2026 sur le poste d’Extro : MSVC 19.44, Release, `/W4 /WX`, neuf tests sur neuf ; la DLL ne dépend que de `KERNEL32` et `WS2_32`.

**Avertissements d’OpenVR.** `openvr_driver.h` n’est inclus que par `src/openvr_driver_include.hpp`, qui coupe ses avertissements (`#pragma warning(push, 0)` sous MSVC). La dépendance `SYSTEM` de CMake ne suffit pas : sous MSVC, elle ne devient `/external:I` qu’à partir de CMake 3.22, et avec CMake 3.19 les avertissements de l’en-tête faisaient échouer `/WX`. Ne pas inclure `openvr_driver.h` directement. Les commandes sont dans le fil du projet et dans la section suivante.

## Mise en service sous Windows (à faire)

Depuis « Developer PowerShell for VS », à la racine du dépôt :

```powershell
cmake -S pc -B work/build-msvc -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build work/build-msvc
ctest --test-dir work/build-msvc --output-on-failure
$vr = "${env:ProgramFiles(x86)}\Steam\steamapps\common\SteamVR\bin\win64\vrpathreg.exe"
& $vr show
& $vr adddriver "$PWD\work\build-msvc\steamvr_driver\00treadmill"
```

Pour retirer le driver : `& $vr removedriver "$PWD\work\build-msvc\steamvr_driver\00treadmill"`.

## Risques et points ouverts

- **Interposition non garantie par Valve.** Une mise à jour de SteamVR peut la casser ; risque accepté dans D-22. Les emplacements 2 et 3 sont identiques dans les versions `_001` à `_005` de l’en-tête épinglé.
- **Manettes Steam Frame.** Vérifié le 14 décembre 2026 : leur driver tourne dans vrserver, appelle `IVRDriverInput` et crée `/input/thumbstick/x` et `/y` ; la manette gauche publie environ 540 mises à jour par seconde. Le comportement dans les jeux de référence reste à mesurer.
- **Ordre de chargement.** Un composant créé avant l’installation des hooks n’est pas vu ; le journal `composant … cree … [cible]` permet de vérifier que le stick a bien été vu. Ce risque est atténué par `loadPriority`, et parce que les manettes s’activent généralement après l’initialisation des drivers.
- **Pilote qui ne publie qu’au changement.** La cadence propre couvre ce cas, mais une valeur injectée écrite en retard après plus de 0,5 s de préemption d’un thread SteamVR ne serait pas corrigée.
- **Fenêtre de déchargement.** Un thread qui a lu l’emplacement patché sans être encore entré dans le hook n’est pas compté. Si une autre DLL patche par-dessus nous, nos emplacements ne sont pas restaurés.
- **Course formelle sur la vtable.** L’écriture de l’emplacement est atomique, alors que SteamVR le lit de façon non atomique. TSan la signale ; elle est sans effet sur x86-64.
- **Commande d’arrêt joueur.** Il n’existe pas encore de bouton ni de raccourci pour armer ou désarmer en jeu. Seuls l’arrêt sur Cleanup, la veille et la fermeture du flux sont branchés.
- **Qualification partielle sur matériel.** Bonelab et Arizona Sunshine Remake sont validés à la main. Restent à faire : la latence de bout en bout, Boneworks, et les réglages sur le vrai tapis.
