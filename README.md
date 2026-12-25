# Synthia Groovebox firmware

A complete groovebox for the CircuitMess **Synthia** (ESP32): four synthesised drum tracks, a **sampler track
that can fetch a random sound from freesound.org over WiFi**, a 16-step sequencer, a master effects chain and a
live-performance mode. No sample files are needed to start: the sampler boots with a built-in pluck.

> Status: the engine, sequencer, UI logic and storage are tested on a PC (`tools/run_tests.sh`).
> It has **not** been run on real Synthia hardware yet - see "Things to verify on the device". The WiFi/HTTPS code
> could only be compile-checked against API stubs (no network in the test environment); the MP3 decoding,
> resampling and JSON parsing are tested on the PC with real MP3 files.

## Build & flash
1. Install the CircuitMess Arduino package (old and new ESP32 cores both work: redirect following and `setInsecure()` are used only if your core has them) (see https://github.com/CircuitMess/Arduino-Packages). It ships
   the Synthia library and CircuitOS.
2. Open `Synthia-Groovebox.ino`, board **Synthia**, upload.
3. The Synthia library halts at boot if there is no SPIFFS partition. A stock Synthia already has one. If you
   see "couldn't start SPIFFS" on the serial port, run *ESP32 Sketch Data Upload* once (the `data/` folder is
   only there to create the filesystem).

To go back to the stock firmware, flash https://github.com/CircuitMess/Synthia-Firmware.

## Tracks and sound engine
| Track | Voice | TUN | DEC | TON | MOD |
|---|---|---|---|---|---|
| 1 KICK | sine + pitch sweep | base pitch | body length | sweep depth | click |
| 2 SNARE | 2 sines + filtered noise | body pitch | noise length | noise brightness | noise/body mix |
| 3 HAT | 6 square "metal" oscillators + noise | metal pitch | length (open/closed) | high-pass | noise/metal |
| 4 CLAP | multi-burst filtered noise | filter shift | tail | filter freq | burst spread |
| 5 SMPL | one-shot sample player (linear interpolation) | fine tune | decay (max = whole sample) | low-pass (max = open) | start offset |

Each track also has LEVEL, DELAY send, REVERB send and DUCK (sidechain from the kick). The sampler has TAG (the
freesound search tag), SCALE (step notes are quantised to chromatic/minor/major/pentatonic/dorian/phrygian) and
GET. A step's **parameter lock** on the sampler track is the start offset, so every step can slice a different
part of the sample; on the drum tracks it is the decay (open hats, long kicks). Step notes transpose the sample
in semitones.

## Freesound sampler
Tip: the sampler is monophonic, so every new step cuts the previous one. To hear a long sample in full set DEC to maximum
(255) and use sparse steps. The serial console prints a `Groovebox build:` line at boot so you can see which firmware is running.

1. **One-time setup** over the serial monitor (115200 baud, send with newline):
   ```
   ssid <your wifi name>
   pass <your wifi password>
   key  <freesound API key>      (free: https://freesound.org/apiv2/apply)
   net                           (shows what is stored)
   ```
   Credentials are stored in `/net.cfg` on the SPIFFS partition. `wipe` removes them, `fetch` starts a download.
2. In **SOUND** mode select track 5, turn the left encoder to **TAG** and pick a category with the right encoder
   (PERC, KICK, SNRE, HAT, CLAP, BASS, SYNT, VOX, NOIS, FX, PLUK, ANY).
3. Go to **GET** (the last entry) and turn the right encoder once. The display shows `WIFI` -> `SRCH` -> `LOAD`
   (the cursor strip is the progress bar) -> `OK`, and the new sample is played. Errors are shown as `NOWF` (no
   WiFi credentials), `NOKY` (no API key), `WIFI`, `SRCH`, `NONE` (no matches), `DL`, `DEC`, `MEM`.

What happens: the engine is muted (WiFi traffic starves the audio task), WiFi reconnects directly to the last access
point, and a search request fetches **15 random candidates** (CC0, duration up to the sample capacity, optional tag)
over one TLS connection. The list is cached, so the next downloads of the same tag need **no search**. **One** 64 kbit/s
MP3 preview is downloaded into RAM, WiFi is switched off for good, and minimp3 decodes, resamples to 24 kHz mono, trims,
normalises and stores it as 8-bit mu-law. Nothing runs in the background afterwards (an experiment with background
prefetching froze the device). The new sample is written to `/sample.bin` (survives reboots, works offline) a few
seconds later **when the sequencer is stopped and idle**, because flash writes stall the audio task. A failed
download keeps the previous sample. The console prints the time of each stage.

Notes: the sound is a **preview** rendition (lossy, 64 kbit/s), which is plenty for a lo-fi 24 kHz sampler.
Only CC0 sounds are requested, so no attribution is required, but the author is stored anyway. TLS
certificates are **not verified** by default (see `kRootCaPem` in `src/Net/Freesound.cpp` to pin a root CA);
the API key is sent in a request header, so use a network you trust. Nothing is sent to anyone but freesound.org.

## Sequencer
* 16 steps x 5 tracks x 8 patterns, 96 PPQN sample-accurate clock, 40-240 BPM, swing 0-8 ticks.
* Per step: on/off, **accent**, **note**, **probability** (10-100 %), **ratchet** x1-4, **parameter lock** (sampler: start offset, drums: decay -> open hats, long kicks).
* Per track: **length 1-16** (polymeter), Euclidean fill, rotate.
* Pattern changes are queued and switch at the next bar. **Song chain**: up to 16 entries with 1-8 repeats.
* Live recording quantises to the nearest 16th.

## Effects (master)
DRIVE, CRUSH (bit depth + rate), LOW-PASS FILTER (cutoff + resonance, fully open = bypass), tempo-synced DELAY
(1/16 ... 1/2, filtered saturating feedback), REVERB (size/damp/level), plus performance punch-ins
(STUTTER 1/4, 1/8, 1/16 beat-repeat, FILTER DROP, DELAY+REVERB THROW) and a master limiter.
Signal flow: tracks -> **stutter** -> drive -> crush -> (+ delay and reverb returns) -> low-pass filter -> DC blocker -> master volume -> limiter.
The master level is 1/4 of the first versions; use SHIFT + left slider to set it.

## Controls
`SHIFT` = hold the **left encoder button**.

| Global | |
|---|---|
| SHIFT + slot 1-5 | mode: **SEQ, LIVE, SOUND, FX, SONG** |
| SHIFT + left encoder | queue next pattern |
| SHIFT + right encoder | swing |
| SHIFT + left / right slider | master volume / LED brightness |
| Right encoder push | play / stop; hold 0.6 s = arm/disarm live recording |
| Right encoder turn | tempo (context dependent) |
| Sliders (SEQ, LIVE, SONG) | left = low-pass cutoff, right = delay level |

Sliders use *pick-up*: after a context change they only take over when you pass the stored value.
The LED bars beside the sliders always show the stored value.

**SEQ** - left encoder moves the cursor, slot n toggles that track's step (on release). Hold a slot to edit the
step: right encoder = note, left encoder = probability, left-encoder push = accent, right-encoder push = cycle
ratchet x1-4, left slider = parameter lock (slide fully down to clear). Hold a slot 0.7 s = clear step.

**LIVE** - left-encoder push cycles pages. *PAD*: slots play the tracks (hold = note repeat; hold + right
encoder = rate; left encoder = sampler pitch). *MUTE*: slots toggle mutes. *PUNCH*: slots 1-3 stutter, 4 filter drop,
5 throw (active while held).

**SOUND** - slot selects the track (and auditions it), left encoder picks a parameter, right encoder or left
slider changes it, right slider = level, left-encoder push = mute. Extra entries: LEN, EUCL (Euclid pulses),
ROT (rotate), and for the sampler TAG, SCL and GET (see above).

**FX** - slot selects the unit, sliders = parameters A/B, left encoder = parameter C (delay: time division),
left-encoder push = bypass.

**SONG** - slot 1 copy, 2 paste, 3 clear (hold), 4 chain+ (tap = append current pattern, hold = clear chain),
5 song on/off. Left encoder selects/queues patterns.

Everything is stored automatically in `/groovebox.bin` ~1.2 s after you stop editing **while stopped** (flash
writes can glitch audio, so nothing is written during playback).

## Layout
```
Synthia-Groovebox.ino   setup/loop
src/Core                data model, factory project, engine (sequencer + mixer), command queue
src/Dsp                 drum voices, sampler voice, effects (portable C++)
src/Net                 Freesound client (WiFi/HTTPS task), MP3 decoder wrapper, JSON helpers, minimp3
src/Hal                 I2S audio task (core 0), SPIFFS storage (project + sample)
src/Ui                  buttons/encoders/sliders/LEDs
tools                   host tests, UI simulator + hardware stubs (run_tests.sh)
```
The audio task owns the project; the UI talks to it through a lock-free command ring, so UI work can never
interrupt audio.

## Things to verify on the device
* **Encoder feel**: `kEncDivider` in `src/Ui/Ui.cpp` (2 edges per detent assumed).
* **Audio level/format**: output uses the stock config (24 kHz, 32-bit slots, right channel, int16 in the top
  half). Master volume defaults to ~67 %; raise it with SHIFT + left slider.
* **LED orientation**: track 1 is assumed to be the top matrix row and slider bars fill from the bottom.
* **Heap**: the sample buffer is 72 KB (`kSampleMaxSamples` in `src/Dsp/Sampler.h`, lower it if needed). During a
  download the effect buffers (~60 KB) are freed; if the heap is too fragmented to re-create them afterwards the
  delay/stutter stay silent until the next download. The fetch task needs a 28 KB stack (minimp3 scratch).
* **Audio dropouts during WiFi**: the engine is deliberately muted while downloading.
* **Freesound API**: the exact paging limits and whether preview URLs need the token header were taken from the
  public docs; `Freesound: HTTP <code>` lines on the serial console show what the server answered.
* Not included: microphone sampling/recording (the stock firmware's sampler) and USB/MIDI.
