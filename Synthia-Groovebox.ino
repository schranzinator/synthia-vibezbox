// Synthia Groovebox firmware
// 5-track groovebox: synthesised drums + a sampler track that can pull a random CC0 sound from freesound.org
// over WiFi. 16-step sequencer with probability, ratchets, parameter locks, swing and polymeter,
// 8 patterns + song chain, 5 master effects, live performance mode.
// Board: CircuitMess Synthia (ESP32). Build with the CircuitMess Arduino package (board "Synthia").
#include <Arduino.h>
#include <Synthia.h>
#include <CircuitOS.h>
#include <Loop/LoopManager.h>
#include "src/Core/Engine.h"
#include "src/Core/Mem.h"
#include "src/Hal/AudioOut.h"
#include "src/Hal/Storage.h"
#include "src/Hal/SampleStore.h"
#include "src/Net/Freesound.h"
#include "src/Ui/Ui.h"

#define GB_BUILD "2026-12-22 sampler v13 (1 sample per fetch, stutter first)"

static gb::Engine* engine = nullptr;   // heap-allocated: holds three copies of the project

void setup(){
	Serial.begin(115200);
	Synthia.begin();                    // pins, LEDs, inputs, SPIFFS (see README if it stalls here)

	engine = new gb::Engine();
	engine->init();

	static gb::Project loaded;
	const bool haveProject = gb::storage::load(loaded);
	if(haveProject) engine->setProject(loaded);

	// restore the last downloaded sample (falls back to the built-in pluck)
	const bool haveSample = gb::samplestore::load(engine->sample());
	if(!haveSample) engine->useDefaultSample();
	gb::net::begin(engine);
	Serial.println("Groovebox build: " GB_BUILD);
	Serial.printf("PSRAM: %s (%u bytes free), sample capacity %.1f s\n", gb::mem::hasPsram() ? "yes" : "NO", (unsigned) ESP.getFreePsram(), (double) gb::sampleMaxSeconds());
	Serial.printf("Groovebox: project %s, sample \"%s\"\n", haveProject ? "restored" : "factory default", engine->sample().info.name);
	Serial.println("WiFi sampler setup: type  ssid <name> / pass <password> / key <freesound api key>  (newline terminated), then  net");

	if(!gb::AudioOut::begin(engine)){
		Serial.println("Groovebox: I2S init failed");
	}
	gb::ui.begin(engine, haveProject);
}

void loop(){
	LoopManager::loop();
	gb::net::serviceSerial();
}
