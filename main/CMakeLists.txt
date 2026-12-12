# Пароль Wi‑Fi лежить у secrets.h (не в git). Немає — створюємо з прикладу.
if(NOT EXISTS "${CMAKE_CURRENT_LIST_DIR}/secrets.h")
    configure_file("${CMAKE_CURRENT_LIST_DIR}/secrets.example.h" "${CMAKE_CURRENT_LIST_DIR}/secrets.h" COPYONLY)
endif()

idf_component_register(
    SRCS
        "main.cpp"
        "leds.cpp"
        "button.cpp"
        "power.cpp"
        "settings.cpp"
        "imu.cpp"
        "calibration.cpp"
        "effects.cpp"
        "geometry.cpp"
        "mode_gravity.cpp"
        "mode_classic.cpp"
        "mode_toys.cpp"
        "mode_snake.cpp"
        "mode_rainbow.cpp"
        "led_map_test.cpp"
        "tunables.cpp"
        "web.cpp"
    INCLUDE_DIRS "."
    EMBED_TXTFILES "web/index.html"
    PRIV_REQUIRES led_strip I2Cdev MPU6050 driver nvs_flash esp_driver_gpio
                  esp_wifi esp_netif esp_event esp_http_server app_update esp_app_format lwip
)
