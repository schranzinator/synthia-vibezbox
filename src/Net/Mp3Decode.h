// Streaming MP3 -> mono 24 kHz int16 converter (minimp3 + box-filter resampler).
// Feed it the compressed bytes in chunks of any size; it writes straight into the sample buffer.
#pragma once
#include <stdint.h>
#include <stddef.h>

namespace gb {
namespace net {

class Mp3ToSample {
public:
	// |out| may be null: allocate the decoder first (its blocks are the awkward ones), then call setOutput().
	Mp3ToSample(uint8_t* out, uint32_t capacity);
	void setOutput(uint8_t* o, uint32_t capacity){ out = o; cap = capacity; outLen = 0; }
	~Mp3ToSample();
	bool ok() const { return dec != nullptr && inBuf != nullptr && pcm != nullptr && scratch != nullptr; }

	// Returns false once the output buffer is full (stop sending data).
	bool feed(const uint8_t* data, size_t n);
	void finish();                          // decode whatever is left at end of stream

	uint32_t length() const { return outLen; }
	bool full() const { return outLen >= cap; }
	int sourceRate() const { return srcHz; }
	int frames() const { return nFrames; }

private:
	void* dec;
	void* scratch;
	uint8_t* inBuf;
	int16_t* pcm;
	size_t have = 0;
	uint8_t* out;
	uint32_t cap, outLen = 0;
	int srcHz = 0, nFrames = 0;
	float phase = 0, step = 1, acc = 0; int accN = 0;

	void drain(bool atEnd);
	void emit(const int16_t* samples, int perChannel, int channels, int hz);
};

} // namespace net
} // namespace gb
