// Small DSP toolbox: oscillator table, noise, filters, helpers. Float math (ESP32 has an FPU).
#pragma once
#include <math.h>
#include <stdint.h>
#include "../Core/Types.h"

namespace gb {
namespace dsp {

constexpr float kSR    = (float) kSampleRate;
constexpr float kPi    = 3.14159265358979f;
constexpr float kTwoPi = 6.28318530717959f;

inline float u8(uint8_t v){ return (float) v * (1.0f / 255.0f); }
inline float clampf(float x, float lo, float hi){ return x < lo ? lo : (x > hi ? hi : x); }
inline float lerpf(float a, float b, float t){ return a + (b - a) * t; }
inline float ratioFromSemitones(float st){ return exp2f(st * (1.0f / 12.0f)); }
inline float midiToHz(float m){ return 440.0f * exp2f((m - 69.0f) * (1.0f / 12.0f)); }
// time constant (seconds) -> per-sample decay multiplier
inline float decayCoef(float seconds){ return expf(-1.0f / (seconds * kSR)); }
// exponential map 0..1 -> [lo, hi]
inline float expMap(float t, float lo, float hi){ return lo * powf(hi / lo, t); }

// Cheap rational tanh approximation (soft clipper)
inline float softClip(float x){
	if(x > 3.0f) return 1.0f;
	if(x < -3.0f) return -1.0f;
	float x2 = x * x;
	return x * (27.0f + x2) / (27.0f + 9.0f * x2);
}

// Flush denormals to zero in feedback paths
inline float flush(float x){ return (x > -1e-15f && x < 1e-15f) ? 0.0f : x; }

struct Noise {
	uint32_t s = 0x1234567u;
	inline float next(){
		s ^= s << 13; s ^= s >> 17; s ^= s << 5;
		return (float)(int32_t) s * (1.0f / 2147483648.0f);
	}
};

// 1024-point sine table with linear interpolation. phase in [0,1)
struct SineTable {
	float t[1025];
	SineTable(){ for(int i = 0; i <= 1024; i++) t[i] = sinf(kTwoPi * i / 1024.0f); }
};
inline const SineTable& sineTable(){ static SineTable tab; return tab; }
inline float fastSin(float phase){
	const SineTable& tab = sineTable();
	float p = phase * 1024.0f;
	int i = (int) p;
	float f = p - i;
	i &= 1023;
	return tab.t[i] + (tab.t[i + 1] - tab.t[i]) * f;
}

// polyBLEP residual for band-limited saw/square edges
inline float polyBlep(float t, float dt){
	if(t < dt){ t /= dt; return t + t - t * t - 1.0f; }
	if(t > 1.0f - dt){ t = (t - 1.0f) / dt; return t * t + t + t + 1.0f; }
	return 0.0f;
}

// Zero-delay-feedback state variable filter (TPT). Stable under fast modulation.
struct SVF {
	float ic1 = 0, ic2 = 0;
	float a1 = 0, a2 = 0, a3 = 0, k = 1;
	float lp = 0, bp = 0, hp = 0;

	void set(float fc, float q){ // q: 0.5 (damped) .. ~20 (screaming)
		fc = clampf(fc, 20.0f, kSR * 0.45f);
		float g = tanf(kPi * fc / kSR);
		k = 1.0f / q;
		a1 = 1.0f / (1.0f + g * (g + k));
		a2 = g * a1;
		a3 = g * a2;
	}
	inline void tick(float x){
		float v3 = x - ic2;
		float v1 = a1 * ic1 + a2 * v3;
		float v2 = ic2 + a2 * ic1 + a3 * v3;
		ic1 = flush(2.0f * v1 - ic1);
		ic2 = flush(2.0f * v2 - ic2);
		lp = v2; bp = v1; hp = x - k * v1 - v2;
	}
	void reset(){ ic1 = ic2 = lp = bp = hp = 0; }
};

struct OnePole {
	float z = 0;
	inline float lp(float x, float a){ z += a * (x - z); return z; } // a: 0..1
};

} // namespace dsp
} // namespace gb
