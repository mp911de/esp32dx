#include "mt32.h"

#include <atomic>
#include <cstring>
#include <new>

#include "File.h"
#include "MidiStreamParser.h"
#include "ROMInfo.h"
#include "Synth.h"
#include "Tables.h"
#include "internals.h"
#include "pcm.h"
#ifdef ESP_PLATFORM
#include "esp_attr.h"
#include "freertos/FreeRTOS.h"
#include "freertos/idf_additions.h"
#include "priority.h"
#include "sdkconfig.h"
#define RING_MEMORY EXT_RAM_BSS_ATTR
#else
#define RING_MEMORY
#endif

namespace {

enum {
	SYNTH_RATE = 32000,
	CHUNK_FRAMES = 128,
	RING_FRAMES = 4096,
#ifdef ESP_PLATFORM
	AHEAD_FRAMES = PCM_RATE * CONFIG_ESP386_MT32_BUFFER_MS / 1000,
	STACK = 8192,
	BUSY_MS = 100,
	PAUSE_MS = 2
#endif
};

enum {
	MIDI_CHANNELS = 16,
	KEY_PRESSURE = 0xA,
	CONTROL_CHANGE = 0xB,
	HOLD_PEDAL = 0x40,
	ALL_NOTES_OFF = 0x7B
};

struct Image {
	uint32_t control_bytes;
	uint32_t pcm_bytes;
	MT32Emu::File::SHA1Digest pcm_digest;
	char reserved[3];
};

MT32Emu::Synth* synth;
MT32Emu::DefaultMidiStreamParser* parser;
int16_t earlier[2];
int16_t later[2];
uint32_t phase;
RING_MEMORY int16_t ring[RING_FRAMES * 2];
std::atomic<uint32_t> produced;
std::atomic<uint32_t> consumed;
std::atomic<bool> sounding;

int16_t clamp(int value) {
	return (int16_t)(value > INT16_MAX   ? INT16_MAX
					 : value < INT16_MIN ? INT16_MIN
										 : value);
}

void render_chunk() {
	int16_t rendered[CHUNK_FRAMES * 2];
	const uint32_t start = produced.load(std::memory_order_relaxed);
	const uint32_t room =
		RING_FRAMES - (start - consumed.load(std::memory_order_acquire));
	const unsigned frames = room < CHUNK_FRAMES ? room : CHUNK_FRAMES;
	if (frames == 0) {
		return;
	}
	const unsigned needed = (phase + (frames - 1) * SYNTH_RATE) / PCM_RATE;
	synth->playMsgOnPart(0, KEY_PRESSURE, 0, 0);
	synth->render(rendered, needed);
	const int16_t* next = rendered;
	for (unsigned frame = 0; frame < frames; frame++) {
		for (; phase >= PCM_RATE; phase -= PCM_RATE, next += 2) {
			memcpy(earlier, later, sizeof(earlier));
			memcpy(later, next, sizeof(later));
		}
		int16_t* sample = &ring[((start + frame) % RING_FRAMES) * 2];
		for (int channel = 0; channel < 2; channel++) {
			sample[channel] = (int16_t)(earlier[channel] +
										(later[channel] - earlier[channel]) *
											(int)phase / PCM_RATE);
		}
		phase += SYNTH_RATE;
	}
	produced.store(start + frames, std::memory_order_release);
}

#ifdef ESP_PLATFORM
void run(void*) {
	TickType_t rested = xTaskGetTickCount();
	for (;;) {
		if (xTaskGetTickCount() - rested >= pdMS_TO_TICKS(BUSY_MS)) {
			vTaskDelay(pdMS_TO_TICKS(PAUSE_MS));
			rested = xTaskGetTickCount();
		}
		const uint32_t ready = produced.load(std::memory_order_relaxed) -
							   consumed.load(std::memory_order_acquire);
		if (ready >= AHEAD_FRAMES || !sounding.load()) {
			vTaskDelay(1);
			rested = xTaskGetTickCount();
		} else {
			render_chunk();
			sounding.store(false);
			if (synth->isActive()) {
				sounding.store(true);
			}
		}
	}
}
#endif

}

