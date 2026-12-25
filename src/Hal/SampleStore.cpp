#include <Arduino.h>
#include <SPIFFS.h>
#include "SampleStore.h"
#include "../Core/Types.h"

namespace gb {
namespace samplestore {

static const char* kPath   = "/sample.bin";
static const char* kLegacy = "/sample.tmp";      // left behind by older firmware versions: it wastes space
static const uint32_t kMagic = 0x53424733;       // 'SBG3': raw 8-bit mu-law bytes, exactly as kept in RAM

#pragma pack(push, 1)
struct Header { uint32_t magic; uint32_t len; uint32_t crc; SampleInfo info; };
#pragma pack(pop)

static const size_t kChunk = 512;

bool load(SampleBank& bank){
	if(!bank.data) return false;
	File f = SPIFFS.open(kPath, "r");
	if(!f) return false;
	Header h;
	if(f.read((uint8_t*) &h, sizeof(h)) != sizeof(h) || h.magic != kMagic || h.len < 8 || h.len > bank.cap){ f.close(); return false; }

	uint8_t buf[kChunk];
	uint32_t crc = 0xFFFFFFFFu, done = 0;
	while(done < h.len){
		size_t want = h.len - done < kChunk ? h.len - done : kChunk;
		if(f.read(buf, want) != want){ f.close(); return false; }
		crc = crc32Update(crc, buf, want);
		memcpy(bank.data + done, buf, want);
		done += want;
	}
	f.close();
	if(~crc != h.crc) return false;               // caller restores the default sample
	h.info.name[sizeof(h.info.name) - 1] = 0;
	h.info.user[sizeof(h.info.user) - 1] = 0;
	h.info.license[sizeof(h.info.license) - 1] = 0;
	bank.info = h.info;
	bank.len = h.len;
	return true;
}

bool save(const SampleBank& bank){
	if(!bank.data || bank.len < 8){ Serial.println("SampleStore: nothing to save"); return false; }

		Header h; h.magic = kMagic; h.len = bank.len; h.crc = crc32(bank.data, bank.len); h.info = bank.info;

	// Free the old files FIRST: SPIFFS is small and keeping two copies at once is what made saving fail.
	SPIFFS.remove(kPath);
	SPIFFS.remove(kLegacy);

	// SPIFFS needs free blocks to garbage-collect; writing into an almost full partition can stall for a very long time.
	const size_t need = sizeof(h) + bank.len, freeBytes = SPIFFS.totalBytes() - SPIFFS.usedBytes();
	if(freeBytes < need + 16384){
		Serial.printf("SampleStore: flash too full to save safely (%u free, %u needed + 16 KB reserve) - sample kept in RAM only\n", (unsigned) freeBytes, (unsigned) need);
		return false;
	}
	File f = SPIFFS.open(kPath, "w");
	bool ok = (bool) f && f.write((const uint8_t*) &h, sizeof(h)) == sizeof(h);
	for(uint32_t done = 0; ok && done < bank.len;){
		size_t n = bank.len - done < kChunk ? bank.len - done : kChunk;
		ok = f.write(bank.data + done, n) == n;
		done += n;
	}
	if(f) f.close();
	if(!ok){
		Serial.printf("SampleStore: write failed (SPIFFS used %u of %u bytes, need ~%u)\n",
			(unsigned) SPIFFS.usedBytes(), (unsigned) SPIFFS.totalBytes(), (unsigned)(sizeof(h) + bank.len));
		SPIFFS.remove(kPath);
	}
	if(ok) Serial.printf("SampleStore: saved %u bytes (SPIFFS %u of %u used)\n", (unsigned) need, (unsigned) SPIFFS.usedBytes(), (unsigned) SPIFFS.totalBytes());
	return ok;
}

} // namespace samplestore
} // namespace gb
