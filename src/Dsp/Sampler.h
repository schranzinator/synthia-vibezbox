// Sample playback voice + sample memory. The 5th track plays one short sample (default: a synthesised
// pluck; optionally a random CC0 sound fetched from freesound.org, see src/Net).
//
//   SMPL: TUN = fine tune (+-12 st)   DEC = decay (255 = play whole sample)
//         TON = low-pass cutoff (255 = open)   MOD = start offset (0..70 % of the sample)
//         step lock = start offset (slice/chop different parts of the sample per step)
#pragma once
#include <stdlib.h>
#include <string.h>
#include "Dsp.h"
#include "Voices.h"
#include "MuLaw.h"
#include "../Core/Mem.h"

namespace gb {

constexpr uint32_t kSampleMaxSamples = 72000;   // 3 s @ 24 kHz stored as 8-bit mu-law = 72 KB. Lower it if heap gets tight.
constexpr uint32_t kSampleMaxSamplesPsram = 144000;   // 6 s = 144 KB when the board has PSRAM (Synthia: 4 MB)
inline uint32_t sampleCapacity(){ return mem::hasPsram() ? kSampleMaxSamplesPsram : kSampleMaxSamples; }
inline float    sampleMaxSeconds(){ return (float) sampleCapacity() / (float) kSampleRate; }

struct SampleInfo {
	uint32_t id;
	char name[48];
	char user[32];
	char license[40];
	SampleInfo(){ clear(); }
	void clear(){ memset(this, 0, sizeof(*this)); }
};

struct SampleBank {
	uint8_t* data = nullptr;         // 8-bit mu-law, mono, 24 kHz
	uint32_t cap = 0;
	volatile uint32_t len = 0;
	SampleInfo info;
	bool alloc(uint32_t n){
		data = (uint8_t*) mem::alloc(n);
		if(data) memset(data, 0xFF, n);   // 0xFF = digital silence in mu-law
		cap = data ? n : 0;
		len = 0;
		return data != nullptr;
	}
};

// Synthesised plucked-saw one-shot so the track works before/without any download.
inline uint32_t makeDefaultSample(uint8_t* out, uint32_t cap){
	uint32_t n = (uint32_t)(0.55f * kSampleRate);
	if(n > cap) n = cap;
	float ph = 0, lp = 0;
	const float f = 110.0f / kSampleRate;
	for(uint32_t i = 0; i < n; i++){
		float t = (float) i / kSampleRate;
		ph += f; if(ph >= 1.0f) ph -= 1.0f;
		float saw = 2.0f * ph - 1.0f;
		float a = 0.25f + 0.55f * expf(-t * 9.0f);          // brightness decays like a pluck
		lp += a * (saw - lp);
		float env = expf(-t * 4.5f) * (i < 48 ? i / 48.0f : 1.0f);
		out[i] = mulawEncode((int16_t)(lp * env * 26000.0f));
	}
	return n;
}

// Clean up a freshly decoded sample (in place, mu-law): remove DC, trim leading silence, normalise, fade the tail.
inline uint32_t finishSample(uint8_t* d, uint32_t len){
	if(len < 16) return len;
	const int16_t* tbl = mulawTable();
	double sum = 0;
	for(uint32_t i = 0; i < len; i++) sum += tbl[d[i]];
	const int dc = (int)(sum / len);
	int peak = 1;
	for(uint32_t i = 0; i < len; i++){ int a = tbl[d[i]] - dc; if(a < 0) a = -a; if(a > peak) peak = a; }
	// trim leading silence (< 3 % of peak), keep 8 samples of pre-roll
	const int thr = peak * 3 / 100;
	uint32_t first = 0;
	while(first < len){ int a = tbl[d[first]] - dc; if(a < 0) a = -a; if(a > thr) break; first++; }
	first = first > 8 ? first - 8 : 0;
	// normalise to ~0.9 FS, but never boost near-silence by more than 12x
	float g = 29000.0f / (float) peak;
	if(g > 12.0f) g = 12.0f;
	const uint32_t n = len - first;
	const uint32_t fade = n < 128 ? n : 96;
	for(uint32_t i = 0; i < n; i++){
		float v = (float)(tbl[d[first + i]] - dc) * g;
		if(i + fade >= n) v *= (float)(n - 1 - i) / (float) fade;   // tail fade avoids a click
		d[i] = mulawEncode((int16_t)(v > 32767.0f ? 32767.0f : (v < -32768.0f ? -32768.0f : v)));
	}
	return n;
}

namespace dsp {

struct Sampler {
	const SampleBank* bank = nullptr;
	float pos = 0, rate = 1, amp = 0, ampCoef = 1, vel = 0;
	uint32_t age = 0;
	SVF lp;
	bool lpOn = false, active = false;

	void stop(){ active = false; }

	// semis: pitch offset in semitones (step note); lockStart < 0 => use the MOD parameter
	void trigger(const SampleBank& b, float v, float semis, const VoiceParams& p, int lockStart){
		bank = &b;
		if(!b.data || b.len < 8){ active = false; return; }
		const float tuneSt = ((float) p.tune - 128.0f) * (12.0f / 128.0f);
		rate = ratioFromSemitones(semis + tuneSt);
		const float startFrac = lockStart >= 0 ? u8((uint8_t) lockStart) : u8(p.mod);
		pos = startFrac * 0.7f * (float) b.len;
		amp = 1.0f; vel = v; age = 0;
		ampCoef = p.decay >= 250 ? 1.0f : decayCoef(expMap(u8(p.decay), 0.03f, 2.5f));
		lpOn = p.tone < 250;
		if(lpOn){ lp.set(expMap(u8(p.tone), 150.0f, 10500.0f), 0.9f); lp.reset(); }
		active = true;
	}

	inline float process(){
		if(!active) return 0.0f;
		const uint32_t len = bank->len;
		const uint8_t* d = bank->data;
		const int16_t* tbl = mulawTable();
		if(!d || pos >= (float)(len - 1)){ active = false; return 0.0f; }
		const int i = (int) pos;
		const float f = pos - (float) i;
		const float a0 = (float) tbl[d[i]], a1 = (float) tbl[d[i + 1]];
		float s = (a0 + (a1 - a0) * f) * (1.0f / 32768.0f);
		pos += rate;
		float g = amp;
		if(age < 24) g *= (float) age / 24.0f;                 // click-free attack
		age++;
		amp *= ampCoef;
		if(amp < 0.0005f) active = false;
		if(lpOn){ lp.tick(s); s = lp.lp; }
		return s * g * (0.55f + 0.45f * vel);
	}
};

} // namespace dsp
} // namespace gb
