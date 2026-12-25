// Factory project: a playable house/techno kit so the box makes music straight out of the box.
#pragma once
#include "Types.h"

namespace gb {

inline void setStep(Pattern& p, int t, int s, int note = 0, bool accent = false, int ratchet = 1, int prob = 100){
	Step& st = p.track[t].steps[s];
	st.flags = SF_ON | (accent ? SF_ACCENT : 0);
	st.note = (int8_t) note;
	st.ratchet = (uint8_t) ratchet;
	st.prob = (uint8_t) prob;
}

inline void loadFactoryProject(Project& pr){
	pr = Project();

	//                          LVL TUN DEC TON MOD DLY REV DUK ROOT SCL
	const uint8_t kick [kNumParams] = {230, 128,  90, 110, 110,   0,   0,   0, 0, 1};
	const uint8_t snare[kNumParams] = {190, 128, 110, 150, 130,  30,  50,   0, 0, 1};
	const uint8_t hat  [kNumParams] = {150, 128,  40, 170, 100,  40,  10,   0, 0, 1};
	const uint8_t clap [kNumParams] = {185, 128, 100, 130, 120,  50,  60,   0, 0, 1};
	const uint8_t smpl [kNumParams] = {200, 128, 200, 200,   0,   0,   0, 150, 5, 0}; // tag BASS, chromatic
	memcpy(pr.sound[T_KICK].p, kick, sizeof(kick));
	memcpy(pr.sound[T_SNARE].p, snare, sizeof(snare));
	memcpy(pr.sound[T_HAT].p, hat, sizeof(hat));
	memcpy(pr.sound[T_CLAP].p, clap, sizeof(clap));
	memcpy(pr.sound[T_SMPL].p, smpl, sizeof(smpl));

	// FX: drive off, crush off, low-pass filter on (fully open), delay on, reverb on
	pr.fx[FX_DRIVE]  = { 0, 70, 128, 0 };
	pr.fx[FX_CRUSH]  = { 0, 90, 60, 0 };
	pr.fx[FX_FILTER] = { 1, 255, 60, 0 };
	pr.fx[FX_DELAY]  = { 1, 110, 110, 2 };
	pr.fx[FX_REVERB] = { 1, 150, 100, 120 };

	// ---- Pattern 0 : four on the floor ----
	Pattern& p0 = pr.pat[0];
	for(int s = 0; s < 16; s += 4) setStep(p0, T_KICK, s, 0, s == 0);
	setStep(p0, T_CLAP, 4, 0, true);
	setStep(p0, T_CLAP, 12, 0, true);
	for(int s = 2; s < 16; s += 4) setStep(p0, T_HAT, s, 0, false);
	setStep(p0, T_HAT, 14, 0, true); // open hat via decay lock
	p0.track[T_HAT].steps[14].flags |= SF_LOCK;
	p0.track[T_HAT].steps[14].lock = 190;
	setStep(p0, T_HAT, 7, 0, false, 1, 40);
	setStep(p0, T_HAT, 15, 0, false, 2, 50);

	// rolling sample line (default pluck sample): pitch offsets in semitones
	const int bassSteps[] = { 1, 3, 5, 7, 9, 11, 13, 15 };
	const int bassNotes[] = { 0, 0, 12, 0, 3, 0, 7, 5 };
	for(int i = 0; i < 8; i++) setStep(p0, T_SMPL, bassSteps[i], bassNotes[i], i == 4);
	p0.track[T_SMPL].steps[11].flags |= SF_LOCK;   // start offset lock: this hit begins part-way into the sample
	p0.track[T_SMPL].steps[11].lock = 40;

	// ---- Pattern 1 : breakdown-ish variation ----
	pr.pat[1] = p0;
	for(int s = 0; s < 16; s++) pr.pat[1].track[T_KICK].steps[s].flags = 0;
	setStep(pr.pat[1], T_KICK, 0, 0, true);
	setStep(pr.pat[1], T_KICK, 10, 0, false);
	setStep(pr.pat[1], T_SNARE, 12, 0, false, 4);

	// ---- Pattern 2 : breakbeat-ish ----
	Pattern& p2 = pr.pat[2];
	setStep(p2, T_KICK, 0, 0, true); setStep(p2, T_KICK, 7, 0); setStep(p2, T_KICK, 10, 0);
	setStep(p2, T_SNARE, 4, 0, true); setStep(p2, T_SNARE, 12, 0, true); setStep(p2, T_SNARE, 15, 0, false, 1, 50);
	for(int s = 0; s < 16; s += 2) setStep(p2, T_HAT, s, 0, s % 4 == 2);
	setStep(p2, T_SMPL, 0, 0, true); setStep(p2, T_SMPL, 3, 7); setStep(p2, T_SMPL, 8, 5); setStep(p2, T_SMPL, 11, 3);

	pr.chainLen = 0;
	pr.curPattern = 0;
}


// Clamp every field of a project that came from storage so corrupt data can never crash the engine.
inline void sanitize(Project& p){
	auto cl = [](int v, int lo, int hi){ return v < lo ? lo : (v > hi ? hi : v); };
	p.bpm = (uint16_t) cl(p.bpm, 40, 240);
	p.swing = (uint8_t) cl(p.swing, 0, 8);
	if(p.curPattern >= kPatterns) p.curPattern = 0;
	if(p.chainLen > kMaxChain) p.chainLen = 0;
	for(int i = 0; i < kMaxChain; i++){
		if(p.chain[i].pattern >= kPatterns) p.chain[i].pattern = 0;
		p.chain[i].reps = (uint8_t) cl(p.chain[i].reps, 1, 8);
	}
	for(int pi = 0; pi < kPatterns; pi++) for(int t = 0; t < kTracks; t++){
		TrackPattern& tp = p.pat[pi].track[t];
		tp.length = (uint8_t) cl(tp.length, 1, kSteps);
		for(int s = 0; s < kSteps; s++){
			Step& st = tp.steps[s];
			st.flags &= (SF_ON | SF_ACCENT | SF_LOCK | SF_SLIDE);
			st.note = (int8_t) cl(st.note, -12, 24);
			st.prob = (uint8_t) cl(st.prob, 1, 100);
			st.ratchet = (uint8_t) cl(st.ratchet, 1, 4);
		}
	}
	for(int t = 0; t < kTracks; t++){
		p.sound[t].mute &= 1;
		if(p.sound[t].p[P_ROOT] > 11) p.sound[t].p[P_ROOT] = 0;
		if(p.sound[t].p[P_SCALE] >= kNumScales) p.sound[t].p[P_SCALE] = 0;
	}
	for(int u = 0; u < kFxUnits; u++){
		p.fx[u].on &= 1;
		if(u == FX_DELAY && p.fx[u].c > 5) p.fx[u].c = 5;
	}
}

} // namespace gb
