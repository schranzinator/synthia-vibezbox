// Tests for the portable network-side code: JSON helpers, MP3 streaming decode + resample, sample post-processing.
#include <cstdio>
#include <cmath>
#include <vector>
#include <string>
#include "../src/Net/MiniJson.h"
#include "../src/Net/Mp3Decode.h"
#include "../src/Dsp/Sampler.h"
using namespace gb; using namespace gb::net;
static int fails = 0;
#define CHECK(c, m) do{ if(!(c)){ printf("FAIL: %s\n", m); fails++; } else printf("ok:   %s\n", m); }while(0)

static std::vector<uint8_t> readAll(const char* p){
	std::vector<uint8_t> v; FILE* f = fopen(p, "rb"); if(!f) return v;
	uint8_t b[4096]; size_t n; while((n = fread(b, 1, sizeof b, f)) > 0) v.insert(v.end(), b, b + n); fclose(f); return v;
}
static double dominantHz(const uint8_t* d, uint32_t n){   // zero-crossing estimate over the middle part
	uint32_t a = n / 4, b = n * 3 / 4; int zc = 0;
	for(uint32_t i = a + 1; i < b; i++) if((mulawDecode(d[i - 1]) < 0) != (mulawDecode(d[i]) < 0)) zc++;
	return zc / 2.0 / ((double)(b - a) / kSampleRate);
}
static uint32_t decode(const char* path, size_t chunk, std::vector<uint8_t>& out, int& hz){
	std::vector<uint8_t> mp3 = readAll(path);
	out.assign(kSampleMaxSamples, 0);
	Mp3ToSample conv(out.data(), kSampleMaxSamples);
	for(size_t i = 0; i < mp3.size(); i += chunk){
		size_t n = std::min(chunk, mp3.size() - i);
		if(!conv.feed(mp3.data() + i, n)) break;
	}
	conv.finish(); hz = conv.sourceRate();
	return conv.length();
}

