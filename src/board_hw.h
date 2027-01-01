#pragma once

#include <cstdint>

namespace board_hw {

struct PowerStatus {
  bool pmic_present = false;
  bool usb_connected = true;
  bool battery_present = false;
  bool is_charging = false;
  int battery_percent = -1;  // -1 if USB-only / no battery
};

void init_i2c_and_peripherals();
void reset_lcd_via_expander();
void set_pa_enable(bool enabled);
void set_backlight(uint8_t percent);
// Keeps the backlight off through deep sleep (a floating pin could light it).
void hold_backlight_off();
PowerStatus read_power_status();
// Sets the battery charge current. Safe choices are 300, 600 and 1000 mA.
void set_charge_current_ma(int milliamps);

}  // namespace board_hw