bool mt32_start(const void* image, size_t length) {
	const Image* header = static_cast<const Image*>(image);
	if (synth != nullptr || length < sizeof(Image) + sizeof(MT32Emu::Tables) ||
		header->pcm_digest[sizeof(header->pcm_digest) - 1] != 0 ||
		header->control_bytes >
			length - sizeof(Image) - sizeof(MT32Emu::Tables) ||
		header->pcm_bytes != (length - sizeof(Image) - sizeof(MT32Emu::Tables) -
							  header->control_bytes) /
								 2) {
		return false;
	}
	const uint8_t* control = static_cast<const uint8_t*>(image) + sizeof(Image);
	const int16_t* decoded =
		reinterpret_cast<const int16_t*>(control + header->control_bytes);
	const uint32_t samples = header->pcm_bytes / 2;
	MT32Emu::ArrayFile control_file(control, header->control_bytes);
	MT32Emu::ArrayFile pcm_file(nullptr, header->pcm_bytes, header->pcm_digest);
	const MT32Emu::ROMImage* control_rom =
		MT32Emu::ROMImage::makeROMImage(&control_file);
	const MT32Emu::ROMImage* pcm_rom =
		MT32Emu::ROMImage::makeROMImage(&pcm_file);
	const void* tables = decoded + samples * 2;
	MT32Emu::Synth* opened = new (std::nothrow) MT32Emu::Synth;
	bool ok = opened != nullptr && control_rom != nullptr &&
			  pcm_rom != nullptr &&
			  MT32Emu::Tables::setPrepared(tables, sizeof(MT32Emu::Tables));
	if (ok) {
		opened->setPreparedPCMData(decoded, decoded + samples, samples);
		opened->setControlROMInPlaceEnabled(true);
		opened->setChunkedVoiceStealEnabled(true);
		opened->setBlockRenderingEnabled(true);
		opened->setSustainRampSkipEnabled(true);
		opened->setVectorWavesEnabled(true);
		opened->setVectorOutputEnabled(true);
		opened->configureMIDIEventQueueSysexStorage(
			MT32Emu::MAX_STREAM_BUFFER_SIZE);
		ok = opened->open(*control_rom, *pcm_rom);
	}
	MT32Emu::ROMImage::freeROMImage(control_rom);
	MT32Emu::ROMImage::freeROMImage(pcm_rom);
	if (ok) {
		parser = new (std::nothrow) MT32Emu::DefaultMidiStreamParser(*opened);
	}
	if (parser == nullptr) {
		delete opened;
		return false;
	}
	synth = opened;
#ifdef ESP_PLATFORM
	if (xTaskCreatePinnedToCoreWithCaps(run, "mt32", STACK, nullptr,
										PRIORITY_MT32, nullptr, CORE_DEVICES,
										MALLOC_CAP_SPIRAM) != pdPASS) {
		delete parser;
		parser = nullptr;
		delete synth;
		synth = nullptr;
	}
#endif
	return synth != nullptr;
}

void mt32_reset(void) {
	if (synth == nullptr) {
		return;
	}
	for (int channel = 0; channel < MIDI_CHANNELS; channel++) {
		const uint8_t silence[] = {(uint8_t)(CONTROL_CHANGE << 4 | channel),
								   HOLD_PEDAL, 0, ALL_NOTES_OFF, 0};
		for (const uint8_t byte : silence) {
			mt32_midi(byte);
		}
	}
}

bool mt32_ready(void) { return synth != nullptr; }

void mt32_midi(uint8_t byte) {
	parser->parseStream(&byte, 1);
	sounding.store(true);
}

void mt32_mix(int16_t* stereo, unsigned frames) {
	if (synth == nullptr) {
		return;
	}
	const uint32_t start = consumed.load(std::memory_order_relaxed);
#ifndef ESP_PLATFORM
	while (synth->isActive() &&
		   produced.load(std::memory_order_relaxed) - start < frames) {
		render_chunk();
	}
#endif
	const uint32_t ready = produced.load(std::memory_order_acquire) - start;
	const unsigned count = ready < frames ? ready : frames;
	for (unsigned sample = 0; sample < count * 2; sample++) {
		stereo[sample] = clamp(
			stereo[sample] + ring[((start * 2) + sample) % (RING_FRAMES * 2)]);
	}
	consumed.store(start + count, std::memory_order_release);
}
