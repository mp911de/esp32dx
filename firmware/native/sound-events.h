#ifndef SOUND_EVENTS_H
#define SOUND_EVENTS_H

#define SOUND_DATA native_sound_data
void native_sound_data(const char* kind, const unsigned char* data, int bytes);

#define SOUND_EVENT native_sound_event
void native_sound_event(const char* kind, unsigned port, unsigned value,
						unsigned reg, int unsupported);

#endif
