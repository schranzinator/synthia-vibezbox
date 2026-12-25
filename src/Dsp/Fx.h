// Master effects. Large buffers are heap-allocated in init() (not static) to keep .bss small on the ESP32.
#pragma once
#include <stdlib.h>
#include <string.h>
#include "Dsp.h"
#include "../Core/Mem.h"

namespace gb {
namespace dsp {

// ---- Drive: soft-clip saturation --------------------------------------------------------------
struct Drive {
	float gain = 1, level = 1;
	void set(uint8_t amount, uint8_t lvl){
		gain = 1.0f + u8(amount) * 11.0f;
		level = u8(lvl) * 2.0f / sqrtf(gain);
	}
	inline float process(float x){ return softClip(x * gain) * level * 1.6f; }
};

// ---- Bitcrusher: bit-depth + sample-rate reduction --------------------------------------------
struct Crusher {
	float hold = 0, levels = 32768.0f;
	int rate = 1, cnt = 0;
	void set(uint8_t bitsAmt, uint8_t rateAmt){
		float bits = 16.0f - u8(bitsAmt) * 12.5f;       // 16 .. 3.5 bits
		levels = exp2f(bits - 1.0f);
		rate = 1 + (int)(u8(rateAmt) * 11.0f);          // 1 .. 12x hold
	}
	inline float process(float x){
		if(cnt <= 0){ hold = floorf(x * levels + 0.5f) / levels; cnt = rate; }
		cnt--;
		return hold;
	}
};

// ---- Low-pass filter: fully open at 1.0 (bypassed), closes down to ~70 Hz ----------------------
struct DjFilter {
	SVF svf;
	float smoothPos = 1.0f;
	bool active = false;
	float q = 0.8f;

	// targetPos 0..1 (1 = open), res 0..255. Called once per block.
	void update(float targetPos, uint8_t res, float slew){
		smoothPos += (targetPos - smoothPos) * slew;
		q = 0.65f + u8(res) * 7.0f;
		if(smoothPos < 0.97f){
			float t = clampf(smoothPos / 0.97f, 0.0f, 1.0f);
			svf.set(expMap(t, 70.0f, 10500.0f), q);
			active = true;
		}else{
			if(active) svf.reset();
			active = false;
		}
	}
	inline float process(float x){
		if(!active) return x;
		svf.tick(x);
		return svf.lp;
	}
};

// ---- Tempo-synced delay with filtered, saturated feedback -------------------------------------
struct Delay {
	static constexpr int kMax = 18000;           // 0.75 s @ 24 kHz
	int16_t* buf = nullptr;
	int w = 0;
	float curDelay = 6000, targetDelay = 6000;
	float fb = 0.4f, tone = 0.5f;
	float lpState = 0;

	void init(){ if(!buf) buf = (int16_t*) mem::calloc0(kMax * sizeof(int16_t)); w = 0; lpState = 0; }
	void freeBuffer(){ free(buf); buf = nullptr; }
	void setTime(float samples){ targetDelay = clampf(samples, 64.0f, (float)(kMax - 4)); }
	void set(uint8_t feedback){ fb = 0.05f + u8(feedback) * 0.85f; }
	inline float process(float in){
		if(!buf) return 0;
		curDelay += (targetDelay - curDelay) * 0.0006f;       // slewing => tape-like pitch glide
		float rp = (float) w - curDelay;
		if(rp < 0) rp += kMax;
		int i0 = (int) rp; float fr = rp - i0;
		int i1 = i0 + 1; if(i1 >= kMax) i1 = 0;
		float d = (buf[i0] + (buf[i1] - buf[i0]) * fr) * (1.0f / 16384.0f);
		lpState += 0.45f * (d - lpState);                      // darken each repeat
		float wr = softClip(in + lpState * fb);
		buf[w] = (int16_t)(clampf(wr, -1.9f, 1.9f) * 16384.0f);
		if(++w >= kMax) w = 0;
		return d;
	}
};

// ---- Reverb: 4 damped combs + 3 allpasses (Schroeder/Freeverb-lite), mono ---------------------
struct Reverb {
	struct Comb {
		float* b = nullptr; int n = 0, i = 0; float store = 0;
		void init(int len){ n = len; b = (float*) mem::calloc0(len * sizeof(float)); }
		inline float process(float in, float fb, float damp){
			float o = b[i];
			store = flush(o * (1.0f - damp) + store * damp);
			b[i] = flush(in + store * fb);
			if(++i >= n) i = 0;
			return o;
		}
	};
	struct Allpass {
		float* b = nullptr; int n = 0, i = 0;
		void init(int len){ n = len; b = (float*) mem::calloc0(len * sizeof(float)); }
		inline float process(float in){
			float bo = b[i];
			float o = -in + bo;
			b[i] = flush(in + bo * 0.5f);
			if(++i >= n) i = 0;
			return o;
		}
	};
	Comb comb[4];
	Allpass ap[3];
	float fb = 0.85f, damp = 0.3f;

