idf_component_register(SRCS "epd.cpp" "power.cpp" "clock.cpp" "sdcard.cpp" "i2c.cpp" "audio.cpp" "climate.cpp"
                       INCLUDE_DIRS "include"
                       REQUIRES core
                       PRIV_REQUIRES esp_driver_gpio esp_driver_spi esp_driver_i2c esp_driver_sdmmc esp_driver_i2s sdmmc fatfs vfs esp_timer heap)
