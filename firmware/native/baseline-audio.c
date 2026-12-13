#include <windows.h>
#include <mmsystem.h>
#include <stdio.h>
#include <string.h>

static void wait_ms(DWORD duration)
{
	DWORD start = timeGetTime();
	MSG message;
	while (timeGetTime() - start < duration) {
		while (PeekMessage(&message, NULL, 0, 0, PM_REMOVE)) {
			TranslateMessage(&message);
			DispatchMessage(&message);
		}
	}
}

int PASCAL WinMain(HINSTANCE instance, HINSTANCE previous, LPSTR command, int show)
{
	PCMWAVEFORMAT format;
	WAVEOUTCAPS capabilities;
	WAVEHDR header;
	HWAVEOUT wave;
	HMIDIOUT midi;
	UINT result;
	FILE *output = fopen("C:\\BASEAUD.TXT", "w");
	static short samples[8000];
	unsigned i;
	(void)instance;
	(void)previous;
	(void)command;
	(void)show;
	if (output == NULL)
		return 1;
	memset(&capabilities, 0, sizeof(capabilities));
	result = waveOutGetDevCaps(0, &capabilities, sizeof(capabilities));
	fprintf(output, "WAVE_CAPS=%u\n", result);
	fprintf(output, "WAVE_16BIT_FORMATS=%lu\n", capabilities.dwFormats &
		(WAVE_FORMAT_1M16 | WAVE_FORMAT_1S16 | WAVE_FORMAT_2M16 |
		 WAVE_FORMAT_2S16 | WAVE_FORMAT_4M16 | WAVE_FORMAT_4S16));
	memset(&format, 0, sizeof(format));
	format.wf.wFormatTag = WAVE_FORMAT_PCM;
	format.wf.nChannels = 1;
	format.wf.nSamplesPerSec = 8000;
	format.wf.nAvgBytesPerSec = 16000;
	format.wf.nBlockAlign = 2;
	format.wBitsPerSample = 16;
	for (i = 0; i < 8000; i++)
		samples[i] = i % 16 < 8 ? 6000 : -6000;
	wait_ms(1000);
	result = waveOutOpen(&wave, WAVE_MAPPER, &format.wf, 0, 0, CALLBACK_NULL);
	fprintf(output, "WAVE16_OPEN=%u\n", result);
	if (result == MMSYSERR_NOERROR) {
		memset(&header, 0, sizeof(header));
		header.lpData = (LPSTR)samples;
		header.dwBufferLength = sizeof(samples);
		result = waveOutPrepareHeader(wave, &header, sizeof(header));
		fprintf(output, "WAVE16_PREPARE=%u\n", result);
		if (result == MMSYSERR_NOERROR) {
			result = waveOutWrite(wave, &header, sizeof(header));
			fprintf(output, "WAVE16_WRITE=%u\n", result);
			wait_ms(1500);
			fprintf(output, "WAVE16_DONE=%u\n", (header.dwFlags & WHDR_DONE) != 0);
			waveOutReset(wave);
			waveOutUnprepareHeader(wave, &header, sizeof(header));
		}
		waveOutClose(wave);
	}
	wait_ms(1500);
	fprintf(output, "MIDI_DEVICES=%u\n", midiOutGetNumDevs());
	result = midiOutOpen(&midi, 0, 0, 0, CALLBACK_NULL);
	fprintf(output, "MIDI_OPEN=%u\n", result);
	if (result == MMSYSERR_NOERROR) {
		fprintf(output, "MIDI_PROGRAM=%u\n", midiOutShortMsg(midi, 0x000000c0));
		fprintf(output, "MIDI_NOTE_ON=%u\n", midiOutShortMsg(midi, 0x00644590));
		wait_ms(1500);
		fprintf(output, "MIDI_NOTE_OFF=%u\n", midiOutShortMsg(midi, 0x00004580));
		wait_ms(1000);
		midiOutReset(midi);
		midiOutClose(midi);
	}
	fclose(output);
	ExitWindows(0, 0);
	return 0;
}
