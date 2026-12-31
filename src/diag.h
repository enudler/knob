#pragma once

#include <string>

// Read-only troubleshooting page at http://knob.local/status, user "knob".
// Compiled in only when src/secrets.h sets KNOB_OTA_PASSWORD.
// Put no tokens, passwords or URLs in here.
namespace diag {

void note(const char* key, const std::string& value);  // latest value per key, any task
void tick();                                           // call from the UI loop

}  // namespace diag
