#include "panel.h"
#include "board_wiring.h"
#include "driver/gpio.h"
#include "driver/spi_master.h"
#include "esp_heap_caps.h"
#include "esp_rom_crc.h"
#include "esp_check.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

enum {
    CLK = BOARD_LCD_CLK, MOSI = BOARD_LCD_MOSI, RES = BOARD_LCD_RES,
    DC = BOARD_LCD_DC, CS = BOARD_LCD_CS, ROWS = 8
};
static spi_device_handle_t lcd;
static uint16_t *dma;
static int dot_x = -1, dot_y;
static bool failed;
static void tx(bool data, const void *p, int bytes)
{
    if (failed) {
        return;
    }
    gpio_set_level(DC, data);
    spi_transaction_t t = {.length = bytes * 8, .tx_buffer = p};
    esp_err_t rc = bytes > 64 ? spi_device_transmit(lcd, &t) : spi_device_polling_transmit(lcd, &t);
    if (rc != ESP_OK) {
        failed = true;
    }
}
static void command(uint8_t op)
{
    tx(false, &op, 1);
}
static void reg(uint8_t op, uint8_t value)
{
    command(op);
    tx(true, &value, 1);
}
static void write_rect(int x, int y, int w, int h)
{
    uint8_t xx[] = {x >> 8, x, (x + w - 1) >> 8, x + w - 1};
    uint8_t yy[] = {y >> 8, y, (y + h - 1) >> 8, y + h - 1};
    command(0x2a);
    tx(true, xx, 4);
    command(0x2b);
    tx(true, yy, 4);
    command(0x2c);
    tx(true, dma, 2 * w * h);
}
static void wait_ms(int ms)
{
    vTaskDelay(pdMS_TO_TICKS(ms));
}
esp_err_t panel_init(void)
{
    dma = heap_caps_malloc(W * ROWS * 2, MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL);
    if (!dma) {
        return ESP_ERR_NO_MEM;
    }
    gpio_config_t outputs = {.pin_bit_mask = (1ULL << RES) | (1ULL << DC), .mode = GPIO_MODE_OUTPUT};
    ESP_RETURN_ON_ERROR(gpio_config(&outputs), "lcd", "GPIO");
    spi_bus_config_t bus = {.sclk_io_num = CLK, .mosi_io_num = MOSI, .miso_io_num = -1,
                            .quadwp_io_num = -1, .quadhd_io_num = -1, .max_transfer_sz = W * ROWS * 2
                           };
    spi_device_interface_config_t dev = {.clock_speed_hz = 20000000, .mode = 0, .spics_io_num = CS, .queue_size = 1};
    ESP_RETURN_ON_ERROR(spi_bus_initialize(SPI3_HOST, &bus, SPI_DMA_CH_AUTO), "lcd", "SPI");
    ESP_RETURN_ON_ERROR(spi_bus_add_device(SPI3_HOST, &dev, &lcd), "lcd", "device");
    gpio_set_level(RES, 1);
    wait_ms(60);
    gpio_set_level(RES, 0);
    wait_ms(60);
    gpio_set_level(RES, 1);
    wait_ms(160);
    command(0x01);
    wait_ms(160);
    command(0x11);
    wait_ms(160);
    reg(0x3a, 0x55);
    reg(0x36, 0x00);
    command(0x21);
    command(0x13);
    wait_ms(20);
    return failed ? ESP_FAIL : ESP_OK;
}
void panel_update(uint16_t *pixels, int from, int until)
{
    static bool visible;
    static uint32_t signature[H / ROWS];
    int next = -1;
    for (int y = from; y < until; y += ROWS) {
        const uint16_t *src = pixels + y * W;
        uint32_t crc = esp_rom_crc32_le(0, (const uint8_t *)src, W * ROWS * 2);
        if (visible && signature[y / ROWS] == crc) {
            continue;
        }
        signature[y / ROWS] = crc;
        for (int n = 0; n < W * ROWS; n++) {
            dma[n] = __builtin_bswap16(src[n]);
        }
        if (next != y) {
            // Keep RAMWR open across contiguous dirty stripes.
            uint8_t xx[] = {0, 0, 0, W - 1};
            uint8_t yy[] = {y >> 8, y, (H - 1) >> 8, (H - 1) & 255};
            command(0x2a);
            tx(true, xx, 4);
            command(0x2b);
            tx(true, yy, 4);
            command(0x2c);
        }
        tx(true, dma, W * ROWS * 2);
        next = y + ROWS;
    }
    if (!visible) {
        command(0x29);
        visible = true;
    }
}
void panel_clear_dot(uint16_t *pixels)
{
    if (dot_x < 0) {
        return;
    }
    for (int j = 0; j < 16; j++) {
        dma[j] = __builtin_bswap16(pixels[(dot_y + j / 4) * W + dot_x + j % 4]);
    }
    write_rect(dot_x, dot_y, 4, 4);
    dot_x = -1;
}
void panel_dot(uint16_t *pixels, int x, int y)
{
    panel_clear_dot(pixels);
    // Occlude the dot beneath pedals, labels and popups.
    if (pixels[(y + 1) * W + x + 1] != 0x6d78) {
        return;
    }
    for (int j = 0; j < 16; j++) {
        dma[j] = __builtin_bswap16(j == 5 || j == 6 || j == 9 || j == 10 ? 0xff0c : 0x19e9);
    }
    write_rect(x, y, 4, 4);
    dot_x = x;
    dot_y = y;
}
