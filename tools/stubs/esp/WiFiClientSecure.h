#pragma once
#include "Arduino.h"
struct WiFiClient { bool connected(){ return false; } void stop(){} };
struct WiFiClientSecure : WiFiClient { void setInsecure(){} void setCACert(const char*){} bool connect(const char*, uint16_t){ return true; } int lastError(char* b, const size_t){ b[0] = 0; return 0; } };