	void init(){
		const int cl[4] = { 607, 646, 695, 738 };
		const int al[3] = { 303, 240, 185 };
		for(int k = 0; k < 4; k++) if(!comb[k].b) comb[k].init(cl[k]);
		for(int k = 0; k < 3; k++) if(!ap[k].b) ap[k].init(al[k]);
	}
	bool ok() const { for(int k = 0; k < 4; k++) if(!comb[k].b) return false; for(int k = 0; k < 3; k++) if(!ap[k].b) return false; return true; }
	void freeBuffers(){
		for(int k = 0; k < 4; k++){ free(comb[k].b); comb[k].b = nullptr; comb[k].store = 0; }
		for(int k = 0; k < 3; k++){ free(ap[k].b); ap[k].b = nullptr; }
	}
	void set(uint8_t size, uint8_t dampAmt){
		fb = 0.70f + u8(size) * 0.26f;
		damp = 0.08f + u8(dampAmt) * 0.62f;
	}
	inline float process(float in){
		if(!comb[0].b || !comb[1].b || !comb[2].b || !comb[3].b || !ap[0].b || !ap[1].b || !ap[2].b) return 0;
		float x = in * 0.12f;
		float s = 0;
		for(int k = 0; k < 4; k++) s += comb[k].process(x, fb, damp);
		for(int k = 0; k < 3; k++) s = ap[k].process(s);
		return s;
	}
};

// ---- Stutter / beat repeat: freezes the last slice of audio and loops it ----------------------
struct Stutter {
	static constexpr int kN = 12000;             // 0.5 s capture
	int16_t* buf = nullptr;
	int w = 0, len = 3000, start = 0, rpos = 0;
	bool engaged = false;
	float xf = 0;                                 // 0 = live, 1 = stutter

	void init(){ if(!buf) buf = (int16_t*) mem::calloc0(kN * sizeof(int16_t)); w = 0; xf = 0; engaged = false; }
	void freeBuffer(){ engaged = false; xf = 0; free(buf); buf = nullptr; }
	void engage(int lenSamples){
		if(!buf) return;
		len = lenSamples < 256 ? 256 : (lenSamples > kN - 512 ? kN - 512 : lenSamples);
		start = w - len; if(start < 0) start += kN;
		rpos = 0;
		engaged = true;
	}
	void release(){ engaged = false; }
	inline float process(float x){
		if(!buf) return x;
		if(!engaged && xf <= 0.0f){
			buf[w] = (int16_t)(clampf(x, -1.9f, 1.9f) * 16384.0f);
			if(++w >= kN) w = 0;
			return x;
		}
		xf += ((engaged ? 1.0f : 0.0f) - xf) * 0.02f;
		if(!engaged && xf < 0.002f) xf = 0.0f;
		int idx = start + rpos; if(idx >= kN) idx -= kN;
		float y = buf[idx] * (1.0f / 16384.0f);
		float win = 1.0f;
		if(rpos < 32) win = rpos / 32.0f;
		else if(rpos > len - 32) win = (len - rpos) / 32.0f;
		if(++rpos >= len) rpos = 0;
		return x * (1.0f - xf) + y * win * xf;
	}
};

// ---- Master limiter -----------------------------------------------------------------------------
struct Limiter {
	float env = 0, gain = 1, thr = 0.85f;
	inline float process(float x){
		float a = fabsf(x);
		env = a > env ? a : env * 0.9995f;
		float target = env > thr ? thr / env : 1.0f;
		gain += (target - gain) * (target < gain ? 0.2f : 0.002f);
		return softClip(x * gain);
	}
};

} // namespace dsp
} // namespace gb
