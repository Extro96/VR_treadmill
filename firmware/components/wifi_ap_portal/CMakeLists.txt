# Cœur indépendant du hub + adaptateur vers les interfaces de feature/hub-base.
idf_component_register(
    SRCS "wifi_ap_portal.c" "captive_dns.c" "portal_http.c" "hub_adapter.c"
    INCLUDE_DIRS "include"
    REQUIRES esp_http_server hub_core hub_features
    PRIV_REQUIRES esp_wifi esp_netif esp_event esp_http_server nvs_flash lwip freertos log wpa_supplicant
)
target_compile_options(${COMPONENT_LIB} PRIVATE -Wall -Wextra -Werror)
