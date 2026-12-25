extern void* gb_mp3_scratch;                       // heap block for minimp3's scratch (see minimp3.h patch)
#define MINIMP3_SCRATCH_PTR() ((mp3dec_scratch_t*) gb_mp3_scratch)
#define MINIMP3_IMPLEMENTATION
#define MINIMP3_ONLY_MP3
#define MINIMP3_NO_SIMD
#include "minimp3.h"
#include <stdlib.h>
#include <string.h>
#include "Mp3Decode.h"
#include "../Core/Types.h"
#include "../Dsp/MuLaw.h"
#include "../Core/Mem.h"

void* gb_mp3_scratch = nullptr;

namespace gb {
namespace net {

static const size_t kInBuf = 5120;
// minimp3 discards a trailing partial frame as 'junk' when it cannot see the following header, so while
// streaming we only decode while at least two maximum-size frames (2 x 1441 bytes) are buffered.
static const size_t kReserve = 2 * 1441 + 8;

Mp3ToSample::Mp3ToSample(uint8_t* o, uint32_t capacity) : dec(nullptr), scratch(nullptr), inBuf(nullptr), pcm(nullptr), out(o), cap(capacity){
	scratch = mem::allocFast(sizeof(mp3dec_scratch_t));     // biggest block first (~18 KB)
	dec = mem::calloc0Fast(sizeof(mp3dec_t));
	pcm = (int16_t*) mem::allocFast(MINIMP3_MAX_SAMPLES_PER_FRAME * sizeof(int16_t));
	inBuf = (uint8_t*) mem::allocFast(kInBuf);
	gb_mp3_scratch = scratch;
	if(dec) mp3dec_init((mp3dec_t*) dec);
}

Mp3ToSample::~Mp3ToSample(){ gb_mp3_scratch = nullptr; free(scratch); free(dec); free(inBuf); free(pcm); }

void Mp3ToSample::emit(const int16_t* s, int perCh, int ch, int hz){
	if(hz != srcHz){ srcHz = hz; step = (float) hz / (float) kSampleRate; }
	for(int i = 0; i < perCh && outLen < cap; i++){
		int m = ch >= 2 ? ((int) s[i * ch] + (int) s[i * ch + 1]) / 2 : (int) s[i * ch];
		acc += (float) m; accN++;
		phase += 1.0f;
		if(phase >= step){                 // box filter over |step| input samples = cheap anti-alias
			phase -= step;
			out[outLen++] = mulawEncode((int16_t)(acc / (float) accN));
			acc = 0; accN = 0;
		}
	}
}

void Mp3ToSample::drain(bool atEnd){
	size_t off = 0;
	while(have - off > (atEnd ? 0 : kReserve) && !full()){
		mp3dec_frame_info_t info;
		int n = mp3dec_decode_frame((mp3dec_t*) dec, inBuf + off, (int)(have - off), pcm, &info);
		if(info.frame_bytes == 0){
			if(atEnd) off = have;           // nothing decodable left
			break;                          // otherwise: need more data
		}
		off += (size_t) info.frame_bytes;
		if(n > 0){ nFrames++; emit(pcm, n, info.channels, info.hz); }
	}
	if(off > 0 && off < have) memmove(inBuf, inBuf + off, have - off);
	have = (off >= have) ? 0 : have - off;
}

bool Mp3ToSample::feed(const uint8_t* data, size_t n){
	if(!ok()) return false;
	while(n > 0 && !full()){
		size_t room = kInBuf - have;
		size_t take = n < room ? n : room;
		memcpy(inBuf + have, data, take);
		have += take; data += take; n -= take;
		drain(false);
		if(have == kInBuf){ // no frame found in a full buffer: junk/ID3 data, drop half to resync
			memmove(inBuf, inBuf + kInBuf / 2, kInBuf / 2);
			have = kInBuf / 2;
		}
	}
	return !full();
}

void Mp3ToSample::finish(){
	if(ok()) drain(true);
}

} // namespace net
} // namespace gb
