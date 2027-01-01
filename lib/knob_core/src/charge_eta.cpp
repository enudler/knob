#include "charge_eta.h"

namespace knob {

int charge_minutes_left(int percent, int charge_ma) {
  constexpr int kCapacityMah = 3000;
  if (percent < 0 || percent > 100 || charge_ma <= 0) return -1;
  if (percent >= 100) return 0;
  int minutes = (kCapacityMah * (100 - percent) * 60 + charge_ma * 50) / (charge_ma * 100);
  if (percent >= 85) minutes = (minutes * 3 + 1) / 2;
  return minutes < 1 ? 1 : minutes;
}

std::string format_charge_eta(int minutes) {
  if (minutes < 0) return {};
  if (minutes == 0) return "full";
  const int hours = minutes / 60;
  const int mins = minutes % 60;
  if (hours == 0) return std::to_string(mins) + " min";
  if (mins == 0) return std::to_string(hours) + " h";
  return std::to_string(hours) + " h " + std::to_string(mins) + " min";
}

}  // namespace knob
