#pragma once

#include "driver/gpio.h"

/* Waveshare ESP32-C6-Touch-LCD-1.47 pin map */
#define PIN_TWAI_TX         GPIO_NUM_6   /* to CAN transceiver TXD */
#define PIN_TWAI_RX         GPIO_NUM_5   /* from CAN transceiver RXD */

#define PIN_LCD_SCLK        GPIO_NUM_1
#define PIN_LCD_MOSI        GPIO_NUM_2
#define PIN_LCD_CS          GPIO_NUM_14
#define PIN_LCD_DC          GPIO_NUM_15
#define PIN_LCD_RST         GPIO_NUM_22
#define PIN_LCD_BL          GPIO_NUM_23
#define PIN_SD_CS           GPIO_NUM_4   /* held high so the SD slot stays off the shared bus */

#define PIN_TOUCH_SDA       GPIO_NUM_18
#define PIN_TOUCH_SCL       GPIO_NUM_19
#define PIN_TOUCH_RST       GPIO_NUM_20

/* Panel: JD9853, 172x320, portrait with the USB connector at the top */
#define LCD_H_RES           172
#define LCD_V_RES           320
#define LCD_X_OFFSET        34
#define LCD_SPI_HZ          (40 * 1000 * 1000)
#define LCD_BGR             0    /* set to 1 if colours come out red/blue swapped */
#define LVGL_BUF_ROWS       40

/* Touch: AXS5106L at 0x63. Orientation is unverified until tested on the board. */
#define TOUCH_I2C_ADDR      0x63
#define TOUCH_SWAP_XY       0
#define TOUCH_MIRROR_X      0
#define TOUCH_MIRROR_Y      1

#define CAN_LOG_RING        24
#define CAN_EVENT_DEPTH     32
#define CAN_TX_SLOTS        8
