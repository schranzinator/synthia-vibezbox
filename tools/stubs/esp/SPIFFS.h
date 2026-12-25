#pragma once
#include "Arduino.h"
struct File { explicit operator bool() const { return true; } size_t read(uint8_t*, size_t){ return 0; } int read(){ return -1; } size_t write(const uint8_t*, size_t n){ return n; } void close(){} };
struct SPIFFSImpl { File open(const char*, const char* = "r"){ return File(); } bool remove(const char*){ return true; } bool rename(const char*, const char*){ return true; } size_t totalBytes(){ return 1; } size_t usedBytes(){ return 0; } };
extern SPIFFSImpl SPIFFS;
