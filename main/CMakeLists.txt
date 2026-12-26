idf_component_register(SRCS "main.cpp" "settings.cpp" "net.cpp" "portal.cpp" "soak_runner.cpp" "diag.cpp"
                       PRIV_REQUIRES core board nvs_flash esp_wifi esp_netif esp_event esp_http_server lwip
                                     esp_timer esp_driver_gpio espcoredump esp_app_format esp_partition app_update esp_hw_support)
