// ESP32 I2S output. Runs the engine on core 0 so UI/LED work on core 1 can never cause dropouts.
#pragma once
#include "../Core/Engine.h"

namespace gb {

class AudioOut {
public:
	// Installs the I2S driver and starts the audio task. Returns false if the driver could not be installed.
	static bool begin(Engine* engine);
};

} // namespace gb
