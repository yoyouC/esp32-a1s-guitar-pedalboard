# On classic ESP32, I2S RX and TX share an IRQ but IDF 5.5.6 dispatches
# separate handlers. Acknowledging the entire status in the first handler
# can consume its peer's EOF. Build a private copy. Never edit the SDK.
idf_component_get_property(i2s_target esp_driver_i2s COMPONENT_LIB)
idf_component_get_property(i2s_dir esp_driver_i2s COMPONENT_DIR)
set(original "${i2s_dir}/i2s_common.c")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${original}")
file(SHA256 "${original}" digest)
if(NOT digest STREQUAL "b3572eec99e98fc69e47d4fb3ed7972589353d7ba64263f0f1644911aa5c9728")
    message(FATAL_ERROR "Recheck full-duplex EOF acknowledgement for this esp_driver_i2s version (tested ESP-IDF 5.5.6)")
endif()
file(READ "${original}" driver)
set(ack "i2s_hal_clear_intr_status(&(handle->controller->hal), status);")
set(masked "if ((status & I2S_LL_RX_EVENT_MASK) && (status & I2S_LL_TX_EVENT_MASK)) ++pedal_duplex_pending;
    status &= handle->dir == I2S_DIR_RX ? I2S_LL_RX_EVENT_MASK : I2S_LL_TX_EVENT_MASK;
    ${ack}")
string(REPLACE "${ack}" "${masked}" driver "${driver}")
# Preserve the object basename for the existing linker fragment.
set(local "${CMAKE_CURRENT_BINARY_DIR}/duplex/i2s_common.c")
file(CONFIGURE OUTPUT "${local}" CONTENT "volatile unsigned pedal_duplex_pending;\n${driver}" @ONLY)
get_target_property(sources ${i2s_target} SOURCES)
list(FILTER sources EXCLUDE REGEX "(^|/)i2s_common[.]c$")
set_property(TARGET ${i2s_target} PROPERTY SOURCES "${sources};${local}")
target_include_directories(${i2s_target} PRIVATE "${i2s_dir}")
