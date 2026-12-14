# The hardware file compiles to no-ops when LED/button are disabled
# (CONFIG_TVR_STATUS_*_ENABLE=n), so the hub glue always links.
idf_component_register(SRCS "status_indicator.c" "status_indicator_hw.c" "status_indicator_hub.c" "button_fsm_impl.c"
                       INCLUDE_DIRS "include"
                       REQUIRES hub_core hub_features esp_common
                       PRIV_REQUIRES esp_driver_rmt esp_driver_gpio)
