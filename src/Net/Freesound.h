// Fetches a random short CC0 sound from freesound.org over WiFi and loads it into the sampler track.
//
// Setup (once, over the serial monitor @115200, line ending = newline):
//     ssid <network name>
//     pass <password>
//     key  <freesound API key>      (get one at https://freesound.org/apiv2/apply)
//   other commands: net (show status), wipe (forget credentials), fetch (start a download)
//
// Flow: C_HOLD (engine muted) -> WiFi (direct reconnect) -> search only when the cached candidate list for the tag is
// used up (15 candidates in one request) -> download ONE 64 kbit/s MP3 preview into RAM -> WiFi off -> decode with
// minimp3 -> release hold. The flash write happens later, when idle. Everything runs in its own task, the UI only polls state().
#pragma once
#include <stdint.h>
#include "../Core/Engine.h"

namespace gb {
namespace net {

enum State : uint8_t { ST_IDLE = 0, ST_CONNECTING, ST_SEARCHING, ST_DOWNLOADING, ST_DONE, ST_ERROR };
enum Err : uint8_t {
	ERR_NONE = 0, ERR_NO_WIFI_CFG, ERR_NO_KEY, ERR_WIFI, ERR_SEARCH, ERR_NO_RESULTS,
	ERR_DOWNLOAD, ERR_DECODE, ERR_MEMORY, ERR_BUSY
};

void begin(Engine* engine);            // loads credentials from SPIFFS
bool fetch(int tagIndex);              // start a download; false only if one is already running
void poll();                           // call regularly from the UI thread (creates the task once the engine is muted)
State state();
Err   error();
float progress();                      // 0..1 while downloading
const char* errorLabel(Err e);         // <= 4 chars, for the LED display
bool sampleNeedsSave();                // a new sample is in RAM but not in flash yet
void sampleSaved();                    // call after samplestore::save() succeeded
void setStatusCallback(void (*cb)());   // called by the serial command "status"
void serviceSerial();                  // call from loop(): handles the serial commands above

} // namespace net
} // namespace gb
