idf_component_register(
    SRCS "buzzer.c" "i2c_hw.c" "oled.c" "encoder.c" "btn.c" "main.c" "twai_app.c" "Potenciometros.c" "Bt.c"
    INCLUDE_DIRS "."
    REQUIRES bt driver esp_adc esp_driver_gpio esp_timer espressif__ssd1306 nvs_flash
)
