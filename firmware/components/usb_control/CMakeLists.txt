include("${CMAKE_CURRENT_LIST_DIR}/../../../core.cmake")
idf_component_register(
    SRCS "${PEDAL_CORE_DIR}/common/control_protocol.c" "${PEDAL_CORE_DIR}/common/settings_json.c" "usb_control.c" "profile_protocol.c"
    INCLUDE_DIRS "include"
    REQUIRES audio_engine
    PRIV_REQUIRES json esp_driver_uart esp_timer esp_system esp_hw_support esp_app_format heap freertos mbedtls
                  nvs_flash
)
execute_process(COMMAND git rev-parse --short=12 HEAD
    WORKING_DIRECTORY "${CMAKE_CURRENT_LIST_DIR}" OUTPUT_VARIABLE PEDAL_GIT_SHA OUTPUT_STRIP_TRAILING_WHITESPACE)
execute_process(COMMAND git status --porcelain
    WORKING_DIRECTORY "${CMAKE_CURRENT_LIST_DIR}" OUTPUT_VARIABLE PEDAL_DIRTY OUTPUT_STRIP_TRAILING_WHITESPACE)
if(PEDAL_DIRTY)
    set(PEDAL_DIRTY_FLAG 1)
else()
    set(PEDAL_DIRTY_FLAG 0)
endif()
target_compile_definitions(${COMPONENT_LIB} PRIVATE PEDAL_CORE_SHA="${PEDAL_CORE_SHA}" PEDAL_GIT_SHA="${PEDAL_GIT_SHA}" PEDAL_GIT_DIRTY=${PEDAL_DIRTY_FLAG})
target_compile_definitions(${COMPONENT_LIB} PRIVATE PEDAL_WIFI_REMOTE=$<BOOL:${PEDAL_WIFI_REMOTE}>)
target_compile_definitions(${COMPONENT_LIB} PRIVATE PEDAL_ADC_CAPTURE=$<BOOL:${PEDAL_ADC_CAPTURE}>)
target_compile_definitions(${COMPONENT_LIB} PRIVATE PEDAL_WIFI_DEFER_START=$<BOOL:${PEDAL_WIFI_DEFER_START}>)
target_compile_options(${COMPONENT_LIB} PRIVATE -Wall -Wextra -Werror)

