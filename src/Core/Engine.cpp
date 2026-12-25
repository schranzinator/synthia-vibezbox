#include "Engine.h"
#include <algorithm>

namespace gb {

using namespace dsp;

static const uint8_t kDelaySteps[6] = { 1, 2, 3, 4, 6, 8 }; // 1/16, 1/8, dotted 1/8, 1/4, dotted 1/4, 1/2

Engine::Engine(){
	for(int t = 0; t < kTracks; t++){
		trigs[t].store(0);
		lastFired[t] = -1; skipStep[t] = -1; ratchetPass[t] = true;
		gain[t] = gainT[t] = sendD[t] = sendDT[t] = sendR[t] = sendRT[t] = 0;
		duckAmt[t] = 0;
	}
	loadFactoryProject(proj);
}

void Engine::init(){
	bank.alloc(sampleCapacity());
	useDefaultSample();
	delay.init();
	reverb.init();
	stutter.init();
	duckCoef = decayCoef(0.16f);
	spt = samplesPerTick(proj.bpm);
	blockUpdate();
	for(int t = 0; t < kTracks; t++){ gain[t] = gainT[t]; sendD[t] = sendDT[t]; sendR[t] = sendRT[t]; }
}

void Engine::useDefaultSample(){
	if(!bank.data) return;
	bank.info.clear();
	strncpy(bank.info.name, "built-in pluck", sizeof(bank.info.name) - 1);
	bank.len = makeDefaultSample(bank.data, bank.cap);
}

void Engine::setProject(const Project& p){
	proj = p;
	if(proj.curPattern >= kPatterns) proj.curPattern = 0;
	spt = samplesPerTick(proj.bpm);
	blockUpdate();
}

// ---------------------------------------------------------------------------------------------
// Rendering
// ---------------------------------------------------------------------------------------------
void Engine::render(int16_t* out, int n){
	int done = 0;
	while(done < n){
		int blk = std::min(n - done, (int) kBlock);
		drain();
		if(holdWanted){ holdSamples += blk; if(holdSamples > 150u * kSampleRate) setHold(false); }   // 150 s watchdog
		blockUpdate();

		for(int i = 0; i < blk; i++){
			// ---- clock ----
			tickAcc += 1.0f;
			if(tickAcc >= spt){ tickAcc -= spt; onTick(); }

			// ---- voices ----
			float v[kTracks];
			v[T_KICK]  = kick.process();
			v[T_SNARE] = snare.process();
			v[T_HAT]   = hat.process();
			v[T_CLAP]  = clap.process();
			v[T_SMPL]  = smpl.process();

			float duck = kickEnv; kickEnv *= duckCoef;

			float dry = 0, sd = 0, sr = 0;
			for(int t = 0; t < kTracks; t++){
				gain[t]  += (gainT[t]  - gain[t])  * 0.003f;
				sendD[t] += (sendDT[t] - sendD[t]) * 0.003f;
				sendR[t] += (sendRT[t] - sendR[t]) * 0.003f;
				float sig = v[t] * gain[t] * (1.0f - duckAmt[t] * duck);
				dry += sig; sd += sig * sendD[t]; sr += sig * sendR[t];
			}

			// ---- master chain ----
			// Stutter sits FIRST in the master chain: it freezes/loops the raw track mix, and drive, crush,
			// delay/reverb and the filter then process the stuttering signal.
			float x = stutter.process(dry);
			if(driveOn) x = drive.process(x);
			if(crushOn) x = crush.process(x);

			float dl = delay.process(delayIn ? sd : 0.0f) * delayReturn;
			float rv = reverb.process(reverbIn ? sr : 0.0f) * reverbReturn;
			float y = x + dl + rv;

			y = djf.process(y);
			// DC blocker (~20 Hz) protects the speaker/amp from offset
			float dcOut = y - dcX + 0.9948f * dcY; dcX = y; dcY = flush(dcOut);
			holdGain += ((holdWanted ? 0.0f : 1.0f) - holdGain) * 0.01f;
			y = limiter.process(dcOut * masterGain * holdGain);
			if(!(y > -4.0f && y < 4.0f)){                      // NaN / inf / runaway: flush every recursive state so one bad value cannot silence the box for good
				nans.fetch_add(1, std::memory_order_relaxed);
				y = 0; limiter.env = 0; limiter.gain = 1; dcX = dcY = 0; djf.svf.reset(); smpl.stop();
				kick.active = snare.active = hat.active = clap.active = false;
			}

			int s = (int)(y * 32767.0f);
			if(s > 32767) s = 32767; else if(s < -32768) s = -32768;
			out[done + i] = (int16_t) s;
		}
		done += blk;
	}
}

// Recompute control-rate values from the project once per block.
void Engine::blockUpdate(){
	spt = samplesPerTick(proj.bpm);
	const float sps = spt * kTicksPerStep;

	for(int t = 0; t < kTracks; t++){
		const TrackSound& s = proj.sound[t];
		float l = u8(s.p[P_LEVEL]);
		gainT[t]  = l * l * 1.25f;
		sendDT[t] = u8(s.p[P_DELAY]);
		sendRT[t] = u8(s.p[P_REVERB]);
		if(throwHeld){ sendDT[t] = std::max(sendDT[t], 0.9f); sendRT[t] = std::max(sendRT[t], 0.7f); }
		duckAmt[t] = t == T_KICK ? 0.0f : u8(s.p[P_DUCK]);
	}

	const FxUnit& fd = proj.fx[FX_DRIVE];
	driveOn = fd.on; drive.set(fd.a, fd.b);
	const FxUnit& fc = proj.fx[FX_CRUSH];
	crushOn = fc.on; crush.set(fc.a, fc.b);

	const FxUnit& ff = proj.fx[FX_FILTER];
	float pos = ff.on ? u8(ff.a) : 1.0f;
	float slew = 0.2f;
	if(dropHeld){ pos = 0.02f; slew = 0.025f; }
	djf.update(pos, ff.b, slew);

	const FxUnit& fl = proj.fx[FX_DELAY];
	delayIn = fl.on || throwHeld;
	delayReturn = u8(fl.b) * 1.1f; // return stays open so tails ring out after the unit is switched off
	int div = fl.c; if(div > 5) div = 5;
	float dsamp = sps * kDelaySteps[div];
	while(dsamp > Delay::kMax - 8) dsamp *= 0.5f;
	delay.setTime(dsamp);
	delay.set(throwHeld ? (uint8_t) std::max<int>(fl.a, 200) : fl.a);

	const FxUnit& fr = proj.fx[FX_REVERB];
	reverbIn = fr.on || throwHeld;
	reverbReturn = u8(fr.b) * 2.6f;
	reverb.set(fr.a, fr.c);

	float m = u8(proj.master);
	masterGain = m * m * 0.325f;      // 1/4 of the former level (-12 dB)
}

// ---------------------------------------------------------------------------------------------
// Sequencer clock
// ---------------------------------------------------------------------------------------------
void Engine::onTick(){
	// note repeat (runs on the live clock even when stopped)
	const uint32_t phaseTick = playing.load(std::memory_order_relaxed) ? tickCount : liveTick;
	for(int t = 0; t < kTracks; t++){
		if(repeatInterval[t] > 0 && (phaseTick % (uint32_t) repeatInterval[t]) == 0){
			liveTrigger(t, repeatVel[t], repeatNote[t]);
		}
	}
	liveTick++;

	if(!playing.load(std::memory_order_relaxed)) return;

	const uint32_t s = tickCount / kTicksPerStep;
	const int phase = (int)(tickCount % kTicksPerStep);

	if(phase == 0 && (s % kSteps) == 0) advanceBar(s);
	stepNo.store(s, std::memory_order_relaxed);
	fireSteps(s, phase);
	tickCount++;
}

void Engine::advanceBar(uint32_t s){
	if(proj.songMode && proj.chainLen > 0){
		if(s == 0){
			chainPos.store(0); chainRep = 0;
		}else{
			chainRep++;
			int cp = chainPos.load();
			if(chainRep >= proj.chain[cp].reps){
				chainRep = 0;
				chainPos.store((cp + 1) % proj.chainLen);
			}
		}
		int p = proj.chain[chainPos.load()].pattern;
		if(p < kPatterns) proj.curPattern = (uint8_t) p;
	}else{
		int q = queued.load();
		if(q >= 0 && q < kPatterns){
			proj.curPattern = (uint8_t) q;
			queued.store(-1);
		}
	}
}

void Engine::fireSteps(uint32_t s, int phase){
	const Pattern& pat = proj.pat[proj.curPattern];
	const int off = (s & 1) ? std::min<int>(proj.swing, 8) : 0;
	const int rel = phase - off;
	if(rel < 0) return;

	for(int t = 0; t < kTracks; t++){
		const TrackPattern& tp = pat.track[t];
		const int len = tp.length < 1 ? 1 : (tp.length > kSteps ? kSteps : tp.length);
		const Step& st = tp.steps[s % len];
		if(!st.on()) continue;

		int r = st.ratchet < 1 ? 1 : (st.ratchet > 4 ? 4 : st.ratchet);
		int spacing = (kTicksPerStep - off) / r;
		if(spacing < 1) spacing = 1;
		if(rel % spacing) continue;
		int k = rel / spacing;
		if(k >= r) continue;

		if(k == 0){
			if(skipStep[t] == (int64_t) s){ skipStep[t] = -1; lastFired[t] = s; ratchetPass[t] = false; continue; }
			ratchetPass[t] = (int)(rand32() % 100) < st.prob;
			lastFired[t] = s;
		}
		if(!ratchetPass[t] || proj.sound[t].mute) continue;

		float vel = st.accent() ? 1.0f : 0.72f;
		vel *= 1.0f - 0.10f * k;                       // ratchets fade slightly
		triggerVoice(t, vel, st.note, st.locked() ? st.lock : -1);
	}
}

// ---------------------------------------------------------------------------------------------
// Voices
// ---------------------------------------------------------------------------------------------
void Engine::triggerVoice(int t, float vel, int note, int lockVal){
	const TrackSound& s = proj.sound[t];
	VoiceParams vp{ s.p[P_TUNE], s.p[P_DECAY], s.p[P_TONE], s.p[P_MOD] };
	if(lockVal >= 0 && t != T_SMPL) vp.decay = (uint8_t) lockVal;
	const float pr = ratioFromSemitones((float) note);

	switch(t){
		case T_KICK:  kick.trigger(vel, pr, vp); kickEnv = 1.0f; break;
		case T_SNARE: snare.trigger(vel, pr, vp); break;
		case T_HAT:   hat.trigger(vel, pr, vp); break;
		case T_CLAP:  clap.trigger(vel, pr, vp); break;
		case T_SMPL:
			if(!held.load(std::memory_order_relaxed)) smpl.trigger(bank, vel, (float) note, vp, lockVal);
			break;
	}
	trigs[t].fetch_add(1, std::memory_order_relaxed);
}

void Engine::liveTrigger(int t, int vel127, int note){
	if(proj.sound[t].mute) { /* muted tracks stay silent when played live too */ return; }
	triggerVoice(t, std::min(1.0f, vel127 / 127.0f), note, -1);

	if(recArmed.load(std::memory_order_relaxed) && playing.load(std::memory_order_relaxed)){
		const uint32_t s = tickCount / kTicksPerStep;
		const int ph = (int)(tickCount % kTicksPerStep);
		const uint32_t target = ph >= kTicksPerStep / 2 ? s + 1 : s;
		TrackPattern& tp = curTrack(t);
		const int len = tp.length < 1 ? 1 : tp.length;
		Step& st = tp.steps[target % len];
		st.flags = SF_ON | (vel127 >= 100 ? SF_ACCENT : 0);
		st.note = (int8_t) note;
		st.prob = 100; st.ratchet = 1;
		if((int64_t) target > lastFired[t]) skipStep[t] = (int64_t) target; // already sounded live
		touch();
	}
}

// ---------------------------------------------------------------------------------------------
// Commands
// ---------------------------------------------------------------------------------------------
void Engine::drain(){
	Cmd c;
	while(ringAux.pop(c)) apply(c);
	while(ring.pop(c)) apply(c);
}

void Engine::startTransport(){
	tickCount = 0; tickAcc = spt;  // first tick fires on the very next sample
	for(int t = 0; t < kTracks; t++){ lastFired[t] = -1; skipStep[t] = -1; ratchetPass[t] = true; }
	chainRep = 0; chainPos.store(0);
	playing.store(true);
}

void Engine::stopTransport(){
	playing.store(false);
	tickCount = 0;
	stepNo.store(0);
}

void Engine::setHold(bool on){
	if(on == holdWanted) return;
	holdWanted = on;
	holdSamples = 0;
	if(on){
		smpl.stop();
		if(!mem::hasPsram()){     // internal heap is tight: lend the effect memory to WiFi/TLS
			delay.freeBuffer();       // ~36 KB
			stutter.freeBuffer();     // ~24 KB
			reverb.freeBuffers();     // ~14 KB
		}
		held.store(true, std::memory_order_release);
	}else{
		delay.init();
		stutter.init();
		reverb.init();
		if(!delay.buf || !stutter.buf) { /* heap too fragmented: effect stays off until next hold cycle */ }
		held.store(false, std::memory_order_release);
	}
}

static inline int clampi(int x, int lo, int hi){ return x < lo ? lo : (x > hi ? hi : x); }

void Engine::apply(const Cmd& c){
	const int t = c.a < kTracks ? c.a : 0;
	switch(c.type){
		// ---- transport ----
		case C_PLAY: startTransport(); break;
		case C_STOP: stopTransport(); break;
		case C_TOGGLE_PLAY:
			if(playing.load()) stopTransport(); else startTransport();
			break;
		case C_BPM_ADJ: proj.bpm = (uint16_t) clampi((int) proj.bpm + c.v, 40, 240); touch(); break;
		case C_SWING_ADJ: proj.swing = (uint8_t) clampi((int) proj.swing + c.v, 0, 8); touch(); break;
		case C_MASTER_SET: proj.master = (uint8_t) clampi(c.v, 0, 255); touch(); break;

		// ---- steps ----
		case C_STEP_TOGGLE: {
			Step& s = curTrack(t).steps[c.b & 15];
			s.flags ^= SF_ON;
			if(s.on()){ if(s.prob == 0) s.prob = 100; if(s.ratchet < 1) s.ratchet = 1; }
			touch(); break;
		}
		case C_STEP_NOTE: {
			Step& s = curTrack(t).steps[c.b & 15];
			if(t == T_SMPL){
				int sc = proj.sound[T_SMPL].p[P_SCALE];
				s.note = (int8_t) stepInScale(s.note, c.v > 0 ? 1 : -1, sc, -12, 24);
			}else{
				s.note = (int8_t) clampi(s.note + (c.v > 0 ? 1 : -1), -12, 12);
			}
			touch(); break;
		}
		case C_STEP_PROB: {
			Step& s = curTrack(t).steps[c.b & 15];
			s.prob = (uint8_t) clampi((int) s.prob + c.v * 10, 10, 100);
			touch(); break;
		}
		case C_STEP_ACCENT: curTrack(t).steps[c.b & 15].flags ^= SF_ACCENT; touch(); break;
		case C_STEP_RATCHET: {
			Step& s = curTrack(t).steps[c.b & 15];
			s.flags &= (uint8_t) ~SF_SLIDE;                       // legacy flag, no longer used
			s.ratchet = (uint8_t)((s.ratchet < 1 ? 0 : s.ratchet) % 4 + 1);   // 1 -> 2 -> 3 -> 4 -> 1
			touch(); break;
		}
		case C_STEP_LOCK: {
			Step& s = curTrack(t).steps[c.b & 15];
			if(c.v < 0){ s.flags &= (uint8_t) ~SF_LOCK; }
			else { s.flags |= SF_LOCK; s.lock = (uint8_t) clampi(c.v, 0, 255); }
			touch(); break;
		}
		case C_STEP_CLEAR: curTrack(t).steps[c.b & 15] = Step(); touch(); break;

		// ---- tracks ----
		case C_TRACK_LEN: {
			TrackPattern& tp = curTrack(t);
			tp.length = (uint8_t) clampi((int) tp.length + c.v, 1, kSteps);
			touch(); break;
		}
		case C_PARAM_SET:
			if(c.b < kNumParams) proj.sound[t].p[c.b] = (uint8_t) clampi(c.v, 0, 255);
			touch(); break;
		case C_PARAM_ADJ: {
			if(c.b >= kNumParams) break;
			uint8_t& p = proj.sound[t].p[c.b];
			if(c.b == P_ROOT)       p = (uint8_t)(((int) p + (c.v > 0 ? 1 : 11)) % 12);
			else if(c.b == P_SCALE) p = (uint8_t)(((int) p + (c.v > 0 ? 1 : kNumScales - 1)) % kNumScales);
			else                    p = (uint8_t) clampi((int) p + c.v * 4, 0, 255);
			touch(); break;
		}
		case C_MUTE_TOGGLE: proj.sound[t].mute ^= 1; touch(); break;
		case C_EUCLID: {
			TrackPattern& tp = curTrack(t);
			bool e[kSteps];
			int len = clampi(tp.length, 1, kSteps);
			euclid(e, len, clampi(c.v, 0, len));
			for(int i = 0; i < len; i++){
				if(e[i]){ if(!tp.steps[i].on()){ tp.steps[i] = Step(); tp.steps[i].flags = SF_ON; } }
				else tp.steps[i] = Step();
			}
			touch(); break;
		}
		case C_ROTATE: {
			TrackPattern& tp = curTrack(t);
			int len = clampi(tp.length, 1, kSteps);
			Step tmp[kSteps];
			for(int i = 0; i < len; i++) tmp[(i + (c.v > 0 ? 1 : len - 1)) % len] = tp.steps[i];
			for(int i = 0; i < len; i++) tp.steps[i] = tmp[i];
			touch(); break;
		}

		// ---- fx ----
		case C_FX_SET: case C_FX_ADJ: {
			FxUnit& f = proj.fx[c.a % kFxUnits];
			if(c.b == 0){
				if(c.type == C_FX_SET) f.on = c.v ? 1 : 0; else f.on ^= 1;
			}else{
				uint8_t* fld = c.b == 1 ? &f.a : (c.b == 2 ? &f.b : &f.c);
				if(c.type == C_FX_SET) *fld = (uint8_t) clampi(c.v, 0, 255);
				else if(c.a == FX_DELAY && c.b == 3) *fld = (uint8_t) clampi((int) *fld + (c.v > 0 ? 1 : -1), 0, 5);
				else *fld = (uint8_t) clampi((int) *fld + c.v * 4, 0, 255);
			}
			touch(); break;
		}

		// ---- live ----
		case C_TRIG: liveTrigger(t, clampi(c.b, 1, 127), (int) c.v); break;
		case C_REPEAT: {
			if(c.b){
				repeatInterval[t] = c.v & 0xFFFF;
				repeatNote[t] = (int)((c.v >> 16) & 0xFF) - 64;
				repeatVel[t] = c.c ? c.c : 100;
			}else{
				repeatInterval[t] = 0;
			}
			break;
		}
		case C_PUNCH:
			if(c.a == PUNCH_STUTTER){
				if(c.b) stutter.engage((int)(c.v * spt)); else stutter.release();
			}else if(c.a == PUNCH_FILTER_DROP) dropHeld = c.b != 0;
			else if(c.a == PUNCH_THROW) throwHeld = c.b != 0;
			break;
		case C_REC_TOGGLE: recArmed.store(!recArmed.load()); break;

		// ---- patterns / song ----
		case C_QUEUE_PATTERN: {
			int p = clampi(c.a, 0, kPatterns - 1);
			if(!playing.load()){ proj.curPattern = (uint8_t) p; queued.store(-1); touch(); }
			else if(p == proj.curPattern) queued.store(-1);
			else queued.store(p);
			break;
		}
		case C_SET_PATTERN: proj.curPattern = (uint8_t) clampi(c.a, 0, kPatterns - 1); queued.store(-1); touch(); break;
		case C_PAT_COPY: clipboard.pat[0] = proj.pat[proj.curPattern]; clipboardValid = true; break;
		case C_PAT_PASTE: if(clipboardValid){ proj.pat[proj.curPattern] = clipboard.pat[0]; touch(); } break;
		case C_PAT_CLEAR: proj.pat[proj.curPattern] = Pattern(); touch(); break;
		case C_CHAIN_ADD: {
			int p = clampi(c.a, 0, kPatterns - 1);
			if(proj.chainLen > 0 && proj.chain[proj.chainLen - 1].pattern == p && proj.chain[proj.chainLen - 1].reps < 8){
				proj.chain[proj.chainLen - 1].reps++;
			}else if(proj.chainLen < kMaxChain){
				proj.chain[proj.chainLen].pattern = (uint8_t) p;
				proj.chain[proj.chainLen].reps = 1;
				proj.chainLen++;
			}
			touch(); break;
		}
		case C_CHAIN_CLEAR: proj.chainLen = 0; proj.songMode = 0; touch(); break;
		case C_SONG_TOGGLE:
			if(proj.chainLen > 0) proj.songMode ^= 1;
			touch(); break;

		case C_HOLD: setHold(c.b != 0); break;

		case C_SNAPSHOT:
			snap = proj;
			snapSeq.fetch_add(1, std::memory_order_release);
			break;
		default: break;
	}
}

} // namespace gb
