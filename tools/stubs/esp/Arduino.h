#pragma once
#define GB_ESP_STUBS
// compile-check stub with String/Serial/Stream (mirrors the arduino-esp32 API subset used)
#include "../Arduino.h"
#include <string>
#include <algorithm>
class String { public: std::string s;
 String(){} String(const char* c) : s(c) {} String(char c) : s(1, c) {} String(const std::string& x) : s(x) {}
 size_t length() const { return s.size(); } const char* c_str() const { return s.c_str(); }
 String& operator+=(char c){ s += c; return *this; } String& operator+=(const String& o){ s += o.s; return *this; }
 String operator+(const String& o) const { return String(s + o.s); } String operator+(const char* o) const { return String(s + o); }
 int indexOf(char c) const { auto p = s.find(c); return p == std::string::npos ? -1 : (int) p; }
 String substring(int a) const { return String(s.substr(a)); } String substring(int a, int b) const { return String(s.substr(a, b - a)); }
 void toLowerCase(){ for(auto& c : s) c = tolower(c); } bool operator==(const char* o) const { return s == o; } };
inline String operator+(const char* a, const String& b){ return String(std::string(a) + b.s); }
class Print { public: virtual ~Print(){} virtual size_t write(uint8_t) = 0; virtual size_t write(const uint8_t* b, size_t n){ size_t k = 0; while(n--) k += write(*b++); return k; }
  size_t printf(const char*, ...) __attribute__((format(printf, 2, 3))) { return 0; } size_t println(const char*){ return 0; } };
class Stream : public Print { public: virtual int available() = 0; virtual int read() = 0; virtual int peek() = 0; virtual void flush() = 0; };
struct SerialImpl : Stream { size_t write(uint8_t) override { return 1; } int available() override { return 0; } int read() override { return -1; } int peek() override { return -1; } void flush() override {} void begin(int){} };
extern SerialImpl Serial;
struct EspImpl { uint32_t getFreePsram(){ return 4194252; } uint32_t getFreeHeap(){ return 1; } uint32_t getMaxAllocHeap(){ return 1; } void restart(){} }; extern EspImpl ESP;
#define pdPASS 1
typedef void* TaskHandle_t;
inline int xTaskCreatePinnedToCore(void(*)(void*), const char*, uint32_t, void*, int, TaskHandle_t*, int){ return 1; }
inline void vTaskDelete(void*){}
