#include "board_hw.h"

#include <Arduino.h>
#include <Wire.h>
#include <driver/gpio.h>

#include "board_pins.h"
#include "options.h"

namespace board_hw {

namespace {

constexpr uint8_t kTcaRegInput  = 0x00;
constexpr uint8_t kTcaRegOutput = 0x01;
constexpr uint8_t kTcaRegConfig = 0x03;  // 0 = output, 1 = input

bool g_tca_present = false;
bool g_axp_present = false;
uint8_t g_tca_out_cache = 0xFF;

bool i2c_write_reg(uint8_t addr, uint8_t reg, uint8_t val) {
  Wire.beginTransmission(addr);
  Wire.write(reg);
  Wire.write(val);
  return Wire.endTransmission() == 0;
}

bool i2c_read_reg(uint8_t addr, uint8_t reg, uint8_t* out) {
  Wire.beginTransmission(addr);
  Wire.write(reg);
  if (Wire.endTransmission(false) != 0) return false;
  if (Wire.requestFrom(addr, static_cast<uint8_t>(1)) != 1) return false;
  *out = Wire.read();
  return true;
}

bool i2c_update_reg(uint8_t addr, uint8_t reg, uint8_t mask, uint8_t value) {
  uint8_t cur = 0;
  if (!i2c_read_reg(addr, reg, &cur)) return false;
  const uint8_t next = static_cast<uint8_t>((cur & ~mask) | (value & mask));
  if (next == cur) return true;
  return i2c_write_reg(addr, reg, next);
}

// AXP2101 charge-current register: 25 mA steps up to 200 mA, then 100 mA steps.
uint8_t charge_current_reg(int milliamps) {
  if (milliamps <= 200) return static_cast<uint8_t>(milliamps / 25);
  return static_cast<uint8_t>(8 + (milliamps - 200) / 100);
}

// 3000 mAh pack: 600 mA is the usual 0.2C charge, well under the 1.5 A maximum.
// 4.2 V is the cell's full voltage. The board's own temperature sensor stays on,
// so charging pauses outside about 0-45 C. The chip also cuts current if it gets hot.
void configure_charger() {
  if (!g_axp_present) return;

  const uint8_t addr = board_pins::kAddrAxp2101;
  const int milliamps = options::charge_ma();
  bool ok = true;
  ok = i2c_update_reg(addr, 0x18, 0x0A, 0x0A) && ok;          // charger + fuel gauge on
  ok = i2c_update_reg(addr, 0x16, 0x07, 0x04) && ok;          // input limit 1500 mA
  ok = i2c_update_reg(addr, 0x62, 0x1F, charge_current_reg(milliamps)) && ok;
  ok = i2c_update_reg(addr, 0x63, 0x1F, 0x12) && ok;          // stop at 50 mA
  ok = i2c_update_reg(addr, 0x64, 0x07, 0x03) && ok;          // 4.2 V

  uint8_t ichg = 0;
  uint8_t vreg = 0;
  i2c_read_reg(addr, 0x62, &ichg);
  i2c_read_reg(addr, 0x64, &vreg);
  Serial.printf("[HW] Charger: %s, %d mA to 4.2 V, current reg 0x%02X, voltage reg 0x%02X\n",
                ok ? "ready" : "setup failed", milliamps, ichg, vreg);
}

}  // namespace

void init_i2c_and_peripherals() {
  Wire.begin(board_pins::kI2cSda, board_pins::kI2cScl, 400000);
  delay(20);

  Serial.println("[HW] Scanning I2C bus (SDA=8, SCL=7)...");
  for (uint8_t addr = 1; addr < 127; ++addr) {
    Wire.beginTransmission(addr);
    if (Wire.endTransmission() == 0) {
      Serial.printf("[HW]   Found I2C device at 0x%02X", addr);
      if (addr == board_pins::kAddrTca9554) {
        g_tca_present = true;
        Serial.print(" (TCA9554 IO Expander)");
      } else if (addr == board_pins::kAddrAxp2101) {
        g_axp_present = true;
        Serial.print(" (AXP2101 PMIC)");
      } else if (addr == board_pins::kAddrFt6336) {
        Serial.print(" (FT6336 Touch)");
      }
      Serial.println();
    }
  }

  configure_charger();

  // Release the level held through deep sleep
  gpio_hold_dis(static_cast<gpio_num_t>(board_pins::kLcdBl));
  // Configure backlight PWM on GPIO 6 (Arduino-ESP32 v3 LEDC API)
  ledcAttach(board_pins::kLcdBl, 5000, 8);
  set_backlight(0);
}

void reset_lcd_via_expander() {
  if (!g_tca_present) {
    Serial.println("[HW] TCA9554 not found, skipping expander LCD reset.");
    return;
  }

  uint8_t cfg = 0xFF;
  i2c_read_reg(board_pins::kAddrTca9554, kTcaRegConfig, &cfg);
  // Set EXIO1 (LCD_RST) as output (bit = 0)
  cfg &= static_cast<uint8_t>(~(1u << board_pins::kExioLcdRst));
  i2c_write_reg(board_pins::kAddrTca9554, kTcaRegConfig, cfg);

  uint8_t out = 0xFF;
  i2c_read_reg(board_pins::kAddrTca9554, kTcaRegOutput, &out);
  g_tca_out_cache = out;

  // Pulse LCD_RST low -> high
  g_tca_out_cache &= static_cast<uint8_t>(~(1u << board_pins::kExioLcdRst));
  i2c_write_reg(board_pins::kAddrTca9554, kTcaRegOutput, g_tca_out_cache);
  delay(25);

  g_tca_out_cache |= static_cast<uint8_t>(1u << board_pins::kExioLcdRst);
  i2c_write_reg(board_pins::kAddrTca9554, kTcaRegOutput, g_tca_out_cache);
  delay(120);
  Serial.println("[HW] LCD reset pulsed via TCA9554 EXIO1.");
}

void set_pa_enable(bool enabled) {
  if (!g_tca_present) return;

  uint8_t cfg = 0xFF;
  if (i2c_read_reg(board_pins::kAddrTca9554, kTcaRegConfig, &cfg)) {
    cfg &= static_cast<uint8_t>(~(1u << board_pins::kExioPaCtrl));
    i2c_write_reg(board_pins::kAddrTca9554, kTcaRegConfig, cfg);
  }

  if (enabled) {
    g_tca_out_cache |= static_cast<uint8_t>(1u << board_pins::kExioPaCtrl);
  } else {
    g_tca_out_cache &= static_cast<uint8_t>(~(1u << board_pins::kExioPaCtrl));
  }
  i2c_write_reg(board_pins::kAddrTca9554, kTcaRegOutput, g_tca_out_cache);
}

void set_backlight(uint8_t percent) {
  if (percent > 100) percent = 100;
  uint32_t duty = (static_cast<uint32_t>(percent) * 255u) / 100u;
  ledcWrite(board_pins::kLcdBl, duty);
}

void hold_backlight_off() {
  ledcDetach(board_pins::kLcdBl);
  pinMode(board_pins::kLcdBl, OUTPUT);
  digitalWrite(board_pins::kLcdBl, LOW);
  gpio_hold_en(static_cast<gpio_num_t>(board_pins::kLcdBl));
  gpio_deep_sleep_hold_en();
}

void set_charge_current_ma(int milliamps) {
  if (!g_axp_present) return;
  if (milliamps != 300 && milliamps != 600 && milliamps != 1000) milliamps = 600;
  i2c_update_reg(board_pins::kAddrAxp2101, 0x62, 0x1F, charge_current_reg(milliamps));
  uint8_t ichg = 0;
  i2c_read_reg(board_pins::kAddrAxp2101, 0x62, &ichg);
  Serial.printf("[HW] Charge current: %d mA, reg 0x%02X\n", milliamps, ichg);
}

PowerStatus read_power_status() {
  PowerStatus st;
  st.pmic_present = g_axp_present;
  if (!g_axp_present) return st;

  // AXP2101 status1 (0x00): bit 5 = VBUS good (USB connected), bit 3 = battery present
  uint8_t status1 = 0;
  if (i2c_read_reg(board_pins::kAddrAxp2101, 0x00, &status1)) {
    st.usb_connected = (status1 & (1u << 5)) != 0;
    st.battery_present = (status1 & (1u << 3)) != 0;
  }
  // AXP2101 status2 (0x01): bits 6:5 == 01 means charging
  uint8_t status2 = 0;
  if (i2c_read_reg(board_pins::kAddrAxp2101, 0x01, &status2)) {
    st.is_charging = ((status2 >> 5) & 0x03) == 0x01;
  }
  // AXP2101 battery percentage register (0xA4)
  uint8_t pct = 0;
  if (st.battery_present && i2c_read_reg(board_pins::kAddrAxp2101, 0xA4, &pct)) {
    if (pct <= 100) st.battery_percent = pct;
  }
  return st;
}

}  // namespace board_hw
