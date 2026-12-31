#pragma once

// Waveshare ESP32-S3-Touch-LCD-3.5 (Standard — ST7796 SPI + FT6336 I2C)
namespace board_pins {

// ST7796 SPI Display
constexpr int kLcdSclk = 5;
constexpr int kLcdMosi = 1;
constexpr int kLcdMiso = 2;
constexpr int kLcdDc   = 3;
constexpr int kLcdCs   = -1;  // Tied / dedicated SPI bus on standard 3.5
constexpr int kLcdRst  = -1;  // Controlled via TCA9554 EXIO1
constexpr int kLcdBl   = 6;   // PWM backlight

// Shared I2C Bus (FT6336 touch, TCA9554 expander, AXP2101 PMIC, QMI8658 IMU, PCF85063 RTC)
constexpr int kI2cSda = 8;
constexpr int kI2cScl = 7;

constexpr uint8_t kAddrTca9554 = 0x20;
constexpr uint8_t kAddrAxp2101 = 0x34;
constexpr uint8_t kAddrFt6336  = 0x38;

// TCA9554 Expander bit indices
constexpr uint8_t kExioLcdRst = 1;  // EXIO1
constexpr uint8_t kExioPaCtrl = 7;  // EXIO7 (NS4150B speaker amp enable)

// ES8311 Audio Codec (I2C 0x18 + I2S)
constexpr uint8_t kAddrEs8311 = 0x18;
constexpr int kI2sMclk = 12;
constexpr int kI2sBclk = 13;
constexpr int kI2sLrck = 15;
constexpr int kI2sDout = 16;  // ESP32 -> ES8311 DSDIN
constexpr int kI2sDin  = 14;  // ES8311 ASDOUT -> ESP32

// EC11 rotary encoder pins on Waveshare J8 2x16 header (all RTC-capable <= 21)
constexpr int kEc11Clk = 17;  // J8 pin 16, marked S1 or CLK
constexpr int kEc11Dt  = 18;  // J8 pin 18, marked S2 or DT
constexpr int kEc11Sw  = 21;  // J8 pin 5, marked KEY or SW

}  // namespace board_pins
