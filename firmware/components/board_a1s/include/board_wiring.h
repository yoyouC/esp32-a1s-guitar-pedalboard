#pragma once

// The ES8388 I2S and I2C buses are internal to the A1S module on both boards.
#if PEDAL_BOARD_Y4
// Y4 60 x 75 mm. J7 uses SPI, J8 sets backlight polarity in hardware.
// SW1 and SW2 have external pull-ups. J4 is wired to HPOUTL only.
enum {
    BOARD_LCD_CLK = 14, BOARD_LCD_MOSI = 13, BOARD_LCD_RES = 19,
    BOARD_LCD_DC = 4, BOARD_LCD_CS = 22,
    BOARD_KEY_A = 36, BOARD_KEY_B = 34, BOARD_KEY_B_PULLUP = 0,
    BOARD_USB_BAUD = 115200
};
#else
// Audio Kit with KEY1 and KEY6.
enum {
    BOARD_LCD_CLK = 18, BOARD_LCD_MOSI = 23, BOARD_LCD_RES = 19,
    BOARD_LCD_DC = 22, BOARD_LCD_CS = 14,
    BOARD_KEY_A = 36, BOARD_KEY_B = 5, BOARD_KEY_B_PULLUP = 1,
    BOARD_USB_BAUD = 921600
};
#endif
