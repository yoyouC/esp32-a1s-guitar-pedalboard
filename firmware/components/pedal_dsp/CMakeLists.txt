include("${CMAKE_CURRENT_LIST_DIR}/../../../core.cmake")
include("${PEDAL_CORE_DIR}/dsp/sources.cmake")
idf_component_register(
    SRCS ${PEDAL_DSP_SOURCES} "binding.c"
    INCLUDE_DIRS "${PEDAL_CORE_DIR}/dsp/include" "${PEDAL_CORE_DIR}/common" "include"
        "${PEDAL_CORE_DIR}/asato" "${PEDAL_CORE_DIR}/specs/pbm/v1"
    LDFRAGMENTS "linker.lf" "asato_realtime.lf"
    REQUIRES esp_hw_support heap freertos
)
target_compile_options(${COMPONENT_LIB} PRIVATE -O3 -fno-strict-aliasing -ffp-contract=off -Wall -Wextra -Werror)
target_compile_definitions(${COMPONENT_LIB} PUBLIC ${PEDAL_DEFINES} PEDAL_ASATO_REALTIME=1 PEDAL_DELAY_INTERNAL=0)
target_include_directories(${COMPONENT_LIB} PRIVATE "${CMAKE_BINARY_DIR}/cab" "${PEDAL_CORE_DIR}/dsp/src")
