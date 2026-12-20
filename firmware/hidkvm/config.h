// Board: Waveshare ESP32-S3-Touch-AMOLED-1.43C (ESP32-S3-PICO-1-N8R8).
// Pins from the vendor docs; change here for another board.
#pragma once

#define FW_VERSION "0.5.0"

// 1.43" 466x466 AMOLED, CO5300 over QSPI
#define PIN_LCD_CS 15
#define PIN_LCD_SCK 14
#define PIN_LCD_D0 9
#define PIN_LCD_D1 10
#define PIN_LCD_D2 11
#define PIN_LCD_D3 12
#define PIN_LCD_RST 13
#define LCD_W 466
#define LCD_H 466
#define LCD_COL_OFFSET 6  // CO5300 RAM is wider than the glass

// CST820 touch, shared I2C bus
#define PIN_I2C_SDA 47
#define PIN_I2C_SCL 48
#define PIN_TP_RST 16
#define PIN_TP_INT 17
#define TP_ADDR 0x15

#define PIN_BOOT 0  // BOOT button: short press = pause/resume, long press = next page
#define PIN_LED 5   // user LED

#define HTTP_PORT 80
#define MDNS_NAME "hidkvm"
#define BLE_NAME "hidkvm"  // Bluetooth device name hosts show when pairing
#define UI_DIM_AFTER_MS 120000
#define WIFI_AP_FALLBACK_MS 60000  // start the setup access point if STA has not connected by then
