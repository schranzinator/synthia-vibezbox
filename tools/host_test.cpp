// Host-side test + demo renderer. Build:  g++ -O2 -std=c++14 -Wall -I.. host_test.cpp ../src/Core/Engine.cpp -o host_test
#include <cstdio>
#include <cmath>
#include <vector>
#include <cstring>
#include "../src/Core/Engine.h"
using namespace gb;

static void writeWav(const char* path, const std::vector<int16_t>& d){
	FILE* f = fopen(path, "wb"); if(!f) return;
	uint32_t dataLen = d.size() * 2, sr = kSampleRate, br = sr * 2, riff = 36 + dataLen, fmt = 16;
	uint16_t pcm = 1, ch = 1, ba = 2, bits = 16;
	fwrite("RIFF", 1, 4, f); fwrite(&riff, 4, 1, f); fwrite("WAVEfmt ", 1, 8, f); fwrite(&fmt, 4, 1, f);
	fwrite(&pcm, 2, 1, f); fwrite(&ch, 2, 1, f); fwrite(&sr, 4, 1, f); fwrite(&br, 4, 1, f);
	fwrite(&ba, 2, 1, f); fwrite(&bits, 2, 1, f); fwrite("data", 1, 4, f); fwrite(&dataLen, 4, 1, f);
	fwrite(d.data(), 2, d.size(), f); fclose(f);
}

static int fails = 0;
#define CHECK(cond, msg) do{ if(!(cond)){ printf("FAIL: %s\n", msg); fails++; } else printf("ok:   %s\n", msg); }while(0)

struct Stats { double rms = 0; int peak = 0; bool clipped = false; };
static Stats stats(const std::vector<int16_t>& d, size_t from, size_t to){
	Stats s; double acc = 0;
	for(size_t i = from; i < to && i < d.size(); i++){ int a = abs((int) d[i]); if(a > s.peak) s.peak = a; acc += (double) d[i] * d[i]; }
	s.rms = sqrt(acc / (double)(to - from)); s.clipped = s.peak >= 32767; return s;
}

// RMS of the first difference = crude high-frequency energy measure
static double hfRms(const std::vector<int16_t>& d, size_t from, size_t to){
	double acc = 0; for(size_t i = from + 1; i < to && i < d.size(); i++){ double x = (double) d[i] - d[i - 1]; acc += x * x; }
	return sqrt(acc / (double)(to - from));
}

static void run(Engine& e, std::vector<int16_t>& out, double seconds){
	int n = (int)(seconds * kSampleRate);
	size_t base = out.size(); out.resize(base + n);
	for(int i = 0; i < n; i += kBlock) e.render(&out[base + i], std::min(kBlock, n - i));
}
static void post(Engine& e, uint8_t type, uint8_t a = 0, uint8_t b = 0, int32_t v = 0, uint8_t c = 0){
	Cmd cmd; cmd.type = type; cmd.a = a; cmd.b = b; cmd.c = c; cmd.v = v; e.post(cmd);
}

