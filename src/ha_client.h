#pragma once

#include "ha_protocol.h"

// Optional: reads and controls the TV box through Home Assistant.
namespace ha_client {

bool configured();                       // address, token and player are set
bool has_key(knob::ha::BoxKey key);      // this box supports the key
knob::ha::BoxState fetch_state();
bool send_key(knob::ha::BoxKey key);
std::string picture_url(const std::string& picture);

}  // namespace ha_client
