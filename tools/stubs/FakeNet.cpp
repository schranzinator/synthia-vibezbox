// Stand-in for src/Net/Freesound.cpp so the UI can be simulated on a PC.
#include "../../src/Net/Freesound.h"
#include <Arduino.h>
namespace gb { namespace net {
static State gSt = ST_IDLE; static Err gEr = ERR_NONE; static float gPr = 0; int fakeFetches = 0; int fakeLastTag = -1; uint32_t startedAt = 0; bool fakeFail = false;
void begin(Engine*){}
bool fetch(int tag){ if(gSt == ST_CONNECTING || gSt == ST_SEARCHING || gSt == ST_DOWNLOADING) return false; fakeFetches++; fakeLastTag = tag; gSt = ST_CONNECTING; startedAt = millis(); return true; }
State state(){ uint32_t t = millis() - startedAt;
	if(gSt == ST_CONNECTING || gSt == ST_SEARCHING || gSt == ST_DOWNLOADING){
		if(t < 300) gSt = ST_CONNECTING; else if(t < 600) gSt = ST_SEARCHING; else if(t < 1500){ gSt = ST_DOWNLOADING; gPr = (t - 600) / 900.0f; }
		else if(fakeFail){ gSt = ST_ERROR; gEr = ERR_WIFI; } else { gSt = ST_DONE; gEr = ERR_NONE; }
	}
	return gSt; }
Err error(){ return gEr; }
float progress(){ return gPr; }
const char* errorLabel(Err){ return "WIFI"; }
void serviceSerial(){}
void poll(){}
bool sampleNeedsSave(){ return false; }
void sampleSaved(){}
void setStatusCallback(void (*)()){}
}}
