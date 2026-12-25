#pragma once
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <math.h>
typedef unsigned int uint;
extern uint32_t g_millis;
inline uint32_t millis(){ return g_millis; }
inline void delay(uint32_t ms){ g_millis += ms; }
inline long map(long x, long a, long b, long c, long d){ return (x - a) * (d - c) / (b - a) + c; }
#ifndef GB_ESP_STUBS
struct SerialStub { int printf(const char*, ...) __attribute__((format(printf, 2, 3))) { return 0; } int println(const char*){ return 0; } };
extern SerialStub Serial;
struct EspStub { uint32_t getFreeHeap(){ return 1; } uint32_t getMaxAllocHeap(){ return 1; } uint32_t getFreePsram(){ return 1; } };
extern EspStub ESP;
#endif
