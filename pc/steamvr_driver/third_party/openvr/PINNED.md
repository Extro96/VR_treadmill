# OpenVR épinglé

| Élément | Valeur |
| --- | --- |
| Dépôt | https://github.com/ValveSoftware/openvr |
| Étiquette | `v2.18.4` |
| Commit | `89a78f2224fae83a99334ee87609be92daed17f1` |
| Fichier repris | `headers/openvr_driver.h`, sans modification |
| SHA-256 de `openvr_driver.h` | `58b08c7e8e6836605c2bdb2b02459d43b6fe5d9db0c8664ae78d697e8d17a17e` |
| Licence | BSD 3 clauses, `LICENSE` copié depuis le même commit |

Le driver n’utilise que l’en-tête : il n’est lié à aucune bibliothèque OpenVR (`openvr_api` n’est pas nécessaire dans vrserver). Les interfaces `IVRDriverInput_001` à `_005` ont les mêmes emplacements 2 (`CreateScalarComponent`) et 3 (`UpdateScalarComponent`) dans leur table virtuelle ; l’interposition en dépend. Toute montée de version doit revérifier cet ordre.
