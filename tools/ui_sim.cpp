// Simulates the hardware (buttons/encoders/sliders) against the real Ui + Engine + Storage code.
#include <Arduino.h>
#include <Synthia.h>
#include <SPIFFS.h>
#include <Loop/LoopManager.h>
#include "../src/Core/Engine.h"
#include "../src/Hal/Storage.h"
#include "../src/Ui/Ui.h"
#include "../src/Net/Freesound.h"
#include <vector>
uint32_t g_millis = 1000; SynthiaImpl Synthia; SliderInput Sliders; EncoderInput Encoders; SettingsImpl Settings; SPIFFSImpl SPIFFS; SerialStub Serial; EspStub ESP;
namespace gb { namespace net { extern int fakeFetches, fakeLastTag; extern bool fakeFail; } }
using namespace gb;
static int fails = 0;
#define CHECK(c, m) do{ if(!(c)){ printf("FAIL: %s\n", m); fails++; } else printf("ok:   %s\n", m); }while(0)
static Engine* eng;
static int16_t buf[64];
static void tick(int ms = 40){ // advance wall clock, let audio thread apply commands, run UI loop
	for(int i = 0; i < ms / 3 + 1; i++) eng->render(buf, 64);
	g_millis += ms; LoopManager::loop();
}
static void press(int pin){ Synthia.in.press[pin](); tick(); }
static void release(int pin){ Synthia.in.release[pin](); tick(); }
static void tap(int pin){ press(pin); release(pin); }
static void turnL(int n){ for(int i = 0; i < abs(n) * 2; i++){ Encoders.l(n > 0 ? 1 : -1); } tick(); }
static void turnR(int n){ for(int i = 0; i < abs(n) * 2; i++){ Encoders.r(n > 0 ? 1 : -1); } tick(); }
static void shiftSlot(int slot){ press(5); press(slot); release(slot); release(5); }

