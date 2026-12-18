#include "machine.h"
#include "pc.h"
#include "sdkconfig.h"

int machine_sound_card(void) {
#if CONFIG_ESP386_SOUND_NONE
	return SOUND_NONE;
#elif CONFIG_ESP386_SOUND_ADLIB
	return SOUND_ADLIB;
#elif CONFIG_ESP386_SOUND_SBPRO
	return SOUND_SBPRO;
#elif CONFIG_ESP386_SOUND_SB16
	return SOUND_SB16;
#endif
}
