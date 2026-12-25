// Fully synthesised voices: no sample storage needed. Each voice maps the generic
// LVL/TUN/DEC/TON/MOD parameters (0..255) onto engine-specific meanings:
//
//   KICK : TUN = base pitch      DEC = body length   TON = pitch-sweep depth   MOD = click amount
//   SNARE: TUN = body pitch      DEC = noise length  TON = noise brightness    MOD = noise/body balance
//   HAT  : TUN = metal pitch     DEC = length        TON = high-pass freq      MOD = noise/metal balance
//   CLAP : TUN = filter shift    DEC = tail length   TON = filter frequency    MOD = burst spread
//   (sample track: see Sampler.h)
#pragma once
#include "Dsp.h"

namespace gb {
namespace dsp {

struct VoiceParams {
	uint8_t tune, decay, tone, mod;
};

// ---------------------------------------------------------------------------------------------
struct Kick {
	float phase = 0, amp = 0, pEnv = 0, base = 50, sweep = 4, click = 0, clickEnv = 0;
	float ampCoef = 0.999f, pCoef = 0.99f, clickCoef = 0.9f;
	Noise noise;
	bool active = false;

	void trigger(float vel, float pitchRatio, const VoiceParams& p){
		float tuneSt = ((float) p.tune - 128.0f) * (12.0f / 128.0f);
		base   = 50.0f * ratioFromSemitones(tuneSt) * pitchRatio;
		sweep  = 1.0f + 7.0f * u8(p.tone);
		pEnv   = 1.0f;
		pCoef  = decayCoef(0.018f + 0.012f * u8(p.tone));
		ampCoef = decayCoef(0.06f + 0.30f * u8(p.decay) * u8(p.decay) + 0.04f * u8(p.decay));
		click  = 0.6f * u8(p.mod);
		clickEnv = 1.0f;
		clickCoef = decayCoef(0.0015f);
		amp = vel;
		phase = 0;
		active = true;
	}
	inline float process(){
		if(!active) return 0.0f;
		float f = base * (1.0f + sweep * pEnv);
		phase += f * (1.0f / kSR);
		if(phase >= 1.0f) phase -= 1.0f;
		float s = fastSin(phase) * amp;
		s += noise.next() * click * clickEnv * 0.5f;
		pEnv *= pCoef; amp *= ampCoef; clickEnv *= clickCoef;
		if(amp < 0.0004f){ active = false; amp = 0; }
		return softClip(s * 1.5f);
	}
};

// ---------------------------------------------------------------------------------------------
struct Snare {
	float phase1 = 0, phase2 = 0, body = 0, nEnv = 0, f1 = 180, pEnv = 0, vel = 0;
	float bodyCoef = 0.99f, nCoef = 0.999f, pCoef = 0.99f, noiseGain = 0.7f, bodyGain = 0.6f;
	SVF filt;
	Noise noise;
	bool active = false;

