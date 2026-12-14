if(CONFIG_TVR_STATUS_LED_ENABLE OR CONFIG_TVR_STATUS_BUTTON_ENABLE)
    idf_component_register(SRCS "status_indicator.c" "status_indicator_hw.c" "status_indicator_hub.c" "button_fsm_impl.c"
                           INCLUDE_DIRS "include"
                           REQUIRES hub_core hub_features PRIV_REQUIRES esp_driver_rmt esp_driver_gpio)
else()
    idf_component_register(SRCS "status_indicator.c" INCLUDE_DIRS "include")
endif()
