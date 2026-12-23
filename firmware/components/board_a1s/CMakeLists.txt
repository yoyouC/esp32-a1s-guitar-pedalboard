idf_component_register(
    SRCS "board_a1s.c"
    INCLUDE_DIRS "include"
    REQUIRES pedal_dsp
    PRIV_REQUIRES esp_driver_gpio esp_driver_i2c esp_driver_i2s esp_timer
)
target_compile_definitions(${COMPONENT_LIB} PRIVATE PEDAL_CODEC_RESYNC=$<BOOL:${PEDAL_CODEC_RESYNC}>)
target_compile_definitions(${COMPONENT_LIB} PUBLIC PEDAL_BOARD_Y4=$<BOOL:${PEDAL_BOARD_Y4}>)
target_compile_options(${COMPONENT_LIB} PRIVATE -Wall -Wextra -Werror)
