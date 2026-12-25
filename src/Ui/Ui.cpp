#include "Ui.h"
#include <Synthia.h>
#include <Loop/LoopManager.h>
#include "../Hal/Storage.h"
#include "../Net/Freesound.h"
#include "../Hal/SampleStore.h"

namespace gb {

Ui ui;

// ---- tunables -----------------------------------------------------------------------------------
// Encoder edges per logical step. The Synthia encoders emit 2 edges per detent. Set to 1 if turning
// feels sluggish, 4 if it feels jumpy.
static const int kEncDivider = 2;
static const uint32_t kLongPressMs = 700;
static const uint32_t kRepeatDelayMs = 220;

static const uint8_t kTrackColor[kTracks][3] = {
	{255, 30, 20}, {255, 150, 0}, {0, 200, 255}, {255, 0, 200}, {40, 255, 40}
};
static const uint8_t kFxColor[kFxUnits][3] = {
	{255, 90, 0}, {200, 0, 255}, {0, 255, 150}, {0, 120, 255}, {130, 130, 255}
};
static const uint8_t kWhite[3] = { 255, 255, 255 };
static const uint8_t kRed[3]   = { 255, 0, 0 };
static const uint8_t kSongColor[5][3] = {
	{0, 80, 255}, {0, 220, 255}, {255, 0, 0}, {255, 220, 0}, {0, 255, 60}
};
static const uint8_t kPunchColor[5][3] = {
	{0, 120, 255}, {0, 120, 255}, {0, 120, 255}, {255, 200, 0}, {255, 0, 200}
};

struct Rate { const char* name; int ticks; };
static const Rate kRates[7] = {
	{ "1/8", 48 }, { "1/8T", 32 }, { "1/16", 24 }, { "1/16T", 16 }, { "1/32", 12 }, { "1/32T", 8 }, { "OFF", 0 }
};
static const char* kModeNames[kNumModes] = { "SEQ", "LIVE", "SND", "FX", "SONG" };

// ---- 3x5 pixel font (rows are 3 bits, MSB = left pixel) --------------------------------------
#define G(a, b, c, d, e) (uint16_t)(((a) << 12) | ((b) << 9) | ((c) << 6) | ((d) << 3) | (e))
static uint16_t glyph(char ch){
	switch(ch){
		case '0': return G(7,5,5,5,7); case '1': return G(2,6,2,2,7); case '2': return G(7,1,7,4,7);
		case '3': return G(7,1,7,1,7); case '4': return G(5,5,7,1,1); case '5': return G(7,4,7,1,7);
		case '6': return G(7,4,7,5,7); case '7': return G(7,1,2,2,2); case '8': return G(7,5,7,5,7);
		case '9': return G(7,5,7,1,7);
		case 'A': return G(2,5,7,5,5); case 'B': return G(6,5,6,5,6); case 'C': return G(3,4,4,4,3);
		case 'D': return G(6,5,5,5,6); case 'E': return G(7,4,6,4,7); case 'F': return G(7,4,6,4,4);
		case 'G': return G(3,4,5,5,3); case 'H': return G(5,5,7,5,5); case 'I': return G(7,2,2,2,7);
		case 'J': return G(1,1,1,5,2); case 'K': return G(5,5,6,5,5); case 'L': return G(4,4,4,4,7);
		case 'M': return G(5,7,7,5,5); case 'N': return G(6,5,5,5,5); case 'O': return G(2,5,5,5,2);
		case 'P': return G(6,5,6,4,4); case 'Q': return G(2,5,5,6,3); case 'R': return G(6,5,6,5,5);
		case 'S': return G(3,4,2,1,6); case 'T': return G(7,2,2,2,2); case 'U': return G(5,5,5,5,7);
		case 'V': return G(5,5,5,5,2); case 'W': return G(5,5,7,7,5); case 'X': return G(5,5,2,5,5);
		case 'Y': return G(5,5,2,2,2); case 'Z': return G(7,1,2,4,7);
		case '-': return G(0,0,7,0,0); case '+': return G(0,2,7,2,0); case '.': return G(0,0,0,0,2);
		case '/': return G(1,1,2,4,4); case '#': return G(5,7,5,7,5);
		default: return 0;
	}
}

static inline bool blink0(uint32_t now){ return (now / 400) & 1; }
static inline int clampi(int v, int lo, int hi){ return v < lo ? lo : (v > hi ? hi : v); }

// ---- static input shims -----------------------------------------------------------------------
#define SLOT_SHIM(N) static void slotDown##N(){ ui.onSlot(N, true); } static void slotUp##N(){ ui.onSlot(N, false); }
SLOT_SHIM(0) SLOT_SHIM(1) SLOT_SHIM(2) SLOT_SHIM(3) SLOT_SHIM(4)
static void encLDown(){ ui.onEncLBtn(true); }
static void encLUp(){ ui.onEncLBtn(false); }
static void encRDown(){ ui.onEncRBtn(true); }
static void encRUp(){ ui.onEncRBtn(false); }
static void encLTurn(int8_t d){ ui.onEncL(d); }
static void encRTurn(int8_t d){ ui.onEncR(d); }
static void sliderL(uint8_t v){ ui.onSliderL(v); }
static void sliderR(uint8_t v){ ui.onSliderR(v); }

// ---- setup ------------------------------------------------------------------------------------
void Ui::begin(Engine* engine, bool projectLoaded){
	eng = engine;
	cur.clear(); shown.clear();

	Input* in = Synthia.getInput();
	in->setBtnPressCallback(BTN_1, slotDown0); in->setBtnReleaseCallback(BTN_1, slotUp0);
	in->setBtnPressCallback(BTN_2, slotDown1); in->setBtnReleaseCallback(BTN_2, slotUp1);
	in->setBtnPressCallback(BTN_3, slotDown2); in->setBtnReleaseCallback(BTN_3, slotUp2);
	in->setBtnPressCallback(BTN_4, slotDown3); in->setBtnReleaseCallback(BTN_4, slotUp3);
	in->setBtnPressCallback(BTN_5, slotDown4); in->setBtnReleaseCallback(BTN_5, slotUp4);
	in->setBtnPressCallback(BTN_ENC_L, encLDown); in->setBtnReleaseCallback(BTN_ENC_L, encLUp);
	in->setBtnPressCallback(BTN_ENC_R, encRDown); in->setBtnReleaseCallback(BTN_ENC_R, encRUp);
	Encoders.setLeftEncCallback(encLTurn);
	Encoders.setRightEncCallback(encRTurn);
	Sliders.setLeftPotCallback(sliderL);
	Sliders.setRightPotCallback(sliderR);

	applyBrightness();
	animateBoot();

	lastEditSeq = eng->editSeq();
	lastSnapSeq = eng->snapshotSeq();
	for(int t = 0; t < kTracks; t++) lastTrig[t] = eng->trigCount(t);
	dirty = !projectLoaded;   // first boot: persist the factory project once the box is idle
	dirtyAt = millis();
	showText(kModeNames[mode], 900);

	net::setStatusCallback([](){ ui.dumpStatus(); });
	LoopManager::addListener(this);
}

void Ui::animateBoot(){
	Matrix& m = Synthia.TrackMatrix;
	for(int x = 0; x < 20; x++){
		m.clear();
		for(int k = 0; k < 4; k++){
			int cx = x - k;
			if(cx < 0 || cx > 15) continue;
			for(int y = 0; y < 5; y++) m.drawPixel(cx, y, MatrixPixel{ 255, 255, 255, (uint8_t)(255 >> (k * 2)) });
		}
		m.push();
		delay(22);
	}
	m.clear(); m.push();
}

void Ui::applyBrightness(){
	const uint8_t b = Settings.get().brightness;
	Synthia.getCharlie().setBrightness((uint8_t) map(b, 0, 255, 50, 150));
	Synthia.SlotRGB.setBrightness(b);
	Synthia.TrackRGB.setBrightness(b);
}

void Ui::send(uint8_t type, uint8_t a, uint8_t b, int32_t v, uint8_t c){
	Cmd cmd; cmd.type = type; cmd.a = a; cmd.b = b; cmd.c = c; cmd.v = v;
	eng->post(cmd);
}

void Ui::showText(const char* s, uint32_t ms){
	size_t i = 0;
	for(; s[i] && i < sizeof(overlay) - 1; i++){
		char ch = s[i];
		overlay[i] = (ch >= 'a' && ch <= 'z') ? (char)(ch - 32) : ch;
	}
	overlay[i] = 0;
	overlayUntil = millis() + ms;
}

void Ui::resetPickups(){ pickL.armed = false; pickR.armed = false; }

void Ui::setMode(Mode m){
	// release anything that is held so nothing sticks across modes
	for(int n = 0; n < kTracks; n++){
		if(repeating[n]){ send(C_REPEAT, n, 0); repeating[n] = false; }
		if(mode == M_LIVE && livePage == 2 && (heldMask & (1 << n))){
			if(n < 3) send(C_PUNCH, PUNCH_STUTTER, 0);
			else if(n == 3) send(C_PUNCH, PUNCH_FILTER_DROP, 0);
			else send(C_PUNCH, PUNCH_THROW, 0);
		}
	}
	heldMask = 0;
	mode = m;
	resetPickups();
	showText(kModeNames[m], 900);
}

// ---- input: slots ---------------------------------------------------------------------------------
int Ui::lowestHeld() const {
	for(int n = 0; n < kTracks; n++) if(heldMask & (1 << n)) return n;
	return -1;
}

void Ui::onSlot(uint8_t n, bool down){
	if(n >= kTracks) return;
	const uint32_t now = millis();

	if(down){
		if(shiftDown){
			shiftUsed = true;
			slotConsumed[n] = true;
			setMode((Mode) n);
			return;
		}
		heldMask |= (uint8_t)(1 << n);
		slotDownAt[n] = now;
		slotEdited[n] = false;
		slotConsumed[n] = false;
	}else{
		if(!(heldMask & (1 << n))){ slotConsumed[n] = false; return; }  // press was eaten by a shift combo
	}

	switch(mode){
		case M_SEQ:   handleSeqSlot(n, down); break;
		case M_LIVE:  handleLiveSlot(n, down); break;
		case M_SOUND: handleSoundSlot(n, down); break;
		case M_FX:    handleFxSlot(n, down); break;
		case M_SONG:  handleSongSlot(n, down); break;
		default: break;
	}
	if(!down) heldMask &= (uint8_t) ~(1 << n);
}

void Ui::handleSeqSlot(uint8_t n, bool down){
	const Project& p = eng->project();
	if(down){
		if(!eng->isPlaying()){   // audition while stopped so tapping steps is audible
			int note = p.pat[p.curPattern].track[n].steps[cursorStep].note;
			send(C_TRIG, n, 90, note);
		}
	}else if(!slotEdited[n]){
		uint32_t held = millis() - slotDownAt[n];
		if(held >= kLongPressMs) send(C_STEP_CLEAR, n, cursorStep);
		else send(C_STEP_TOGGLE, n, cursorStep);
	}
}

// what: 0 note, 1 probability, 2 accent, 3 ratchet/slide cycle
void Ui::editHeldStep(int what, int delta){
	const Project& p = eng->project();
	for(int n = 0; n < kTracks; n++){
		if(!(heldMask & (1 << n))) continue;
		const Step& st = p.pat[p.curPattern].track[n].steps[cursorStep];
		if(!slotEdited[n] && !st.on()) send(C_STEP_TOGGLE, n, cursorStep);   // editing an empty step switches it on
		slotEdited[n] = true;
		switch(what){
			case 0: send(C_STEP_NOTE, n, cursorStep, delta); break;
			case 1: send(C_STEP_PROB, n, cursorStep, delta); break;
			case 2: send(C_STEP_ACCENT, n, cursorStep); break;
			case 3: send(C_STEP_RATCHET, n, cursorStep); break;
		}
	}
}

void Ui::handleLiveSlot(uint8_t n, bool down){
	if(livePage == 0){
		if(down){
			int note = (n == T_SMPL) ? liveNote : 0;
			send(C_TRIG, n, 90, note);
		}else if(repeating[n]){
			send(C_REPEAT, n, 0);
			repeating[n] = false;
		}
	}else if(livePage == 1){
		if(down) send(C_MUTE_TOGGLE, n);
	}else{
		const uint8_t kind = n < 3 ? PUNCH_STUTTER : (n == 3 ? PUNCH_FILTER_DROP : PUNCH_THROW);
		const int ticks = n == 0 ? 96 : (n == 1 ? 48 : 24);
		send(C_PUNCH, kind, down ? 1 : 0, ticks);
	}
}

void Ui::handleSoundSlot(uint8_t n, bool down){
	if(!down) return;
	soundTrack = n;
	soundParam = clampi(soundParam, 0, pageParamCount(n) - 1);
	resetPickups();
	send(C_TRIG, n, 100, 0);   // audition
}

void Ui::handleFxSlot(uint8_t n, bool down){
	if(!down) return;
	fxUnit = n;
	resetPickups();
}

void Ui::handleSongSlot(uint8_t n, bool down){
	const Project& p = eng->project();
	const uint32_t held = millis() - slotDownAt[n];
	switch(n){
		case 0: if(down){ send(C_PAT_COPY); showText("COPY"); } break;
		case 1: if(down){ send(C_PAT_PASTE); showText("PSTE"); } break;
		case 2:
			if(!down){
				if(held >= kLongPressMs){ send(C_PAT_CLEAR); showText("CLR"); }
				else showText("HOLD");
			}
			break;
		case 3:
			if(!down){
				if(held >= kLongPressMs){ send(C_CHAIN_CLEAR); showText("CLR"); }
				else { send(C_CHAIN_ADD, p.curPattern); showText("ADD"); }
			}
			break;
		case 4:
			if(down){
				if(p.chainLen == 0) showText("NONE");
				else { send(C_SONG_TOGGLE); showText(p.songMode ? "OFF" : "SONG"); }
			}
			break;
	}
}

// ---- input: encoders ------------------------------------------------------------------------------
void Ui::startFetch(){
	if(millis() - fetchEndedAt < 2500) return;          // encoder bounce right after a download must not start the next one
	const net::State st = net::state();
	if(fetchActive || st == net::ST_CONNECTING || st == net::ST_SEARCHING || st == net::ST_DOWNLOADING){ showText("BUSY"); return; }
	if(net::fetch(eng->project().sound[T_SMPL].p[P_ROOT])){ fetchActive = true; fetchStartedAt = millis(); showText("WIFI", 400); }
	else showText("BUSY");   // only when a download is really still running
}

void Ui::onEncLBtn(bool down){
	if(down){
		shiftDown = true;
		shiftSince = millis();
		shiftUsed = false;
		if(heldMask && mode == M_SEQ){     // slot already held: this is "accent"
			editHeldStep(2, 0);
			shiftUsed = true;
		}
	}else{
		if(shiftDown && !shiftUsed) leftClick();
		shiftDown = false;
	}
}

void Ui::leftClick(){
	const Project& p = eng->project();
	switch(mode){
		case M_LIVE: {
			for(int n = 0; n < kTracks; n++) if(repeating[n]){ send(C_REPEAT, n, 0); repeating[n] = false; }
			livePage = (livePage + 1) % 3;
			static const char* names[3] = { "PAD", "MUTE", "PNCH" };
			showText(names[livePage]);
			break;
		}
		case M_SOUND:
			send(C_MUTE_TOGGLE, soundTrack);
			showText(p.sound[soundTrack].mute ? "ON" : "MUTE");
			break;
		case M_FX:
			send(C_FX_ADJ, fxUnit, 0, 1);
			showText(p.fx[fxUnit].on ? "OFF" : "ON");
			break;
		default: break;
	}
}

void Ui::onEncL(int8_t d){
	encAccL += d;
	if(abs(encAccL) < kEncDivider) return;
	const int step = encAccL > 0 ? 1 : -1;
	encAccL = 0;
	const Project& p = eng->project();
	char buf[16];

	if(shiftDown){
		shiftUsed = true;
		int base = eng->queuedPattern() >= 0 ? eng->queuedPattern() : p.curPattern;
		int np = clampi(base + step, 0, kPatterns - 1);
		send(C_QUEUE_PATTERN, np);
		songSel = np;
		snprintf(buf, sizeof buf, "P%d", np + 1);
		showText(buf);
		return;
	}

	switch(mode){
		case M_SEQ:
			if(heldMask) editHeldStep(1, step);
			else cursorStep = (cursorStep + step + kSteps) % kSteps;
			break;
		case M_LIVE:
			if(livePage == 0){
				liveNote = stepInScale(liveNote, step, p.sound[T_SMPL].p[P_SCALE], -12, 24);
				snprintf(buf, sizeof buf, "%+d", liveNote);
				showText(buf, 600);
			}
			break;
		case M_SOUND:
			soundParam = clampi(soundParam + step, 0, pageParamCount(soundTrack) - 1);
			resetPickups();
			showText(pageParamName(soundParam, soundTrack), 500);
			break;
		case M_FX:
			send(C_FX_ADJ, fxUnit, 3, step);
			break;
		case M_SONG: {
			songSel = clampi(songSel + step, 0, kPatterns - 1);
			send(C_QUEUE_PATTERN, songSel);
			snprintf(buf, sizeof buf, "P%d", songSel + 1);
			showText(buf);
			break;
		}
		default: break;
	}
}

void Ui::onEncR(int8_t d){
	if(rDown) rUsed = true;
	encAccR += d;
	if(abs(encAccR) < kEncDivider) return;
	const int step = encAccR > 0 ? 1 : -1;
	encAccR = 0;
	const Project& p = eng->project();
	char buf[16];

	if(shiftDown){
		shiftUsed = true;
		send(C_SWING_ADJ, 0, 0, step);
		snprintf(buf, sizeof buf, "SW%d", clampi((int) p.swing + step, 0, 8));
		showText(buf);
		return;
	}
	if(mode == M_SEQ && heldMask){ editHeldStep(0, step); return; }

	if(mode == M_LIVE && livePage == 0 && heldMask){
		rateIdx = clampi(rateIdx + step, 0, 6);
		showText(kRates[rateIdx].name, 600);
		return;
	}

	if(mode == M_SOUND){
		const int t = soundTrack;
		switch(soundParam){
			case PP_LEN:
				send(C_TRACK_LEN, t, 0, step);
				snprintf(buf, sizeof buf, "%d", clampi((int) p.pat[p.curPattern].track[t].length + step, 1, kSteps));
				showText(buf, 600);
				break;
			case PP_EUCLID: {
				const TrackPattern& tp = p.pat[p.curPattern].track[t];
				int count = 0;
				for(int i = 0; i < tp.length; i++) count += tp.steps[i].on();
				int np = clampi(count + step, 0, tp.length);
				send(C_EUCLID, t, 0, np);
				snprintf(buf, sizeof buf, "E%d", np);
				showText(buf, 600);
				break;
			}
			case PP_ROTATE:
				send(C_ROTATE, t, 0, step);
				showText(step > 0 ? "R+" : "R-", 400);
				break;
			case PP_ROOT:   // sampler: freesound search tag
				send(C_PARAM_ADJ, t, P_ROOT, step);
				showText(tagLabel((p.sound[t].p[P_ROOT] + step + kNumTags) % kNumTags), 700);
				break;
			case PP_GET:    // turn right = fetch a new random sample
				if(step > 0) startFetch();
				break;
			case PP_SCALE:
				send(C_PARAM_ADJ, t, P_SCALE, step);
				showText(scaleName((p.sound[t].p[P_SCALE] + step + kNumScales) % kNumScales), 600);
				break;
			default:
				send(C_PARAM_ADJ, t, soundParam, step);   // PP_LEVEL..PP_DUCK map 1:1 to P_*
				break;
		}
		return;
	}

	// default: tempo
	send(C_BPM_ADJ, 0, 0, step);
	snprintf(buf, sizeof buf, "%d", clampi((int) p.bpm + step, 40, 240));
	showText(buf, 700);
}

void Ui::onEncRBtn(bool down){
	const uint32_t now = millis();
	if(down){
		rDown = true; rUsed = false; rDownAt = now;
		if(heldMask && mode == M_SEQ){ editHeldStep(3, 0); rUsed = true; }   // ratchet / slide cycle
	}else{
		if(rDown && !rUsed){
			if(now - rDownAt >= 600){
				send(C_REC_TOGGLE);
				showText(eng->isRecording() ? "ROFF" : "REC", 900);
			}else{
				send(C_TOGGLE_PLAY);
			}
		}
		rDown = false;
	}
}

// ---- input: sliders ---------------------------------------------------------------------------------
void Ui::macroSliders(bool left, uint8_t v){
	const Project& p = eng->project();
	if(left){
		if(pickL.feed(v, p.fx[FX_FILTER].a)){
			if(!p.fx[FX_FILTER].on) send(C_FX_SET, FX_FILTER, 0, 1);
			send(C_FX_SET, FX_FILTER, 1, v);
		}
	}else{
		if(pickR.feed(v, p.fx[FX_DELAY].b)){
			if(!p.fx[FX_DELAY].on && v > 5) send(C_FX_SET, FX_DELAY, 0, 1);
			send(C_FX_SET, FX_DELAY, 2, v);
		}
	}
}

void Ui::onSliderL(uint8_t v){
	if(shiftDown){
		shiftUsed = true;
		send(C_MASTER_SET, 0, 0, v);
		char buf[16]; snprintf(buf, sizeof buf, "V%d", v * 100 / 255);
		showText(buf, 600);
		return;
	}
	const Project& p = eng->project();
	switch(mode){
		case M_SEQ:
			if(heldMask){
				const int n = lowestHeld();
				const Step& st = p.pat[p.curPattern].track[n].steps[cursorStep];
				if(!slotEdited[n] && !st.on()) send(C_STEP_TOGGLE, n, cursorStep);
				slotEdited[n] = true;
				send(C_STEP_LOCK, n, cursorStep, v < 4 ? -1 : v);   // slide fully down = clear lock
			}else macroSliders(true, v);
			break;
		case M_SOUND:
			if(soundParam <= PP_DUCK && pickL.feed(v, p.sound[soundTrack].p[soundParam])){
				send(C_PARAM_SET, soundTrack, soundParam, v);
			}
			break;
		case M_FX:
			if(pickL.feed(v, p.fx[fxUnit].a)) send(C_FX_SET, fxUnit, 1, v);
			break;
		default: macroSliders(true, v); break;
	}
}

void Ui::onSliderR(uint8_t v){
	if(shiftDown){
		shiftUsed = true;
		Settings.get().brightness = v;
		applyBrightness();
		brightnessDirtyAt = millis();
		return;
	}
	const Project& p = eng->project();
	switch(mode){
		case M_SOUND:
			if(pickR.feed(v, p.sound[soundTrack].p[P_LEVEL])) send(C_PARAM_SET, soundTrack, P_LEVEL, v);
			break;
		case M_FX:
			if(pickR.feed(v, p.fx[fxUnit].b)) send(C_FX_SET, fxUnit, 2, v);
			break;
		default: macroSliders(false, v); break;
	}
}

// ---- housekeeping -------------------------------------------------------------------------------------
void Ui::service(uint32_t now){
	// a lost button-release must never leave SHIFT stuck (every slot press would then switch modes instead of editing)
	if(shiftDown && now - shiftSince > 8000){ shiftDown = false; shiftUsed = false; showText("SHFT", 600); }

	// note repeat: a pad held longer than the delay starts rolling on the grid
	if(mode == M_LIVE && livePage == 0 && kRates[rateIdx].ticks > 0){
		for(int n = 0; n < kTracks; n++){
			if((heldMask & (1 << n)) && !repeating[n] && now - slotDownAt[n] >= kRepeatDelayMs){
				const int note = (n == T_SMPL) ? liveNote : 0;
				send(C_REPEAT, n, 1, kRates[rateIdx].ticks | ((note + 64) << 16), 90);
				repeating[n] = true;
			}
		}
	}

	// freesound download progress / result
	net::poll();
	if(fetchActive && now - fetchStartedAt > 180000){   // safety net: never cover the display forever
		fetchActive = false;
		showText("TIME", 1500);
	}
	if(fetchActive){
		const net::State st = net::state();
		if(st == net::ST_DONE){
			fetchActive = false; fetchEndedAt = now;
			showText("OK", 900);
			send(C_TRIG, T_SMPL, 100, 0);          // audition the new sample
		}else if(st == net::ST_ERROR){
			fetchActive = false; fetchEndedAt = now;
			showText(net::errorLabel(net::error()), 1500);
		}else{
			showText(st == net::ST_CONNECTING ? "WIFI" : (st == net::ST_SEARCHING ? "SRCH" : "LOAD"), 300);
		}
	}

	// autosave: only while stopped (flash writes can stall audio for a few ms)
	const bool playing = eng->isPlaying();
	if(eng->editSeq() != lastEditSeq){ lastEditSeq = eng->editSeq(); dirty = true; dirtyAt = now; }
	if(wasPlaying && !playing) dirtyAt = now;
	wasPlaying = playing;

	static uint32_t reqEditSeq = 0;
	if(dirty && !playing && !saveRequested && !fetchActive && now - dirtyAt > 1200){
		send(C_SNAPSHOT);
		reqEditSeq = lastEditSeq;
		saveRequested = true;
	}
	if(saveRequested && eng->snapshotSeq() != lastSnapSeq){
		lastSnapSeq = eng->snapshotSeq();
		storage::save(eng->snapshot());
		saveRequested = false;
		dirty = (lastEditSeq != reqEditSeq);
		dirtyAt = now;
	}

	// a freshly downloaded sample is written to flash only while the box is idle and stopped:
	// flash writes stall the audio task, so this must never happen mid-song
	static uint32_t sampleDirtySince = 0;
	if(net::sampleNeedsSave()){
		if(!sampleDirtySince) sampleDirtySince = now;
		if(!playing && !fetchActive && now - sampleDirtySince > 2500){
			if(samplestore::save(eng->sample())) net::sampleSaved();
			else net::sampleSaved();            // do not retry forever; the error is already on the console
			sampleDirtySince = 0;
		}
	}else sampleDirtySince = 0;

	if(brightnessDirtyAt && !playing && now - brightnessDirtyAt > 1500){
		Settings.store();
		brightnessDirtyAt = 0;
	}
}

// ---- rendering ------------------------------------------------------------------------------------------
void Ui::drawBar(int x, uint8_t value, uint8_t maxI){
	const int fill = value * 8;
	for(int i = 0; i < 8; i++){
		int v = fill - (7 - i) * 255;
		v = clampi(v, 0, 255);
		cur.bars[x][i] = (uint8_t)(v * maxI / 255);
	}
}

void Ui::setRgb(uint8_t (*arr)[3], int i, const uint8_t* c, float level){
	if(level < 0) level = 0;
	if(level > 1) level = 1;
	for(int k = 0; k < 3; k++){
		int v = (int)(c[k] * level);
		arr[i][k] = (uint8_t)(v & 0xF0);   // quantised: fewer I2C updates
	}
}

void Ui::drawText(const char* s){
	for(int x = 0; x < 16; x++) for(int y = 0; y < 5; y++) cur.track[x][y] = 0;
	const int len = (int) strlen(s);
	const int w = len * 4 - 1;
	int x0 = (16 - w) / 2;
	if(x0 < 0) x0 = 0;
	for(int i = 0; i < len; i++){
		const uint16_t g = glyph(s[i]);
		for(int row = 0; row < 5; row++){
			const int bits = (g >> (12 - row * 3)) & 7;
			for(int col = 0; col < 3; col++){
				const int x = x0 + i * 4 + col;
				if(x < 16 && (bits & (4 >> col))) cur.track[x][row] = 255;
			}
		}
	}
}

int Ui::soundParamValue(int pp) const {
	const Project& p = eng->project();
	const int t = soundTrack;
	const TrackPattern& tp = p.pat[p.curPattern].track[t];
	switch(pp){
		case PP_LEN: return clampi(tp.length * 16, 0, 255);
		case PP_EUCLID: { int c = 0; for(int i = 0; i < tp.length; i++) c += tp.steps[i].on(); return clampi(c * 16, 0, 255); }
		case PP_ROTATE: return 0;
		case PP_ROOT: return p.sound[t].p[P_ROOT] * 21;
		case PP_GET: return 0;
		case PP_SCALE: return p.sound[t].p[P_SCALE] * (255 / (kNumScales - 1));
		default: return p.sound[t].p[pp];
	}
}

void Ui::dumpStatus(){
	const Project& p = eng->project();
	static const char* modeNames[kNumModes] = { "SEQ", "LIVE", "SOUND", "FX", "SONG" };
	Serial.println("---- groovebox status ----");
	Serial.printf("mode %s | shift %d | held slots 0x%02X | cursor %d | fetchActive %d | net state %d err %d\n",
		modeNames[mode], (int) shiftDown, (unsigned) heldMask, cursorStep, (int) fetchActive, (int) net::state(), (int) net::error());
	Serial.printf("playing %d | rec %d | held(engine) %d | fxBuffers %s | bpm %u | pattern %d (queued %d) | song %d | NaN flushes %u\n",
		(int) eng->isPlaying(), (int) eng->isRecording(), (int) eng->isHeld(), eng->fxBuffersOk() ? "ok" : "MISSING", (unsigned) p.bpm,
		p.curPattern + 1, eng->queuedPattern() + 1, (int) p.songMode, (unsigned) eng->nanEvents());
	for(int t = 0; t < kTracks; t++){
		const TrackPattern& tp = p.pat[p.curPattern].track[t];
		int on = 0; for(int i = 0; i < kSteps; i++) on += tp.steps[i].on();
		Serial.printf("  %-5s mute %d | length %2d | steps on %2d | level %3u | decay %3u | tone %3u | mod %3u | duck %3u\n",
			trackName(t), (int) p.sound[t].mute, (int) tp.length, on, p.sound[t].p[P_LEVEL], p.sound[t].p[P_DECAY], p.sound[t].p[P_TONE], p.sound[t].p[P_MOD], p.sound[t].p[P_DUCK]);
	}
	const SampleBank& b = eng->sample();
	Serial.printf("sample: \"%s\" | %u of %u samples (%.2f s) | buffer %s\n", b.info.name, (unsigned) b.len, (unsigned) b.cap, (double) b.len / kSampleRate, b.data ? "ok" : "NULL");
	Serial.printf("heap free %u (largest %u), psram free %u\n", (unsigned) ESP.getFreeHeap(), (unsigned) ESP.getMaxAllocHeap(), (unsigned) ESP.getFreePsram());
}

void Ui::render(uint32_t now){
	cur.clear();

	// trigger flashes (shared by all modes)
	for(int t = 0; t < kTracks; t++){
		uint32_t c = eng->trigCount(t);
		if(c != lastTrig[t]){ lastTrig[t] = c; flash[t] = 1.0f; }
		flash[t] *= 0.80f;
		if(flash[t] < 0.02f) flash[t] = 0;
	}

	switch(mode){
		case M_SEQ:   renderSeq(now); break;
		case M_LIVE:  renderLive(now); break;
		case M_SOUND: renderSound(now); break;
		case M_FX:    renderFx(now); break;
		case M_SONG:  renderSong(now); break;
		default: break;
	}

	// muted tracks are easy to overlook: show them with a red slot LED in every mode
	for(int t = 0; t < kTracks; t++) if(eng->project().sound[t].mute) setRgb(cur.slotRgb, t, kRed, blink0(now) ? 0.5f : 0.15f);

	// mode indicator on the track RGB column (red blink while record-armed)
	const bool blink = (now / 300) & 1;
	if(eng->isRecording()) setRgb(cur.trackRgb, mode, kRed, blink ? 1.0f : 0.15f);
	else setRgb(cur.trackRgb, mode, kWhite, 0.45f);

	// shift overlay on the bars: left = master volume, right = brightness
	if(shiftDown){
		drawBar(0, eng->project().master);
		drawBar(1, Settings.get().brightness);
	}

	if(fetchActive && net::state() == net::ST_DOWNLOADING){      // download progress on the cursor strip
		const int lit = (int)(net::progress() * 16.0f);
		for(int i = 0; i < 16; i++) cur.cursor[i] = i < lit ? 200 : 12;
	}

	if(now < overlayUntil) drawText(overlay);
}

void Ui::renderSeq(uint32_t now){
	const Project& p = eng->project();
	const Pattern& pat = p.pat[p.curPattern];
	const bool playing = eng->isPlaying();
	const uint32_t sn = eng->stepCounter();
	const bool blink = (now / 200) & 1;

	for(int t = 0; t < kTracks; t++){
		const TrackPattern& tp = pat.track[t];
		const int len = clampi(tp.length, 1, kSteps);
		for(int x = 0; x < kSteps; x++){
			int v = 0;
			if(x < len){
				const Step& st = tp.steps[x];
				if(st.on()){
					v = st.accent() ? 255 : 140;
					if(st.prob < 100) v = v * (35 + st.prob * 65 / 100) / 100;
				}else if(x % 4 == 0) v = 10;
				if(x == cursorStep && v < 40) v = 40;
				if(playing && (int)(sn % len) == x) v = st.on() ? 255 : (v > 90 ? v : 90);
				if(p.sound[t].mute) v /= 3;
			}else if(x == len){
				v = 6;   // marks the loop end of a short track
			}
			if((heldMask & (1 << t)) && x == cursorStep) v = blink ? 255 : 90;
			cur.track[x][t] = (uint8_t) v;
		}
		const float base = p.sound[t].mute ? 0.05f : 0.22f;
		setRgb(cur.slotRgb, t, kTrackColor[t], ((heldMask & (1 << t)) ? 1.0f : base) + flash[t]);
	}

	if(playing) cur.cursor[sn % 16] = 70;
	cur.cursor[cursorStep] = 255;

	if(heldMask){
		const int n = lowestHeld();
		const Step& st = pat.track[n].steps[cursorStep];
		drawBar(0, st.locked() ? st.lock : 0);
		drawBar(1, (uint8_t)(st.prob * 255 / 100));
	}else{
		drawBar(0, p.fx[FX_FILTER].a);
		drawBar(1, p.fx[FX_DELAY].b);
	}
}

void Ui::renderLive(uint32_t now){
	const Project& p = eng->project();
	const Pattern& pat = p.pat[p.curPattern];
	const bool playing = eng->isPlaying();
	const uint32_t sn = eng->stepCounter();
	const bool blink = (now / 250) & 1;

	for(int t = 0; t < kTracks; t++){
		const TrackPattern& tp = pat.track[t];
		const int len = clampi(tp.length, 1, kSteps);
		const bool muted = p.sound[t].mute;
		for(int x = 0; x < kSteps; x++){
			int v = 0;
			if(x < len && tp.steps[x].on()) v = muted ? 6 : 50;
			if(playing && (int)(sn % len) == x) v = v > 0 ? 160 : 14;
			const int f = (int)(flash[t] * 220);
			if(f > v && !muted) v = f;
			if(livePage == 1 && muted && blink) v = (x % 2) ? 0 : 16;
			cur.track[x][t] = (uint8_t) v;
		}
		float level = 0.25f;
		const uint8_t* col = kTrackColor[t];
		if(livePage == 1) level = muted ? 0.04f : 0.7f;
		if(livePage == 2) col = kPunchColor[t];
		if(heldMask & (1 << t)) level = 1.0f;
		if(livePage == 2 && t == 3 && eng->dropOn()) level = 1.0f;
		if(livePage == 2 && t == 4 && eng->throwOn()) level = 1.0f;
		if(livePage == 2 && t < 3 && eng->stutterOn() && (heldMask & (1 << t))) level = 1.0f;
		setRgb(cur.slotRgb, t, col, level + (livePage == 0 ? flash[t] : 0));
		if(livePage == 0 && eng->isRecording()) setRgb(cur.slotRgb, t, kRed, 0.2f + flash[t]);
	}
	if(playing) cur.cursor[sn % 16] = 90;
	// page marker on the cursor strip: 3 dots for pad/mute/punch
	for(int i = 0; i < 3; i++) cur.cursor[13 + i] = (i == livePage) ? 255 : 18;

	drawBar(0, p.fx[FX_FILTER].a);
	drawBar(1, p.fx[FX_DELAY].b);
}

void Ui::renderSound(uint32_t now){
	const Project& p = eng->project();
	const int count = pageParamCount(soundTrack);
	const bool blink = (now / 220) & 1;

	for(int pp = 0; pp < count; pp++){
		const int val = soundParamValue(pp);
		const bool sel = pp == soundParam;
		// column height in 1/255 * 5 rows (bottom up) with a partial top LED
		const int fill = val * 5;
		for(int row = 0; row < 5; row++){
			int v = fill - (4 - row) * 255;
			v = clampi(v, 0, 255);
			v = v * (sel ? 255 : 90) / 255;
			if(sel && v == 0) v = blink ? 14 : 0;
			cur.track[pp][row] = (uint8_t) v;
		}
	}
	cur.cursor[soundParam] = 255;

	for(int t = 0; t < kTracks; t++){
		setRgb(cur.slotRgb, t, kTrackColor[t], t == soundTrack ? 1.0f : (p.sound[t].mute ? 0.03f : 0.12f) + flash[t]);
	}
	drawBar(0, (uint8_t) soundParamValue(soundParam));
	drawBar(1, p.sound[soundTrack].p[P_LEVEL]);
}

void Ui::renderFx(uint32_t now){
	const Project& p = eng->project();
	const bool blink = (now / 250) & 1;

	for(int u = 0; u < kFxUnits; u++){
		const FxUnit& f = p.fx[u];
		const bool sel = u == fxUnit;
		const int base = f.on ? (sel ? 255 : 100) : (sel ? 90 : 20);
		if(u == FX_FILTER){
			// cutoff shown as a bar like the other units (full = open)
			const int fill = f.a * 16;
			for(int x = 0; x < 16; x++) cur.track[x][u] = (uint8_t)(clampi(fill - x * 255, 0, 255) * base / 255);
		}else{
			const int fill = f.a * 16;   // 0..4080 (16 LEDs * 255)
			for(int x = 0; x < 16; x++){
				int v = clampi(fill - x * 255, 0, 255);
				cur.track[x][u] = (uint8_t)(v * base / 255);
			}
		}
		if(sel && blink && cur.track[0][u] == 0) cur.track[0][u] = 10;
		setRgb(cur.slotRgb, u, kFxColor[u], f.on ? (sel ? 1.0f : 0.5f) : (sel ? 0.18f : 0.03f));
	}
	// parameter C marker on the cursor strip (delay: time division 0..5)
	const int cpos = (fxUnit == FX_DELAY) ? clampi(p.fx[FX_DELAY].c, 0, 5) * 3 : p.fx[fxUnit].c * 15 / 255;
	cur.cursor[cpos] = 255;
	drawBar(0, p.fx[fxUnit].a);
	drawBar(1, p.fx[fxUnit].b);
}

void Ui::renderSong(uint32_t now){
	const Project& p = eng->project();
	const bool blink = (now / 250) & 1;
	const int queued = eng->queuedPattern();

	for(int pi = 0; pi < kPatterns; pi++){
		for(int t = 0; t < kTracks; t++){
			const TrackPattern& tp = p.pat[pi].track[t];
			bool any = false;
			for(int i = 0; i < kSteps; i++) if(tp.steps[i].on()){ any = true; break; }
			int v = any ? 70 : 6;
			if(pi == p.curPattern) v = any ? 255 : 40;
			if(pi == queued && blink) v = 200;
			if(pi == songSel && !any && blink) v = 20;
			cur.track[pi * 2][t] = (uint8_t) v;
			cur.track[pi * 2 + 1][t] = (uint8_t) v;
		}
	}
	// chain on the cursor strip: dim = entry, bright = currently playing entry
	for(int i = 0; i < p.chainLen && i < 16; i++){
		cur.cursor[i] = (p.songMode && eng->isPlaying() && i == eng->chainPosition()) ? 255 : 45;
	}
	for(int n = 0; n < kTracks; n++){
		float level = 0.3f;
		if(n == 4) level = p.songMode ? 1.0f : 0.12f;
		if(heldMask & (1 << n)) level = 1.0f;
		setRgb(cur.slotRgb, n, kSongColor[n], level);
	}
	drawBar(0, p.fx[FX_FILTER].a);
	drawBar(1, p.fx[FX_DELAY].b);
}

void Ui::present(){
	bool trackChanged = firstPresent, cursorChanged = firstPresent, barsChanged = firstPresent;
	bool trackRgbChanged = firstPresent, slotRgbChanged = firstPresent;
	if(!firstPresent){
		trackChanged   = memcmp(cur.track, shown.track, sizeof(cur.track)) != 0;
		cursorChanged  = memcmp(cur.cursor, shown.cursor, sizeof(cur.cursor)) != 0;
		barsChanged    = memcmp(cur.bars, shown.bars, sizeof(cur.bars)) != 0;
		trackRgbChanged = memcmp(cur.trackRgb, shown.trackRgb, sizeof(cur.trackRgb)) != 0;
		slotRgbChanged = memcmp(cur.slotRgb, shown.slotRgb, sizeof(cur.slotRgb)) != 0;
	}
	firstPresent = false;

	if(trackChanged){
		for(int x = 0; x < 16; x++)
			for(int y = 0; y < 5; y++)
				Synthia.TrackMatrix.drawPixel(x, y, MatrixPixel{ 255, 255, 255, cur.track[x][y] });
		Synthia.TrackMatrix.push();
	}
	if(cursorChanged){
		for(int x = 0; x < 16; x++) Synthia.CursorMatrix.drawPixel(x, MatrixPixel{ 255, 255, 255, cur.cursor[x] });
		Synthia.CursorMatrix.push();
	}
	if(barsChanged){
		for(int x = 0; x < 2; x++)
			for(int y = 0; y < 8; y++)
				Synthia.SlidersMatrix.drawPixel(x, y, MatrixPixel{ 255, 255, 255, cur.bars[x][y] });
		Synthia.SlidersMatrix.push();
	}
	if(trackRgbChanged){
		for(int i = 0; i < 5; i++) Synthia.TrackRGB.drawPixel(i, MatrixPixel{ cur.trackRgb[i][0], cur.trackRgb[i][1], cur.trackRgb[i][2], 255 });
		Synthia.TrackRGB.push();
	}
	if(slotRgbChanged){
		for(int i = 0; i < 5; i++) Synthia.SlotRGB.drawPixel(i, MatrixPixel{ cur.slotRgb[i][0], cur.slotRgb[i][1], cur.slotRgb[i][2], 255 });
		Synthia.SlotRGB.push();
	}
	shown = cur;
}

void Ui::loop(uint){
	const uint32_t now = millis();
	service(now);
	if(now - lastDraw >= 33){   // ~30 fps; I2C is only touched when something actually changed
		lastDraw = now;
		render(now);
		present();
	}
}

} // namespace gb
