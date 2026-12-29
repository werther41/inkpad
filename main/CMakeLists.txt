idf_component_register(SRCS "main.cpp" "settings.cpp" "net.cpp" "portal.cpp" "soak_runner.cpp" "diag.cpp"
                            "muse_chat.cpp" "muse_pair.cpp" "muse_link.cpp" "work.cpp" "nav_test.cpp" "memory.cpp" "voice.cpp" "book_page.cpp"
                       PRIV_REQUIRES core notes voice books board cjson muse mg_link_setup noise_core secure_random bt esp-tls esp_http_client mbedtls nvs_flash esp_wifi esp_netif esp_event esp_http_server lwip
                                     esp_timer esp_driver_gpio espcoredump esp_app_format esp_partition app_update esp_hw_support
                       EMBED_TXTFILES "books.html")
