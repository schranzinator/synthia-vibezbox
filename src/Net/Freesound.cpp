#include <Arduino.h>
#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <HTTPClient.h>
#include <SPIFFS.h>
#include <esp_system.h>
#include <string>
#include "Freesound.h"
#include "MiniJson.h"
#include "Mp3Decode.h"
#include "../Hal/SampleStore.h"
#include "../Hal/Storage.h"
#include "../Core/Mem.h"

namespace gb {
namespace net {

// ---- tunables -----------------------------------------------------------------------------------
static const bool     kUseHqPreview   = false;   // lq = 64 kbit/s (faster, less RAM); hq = 128 kbit/s
static const uint32_t kWifiTimeoutMs  = 15000;
static const uint32_t kHttpTimeoutMs  = 12000;
static const int      kPageSize       = 15;      // candidates fetched per search request; later downloads of the same tag need no search
static const long     kMaxPages       = 60;      // random page out of the first N
// TLS: the certificate is NOT verified by default (saves ~2 KB and avoids shipping a root CA that expires).
// The API key travels in the request header, so on an untrusted network a man-in-the-middle could read it.
// To pin the server, paste a PEM root certificate here and the client will verify against it.
static const char*    kRootCaPem      = nullptr;

static const size_t   kMaxDownload    = 192 * 1024;    // safety limit for one preview file (with PSRAM)
static const size_t   kMaxDownloadNoPsram = 40 * 1024;
static const char*    kApiBase        = "https://freesound.org/apiv2/search/text/";
static const char*    kCfgPath        = "/net.cfg";

// ---- shared state -------------------------------------------------------------------------------
static Engine* gEngine = nullptr;
static volatile State gState = ST_IDLE;
static volatile Err gErr = ERR_NONE;
static volatile float gProgress = 0;
static volatile bool gRunning = false;
static bool gSampleDirty = false;            // the current sample is not in flash yet (saved later by the UI when idle)
static volatile bool gPending = false;      // hold requested, task not created yet
static volatile int  gPendingTag = 0;
static uint32_t gHoldAskedAt = 0;

// search cache: the next downloads of the same tag come from this list without any search request
static Candidate gCand[kPageSize];
static int  gCandCount = 0, gCandNext = 0, gCandTag = -1;
static long gTagCount[kNumTags];             // total matches per tag (0 = unknown)
// fast reconnects: remember the access point
static uint8_t gBssid[6];
static int32_t gChannel = 0;
static bool gHaveAp = false;

static void logHeap(const char* where){
	Serial.printf("Freesound: %s (free heap %u, largest block %u)\n", where, (unsigned) ESP.getFreeHeap(), (unsigned) ESP.getMaxAllocHeap());
}

static String gSsid, gPass, gKey;

State state(){ return gState; }
Err error(){ return gErr; }
float progress(){ return gProgress; }
bool sampleNeedsSave(){ return gSampleDirty && !gRunning; }
void sampleSaved(){ gSampleDirty = false; }

const char* errorLabel(Err e){
	switch(e){
		case ERR_NO_WIFI_CFG: return "NOWF";
		case ERR_NO_KEY: return "NOKY";
		case ERR_WIFI: return "WIFI";
		case ERR_SEARCH: return "SRCH";
		case ERR_NO_RESULTS: return "NONE";
		case ERR_DOWNLOAD: return "DL";
		case ERR_DECODE: return "DEC";
		case ERR_MEMORY: return "MEM";
		case ERR_BUSY: return "BUSY";
		default: return "ERR";
	}
}

// ---- credentials ----------------------------------------------------------------------------------
static void cfgSave(){
	File f = SPIFFS.open(kCfgPath, "w");
	if(!f) return;
	String s = gSsid + "\n" + gPass + "\n" + gKey + "\n";
	f.write((const uint8_t*) s.c_str(), s.length());
	f.close();
}

static void cfgLoad(){
	File f = SPIFFS.open(kCfgPath, "r");
	if(!f) return;
	String* fields[3] = { &gSsid, &gPass, &gKey };
	for(int i = 0; i < 3; i++){
		String line;
		int c;
		uint8_t b;
		while(f.read(&b, 1) == 1){
			c = b;
			if(c == '\n') break;
			if(c != '\r') line += (char) c;
		}
		*fields[i] = line;
	}
	f.close();
}

static void (*gStatusCb)() = nullptr;
void setStatusCallback(void (*cb)()){ gStatusCb = cb; }

void begin(Engine* engine){
	gEngine = engine;
	cfgLoad();
}

// ---- core-version tolerant helpers -----------------------------------------------------------------
// Older arduino-esp32 cores (<= 1.0.4) have neither WiFiClientSecure::setInsecure() nor
// HTTPClient::setFollowRedirects(); there, a client without a CA certificate simply skips verification.
// Newer cores need setInsecure(). These overloads call the method only if it exists.
template<typename T> static auto callInsecure(T& c, int) -> decltype(c.setInsecure(), void()) { c.setInsecure(); }
template<typename T> static void callInsecure(T&, long) {}

template<typename T, typename A> static void callFollow(T& h, void (T::*)(A)){ h.setFollowRedirects(static_cast<A>(1)); } // 1 = strict
template<typename T> static auto followRedirects(T& h, int) -> decltype((void) &T::setFollowRedirects, void()) { callFollow(h, &T::setFollowRedirects); }
template<typename T> static void followRedirects(T&, long) {}

template<typename T> static auto callLastError(T& c, char* buf, size_t n, int) -> decltype(c.lastError(buf, n)) { return c.lastError(buf, n); }
template<typename T> static int callLastError(T&, char* buf, size_t, long){ buf[0] = 0; return 0; }

static void configureClient(WiFiClientSecure& c){
	if(kRootCaPem) c.setCACert(kRootCaPem);
	else callInsecure(c, 0);
}

static bool isFreesoundApi(const std::string& url){ return endsWith(urlHost(url), "freesound.org") && urlHost(url) != "cdn.freesound.org"; }

// Opens the TLS connection ourselves first so a failure can be explained (HTTPClient only says "-1").
static bool connectTls(WiFiClientSecure& client, const std::string& url){
	const std::string host = urlHost(url);
	if(client.connect(host.c_str(), 443)) return true;
	char msg[120] = {0};
	int code = callLastError(client, msg, sizeof msg, 0);
	Serial.printf("Freesound: TLS connect to %s failed (mbedtls %d: %s)\n", host.c_str(), code, msg);
	logHeap("after TLS failure");
	return false;
}

static bool waitFor(bool (*pred)(), uint32_t ms){
	uint32_t t0 = millis();
	while(!pred()){ if(millis() - t0 > ms) return false; delay(10); }
	return true;
}
static bool wifiPred(){ return WiFi.status() == WL_CONNECTED; }

// ---- WiFi: no flash writes, no modem sleep, direct reconnect to the last access point -------------------
static bool connectWifi(){
	WiFi.persistent(false);                 // do not write the credentials to flash on every begin()
	WiFi.mode(WIFI_STA);
	WiFi.setSleep(false);                   // modem sleep adds latency to every request
	if(gHaveAp){                            // skip the channel scan
		WiFi.begin(gSsid.c_str(), gPass.c_str(), gChannel, gBssid);
		if(waitFor(wifiPred, 6000)) return true;
		WiFi.disconnect();
	}
	WiFi.begin(gSsid.c_str(), gPass.c_str());
	if(!waitFor(wifiPred, kWifiTimeoutMs)) return false;
	gChannel = WiFi.channel();
	memcpy(gBssid, WiFi.BSSID(), 6);
	gHaveAp = true;
	return true;
}

static void wifiOff(){
	WiFi.disconnect(true);
	WiFi.mode(WIFI_OFF);
}

// ---- search -------------------------------------------------------------------------------------------
static std::string searchUrl(const char* tag, const char* extra){
	std::string f = buildFilter(tag, sampleMaxSeconds() - 0.03f);
	return std::string(kApiBase) + "?query=&filter=" + urlEncode(f.c_str()) + extra;
}

// One JSON GET on a (possibly already open) TLS connection: the count request and the page request share it.
static bool getJson(WiFiClientSecure& client, const std::string& url, String& out){
	if(!client.connected() && !connectTls(client, url)) return false;
	HTTPClient http;
	http.setReuse(true);
	http.setTimeout(kHttpTimeoutMs);
	followRedirects(http, 0);
	if(!http.begin(client, url.c_str())) return false;
	http.addHeader("Authorization", String("Token ") + gKey);
	int code = http.GET();
	bool ok = code == 200;
	if(ok) out = http.getString();
	else Serial.printf("Freesound: HTTP %d for %s\n", code, url.c_str());
	http.end();
	return ok;
}

// One request is normally enough: a random page is requested blindly and the answer carries the total count too.
// Only if that page does not exist (rare tags) a second request on the same connection picks a valid one.
static Err refillCandidates(int tagIndex){
	const char* tag = tagQuery(tagIndex);
	WiFiClientSecure client;
	configureClient(client);
	String body;
	const char* key = kUseHqPreview ? "preview-hq-mp3" : "preview-lq-mp3";

	long count = gTagCount[tagIndex];
	long pages = count > 0 ? (count + kPageSize - 1) / kPageSize : kMaxPages;
	if(pages > kMaxPages) pages = kMaxPages;
	long page = (long)(esp_random() % (uint32_t) pages) + 1;

	int n = 0;
	for(int attempt = 0; attempt < 3 && n == 0; attempt++){
		char extra[120];
		snprintf(extra, sizeof extra, "&fields=id,name,username,license,previews&page_size=%d&page=%ld", kPageSize, page);
		body = "";
		if(getJson(client, searchUrl(tag, extra), body)){
			long c = 0;
			if(jsonInt(body.c_str(), "count", c)){ gTagCount[tagIndex] = c; count = c; }
			n = parseCandidates(body.c_str(), gCand, kPageSize, key);
			if(n == 0 && count <= 0) return ERR_NO_RESULTS;
			if(n == 0){                           // page beyond the end: pick one that exists
				long valid = (count + kPageSize - 1) / kPageSize;
				if(valid < 1) valid = 1;
				page = (long)(esp_random() % (uint32_t) valid) + 1;
			}
		}else{
			page = 1;                             // the request itself failed (e.g. 404 for a page that does not exist): page 1 always exists
		}
	}
	body = "";
	if(n == 0) return ERR_SEARCH;

	for(int i = n - 1; i > 0; i--){                // shuffle so repeated fetches do not follow the search order
		int j = (int)(esp_random() % (uint32_t)(i + 1));
		Candidate t = gCand[i]; gCand[i] = gCand[j]; gCand[j] = t;
	}
	gCandCount = n; gCandNext = 0; gCandTag = tagIndex;
	Serial.printf("Freesound: %ld matches for \"%s\", %d candidates cached\n", count, tag, n);
	return ERR_NONE;
}

// ---- download into RAM -------------------------------------------------------------------------------
class MemSink : public Stream {
public:
	MemSink(uint8_t* b, size_t cap, int total) : buf(b), cap(cap), total(total) {}
	size_t write(const uint8_t* data, size_t n) override {
		if(bytes + n > cap){ overflow = true; return 0; }
		memcpy(buf + bytes, data, n);
		bytes += n;
		gProgress = total > 0 ? 0.5f * (float) bytes / (float) total : 0.25f;   // download = first half of the progress bar
		return n;
	}
	size_t write(uint8_t b) override { return write(&b, 1); }
	int available() override { return 0; }
	int read() override { return -1; }
	int peek() override { return -1; }
	void flush() override {}
	size_t bytes = 0;
	bool overflow = false;
private:
	uint8_t* buf; size_t cap; int total;
};

// Downloads one preview over |client|. The buffer is allocated to the exact size.
static bool downloadPreview(WiFiClientSecure& client, const Candidate& c, uint8_t*& outBuf, size_t& outLen){
	const std::string url = c.url;               // the CDN answers plain HTTP with a 301 to HTTPS, so go straight to HTTPS
	if(!client.connected() && !connectTls(client, url)) return false;

	HTTPClient http;
	http.setReuse(true);
	http.setTimeout(kHttpTimeoutMs);
	followRedirects(http, 0);
	if(!http.begin(client, url.c_str())) return false;
	int code = http.GET();
	if(code != 200){ Serial.printf("Freesound: preview HTTP %d\n", code); http.end(); return false; }

	const int total = http.getSize();
	const size_t maxBytes = mem::hasPsram() ? kMaxDownload : kMaxDownloadNoPsram;
	size_t cap = total > 0 ? (size_t) total + 64 : maxBytes;
	if(cap > maxBytes){ Serial.printf("Freesound: preview too large (%d bytes)\n", total); http.end(); return false; }
	uint8_t* buf = (uint8_t*) mem::alloc(cap);
	if(!buf){ logHeap("cannot allocate the download buffer"); http.end(); return false; }

	MemSink sink(buf, cap, total);
	http.writeToStream(&sink);
	http.end();
	if(sink.overflow || sink.bytes < 256){ free(buf); return false; }
	outBuf = buf; outLen = sink.bytes;
	return true;
}

// ---- the whole job -----------------------------------------------------------------------------------
static Err doFetch(int tagIndex){
	SampleBank& bank = gEngine->sample();
	const uint32_t t0 = millis();
	uint32_t tWifi = 0, tSearch = 0, tDownload = 0;
	logHeap("task started");

	Err err = ERR_NONE;
	bool bufferTouched = false;
	uint8_t* newBuf = nullptr;            // staging buffer for the new sample (PSRAM path)
	uint32_t newCap = 0;
	uint8_t* mp3 = nullptr;               // the compressed preview
	size_t mp3Len = 0;
	SampleInfo info;

	do{
		// without PSRAM the old sample has to make room for WiFi/TLS (save it first if it never reached flash)
		if(!mem::hasPsram()){
			if(gSampleDirty && samplestore::save(bank)) gSampleDirty = false;
			free(bank.data); bank.data = nullptr; bank.len = 0;
			bufferTouched = true;
			logHeap("sample buffer released");
		}

		// 1. WiFi
		gState = ST_CONNECTING;
		if(!connectWifi()){ err = ERR_WIFI; break; }
		tWifi = millis() - t0;

		// 2. candidates: cached list unless the tag changed or the list is used up
		gState = ST_SEARCHING;
		if(gCandTag != tagIndex || gCandNext >= gCandCount){
			err = refillCandidates(tagIndex);
			if(err != ERR_NONE) break;
		}
		tSearch = millis() - t0 - tWifi;

		// 3. download ONE preview (next candidate if one fails). Nothing runs in the background afterwards:
		//    WiFi traffic while the sequencer plays made the device freeze.
		gState = ST_DOWNLOADING;
		gProgress = 0;
		{
			WiFiClientSecure cdn;
			configureClient(cdn);
			bool got = false;
			for(int attempt = 0; attempt < 3 && !got; attempt++){
				if(gCandNext >= gCandCount){ if(refillCandidates(tagIndex) != ERR_NONE) break; }
				const Candidate& c = gCand[gCandNext++];
				if(downloadPreview(cdn, c, mp3, mp3Len)){
					got = true;
					info.id = (uint32_t) c.id;
					strncpy(info.name, c.name, sizeof info.name - 1);
					strncpy(info.user, c.user, sizeof info.user - 1);
					strncpy(info.license, c.license, sizeof info.license - 1);
				}
			}
			if(!got){ err = ERR_DOWNLOAD; break; }
		}
		tDownload = millis() - t0 - tWifi - tSearch;
		wifiOff();                                   // WiFi is off for good before decoding / playing
		Serial.printf("Freesound: preview %u bytes\n", (unsigned) mp3Len);
		const uint32_t tDecodeStart = millis();

		// 5. decode into a fresh sample buffer (the old one stays valid until the swap)
		Mp3ToSample* conv = new Mp3ToSample(nullptr, 0);
		if(!conv || !conv->ok()){ logHeap("cannot allocate the MP3 decoder"); delete conv; err = ERR_MEMORY; break; }
		uint32_t want = sampleCapacity();
		const uint32_t block = (uint32_t) mem::largestBlock();
		if(block < want + 1024) want = block > 1024 ? block - 1024 : 0;
		if(want < 8000){ logHeap("not enough memory for a sample buffer"); delete conv; err = ERR_MEMORY; break; }
		if(want < sampleCapacity()) Serial.printf("Freesound: sample limited to %.2f s by free memory\n", (double) want / kSampleRate);
		if(mem::hasPsram()){
			newBuf = (uint8_t*) mem::alloc(want);
			if(!newBuf){ logHeap("cannot allocate the sample buffer"); delete conv; err = ERR_MEMORY; break; }
			newCap = want;
		}else{
			if(!bank.alloc(want)){ logHeap("cannot allocate the sample buffer"); delete conv; err = ERR_MEMORY; break; }
			newBuf = bank.data; newCap = bank.cap;
		}
		conv->setOutput(newBuf, newCap);
		for(size_t off = 0; off < mp3Len; off += 4096){
			size_t n = mp3Len - off < 4096 ? mp3Len - off : 4096;
			bool more = conv->feed(mp3 + off, n);
			gProgress = 0.5f + 0.5f * (float) conv->length() / (float) newCap;
			if(!more) break;
		}
		conv->finish();
		uint32_t n = conv->length();
		delete conv;
		if(n < 400){ err = ERR_DECODE; break; }      // < 17 ms: nothing usable came out

		n = finishSample(newBuf, n);
		if(newBuf != bank.data){                      // PSRAM path: swap the buffers (engine is muted)
			uint8_t* old = bank.data;
			bank.data = newBuf; bank.cap = newCap;
			newBuf = nullptr;
			free(old);
		}
		bank.info = info;
		bank.len = n;
		bufferTouched = false;
		Serial.printf("Freesound: decoded in %u ms\n", (unsigned)(millis() - tDecodeStart));
		gSampleDirty = true;                          // flash write happens later, when the box is idle
		Serial.printf("Freesound: #%u \"%s\" by %s (%s), %.2f s\n", (unsigned) info.id, info.name, info.user, info.license, (double) n / kSampleRate);
	}while(false);

	free(mp3);
	if(newBuf && newBuf != bank.data) free(newBuf);   // staging buffer of a failed download
	wifiOff();
	if(!bank.data) bank.alloc(sampleCapacity());
	if(err != ERR_NONE && bufferTouched){             // only the no-PSRAM path destroys the old sample
		if(!samplestore::load(bank)) gEngine->useDefaultSample();
	}
	Serial.printf("Freesound: wifi %u ms, search %u ms%s, download %u ms, total %u ms\n", (unsigned) tWifi, (unsigned) tSearch,
		tSearch < 50 ? " (cached)" : "", (unsigned) tDownload, (unsigned)(millis() - t0));

	Cmd off; off.type = C_HOLD; off.b = 0;
	gEngine->postAux(off);
	return err;
}

// After a download the engine re-creates its big effect buffers. If the heap is too fragmented for that
// (only possible without PSRAM) the cleanest fix is a restart; project and sample are saved first.
static void healthCheck(){
	uint32_t t0 = millis();
	while(gEngine->isHeld() && millis() - t0 < 3000) delay(20);
	delay(150);
	if(gEngine->fxBuffersOk()) return;
	logHeap("effect buffers could not be re-created");
	if(gSampleDirty){
		if(samplestore::save(gEngine->sample())) gSampleDirty = false;
		else { Serial.println("Freesound: heap is fragmented but the new sample could not be saved, so no restart. Restart manually to restore the effects."); return; }
	}
	Serial.println("Freesound: heap fragmented - saving the project and restarting to get a clean heap");
	uint32_t seq = gEngine->snapshotSeq();
	Cmd s; s.type = C_SNAPSHOT; gEngine->postAux(s);
	t0 = millis();
	while(gEngine->snapshotSeq() == seq && millis() - t0 < 1500) delay(10);
	storage::save(gEngine->snapshot());
	delay(300);
	ESP.restart();
}

static void fetchTask(void* arg){
	const int tag = (int)(intptr_t) arg;
	logHeap("fetch begins");
	Err e = doFetch(tag);
	healthCheck();
	gErr = e;
	gState = e == ERR_NONE ? ST_DONE : ST_ERROR;
	if(e != ERR_NONE) Serial.printf("Freesound: failed (%s)\n", errorLabel(e));
	gRunning = false;
	vTaskDelete(nullptr);
}

bool fetch(int tagIndex){
	if(gRunning || !gEngine || gEngine->isHeld()) return false;   // still busy, or the previous hold is not released yet
	gErr = ERR_NONE;
	gProgress = 0;
	if(gSsid.length() == 0){ gErr = ERR_NO_WIFI_CFG; gState = ST_ERROR; Serial.println("Freesound: no WiFi credentials, use: ssid <name> / pass <password>"); return true; }
	if(gKey.length() == 0){ gErr = ERR_NO_KEY; gState = ST_ERROR; Serial.println("Freesound: no API key, use: key <api key>"); return true; }

	gRunning = true;
	gState = ST_CONNECTING;
	gPendingTag = tagIndex;
	gHoldAskedAt = millis();
	gPending = true;
	// Mute the engine first (without PSRAM this also frees the effect buffers) so the task stack, WiFi and TLS find heap.
	Cmd c; c.type = C_HOLD; c.b = 1;
	gEngine->post(c);                         // UI thread = producer of the main ring
	return true;
}

void poll(){
	if(!gPending) return;
	if(gEngine->isHeld()){
		gPending = false;
		logHeap("engine muted");
		// 16 KB: TLS handshake + HTTPClient. The MP3 decoder's big scratch buffer lives on the heap (see Mp3Decode.cpp).
		// Core 1 so the audio task on core 0 is untouched.
		if(xTaskCreatePinnedToCore(fetchTask, "gbFetch", 16 * 1024, (void*)(intptr_t) gPendingTag, 2, nullptr, 1) != pdPASS){
			logHeap("cannot create the download task: out of memory");
			gErr = ERR_MEMORY; gState = ST_ERROR; gRunning = false;
			Cmd off; off.type = C_HOLD; off.b = 0; gEngine->post(off);
		}
	}else if(millis() - gHoldAskedAt > 1500){
		gPending = false;
		Serial.println("Freesound: the audio engine did not acknowledge the mute request");
		gErr = ERR_BUSY; gState = ST_ERROR; gRunning = false;
		Cmd off; off.type = C_HOLD; off.b = 0; gEngine->post(off);
	}
}

// ---- serial console ------------------------------------------------------------------------------------
void serviceSerial(){
	static String line;
	while(Serial.available()){
		char ch = (char) Serial.read();
		if(ch == '\r') continue;
		if(ch != '\n'){ if(line.length() < 120) line += ch; continue; }

		String cmd = line, arg;
		line = "";
		int sp = cmd.indexOf(' ');
		if(sp > 0){ arg = cmd.substring(sp + 1); cmd = cmd.substring(0, sp); }
		cmd.toLowerCase();

		if(cmd == "ssid"){ gSsid = arg; cfgSave(); Serial.println("ssid saved"); }
		else if(cmd == "pass"){ gPass = arg; cfgSave(); Serial.println("password saved"); }
		else if(cmd == "key"){ gKey = arg; cfgSave(); Serial.println("API key saved"); }
		else if(cmd == "wipe"){ gSsid = gPass = gKey = ""; SPIFFS.remove(kCfgPath); Serial.println("credentials removed"); }
		else if(cmd == "heap"){ logHeap("heap"); }
		else if(cmd == "status"){ if(gStatusCb) gStatusCb(); }
		else if(cmd == "net"){
			Serial.printf("SPIFFS: %u of %u bytes used\n", (unsigned) SPIFFS.usedBytes(), (unsigned) SPIFFS.totalBytes());
			Serial.printf("ssid: %s | password: %s | key: %s | state %d\n",
				gSsid.length() ? gSsid.c_str() : "(none)", gPass.length() ? "set" : "(none)", gKey.length() ? "set" : "(none)", (int) gState);
			if(gEngine) Serial.printf("sample: \"%s\" by %s (%s), %u samples\n", gEngine->sample().info.name, gEngine->sample().info.user,
				gEngine->sample().info.license, (unsigned) gEngine->sample().len);
		}
		else if(cmd == "fetch"){
			int tag = gEngine ? gEngine->project().sound[T_SMPL].p[P_ROOT] : 0;
			Serial.println(fetch(tag) ? "fetching..." : "busy");
		}
		else if(cmd.length()) Serial.println("commands: ssid <name> | pass <password> | key <api key> | net | status | heap | fetch | wipe");
	}
}

} // namespace net
} // namespace gb
