idf_component_register(
    SRCS "tron_two_players.cpp"
    INCLUDE_DIRS "."
    REQUIRES ssd1306 esp_wifi esp_netif esp_event nvs_flash
)