	void trigger(float v, float pitchRatio, const VoiceParams& p){
		float tuneSt = ((float) p.tune - 128.0f) * (12.0f / 128.0f);
		f1 = 185.0f * ratioFromSemitones(tuneSt) * pitchRatio;
		vel = v;
		body = 1.0f; nEnv = 1.0f; pEnv = 1.0f;
		bodyCoef = decayCoef(0.045f + 0.03f * u8(p.decay));
		nCoef = decayCoef(0.04f + 0.22f * u8(p.decay));
		pCoef = decayCoef(0.012f);
		float m = u8(p.mod);
		noiseGain = 0.45f + 0.55f * m;
		bodyGain = 0.9f - 0.55f * m;
		filt.set(expMap(u8(p.tone), 1200.0f, 6500.0f), 1.2f);
		filt.reset();
		phase1 = phase2 = 0;
		active = true;
	}
	inline float process(){
		if(!active) return 0.0f;
		float f = f1 * (1.0f + 0.6f * pEnv);
		phase1 += f * (1.0f / kSR); if(phase1 >= 1.0f) phase1 -= 1.0f;
		phase2 += f * 1.72f * (1.0f / kSR); if(phase2 >= 1.0f) phase2 -= 1.0f;
		float tone = (fastSin(phase1) + 0.45f * fastSin(phase2)) * body * bodyGain;
		filt.tick(noise.next());
		float n = (filt.hp * 0.7f + filt.bp * 0.5f) * nEnv * noiseGain;
		body *= bodyCoef; nEnv *= nCoef; pEnv *= pCoef;
		if(nEnv < 0.0004f && body < 0.0004f) active = false;
		return softClip((tone + n) * vel * 1.3f);
	}
};

// ---------------------------------------------------------------------------------------------
struct Hat {
	float ph[6] = {0};
	float inc[6] = {0};
	float env = 0, coef = 0.99f, vel = 0, noiseMix = 0.3f;
	SVF hp;
	Noise noise;
	bool active = false;

	void trigger(float v, float pitchRatio, const VoiceParams& p){
		static const float ratios[6] = { 205.3f, 304.4f, 369.6f, 522.7f, 540.0f, 800.0f };
		float tuneSt = ((float) p.tune - 128.0f) * (12.0f / 128.0f);
		float mul = 2.6f * ratioFromSemitones(tuneSt) * pitchRatio;
		for(int i = 0; i < 6; i++) inc[i] = ratios[i] * mul * (1.0f / kSR);
		hp.set(expMap(u8(p.tone), 2500.0f, 7500.0f), 1.0f);
		hp.reset();
		noiseMix = 0.15f + 0.55f * u8(p.mod);
		coef = decayCoef(expMap(u8(p.decay), 0.012f, 0.45f));
		env = 1.0f; vel = v;
		active = true;
	}
	inline float process(){
		if(!active) return 0.0f;
		float s = 0;
		for(int i = 0; i < 6; i++){
			ph[i] += inc[i]; if(ph[i] >= 1.0f) ph[i] -= 1.0f;
			s += ph[i] < 0.5f ? 1.0f : -1.0f;
		}
		s = s * (1.0f / 6.0f) * (1.0f - noiseMix) + noise.next() * noiseMix;
		hp.tick(s);
		float out = hp.hp * env * vel;
		env *= coef;
		if(env < 0.0005f) active = false;
		return out * 1.1f;
	}
};

// ---------------------------------------------------------------------------------------------
struct Clap {
	SVF bp;
	Noise noise;
	uint32_t n = 0, burstLen = 264, bursts = 3;
	float tail = 0, tailCoef = 0.999f, vel = 0, drive = 1.0f;
	bool active = false;

	void trigger(float v, float pitchRatio, const VoiceParams& p){
		float tuneSt = ((float) p.tune - 128.0f) * (12.0f / 128.0f);
		float fc = expMap(u8(p.tone), 800.0f, 2600.0f) * ratioFromSemitones(tuneSt) * pitchRatio;
		bp.set(fc, 2.2f);
		bp.reset();
		burstLen = (uint32_t)(kSR * (0.006f + 0.010f * u8(p.mod)));
		tailCoef = decayCoef(0.03f + 0.22f * u8(p.decay));
		vel = v; n = 0; tail = 0; active = true;
	}
	inline float process(){
		if(!active) return 0.0f;
		float e;
		if(n < bursts * burstLen){
			float frac = (float)(n % burstLen) / (float) burstLen;
			e = (1.0f - frac); e *= e;
			if(n == bursts * burstLen - 1) tail = 0.9f;
		}else{
			e = tail; tail *= tailCoef;
			if(tail < 0.0005f) active = false;
		}
		n++;
		bp.tick(noise.next());
		return softClip(bp.bp * 2.2f * e * vel);
	}
};

} // namespace dsp
} // namespace gb
