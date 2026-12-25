// G.711 mu-law companding. Samples are kept as 8-bit mu-law in RAM and in flash (half the size of 16-bit PCM,
// ~13 bit dynamic range, perfect for a lo-fi groovebox sampler).
#pragma once
#include <stdint.h>

namespace gb {

inline uint8_t mulawEncode(int16_t pcm){
	int s = pcm, sign = 0;
	if(s < 0){ s = -s; sign = 0x80; }
	if(s > 32635) s = 32635;
	s += 0x84;
	int exp = 7;
	for(int mask = 0x4000; (s & mask) == 0 && exp > 0; mask >>= 1) exp--;
	const int mant = (s >> (exp + 3)) & 0x0F;
	return (uint8_t) ~(sign | (exp << 4) | mant);
}

inline int16_t mulawDecode(uint8_t u){
	u = (uint8_t) ~u;
	const int sign = u & 0x80, exp = (u >> 4) & 7, mant = u & 0x0F;
	int s = ((mant << 3) + 0x84) << exp;
	s -= 0x84;
	return (int16_t)(sign ? -s : s);
}

// 256-entry decode table (512 bytes), built on first use
struct MuLawTable {
	int16_t v[256];
	MuLawTable(){ for(int i = 0; i < 256; i++) v[i] = mulawDecode((uint8_t) i); }
};
inline const int16_t* mulawTable(){ static MuLawTable t; return t.v; }

} // namespace gb
