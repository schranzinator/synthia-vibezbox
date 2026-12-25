#pragma once
#include "Arduino.h"
struct WiFiClient { bool connected(){ return false; } void stop(){} };
struct WiFiClientSecure : WiFiClient { void setCACert(const char*){} bool connect(const char*, uint16_t){ return true; } };
