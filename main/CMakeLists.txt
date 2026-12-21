idf_component_register(SRCS "main.cpp" "canvas.cpp" "storage.cpp" "net.cpp"
                       INCLUDE_DIRS "." 
                       REQUIRES LovyanGFX driver esp_adc mqtt nvs_flash esp_partition
                                esp_wifi esp_netif esp_event)
