#pragma once
#include <Arduino.h>
#include <string>
struct File {
	FILE* f = nullptr;
	explicit operator bool() const { return f != nullptr; }
	size_t read(uint8_t* b, size_t n){ return fread(b, 1, n, f); }
	size_t write(const uint8_t* b, size_t n){ return fwrite(b, 1, n, f); }
	void close(){ if(f) fclose(f); f = nullptr; }
};
struct SPIFFSImpl {
	static std::string p(const char* x){ return std::string("/tmp/spiffs_sim") + x; }
	File open(const char* path, const char* mode){ File fl; fl.f = fopen(p(path).c_str(), std::string(mode) == "w" ? "wb" : "rb"); return fl; }
	bool remove(const char* path){ return ::remove(p(path).c_str()) == 0; }
	size_t totalBytes(){ return 1; } size_t usedBytes(){ return 0; }
	bool rename(const char* a, const char* b){ return ::rename(p(a).c_str(), p(b).c_str()) == 0; }
};
extern SPIFFSImpl SPIFFS;
