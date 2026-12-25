// Groovebox data model. Pure C++ (no Arduino dependency) so it can be unit-tested on a PC.
#pragma once
#include <stdint.h>
#include <string.h>
#include <stddef.h>

namespace gb {

constexpr int kSampleRate    = 24000;  // matches the stock Synthia audio rate
constexpr int kTracks        = 5;
constexpr int kSteps         = 16;
constexpr int kPatterns      = 8;
constexpr int kTicksPerStep  = 24;     // 96 PPQN
constexpr int kMaxChain      = 16;
constexpr int kBlock         = 64;
constexpr int kFxUnits       = 5;

enum TrackId : uint8_t { T_KICK = 0, T_SNARE, T_HAT, T_CLAP, T_SMPL };
enum FxId    : uint8_t { FX_DRIVE = 0, FX_CRUSH, FX_FILTER, FX_DELAY, FX_REVERB };

enum StepFlag : uint8_t { SF_ON = 1, SF_ACCENT = 2, SF_LOCK = 4, SF_SLIDE = 8 };

struct Step {
	uint8_t flags   = 0;
	int8_t  note    = 0;     // semitones (drums: pitch offset, sampler: pitch offset, scale-quantised)
	uint8_t prob    = 100;   // trigger probability in %
	uint8_t ratchet = 1;     // 1..4 retriggers inside the step
	uint8_t lock    = 128;   // parameter lock (sampler: start offset, drums: decay)

