// Status / settings / login pages on http://<ip>/ (plain HTTP, LAN only).
#pragma once

#include <stdint.h>

void web_begin();
void web_handle();

// Milliseconds since the last web request. TLS work waits until the web
// server has been quiet for a moment, so closing browser connections have
// released their buffers (TLS needs ~26 KB of the ~33 KB free heap).
uint64_t web_idle_ms();
