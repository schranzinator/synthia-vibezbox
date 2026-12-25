#pragma once
#include "Arduino.h"
#include "WiFiClientSecure.h"
enum followRedirects_t { HTTPC_DISABLE_FOLLOW_REDIRECTS, HTTPC_STRICT_FOLLOW_REDIRECTS, HTTPC_FORCE_FOLLOW_REDIRECTS };
struct HTTPClient { void setTimeout(uint16_t){} void setFollowRedirects(followRedirects_t){} bool begin(WiFiClient&, const String&){ return true; } void setReuse(bool){}
  void addHeader(const String&, const String&){} int GET(){ return 200; } int getSize(){ return -1; } String getString(){ return String(); } int writeToStream(Stream*){ return 0; } void end(){} };
