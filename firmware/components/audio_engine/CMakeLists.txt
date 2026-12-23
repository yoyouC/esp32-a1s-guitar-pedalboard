include("${CMAKE_CURRENT_LIST_DIR}/../../../core.cmake")
idf_component_register(
    SRCS "audio_engine.c" "${PEDAL_CORE_DIR}/common/loop_source.c" "loop_asset.c"
    LDFRAGMENTS "linker.lf"
    INCLUDE_DIRS "include"
    REQUIRES pedal_dsp board_a1s
    PRIV_REQUIRES esp_timer esp_psram heap freertos esp_partition esp_rom
)
target_compile_definitions(${COMPONENT_LIB} PRIVATE PEDAL_ADC_CAPTURE=$<BOOL:${PEDAL_ADC_CAPTURE}>)
if(PEDAL_CHAIN_IO_PROFILE)
    target_compile_definitions(${COMPONENT_LIB} PUBLIC PEDAL_CHAIN_IO_PROFILE=1)
endif()
if(PEDAL_ADC_CAPTURE)
    target_sources(${COMPONENT_LIB} PRIVATE "adc_capture.c")
endif()
target_compile_options(${COMPONENT_LIB} PRIVATE -O2 -ffp-contract=off -Wall -Wextra -Werror)

# Count the actual selected kernels, excluding the rest of the chain and I2S.
if(PEDAL_ESR13_BENCH AND PEDAL_VC30)
    target_link_options(${COMPONENT_LIB} INTERFACE
        "-Wl,--wrap=asato_model_process" "-Wl,--wrap=pedal_color_render")
endif()
if(PEDAL_MYGO_LCD)
    target_compile_definitions(${COMPONENT_LIB} PUBLIC PEDAL_MYGO_LCD=1)
endif()
