// Groovebox engine: sample-accurate sequencer + 5 voices + master FX.
//
// Threading model
//   * The audio task calls Engine::render() (block by block). It is the ONLY writer of the live Project.
//   * The UI thread talks to the engine exclusively through post(Cmd) (lock-free SPSC ring buffer) and reads
//     state through project() / the atomic status fields. Torn reads in the UI are harmless (display only).
#pragma once
#include <atomic>
#include "Types.h"
#include "Project.h"
#include "../Dsp/Dsp.h"
#include "../Dsp/Voices.h"
#include "../Dsp/Sampler.h"
#include "../Dsp/Fx.h"

namespace gb {

enum CmdType : uint8_t {
	C_NONE = 0,
	// transport / globals
	C_PLAY, C_STOP, C_TOGGLE_PLAY, C_BPM_ADJ, C_SWING_ADJ, C_MASTER_SET,
	// step editing            a=track b=step c=aux v=value
	C_STEP_TOGGLE, C_STEP_NOTE, C_STEP_PROB, C_STEP_ACCENT, C_STEP_RATCHET, C_STEP_LOCK, C_STEP_CLEAR,
	// track editing           a=track b=param/aux v=value
	C_TRACK_LEN, C_PARAM_SET, C_PARAM_ADJ, C_MUTE_TOGGLE, C_EUCLID, C_ROTATE,
	// fx                      a=unit b=field(0 on,1 a,2 b,3 c) v=value
	C_FX_SET, C_FX_ADJ,
	// live performance
	C_TRIG,        // a=track b=velocity(1..127) v=note
	C_REPEAT,      // a=track b=on c=velocity v=(interval ticks) | ((note+64) << 16)
	C_PUNCH,       // a=kind b=on v=ticks
	C_REC_TOGGLE,
	// patterns / song
	C_QUEUE_PATTERN, C_SET_PATTERN, C_PAT_COPY, C_PAT_PASTE, C_PAT_CLEAR,
	C_CHAIN_ADD, C_CHAIN_CLEAR, C_SONG_TOGGLE,
	// storage
	C_SNAPSHOT,
	// sample loading: C_HOLD(on) silences the engine and frees the delay/stutter buffers so WiFi+TLS have heap
	C_HOLD
};

enum PunchKind : uint8_t { PUNCH_STUTTER = 0, PUNCH_FILTER_DROP, PUNCH_THROW };

struct Cmd {
	uint8_t type = C_NONE, a = 0, b = 0, c = 0;
	int32_t v = 0;
};

// Single-producer / single-consumer lock-free ring (UI thread -> audio thread)
template<size_t N>
class SpscRing {
	static_assert((N & (N - 1)) == 0, "N must be a power of two");
public:
	bool push(const Cmd& c){
		uint32_t h = head.load(std::memory_order_relaxed);
		uint32_t n = (h + 1) & (N - 1);
		if(n == tail.load(std::memory_order_acquire)) return false;
		buf[h] = c;
		head.store(n, std::memory_order_release);
		return true;
	}
	bool pop(Cmd& c){
		uint32_t t = tail.load(std::memory_order_relaxed);
		if(t == head.load(std::memory_order_acquire)) return false;
		c = buf[t];
		tail.store((t + 1) & (N - 1), std::memory_order_release);
		return true;
	}
private:
	Cmd buf[N];
	std::atomic<uint32_t> head{0}, tail{0};
};

class Engine {
public:
	Engine();
	void init();                              // allocate DSP buffers, load factory project
	void setProject(const Project& p);        // call only while the audio task is NOT running
	bool post(const Cmd& c){ return ring.push(c); }          // UI thread only
	bool postAux(const Cmd& c){ return ringAux.push(c); }    // second producer: the network task (separate ring: SPSC stays lock-free)
	void render(int16_t* out, int n);         // audio thread

