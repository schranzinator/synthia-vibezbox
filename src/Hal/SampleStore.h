// Persists the current sampler sample (raw 16-bit mono @24 kHz + attribution) to SPIFFS so it survives a reboot.
#pragma once
#include "../Dsp/Sampler.h"

namespace gb {
namespace samplestore {

bool load(SampleBank& bank);          // false if missing/corrupt; bank untouched on failure
bool save(const SampleBank& bank);

} // namespace samplestore
} // namespace gb