int main(){
	// ---- JSON ----
	const char* count = "{\"count\": 4821,\"next\":\"https:\\/\\/freesound.org\\/apiv2\\/search\\/text\\/?page=2\",\"results\":[{\"id\":1}]}";
	long n = 0;
	CHECK(jsonInt(count, "count", n) && n == 4821, "json: count parsed");
	const char* res = "{\"count\":9,\"results\":[{\"id\":371231,\"name\":\"Snare \\\"Hit\\\" \\u00e9.wav\",\"username\":\"dj_x\","
	                  "\"license\":\"http:\\/\\/creativecommons.org\\/publicdomain\\/zero\\/1.0\\/\",\"duration\":0.74,"
	                  "\"previews\":{\"preview-hq-mp3\":\"https:\\/\\/cdn.freesound.org\\/previews\\/371\\/371231_1-hq.mp3\","
	                  "\"preview-lq-mp3\":\"https:\\/\\/cdn.freesound.org\\/previews\\/371\\/371231_1-lq.mp3\"}}]}";
	char buf[200];
	CHECK(jsonStr(res, "preview-lq-mp3", buf, sizeof buf) && std::string(buf) == "https://cdn.freesound.org/previews/371/371231_1-lq.mp3", "json: preview URL unescaped");
	CHECK(jsonStr(res, "name", buf, sizeof buf) && std::string(buf) == "Snare \"Hit\" ?.wav", "json: name with escapes");
	CHECK(jsonInt(res, "id", n) && n == 371231, "json: id");
	char tiny[6]; CHECK(jsonStr(res, "username", tiny, sizeof tiny) && std::string(tiny) == "dj_x", "json: short string fits");
	char tiny2[4]; CHECK(jsonStr(res, "license", tiny2, sizeof tiny2) && strlen(tiny2) == 3, "json: truncates safely");
	CHECK(!jsonStr(res, "nope", buf, sizeof buf), "json: missing key");
	std::string f = buildFilter("kick", 1.3f);
	std::string e = urlEncode(f.c_str());
	printf("   filter: %s\n   encoded: %s\n", f.c_str(), e.c_str());
	CHECK(e.find(' ') == std::string::npos && e.find("%22Creative%20Commons%200%22") != std::string::npos, "url-encoded filter has no raw spaces/quotes");
	CHECK(urlHost("https://cdn.freesound.org/previews/1.mp3") == "cdn.freesound.org" && endsWith(urlHost("https://cdn.freesound.org/x"), "freesound.org"), "url host helper");

	// ---- candidate list (arbitrary key order, nested objects, braces/quotes inside strings) ----
	{
		const char* list = "{\"count\": 321, \"results\": ["
			"{\"previews\": {\"preview-hq-mp3\": \"https:\\/\\/cdn.freesound.org\\/a-hq.mp3\", \"preview-lq-mp3\": \"https:\\/\\/cdn.freesound.org\\/a-lq.mp3\"}, \"id\": 11, \"name\": \"kick {big} \\\"one\\\"\", \"username\": \"u1\", \"license\": \"cc0-1\"},"
			"{\"id\": 22, \"name\": \"snare\", \"username\": \"u2\", \"license\": \"cc0-2\", \"previews\": {\"preview-lq-mp3\": \"https:\\/\\/cdn.freesound.org\\/b-lq.mp3\"}},"
			"{\"id\": 33, \"name\": \"no preview here\", \"username\": \"u3\", \"license\": \"x\", \"previews\": {}},"
			"{\"id\": 44, \"name\": \"last\", \"username\": \"u4\", \"license\": \"y\", \"previews\": {\"preview-lq-mp3\": \"https:\\/\\/cdn.freesound.org\\/d-lq.mp3\"}}"
			"], \"next\": null}";
		Candidate c[15];
		int k = parseCandidates(list, c, 15, "preview-lq-mp3");
		printf("   parsed %d candidates: %ld %ld %ld\n", k, c[0].id, c[1].id, c[2].id);
		CHECK(k == 3 && c[0].id == 11 && c[1].id == 22 && c[2].id == 44, "candidate list: 3 usable of 4, any key order, nested previews");
		CHECK(std::string(c[0].url) == "https://cdn.freesound.org/a-lq.mp3" && std::string(c[0].name) == "kick {big} \"one\"", "candidate fields (escaped quotes and braces in the name)");
		CHECK(parseCandidates(list, c, 2, "preview-lq-mp3") == 2, "candidate list respects the maximum");
		CHECK(parseCandidates("{\"count\":0,\"results\":[]}", c, 15, "preview-lq-mp3") == 0 && parseCandidates("garbage", c, 15, "x") == 0, "empty / garbage lists");
	}

	// ---- MP3 decode ----
	std::vector<uint8_t> o; int hz = 0;
	uint32_t len = decode("testdata/sine440_mono44k.mp3", 1000, o, hz);
	printf("   mono 44.1k: %u samples, %.1f Hz, src %d Hz\n", len, dominantHz(o.data(), len), hz);
	CHECK(hz == 44100 && len > 14000 && len < 16500, "mono 44.1 kHz -> ~0.65 s at 24 kHz (incl. encoder padding)");
	CHECK(fabs(dominantHz(o.data(), len) - 440.0) < 12.0, "pitch preserved after resampling (440 Hz)");
	for(size_t chunk : { (size_t)1, (size_t)7, (size_t)333, (size_t)5000 }){
		std::vector<uint8_t> o2; int hz2;
		uint32_t l2 = decode("testdata/sine440_mono44k.mp3", chunk, o2, hz2);
		char m[80]; snprintf(m, sizeof m, "streaming in %zu-byte chunks gives the same result", chunk);
		CHECK(l2 == len && memcmp(o.data(), o2.data(), len) == 0, m);
	}
	len = decode("testdata/sine1k_stereo48k.mp3", 512, o, hz);
	printf("   stereo 48k: %u samples, %.1f Hz, src %d Hz\n", len, dominantHz(o.data(), len), hz);
	CHECK(hz == 48000 && fabs(dominantHz(o.data(), len) - 1000.0) < 25.0, "stereo 48 kHz handled (1 kHz)");
	len = decode("testdata/long_22k.mp3", 800, o, hz);
	printf("   long 22.05k clip (4.5 s) -> %u samples (cap %u)\n", len, (unsigned) kSampleMaxSamples);
	CHECK(len == kSampleMaxSamples, "output is capped at the sample buffer size (3 s), no overflow");
	// guard bytes beyond cap stay untouched
	{
		std::vector<uint8_t> big(kSampleMaxSamples + 64, 0x5A);
		std::vector<uint8_t> mp3 = readAll("testdata/long_22k.mp3");
		Mp3ToSample c(big.data(), kSampleMaxSamples); for(size_t i = 0; i < mp3.size(); i += 900) if(!c.feed(mp3.data() + i, std::min<size_t>(900, mp3.size() - i))) break;
		bool guard = true; for(int i = 0; i < 64; i++) if(big[kSampleMaxSamples + i] != 0x5A) guard = false;
		CHECK(guard, "no write past the end of the buffer");
	}
	// decoder allocated first, output attached afterwards (the order the firmware uses)
	{
		std::vector<uint8_t> mp3 = readAll("testdata/sine440_mono44k.mp3");
		std::vector<uint8_t> a(kSampleMaxSamples, 0xFF);
		Mp3ToSample c(nullptr, 0); CHECK(c.ok(), "decoder can be created without an output buffer");
		c.setOutput(a.data(), kSampleMaxSamples);
		for(size_t i = 0; i < mp3.size(); i += 700) c.feed(mp3.data() + i, std::min<size_t>(700, mp3.size() - i));
		c.finish();
		CHECK(c.length() == 15673 && fabs(dominantHz(a.data(), c.length()) - 440.0) < 12.0, "setOutput() path decodes identically");
	}
	// garbage in -> no crash, nothing decoded
	{
		std::vector<uint8_t> g(kSampleMaxSamples); Mp3ToSample c(g.data(), kSampleMaxSamples);
		std::vector<uint8_t> junk(20000); for(size_t i = 0; i < junk.size(); i++) junk[i] = (uint8_t)(i * 31 + 7);
		for(size_t i = 0; i < junk.size(); i += 1500) c.feed(junk.data() + i, 1500);
		c.finish();
		CHECK(c.length() < 100, "garbage input is rejected without crashing");
	}

	// ---- post-processing ----
	{
		std::vector<uint8_t> s(24000, 0xFF);
		for(int i = 0; i < 12000; i++) s[i] = mulawEncode((int16_t)(300 + (i >= 3000 ? 2500 * sin(i * 0.05) : 0)));   // DC offset + 3000 samples of leading silence
		uint32_t l = finishSample(s.data(), 12000);
		int peak = 0; double sum = 0; for(uint32_t i = 0; i < l; i++){ int v = mulawDecode(s[i]); peak = std::max(peak, abs(v)); sum += v; }
		printf("   finishSample: len %u peak %d mean %.1f\n", l, peak, sum / l);
		CHECK(l < 9500 && l > 8900, "leading silence trimmed");
		CHECK(peak > 24000 && peak <= 32767, "normalised to near full scale");
		CHECK(fabs(sum / l) < 1500, "DC removed");
		CHECK(abs(mulawDecode(s[l - 1])) < 400, "tail faded to avoid clicks");
	}
	printf("\n%s (%d failures)\n", fails ? "FAILED" : "ALL PASSED", fails);
	return fails ? 1 : 0;
}