	// ---- read-only state for the UI ----
	const Project& project() const { return proj; }
	bool     isPlaying()   const { return playing.load(std::memory_order_relaxed); }
	bool     isRecording() const { return recArmed.load(std::memory_order_relaxed); }
	uint32_t stepCounter() const { return stepNo.load(std::memory_order_relaxed); }
	int      queuedPattern() const { return queued.load(std::memory_order_relaxed); } // -1 = none
	int      chainPosition() const { return chainPos.load(std::memory_order_relaxed); }
	uint32_t trigCount(int t) const { return trigs[t].load(std::memory_order_relaxed); }
	uint32_t editSeq() const { return edits.load(std::memory_order_relaxed); }
	uint32_t snapshotSeq() const { return snapSeq.load(std::memory_order_acquire); }
	const Project& snapshot() const { return snap; }
	bool     stutterOn() const { return stutter.engaged; }
	bool     throwOn()   const { return throwHeld; }
	bool     isHeld()    const { return held.load(std::memory_order_acquire); }   // acknowledged by the audio thread
	uint32_t nanEvents() const { return nans.load(std::memory_order_relaxed); }   // times a NaN/inf had to be flushed from the audio path
	bool     fxBuffersOk() const { return delay.buf && stutter.buf && reverb.ok(); }  // false if the heap was too fragmented to re-create them

	// ---- sample memory (written by the fetch task ONLY while isHeld()) ----
	SampleBank& sample() { return bank; }
	const SampleBank& sample() const { return bank; }
	void useDefaultSample();                  // synthesised pluck (call while held or before the audio task starts)
	bool     dropOn()    const { return dropHeld; }

	// ---- helpers shared with the UI ----
	static float samplesPerTick(int bpm){ return (float) kSampleRate * 60.0f / ((float) bpm * 96.0f); }

private:
	Project proj;
	Project clipboard;
	bool clipboardValid = false;
	Project snap;
	SpscRing<256> ring;
	SpscRing<16> ringAux;

	// transport
	std::atomic<bool> playing{false};
	std::atomic<bool> recArmed{false};
	std::atomic<uint32_t> stepNo{0};
	std::atomic<int> queued{-1};
	std::atomic<int> chainPos{0};
	std::atomic<uint32_t> trigs[kTracks];
	std::atomic<uint32_t> edits{0};
	std::atomic<uint32_t> snapSeq{0};
	std::atomic<uint32_t> nans{0};
	int chainRep = 0;
	uint32_t tickCount = 0, liveTick = 0;
	float tickAcc = 0, spt = 125.0f;
	int64_t lastFired[kTracks];
	int64_t skipStep[kTracks];
	bool ratchetPass[kTracks];
	uint32_t rng = 0xC0FFEEu;

	// note repeat
	int repeatInterval[kTracks] = {0};
	int repeatNote[kTracks] = {0};
	uint8_t repeatVel[kTracks] = {100};

	// voices
	dsp::Kick kick; dsp::Snare snare; dsp::Hat hat; dsp::Clap clap; dsp::Sampler smpl;
	SampleBank bank;
	std::atomic<bool> held{false};
	float holdGain = 1.0f;
	bool holdWanted = false;
	uint32_t holdSamples = 0;                // watchdog: a hold that is never released (hung download) ends by itself
	float kickEnv = 0, duckCoef = 0.9998f;

	// fx
	dsp::Drive drive; dsp::Crusher crush; dsp::DjFilter djf;
	dsp::Delay delay; dsp::Reverb reverb; dsp::Stutter stutter; dsp::Limiter limiter;
	bool dropHeld = false, throwHeld = false;
	float delayReturn = 0, reverbReturn = 0, masterGain = 1;
	float dcX = 0, dcY = 0;
	bool delayIn = false, reverbIn = false, driveOn = false, crushOn = false;

	// smoothed per-track mix values
	float gain[kTracks], gainT[kTracks], sendD[kTracks], sendDT[kTracks], sendR[kTracks], sendRT[kTracks];
	float duckAmt[kTracks];

	void drain();
	void apply(const Cmd& c);
	void blockUpdate();
	void onTick();
	void fireSteps(uint32_t s, int phase);
	void advanceBar(uint32_t s);
	void triggerVoice(int t, float vel, int note, int lockVal);
	void setHold(bool on);
	void liveTrigger(int t, int vel127, int note);
	void startTransport();
	void stopTransport();
	uint32_t rand32(){ rng ^= rng << 13; rng ^= rng >> 17; rng ^= rng << 5; return rng; }
	void touch(){ edits.fetch_add(1, std::memory_order_relaxed); }
	TrackPattern& curTrack(int t){ return proj.pat[proj.curPattern].track[t]; }
};

} // namespace gb
