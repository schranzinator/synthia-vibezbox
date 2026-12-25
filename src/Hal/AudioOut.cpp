#include <Arduino.h>
#include <driver/i2s.h>
#include <Synthia.h>          // i2s_pin_config (BCK 21 / WS 4 / DO 14)
#include "AudioOut.h"

namespace gb {

static Engine* gEngine = nullptr;
static constexpr int kChunk = 128;   // samples per i2s_write

static void audioTask(void*){
	int16_t pcm[kChunk];
	int32_t frames[kChunk];
	for(;;){
		gEngine->render(pcm, kChunk);
		// The amp expects MSB-justified 32-bit slots (same format as the stock firmware): int16 -> upper half.
		for(int i = 0; i < kChunk; i++) frames[i] = ((int32_t) pcm[i]) << 16;
		size_t written = 0;
		i2s_write(I2S_NUM_0, frames, sizeof(frames), &written, portMAX_DELAY);
	}
}

bool AudioOut::begin(Engine* engine){
	gEngine = engine;

	const i2s_config_t cfg = {
		.mode = i2s_mode_t(I2S_MODE_MASTER | I2S_MODE_TX),
		.sample_rate = kSampleRate,
		.bits_per_sample = I2S_BITS_PER_SAMPLE_32BIT,
		.channel_format = I2S_CHANNEL_FMT_ONLY_RIGHT,
		.communication_format = i2s_comm_format_t(I2S_COMM_FORMAT_I2S | I2S_COMM_FORMAT_I2S_MSB),
		.intr_alloc_flags = 0,
		.dma_buf_count = 3,
		.dma_buf_len = 128,          // ~16 ms total latency
		.use_apll = false,
		.tx_desc_auto_clear = true,
		.fixed_mclk = 0
	};

	if(i2s_driver_install(I2S_NUM_0, &cfg, 0, nullptr) != ESP_OK) return false;

	i2s_pin_config_t pins = i2s_pin_config;
	pins.data_in_num = I2S_PIN_NO_CHANGE;       // microphone is not used by the groovebox
	if(i2s_set_pin(I2S_NUM_0, &pins) != ESP_OK) return false;
	i2s_zero_dma_buffer(I2S_NUM_0);

	xTaskCreatePinnedToCore(audioTask, "gbAudio", 6144, nullptr, 5, nullptr, 0);
	return true;
}

} // namespace gb
