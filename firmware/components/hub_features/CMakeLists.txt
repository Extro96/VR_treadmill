# Each feature branch adds its sources here
# (wifi_prov.c, captive_portal.c, hub_http.c, magnet_test.c, config_tcp.c,
# status_led.c, button.c) and its PRIV_REQUIRES.
idf_component_register(
    SRCS "magnet_test.c"
    INCLUDE_DIRS "include"
    REQUIRES hub_core
    PRIV_REQUIRES magnet_check
)