int main(){
	static Engine e;     // large; keep off the stack
	e.init();
	std::vector<int16_t> out;

	// 1) silence while stopped
	run(e, out, 0.25);
	CHECK(stats(out, 0, out.size()).peak == 0, "silent when stopped");

	// 2) play pattern 0 for 4 bars (122 bpm: bar = 1.967 s)
	post(e, C_PLAY);
	run(e, out, 8.0);
	Stats s1 = stats(out, 0.25 * kSampleRate, out.size());
	printf("   pattern0: peak=%d rms=%.0f\n", s1.peak, s1.rms);
	CHECK(s1.peak > 2000, "pattern 0 is audible (master level is 1/4 of the original)");
	CHECK(s1.peak < 32767, "no hard clipping with factory mix");
	CHECK(e.isPlaying(), "transport running");
	CHECK(e.stepCounter() > 50, "step counter advances");

	// 3) timing accuracy: kick count in 8 s should be ~ bars*4
	//    count rising edges of low-frequency energy is fiddly; instead trust trigCount
	uint32_t kicks = e.trigCount(T_KICK);
	printf("   kick triggers in 8 s @122bpm: %u (expect 16..17)\n", kicks);
	CHECK(kicks >= 16 && kicks <= 17, "kick fires on every beat, sample-accurate clock");

	// 4) pattern queue switches at bar end
	post(e, C_QUEUE_PATTERN, 2);
	run(e, out, 0.05);
	CHECK(e.queuedPattern() == 2, "pattern 2 queued");
	run(e, out, 2.2);
	CHECK(e.project().curPattern == 2 && e.queuedPattern() == -1, "queued pattern applied at bar boundary");

	// 5) step editing through the command queue
	post(e, C_STEP_TOGGLE, T_KICK, 1); post(e, C_STEP_NOTE, T_KICK, 1, 1); post(e, C_STEP_NOTE, T_KICK, 1, 1);
	run(e, out, 0.02);
	CHECK(e.project().pat[2].track[T_KICK].steps[1].on(), "step toggled on");
	CHECK(e.project().pat[2].track[T_KICK].steps[1].note == 2, "note +2 via two encoder clicks");
	post(e, C_STEP_RATCHET, T_SMPL, 3); post(e, C_STEP_RATCHET, T_SMPL, 3); post(e, C_STEP_RATCHET, T_SMPL, 3);
	run(e, out, 0.02);
	CHECK(e.project().pat[2].track[T_SMPL].steps[3].ratchet == 4, "ratchet cycles 1 -> 2 -> 3 -> 4");
	post(e, C_STEP_RATCHET, T_SMPL, 3); run(e, out, 0.02);
	CHECK(e.project().pat[2].track[T_SMPL].steps[3].ratchet == 1, "... and wraps back to 1");

	// 6) euclid + rotate + length
	post(e, C_EUCLID, T_HAT, 0, 5); post(e, C_TRACK_LEN, T_HAT, 0, -4);
	run(e, out, 0.02);
	int pulses = 0; for(int i = 0; i < 16; i++) pulses += e.project().pat[2].track[T_HAT].steps[i].on();
	printf("   euclid hat pulses (len 16 -> 5): %d, len now %d\n", pulses, e.project().pat[2].track[T_HAT].length);
	CHECK(pulses == 5, "euclid(16,5) = 5 pulses");
	CHECK(e.project().pat[2].track[T_HAT].length == 12, "track length 12 (polymeter)");

	// 7) FX: every unit hammered at max settings must stay finite and bounded
	for(int u = 0; u < kFxUnits; u++){
		post(e, C_FX_SET, u, 0, 1); post(e, C_FX_SET, u, 1, 255); post(e, C_FX_SET, u, 2, 200);
		if(u != FX_DELAY) post(e, C_FX_SET, u, 3, 200);
		run(e, out, 1.5);
		Stats st = stats(out, out.size() - (size_t)(1.0 * kSampleRate), out.size());
		char msg[96]; snprintf(msg, sizeof msg, "fx unit %d extreme settings bounded (peak %d, rms %.0f)", u, st.peak, st.rms);
		CHECK(st.peak > 100 && st.peak <= 32767, msg);
		// restore sane values
		post(e, C_FX_SET, u, 1, u == FX_FILTER ? 255 : 90); post(e, C_FX_SET, u, 2, 100);
		if(u == FX_DRIVE || u == FX_CRUSH || u == FX_FILTER) post(e, C_FX_SET, u, 0, 0);
		run(e, out, 0.2);
	}

	// 8) performance: stutter, filter drop, throw
	post(e, C_PUNCH, PUNCH_STUTTER, 1, 24); run(e, out, 1.0); CHECK(e.stutterOn(), "stutter engaged");
	post(e, C_PUNCH, PUNCH_STUTTER, 0); run(e, out, 0.5); CHECK(!e.stutterOn(), "stutter released");
	post(e, C_PUNCH, PUNCH_FILTER_DROP, 1); run(e, out, 1.2);
	double dropHf = hfRms(out, out.size() - (size_t)(0.5 * kSampleRate), out.size());
	post(e, C_PUNCH, PUNCH_FILTER_DROP, 0); run(e, out, 1.0);
	double openHf = hfRms(out, out.size() - (size_t)(0.5 * kSampleRate), out.size());
	printf("   filter drop HF energy=%.0f  released HF energy=%.0f\n", dropHf, openHf);
	CHECK(dropHf < openHf * 0.4, "filter drop removes highs and releases back");
	post(e, C_PUNCH, PUNCH_THROW, 1); run(e, out, 1.0); post(e, C_PUNCH, PUNCH_THROW, 0); run(e, out, 0.5);

	// 9) live trigger + record quantise + note repeat
	post(e, C_STOP); run(e, out, 0.5);
	Stats quiet = stats(out, out.size() - (size_t)(0.3 * kSampleRate), out.size());
	printf("   after stop (tail) rms=%.0f\n", quiet.rms);
	uint32_t before = e.trigCount(T_SNARE);
	post(e, C_TRIG, T_SNARE, 110, 0); run(e, out, 0.3);
	CHECK(e.trigCount(T_SNARE) == before + 1, "live pad triggers voice while stopped");
	before = e.trigCount(T_HAT);
	post(e, C_REPEAT, T_HAT, 1, 24 | ((0 + 64) << 16), 100); run(e, out, 1.0); post(e, C_REPEAT, T_HAT, 0);
	uint32_t reps = e.trigCount(T_HAT) - before;
	printf("   hat note-repeat 1/16 for 1 s @122: %u hits (expect ~8)\n", reps);
	CHECK(reps >= 7 && reps <= 9, "note repeat 1/16 rate correct");

	post(e, C_SET_PATTERN, 4); post(e, C_REC_TOGGLE); post(e, C_PLAY); run(e, out, 0.4);
	post(e, C_TRIG, T_CLAP, 120, 0); run(e, out, 0.1); post(e, C_TRIG, T_KICK, 127, 0);
	run(e, out, 2.2);
	int rec = 0; for(int t = 0; t < kTracks; t++) for(int i = 0; i < 16; i++) rec += e.project().pat[4].track[t].steps[i].on();
	CHECK(rec == 2, "two live hits recorded (quantised) into empty pattern 4");
	post(e, C_REC_TOGGLE); post(e, C_STOP); run(e, out, 0.1);

	// 10) song mode: chain pattern 0 x2 then pattern 2
	post(e, C_SET_PATTERN, 0); post(e, C_CHAIN_ADD, 0); post(e, C_CHAIN_ADD, 0); post(e, C_CHAIN_ADD, 2); post(e, C_SONG_TOGGLE);
	run(e, out, 0.02);
	CHECK(e.project().chainLen == 2 && e.project().chain[0].reps == 2, "chain collapses repeated pattern into reps");
	post(e, C_PLAY); run(e, out, 1.0);
	CHECK(e.project().curPattern == 0, "song starts on chain[0]");
	run(e, out, 2.0 * 1.967);                            // after 2 bars -> pattern 2
	CHECK(e.project().curPattern == 2, "song advances to pattern 2 after 2 reps");
	post(e, C_STOP);

	// 11) snapshot / CRC round trip
	post(e, C_SNAPSHOT); run(e, out, 0.02);
	CHECK(e.snapshotSeq() == 1 && e.snapshot().bpm == e.project().bpm, "snapshot request copies the project");

	// 12) tempo extremes keep the clock sane
	post(e, C_BPM_ADJ, 0, 0, -500); post(e, C_PLAY); run(e, out, 1.0);
	CHECK(e.project().bpm == 40, "bpm clamps at 40");
	post(e, C_BPM_ADJ, 0, 0, 500); run(e, out, 1.0);
	CHECK(e.project().bpm == 240, "bpm clamps at 240");
	post(e, C_STOP);

	// 13) NaN / inf scan over everything rendered
	bool bad = false;  // int16 can't be NaN, but a NaN->int cast would show as INT_MIN pattern; check for stuck DC
	long dc = 0; for(size_t i = 0; i < out.size(); i++) dc += out[i];
	if(fabs((double) dc / out.size()) > 200) bad = true;
	CHECK(!bad, "no DC offset / NaN lock-up across the whole run");

	// 13b) sampler track: default sample, pitch, start offset, hold protocol
	{
		Engine* g = new Engine(); g->init();
		CHECK(g->sample().len > 8000 && g->sample().data != nullptr, "default pluck sample is loaded at init");
		// replace the sample with a 1 kHz sine (0.5 s) and measure playback pitch
		SampleBank& b = g->sample();
		for(uint32_t i = 0; i < 12000; i++) b.data[i] = mulawEncode((int16_t)(20000 * sin(2 * 3.14159265 * 1000.0 * i / kSampleRate)));
		b.len = 12000;
		Project pr; loadFactoryProject(pr);
		for(int p2 = 0; p2 < kPatterns; p2++) for(int t = 0; t < kTracks; t++) for(int st = 0; st < 16; st++) pr.pat[p2].track[t].steps[st] = Step();
		pr.sound[T_SMPL].p[P_DECAY] = 255; pr.sound[T_SMPL].p[P_TONE] = 255; pr.sound[T_SMPL].p[P_MOD] = 0;
		pr.sound[T_SMPL].p[P_LEVEL] = 200; pr.sound[T_SMPL].p[P_DUCK] = 0;
		for(int u = 0; u < kFxUnits; u++) pr.fx[u].on = 0;
		g->setProject(pr);
		auto zc = [&](double secs, int note){
			std::vector<int16_t> o; post(*g, C_STOP); run(*g, o, 0.6);
			o.clear(); post(*g, C_TRIG, T_SMPL, 120, note); run(*g, o, secs);
			size_t a = (size_t)(0.02 * kSampleRate), z = o.size() - 1; int c = 0;
			for(size_t i = a + 1; i < z; i++) if((o[i - 1] < 0) != (o[i] < 0)) c++;
			return c / 2.0 / ((double)(z - a) / kSampleRate);
		};
		double f0 = zc(0.2, 0), f12 = zc(0.2, 12), fm12 = zc(0.2, -12);
		printf("   sampler pitch: 0 st -> %.0f Hz, +12 st -> %.0f Hz, -12 st -> %.0f Hz\n", f0, f12, fm12);
		CHECK(fabs(f0 - 1000) < 40 && fabs(f12 - 2000) < 80 && fabs(fm12 - 500) < 25, "sampler pitch follows the step note (octaves)");

		// start offset: lock = 255 -> 70 % into the sample -> much shorter playback
		std::vector<int16_t> o; post(*g, C_STOP); run(*g, o, 0.6); o.clear();
		pr.sound[T_SMPL].p[P_MOD] = 255; g->setProject(pr);
		post(*g, C_TRIG, T_SMPL, 120, 0); run(*g, o, 0.5);
		int last = 0; for(size_t i = 0; i < o.size(); i++) if(abs(o[i]) > 500) last = (int) i;
		printf("   with MOD=255 the sample ends after %.3f s (full length 0.5 s)\n", last / (double) kSampleRate);
		CHECK(last < 0.25 * kSampleRate && last > 0.10 * kSampleRate, "MOD starts playback 70 % into the sample");
		pr.sound[T_SMPL].p[P_MOD] = 0; g->setProject(pr);

		// hold: silent, no triggering, buffers freed, then everything comes back
		post(*g, C_HOLD, 0, 1); o.clear(); run(*g, o, 0.2);
		CHECK(g->isHeld(), "hold acknowledged by the audio thread");
		o.clear(); post(*g, C_TRIG, T_SMPL, 120, 0); post(*g, C_TRIG, T_KICK, 120, 0); run(*g, o, 0.3);
		CHECK(stats(o, (size_t)(0.1 * kSampleRate), o.size()).peak < 50, "engine is silent while held");
		post(*g, C_HOLD, 0, 0); o.clear(); run(*g, o, 0.2);
		CHECK(!g->isHeld(), "hold released");
		o.clear(); post(*g, C_TRIG, T_KICK, 120, 0); run(*g, o, 0.3);
		CHECK(stats(o, 0, o.size()).peak > 3000, "audio returns after hold");
		post(*g, C_FX_SET, FX_DELAY, 0, 1); post(*g, C_FX_SET, FX_DELAY, 2, 200); post(*g, C_PARAM_SET, T_KICK, P_DELAY, 255);
		o.clear(); post(*g, C_TRIG, T_KICK, 120, 0); run(*g, o, 1.0);
		CHECK(stats(o, (size_t)(0.6 * kSampleRate), o.size()).peak > 100, "delay buffer was re-created after hold");
		delete g;
	}

	// 13c) a hold that is never released (hung download) ends by itself, effects come back
	{
		Engine* g = new Engine(); g->init();
		std::vector<int16_t> o;
		post(*g, C_HOLD, 0, 1); run(*g, o, 0.2);
		CHECK(g->isHeld() && !g->fxBuffersOk(), "hold frees the effect buffers");
		run(*g, o, 152.0);
		CHECK(!g->isHeld() && g->fxBuffersOk(), "hold watchdog releases a stuck hold after 150 s and re-creates the buffers");
		delete g;
	}

	// 13d) with PSRAM the hold only mutes: effect buffers stay allocated
	{
		mem::fakePsram() = true;
		Engine* g = new Engine(); g->init();
		CHECK(g->sample().cap == kSampleMaxSamplesPsram, "PSRAM build allocates the 6 s sample buffer");
		std::vector<int16_t> o;
		post(*g, C_HOLD, 0, 1); run(*g, o, 0.3);
		CHECK(g->isHeld() && g->fxBuffersOk(), "with PSRAM the hold does not free the effect buffers");
		post(*g, C_HOLD, 0, 0); run(*g, o, 0.2);
		CHECK(!g->isHeld() && g->fxBuffersOk(), "hold released, effects intact");
		delete g;
		mem::fakePsram() = false;
	}

	// 14) sanitize must tame garbage and the engine must survive it
	{
		static Project junk; memset((void*)&junk, 0xFF, sizeof junk);
		sanitize(junk);
		Engine* g = new Engine(); g->init(); g->setProject(junk);
		std::vector<int16_t> gout; post(*g, C_PLAY); run(*g, gout, 1.0);
		CHECK(junk.bpm == 240 && junk.pat[3].track[2].length == 16, "sanitize clamps 0xFF garbage");
		CHECK(stats(gout, 0, gout.size()).peak <= 32767, "engine survives sanitised garbage project");
		delete g;
	}
	static Project crcA; loadFactoryProject(crcA); static Project crcB = crcA;
	CHECK(crc32(&crcA, offsetof(Project, crc)) == crc32(&crcB, offsetof(Project, crc)), "crc stable across struct copies");

	// demo render: factory song
	Engine* d = new Engine(); d->init();
	std::vector<int16_t> demo;
	post(*d, C_FX_SET, FX_FILTER, 0, 1);
	post(*d, C_CHAIN_ADD, 0); post(*d, C_CHAIN_ADD, 0); post(*d, C_CHAIN_ADD, 1); post(*d, C_CHAIN_ADD, 2); post(*d, C_SONG_TOGGLE);
	post(*d, C_PLAY);
	run(*d, demo, 8 * 1.967);
	writeWav("demo.wav", demo);
	Stats ds = stats(demo, 0, demo.size());
	printf("demo.wav: %zu samples, peak=%d rms=%.0f\n", demo.size(), ds.peak, ds.rms);

	printf("\n%s (%d failures)\n", fails ? "FAILED" : "ALL PASSED", fails);
	return fails ? 1 : 0;
}
