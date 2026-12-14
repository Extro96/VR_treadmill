if(CONFIG_TVR_STATUS_LED_ENABLE OR CONFIG_TVR_STATUS_BUTTON_ENABLE)
    idf_component_register(SRCS "status_indicator.c" "status_indicator_hw.c"
                           INCLUDE_DIRS "include"
                           PRIV_REQUIRES esp_driver_rmt esp_driver_gpio)
else()
    idf_component_register(SRCS "status_indicator.c" INCLUDE_DIRS "include")
endif()