	bool on()     const { return flags & SF_ON; }
	bool accent() const { return flags & SF_ACCENT; }
	bool locked() const { return flags & SF_LOCK; }
	bool slide()  const { return flags & SF_SLIDE; }
};

struct TrackPattern {
	Step    steps[kSteps];
	uint8_t length = 16;     // 1..16, independent per track -> polymeter
};

struct Pattern {
	TrackPattern track[kTracks];
};

// Per-track sound parameters (index into TrackSound::p)
enum Param : uint8_t {
	P_LEVEL = 0, P_TUNE, P_DECAY, P_TONE, P_MOD, P_DELAY, P_REVERB, P_DUCK,
	P_ROOT, P_SCALE,
	kNumParams
};

struct TrackSound {
	uint8_t p[kNumParams] = { 200, 128, 100, 128, 100, 0, 0, 0, 0, 1 };
	uint8_t mute = 0;
};

struct FxUnit {
	uint8_t on = 0;
	uint8_t a = 0, b = 0, c = 0;
	FxUnit() {}
	FxUnit(uint8_t o, uint8_t a_, uint8_t b_, uint8_t c_) : on(o), a(a_), b(b_), c(c_) {}
};

struct ChainEntry { uint8_t pattern = 0; uint8_t reps = 1; };

struct Project {
	uint32_t magic   = 0x47423031;  // 'GB01'
	uint16_t version = 1;
	uint16_t bpm     = 122;
	uint8_t  swing   = 0;           // 0..8 ticks of delay on odd 16ths
	uint8_t  master  = 170;
	uint8_t  songMode = 0;
	uint8_t  curPattern = 0;
	uint8_t  chainLen = 0;
	ChainEntry chain[kMaxChain];
	Pattern  pat[kPatterns];
	TrackSound sound[kTracks];
	FxUnit   fx[kFxUnits];
	uint32_t crc = 0;
};

static_assert(sizeof(Project) == offsetof(Project, crc) + sizeof(uint32_t), "Project must have no tail padding (it is CRC'd and stored raw)");

// ---- Music helpers ----------------------------------------------------------------------------
constexpr int kNumScales = 6;
inline const char* scaleName(int s){
	static const char* n[kNumScales] = { "CHR", "MIN", "MAJ", "PEN", "DOR", "PHR" };
	return n[s % kNumScales];
}
inline const uint8_t* scaleMask(int s){ // 12 flags per scale
	static const uint8_t m[kNumScales][12] = {
		{1,1,1,1,1,1,1,1,1,1,1,1}, // chromatic
		{1,0,1,1,0,1,0,1,1,0,1,0}, // natural minor
		{1,0,1,0,1,1,0,1,0,1,0,1}, // major
		{1,0,0,1,0,1,0,1,0,0,1,0}, // minor pentatonic
		{1,0,1,1,0,1,0,1,0,1,1,0}, // dorian
		{1,1,0,1,0,1,0,1,1,0,1,0}, // phrygian
	};
	return m[s % kNumScales];
}
inline bool inScale(int semis, int scale){
	int n = ((semis % 12) + 12) % 12;
	return scaleMask(scale)[n] != 0;
}
// Move |note| by one scale degree in direction |dir| (+1/-1), clamped to [lo,hi].
inline int stepInScale(int note, int dir, int scale, int lo, int hi){
	int n = note;
	for(int guard = 0; guard < 24; guard++){
		n += dir;
		if(n < lo) return lo;
		if(n > hi) return hi;
		if(inScale(n, scale)) return n;
	}
	return note;
}
inline int quantizeToScale(int note, int scale, int lo, int hi){
	if(note < lo) note = lo;
	if(note > hi) note = hi;
	if(inScale(note, scale)) return note;
	for(int d = 1; d < 12; d++){
		if(note + d <= hi && inScale(note + d, scale)) return note + d;
		if(note - d >= lo && inScale(note - d, scale)) return note - d;
	}
	return note;
}

// Incremental CRC-32: start with c = 0xFFFFFFFF, feed chunks, finish with ~c.
inline uint32_t crc32Update(uint32_t c, const void* data, size_t len){
	const uint8_t* p = (const uint8_t*) data;
	for(size_t i = 0; i < len; i++){
		c ^= p[i];
		for(int k = 0; k < 8; k++) c = (c >> 1) ^ (0xEDB88320u & (uint32_t)(-(int32_t)(c & 1)));
	}
	return c;
}
inline uint32_t crc32(const void* data, size_t len){ return ~crc32Update(0xFFFFFFFFu, data, len); }

// Euclidean rhythm: |pulses| onsets spread evenly over |len| steps.
inline void euclid(bool* out, int len, int pulses){
	for(int i = 0; i < len; i++){
		out[i] = pulses > 0 && ((i * pulses) % len) < pulses;
	}
}

inline const char* trackName(int t){
	static const char* n[kTracks] = { "KICK", "SNARE", "HAT", "CLAP", "SMPL" };
	return n[t % kTracks];
}

// Number of editable entries on the SOUND page for a track (the sampler has TAG, SCALE and GET extra).
enum PageParam : uint8_t {
	PP_LEVEL = 0, PP_TUNE, PP_DECAY, PP_TONE, PP_MOD, PP_DELAY, PP_REVERB, PP_DUCK,
	PP_LEN, PP_EUCLID, PP_ROTATE,
	PP_ROOT, PP_SCALE, PP_GET,
	kNumPageParams
};
inline int pageParamCount(int track){ return track == T_SMPL ? kNumPageParams : PP_ROOT; }

inline const char* pageParamName(int pp, int track){
	static const char* n[kNumPageParams] = { "LVL","TUN","DEC","TON","MOD","DLY","REV","DUK","LEN","EUC","ROT","TAG","SCL","GET" };
	(void) track;
	return n[pp];
}

// ---- Freesound search tags for the sampler track (stored in the sampler's P_ROOT parameter) -----
constexpr int kNumTags = 12;
inline const char* tagQuery(int i){   // freesound tag used in the search filter ("" = any sound)
	static const char* q[kNumTags] = { "percussion", "kick", "snare", "hihat", "clap", "bass", "synth", "vocal", "noise", "sfx", "pluck", "" };
	return q[(i < 0 || i >= kNumTags) ? 0 : i];
}
inline const char* tagLabel(int i){   // 4-char label for the LED display
	static const char* l[kNumTags] = { "PERC", "KICK", "SNRE", "HAT", "CLAP", "BASS", "SYNT", "VOX", "NOIS", "FX", "PLUK", "ANY" };
	return l[(i < 0 || i >= kNumTags) ? 0 : i];
}

} // namespace gb
