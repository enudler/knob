#pragma once

#include <string>

namespace knob {

// Rough minutes until full for a 3000 mAh pack. -1 if it cannot be estimated,
// 0 if the battery is already full. Above 85% the estimate allows for the
// slower finish, when charge current tapers.
int charge_minutes_left(int percent, int charge_ma);

// "45 min", "2 h", or "2 h 10 min". Empty if minutes is negative.
std::string format_charge_eta(int minutes);

}  // namespace knob
