#pragma once
#include "Arduino.h"
enum { WL_CONNECTED = 3 }; enum { WIFI_OFF = 0, WIFI_STA = 1 };
struct WiFiImpl { void mode(int){} void persistent(bool){} bool setSleep(bool){ return true; } void setAutoReconnect(bool){}
  void begin(const char*, const char*){} void begin(const char*, const char*, int32_t, const uint8_t*, bool = true){}
  int status(){ return WL_CONNECTED; } void disconnect(bool = false){} int32_t channel(){ return 6; } uint8_t* BSSID(){ static uint8_t b[6]; return b; } };
extern WiFiImpl WiFi;
