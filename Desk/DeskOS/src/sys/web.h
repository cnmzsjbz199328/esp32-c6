// Phone management page + JSON API on port 80 (esp_http_server task).
// See Desk/docs/01_ARCHITECTURE.md for the endpoint list.
#pragma once

namespace sys {

void webBegin();
bool webRunning();  // the HTTP server started (false in safe mode or if httpd_start failed)
extern const char *kFirmwareVersion;

}  // namespace sys
