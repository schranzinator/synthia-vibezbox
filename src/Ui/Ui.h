// Hardware UI: 5 slot buttons, 2 encoders (with push), 2 sliders, 16x5 LED matrix, cursor strip, slider bars, RGB LEDs.
//
// Quick reference (also in README.md)
//   SHIFT = hold the LEFT encoder button
//   SHIFT + slot 1..5 ........ mode: 1 SEQ, 2 LIVE, 3 SOUND, 4 FX, 5 SONG
//   SHIFT + left encoder ..... queue next pattern      SHIFT + right encoder ... swing
//   SHIFT + left slider ...... master volume           SHIFT + right slider .... LED brightness
//   Right encoder push ....... play / stop  (hold 0.6 s = arm / disarm live recording)
//   Right encoder turn ....... tempo (context dependent in some modes)
#pragma once
#include <Arduino.h>
#include <Loop/LoopListener.h>
#include "../Core/Engine.h"

namespace gb {

enum Mode : uint8_t { M_SEQ = 0, M_LIVE, M_SOUND, M_FX, M_SONG, kNumModes };

class Ui : public LoopListener {
public:
	void begin(Engine* engine, bool projectLoaded);
	void loop(uint micros) override;

	// input entry points (called from static callbacks)
	void onSlot(uint8_t n, bool down);
	void onEncL(int8_t d);
	void onEncR(int8_t d);
	void onEncLBtn(bool down);
	void onEncRBtn(bool down);
	void onSliderL(uint8_t v);
	void onSliderR(uint8_t v);

private:
	struct Pickup {
		bool armed = false;
		bool feed(uint8_t v, uint8_t target){
			if(!armed){
				int d = (int) v - (int) target;
				if(d < 0) d = -d;
				if(d <= 10) armed = true; else return false;
			}
			return true;
		}
	};

	struct Frame {
		uint8_t track[16][5];
		uint8_t cursor[16];
		uint8_t bars[2][8];
		uint8_t trackRgb[5][3];
		uint8_t slotRgb[5][3];
		void clear(){ memset(this, 0, sizeof(*this)); }
	};

	Engine* eng = nullptr;
	Frame cur, shown;
	bool firstPresent = true;

	Mode mode = M_SEQ;
	// shift / modifiers
	bool shiftDown = false, shiftUsed = false;
	bool rDown = false, rUsed = false;
	uint32_t rDownAt = 0;
	// slots
	uint8_t heldMask = 0;
	uint32_t slotDownAt[5] = {0};
	bool slotEdited[5] = {false};
	bool slotConsumed[5] = {false};
	bool repeating[5] = {false};
	// SEQ
	int cursorStep = 0;
	// LIVE
	int livePage = 0;            // 0 pads, 1 mute, 2 punch
	int liveNote = 0;            // sampler pitch (semitones) for live pads
	int rateIdx = 2;
	// SOUND
	int soundTrack = 0, soundParam = 0;
	// FX
	int fxUnit = 0;
	// SONG
	int songSel = 0;
	// sliders
	Pickup pickL, pickR;
	// feedback
	uint32_t lastTrig[kTracks] = {0};
	float flash[kTracks] = {0};
	char overlay[8] = {0};
	uint32_t overlayUntil = 0;
	int encAccL = 0, encAccR = 0;
	// timing / persistence
	uint32_t lastDraw = 0, lastEditSeq = 0, dirtyAt = 0, lastSnapSeq = 0, brightnessDirtyAt = 0;
	bool dirty = false, saveRequested = false, wasPlaying = false;
	uint32_t fetchStartedAt = 0, fetchEndedAt = 0, shiftSince = 0;
	bool fetchActive = false;    // a freesound download is running / its result has not been shown yet

	void send(uint8_t type, uint8_t a = 0, uint8_t b = 0, int32_t v = 0, uint8_t c = 0);
	void setMode(Mode m);
	void showText(const char* s, uint32_t ms = 800);
	void resetPickups();
	void applyBrightness();
	void startFetch();
public:
	void dumpStatus();
private:

	void handleLiveSlot(uint8_t n, bool down);
	void handleSoundSlot(uint8_t n, bool down);
	void handleFxSlot(uint8_t n, bool down);
	void handleSongSlot(uint8_t n, bool down);
	void handleSeqSlot(uint8_t n, bool down);
	void leftClick();
	int  lowestHeld() const;
	void editHeldStep(int what, int delta);
	void macroSliders(bool left, uint8_t v);

	void service(uint32_t now);
	void render(uint32_t now);
	void renderSeq(uint32_t now);
	void renderLive(uint32_t now);
	void renderSound(uint32_t now);
	void renderFx(uint32_t now);
	void renderSong(uint32_t now);
	void drawText(const char* s);
	void drawBar(int x, uint8_t value, uint8_t maxI = 255);
	void setRgb(uint8_t (*arr)[3], int i, const uint8_t* c, float level);
	void present();
	int  soundParamValue(int pp) const;
	void animateBoot();
};

extern Ui ui;

} // namespace gb
