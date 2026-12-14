# Interface-only for now: each feature branch adds its sources here
# (wifi_prov.c, captive_portal.c, hub_http.c, magnet_test.c, config_tcp.c,
# status_led.c, button.c) and its PRIV_REQUIRES.
idf_component_register(
    INCLUDE_DIRS "include"
    REQUIRES hub_core
)
