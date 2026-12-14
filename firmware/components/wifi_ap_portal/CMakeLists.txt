idf_component_register(
    SRCS "wifi_ap_portal.c" "captive_dns.c" "portal_http.c"
    INCLUDE_DIRS "include"
    PRIV_REQUIRES esp_wifi esp_netif esp_event esp_http_server nvs_flash lwip freertos log
)
target_compile_options(${COMPONENT_LIB} PRIVATE -Wall -Wextra -Werror)