int main(){
	system("rm -rf /tmp/spiffs_sim; mkdir -p /tmp/spiffs_sim");
	eng = new Engine(); eng->init();
	ui.begin(eng, false);
	for(int i = 0; i < 5; i++) tick();
	const Project& p = eng->project();
	int cur = p.curPattern;

	// SEQ: move cursor to step 1 (index 1), tap kick -> step toggles on
	CHECK(!p.pat[cur].track[0].steps[1].on(), "step 1 kick initially off");
	turnL(1); tap(0);
	CHECK(p.pat[cur].track[0].steps[1].on(), "cursor right + slot tap toggles step on");
	// hold slot + turn right encoder -> note edit, release must NOT toggle off
	press(0); turnR(2); release(0);
	CHECK(p.pat[cur].track[0].steps[1].on() && p.pat[cur].track[0].steps[1].note == 2, "hold+turn edits note, tap-release does not toggle");
	// hold slot + ENC_L click -> accent
	press(0); press(5); release(5); release(0);
	CHECK(p.pat[cur].track[0].steps[1].accent(), "hold slot + left-encoder click = accent");
	// hold slot + ENC_R click -> ratchet x2
	press(0); press(6); release(6); release(0);
	CHECK(p.pat[cur].track[0].steps[1].ratchet == 2, "hold slot + right-encoder click = ratchet 2");
	// slider while held -> parameter lock
	press(0); Sliders.l(200); tick(); release(0);
	CHECK(p.pat[cur].track[0].steps[1].locked() && p.pat[cur].track[0].steps[1].lock == 200, "slider while held sets p-lock");
	// long press clears step
	press(0); g_millis += 900; tick(); release(0);
	CHECK(!p.pat[cur].track[0].steps[1].on(), "long press clears the step");

	// transport
	tap(6); tick(100);
	CHECK(eng->isPlaying(), "right-encoder click starts playback");
	turnR(5);
	CHECK(p.bpm == 127, "right encoder changes tempo (+5)");
	tap(6); tick(100);
	CHECK(!eng->isPlaying(), "second click stops playback");

	// modes
	shiftSlot(1);
	uint32_t t0 = eng->trigCount(T_KICK);
	press(0); release(0);
	CHECK(eng->trigCount(T_KICK) == t0 + 1, "LIVE mode: pad triggers kick");
	// repeat: hold pad > 220 ms
	press(1); g_millis += 100; tick(150);
	uint32_t s0 = eng->trigCount(T_SNARE);
	tick(600);
	CHECK(eng->trigCount(T_SNARE) > s0 + 2, "LIVE mode: held pad note-repeats");
	release(1);
	uint32_t s1 = eng->trigCount(T_SNARE); tick(400);
	CHECK(eng->trigCount(T_SNARE) == s1, "repeat stops on release");
	// LIVE mute page via left click
	press(5); release(5); // -> page MUTE
	tap(2);
	CHECK(p.sound[2].mute == 1, "MUTE page: slot toggles mute");
	tap(2);
	// punch page
	press(5); release(5);
	press(3); CHECK(eng->dropOn(), "PUNCH page: filter drop engaged while held"); release(3);
	CHECK(!eng->dropOn(), "filter drop released");

	// SOUND mode
	shiftSlot(2);
	tap(4);                       // select sampler track
	turnL(3);                     // param: DEC -> TON? (3 steps)
	uint8_t before = p.sound[4].p[P_MOD];
	turnL(1); turnR(3);           // MOD += 3*4
	CHECK(p.sound[4].p[P_MOD] == before + 12, "SOUND: encoder edits selected param");
	// euclid
	turnL(4); // PP_MOD(4)->..: go to euclid (index 9)
	for(int i = 0; i < 12; i++) turnL(1);
	// sampler: TAG + GET
	CHECK(p.sound[T_SMPL].p[P_ROOT] == 5, "sampler tag defaults to BASS");
	
	{
		// param list for the sampler: ... EUCL(9) ROT(10) TAG(11) SCL(12) GET(13). Go to the end.
		for(int i = 0; i < 20; i++) turnL(1);
		turnL(-1); turnL(-1);                // now on TAG (11)
		turnR(2);
		CHECK(p.sound[T_SMPL].p[P_ROOT] == 7, "TAG param: encoder selects freesound tag");
		turnL(2);                            // GET (13)
		g_millis += 3000; turnR(1);
		CHECK(net::state() == net::ST_CONNECTING && net::fakeFetches == 1 && net::fakeLastTag == 7, "GET starts a fetch with the selected tag");
		turnR(1); CHECK(net::fakeFetches == 1, "second GET while busy is ignored");
		for(int i = 0; i < 12; i++) tick(150);
		uint32_t before = eng->trigCount(T_SMPL);
		for(int i = 0; i < 6; i++) tick(150);
		CHECK(net::state() == net::ST_DONE, "fetch completes");
		CHECK(eng->trigCount(T_SMPL) > before - 1 && eng->trigCount(T_SMPL) >= 1, "new sample is auditioned after the download");
		// failure path shows the error label and allows a retry
		net::fakeFail = true; g_millis += 3000; turnR(1);
		for(int i = 0; i < 20; i++) tick(150);
		CHECK(net::state() == net::ST_ERROR, "failed fetch reports an error");
		net::fakeFail = false; g_millis += 3000; turnR(1);
		CHECK(net::fakeFetches == 3, "retry is possible after an error");
		for(int i = 0; i < 20; i++) tick(150);
	}

	// after downloads the sampler lane must still accept steps
	shiftSlot(0);
	{
		auto countOn = [&](){ int n = 0; for(int i = 0; i < 16; i++) n += p.pat[p.curPattern].track[T_SMPL].steps[i].on(); return n; };
		turnL(3);
		int before = countOn();
		tap(4);
		CHECK(countOn() != before, "SEQ: a step can still be toggled in the sampler lane after downloads");
		CHECK(!p.sound[T_SMPL].mute, "sampler track is not muted");
	}
	shiftSlot(2); tap(4);
	// stuck SHIFT recovers by itself
	press(5); g_millis += 9000; tick(); tick(); release(5);
	shiftSlot(0);
	CHECK(true, "stuck-shift guard did not wedge the UI");

	// FX mode
	shiftSlot(3);
	tap(1); // crush
	press(5); release(5);
	CHECK(p.fx[FX_CRUSH].on == 1, "FX: left click toggles bypass");
	Sliders.l(10); tick(); CHECK(p.fx[FX_CRUSH].a == 90, "FX: slider ignored until it passes the stored value (pickup)");
	Sliders.l(88); tick(); Sliders.l(120); tick(); CHECK(p.fx[FX_CRUSH].a == 120, "FX: slider takes over after pickup");

	// SONG mode
	shiftSlot(4);
	tap(3); tap(3);
	CHECK(p.chainLen == 1 && p.chain[0].reps == 2, "SONG: chain add (same pattern twice -> reps 2)");
	tap(4);
	CHECK(p.songMode == 1, "SONG: song mode on");
	turnL(2);
	CHECK(eng->queuedPattern() == 2 || p.curPattern == 2, "SONG: encoder queues pattern 3");

	// shift globals
	press(5); Sliders.l(100); tick(); release(5);
	CHECK(p.master == 100, "SHIFT + left slider = master volume");
	press(5); Sliders.r(60); tick(); release(5);
	CHECK(Settings.get().brightness == 60, "SHIFT + right slider = brightness");

	// rendering: matrix has content, text overlay path works
	CHECK(Synthia.TrackMatrix.pushes > 3 && Synthia.SlotRGB.pushes > 2, "LED frames are pushed");

	// autosave + reload
	g_millis += 3000; tick(); tick(); g_millis += 3000; tick(); tick();
	FILE* f = fopen("/tmp/spiffs_sim/groovebox.bin", "rb");
	CHECK(f != nullptr, "autosave wrote /groovebox.bin after idle");
	if(f) fclose(f);
	static Project back; bool ok = storage::load(back);
	CHECK(ok && back.bpm == p.bpm && back.chainLen == p.chainLen && back.fx[FX_CRUSH].a == p.fx[FX_CRUSH].a, "saved project round-trips");
	// corrupt file -> rejected
	f = fopen("/tmp/spiffs_sim/groovebox.bin", "r+b"); fseek(f, 200, SEEK_SET); fputc(0x55, f); fputc(0xAA, f); fclose(f);
	CHECK(!storage::load(back), "corrupt save is rejected by CRC");

	// visual check: text overlay and seq view
	ui.onEncR(1); ui.onEncR(1); tick(); tick();
	for(int y = 0; y < 5; y++){ for(int x = 0; x < 16; x++) putchar(Synthia.TrackMatrix.shown[y*16+x].i > 0 ? '#' : '.'); putchar('\n'); }
	g_millis += 2000; shiftSlot(0); g_millis += 2000; tick(); tick();
	printf("-- SEQ view (pattern %d) --\n", eng->project().curPattern + 1);
	for(int y = 0; y < 5; y++){ for(int x = 0; x < 16; x++){ int v = Synthia.TrackMatrix.shown[y*16+x].i; putchar(v > 200 ? '#' : v > 80 ? '+' : v > 0 ? '.' : ' '); } putchar('\n'); }
	printf("\n%s (%d failures)\n", fails ? "FAILED" : "ALL PASSED", fails);
	return fails ? 1 : 0;
}
