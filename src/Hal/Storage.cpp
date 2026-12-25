#include <Arduino.h>
#include <SPIFFS.h>
#include "Storage.h"
#include "../Core/Project.h"

namespace gb {
namespace storage {

static const char* kPath = "/groovebox.bin";
static const char* kTmp  = "/groovebox.tmp";

#pragma pack(push, 1)
struct Header { uint32_t magic; uint16_t version; uint16_t size; uint32_t crc; };
#pragma pack(pop)

static uint32_t projectCrc(const Project& p){ return crc32(&p, offsetof(Project, crc)); }

bool load(Project& out){
	File f = SPIFFS.open(kPath, "r");
	if(!f) return false;

	Header h;
	bool ok = f.read((uint8_t*) &h, sizeof(h)) == sizeof(h) && h.magic == 0x47423031 && h.size == sizeof(Project);
	static Project tmp;                    // static: keeps the 3.4 KB off the task stack
	if(ok) ok = f.read((uint8_t*) &tmp, sizeof(Project)) == sizeof(Project);
	f.close();
	if(!ok) return false;
	if(projectCrc(tmp) != h.crc) return false;
	if(tmp.magic != 0x47423031) return false;

	sanitize(tmp);
	out = tmp;
	return true;
}

bool save(const Project& in){
	static Project tmp;
	tmp = in;
	tmp.crc = 0;
	Header h { 0x47423031, 1, (uint16_t) sizeof(Project), projectCrc(tmp) };
	tmp.crc = h.crc;

	File f = SPIFFS.open(kTmp, "w");
	if(!f) return false;
	bool ok = f.write((const uint8_t*) &h, sizeof(h)) == sizeof(h)
	       && f.write((const uint8_t*) &tmp, sizeof(Project)) == sizeof(Project);
	f.close();
	if(!ok){
		Serial.printf("Storage: write failed (SPIFFS used %u of %u bytes)\n", (unsigned) SPIFFS.usedBytes(), (unsigned) SPIFFS.totalBytes());
		SPIFFS.remove(kTmp);
		return false;
	}

	SPIFFS.remove(kPath);
	return SPIFFS.rename(kTmp, kPath);
}

void erase(){ SPIFFS.remove(kPath); SPIFFS.remove(kTmp); }

} // namespace storage
} // namespace gb
