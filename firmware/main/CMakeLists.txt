set(main_src "main.c")
if(PEDAL_MYGO_LCD)
    list(APPEND main_src "mygo/device.c" "mygo/controls.c" "mygo/presets.c" "mygo/bank.c" "mygo/preset_rpc.c" "mygo/panel.c" "mygo/ui.c" "mygo/draw.c" "mygo/gesture.c" "mygo/pitch.c")
endif()
idf_component_register(SRCS ${main_src} INCLUDE_DIRS "."
    PRIV_REQUIRES esp_driver_spi esp_driver_gpio esp_timer json nvs_flash esp_partition audio_engine usb_control pedal_dsp)
target_compile_definitions(${COMPONENT_LIB} PRIVATE PEDAL_PANEL_KEYS=1)
