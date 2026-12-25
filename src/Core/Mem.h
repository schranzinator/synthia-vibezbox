// Big buffers (samples, delay/reverb/stutter memory, the MP3 decoder) live in PSRAM when the board has it
// (Synthia has 4 MB). That leaves the small internal heap free for WiFi/TLS and stops it from fragmenting.
// Without PSRAM everything falls back to the normal heap, and the download code frees buffers temporarily.
#pragma once
#include <stdlib.h>
#include <string.h>
#ifdef ARDUINO
#include <Arduino.h>
#include <esp_heap_caps.h>
#endif

namespace gb {
namespace mem {

#ifdef ARDUINO
inline bool hasPsram(){
	static int v = -1;
	// heap_caps_get_free_size exists in old ESP-IDF 3.x too (get_total_size does not)
	if(v < 0) v = heap_caps_get_free_size(MALLOC_CAP_SPIRAM) > 0 ? 1 : 0;
	return v == 1;
}
inline void* alloc(size_t n){
	void* p = nullptr;
	if(hasPsram()) p = heap_caps_malloc(n, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
	return p ? p : malloc(n);
}
// Fast memory for hot scratch data (decoder state): internal RAM first, PSRAM if that is full.
inline void* allocFast(size_t n){
	void* p = heap_caps_malloc(n, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
	return p ? p : alloc(n);
}
inline size_t largestBlock(){
	return hasPsram() ? heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM) : heap_caps_get_largest_free_block(MALLOC_CAP_8BIT);
}
#else
// host builds: plain malloc; tests can pretend PSRAM exists to exercise that code path
inline bool& fakePsram(){ static bool v = false; return v; }
inline bool hasPsram(){ return fakePsram(); }
inline void* alloc(size_t n){ return malloc(n); }
inline void* allocFast(size_t n){ return malloc(n); }
inline size_t largestBlock(){ return (size_t) 64 * 1024 * 1024; }
#endif

inline void* calloc0Fast(size_t n){
	void* p = allocFast(n);
	if(p) memset(p, 0, n);
	return p;
}

inline void* calloc0(size_t n){
	void* p = alloc(n);
	if(p) memset(p, 0, n);
	return p;
}

} // namespace mem
} // namespace gb
