#include <string.h>

#include "cdda.h"
#include "machine-internal.h"
#include "optical.h"

enum {
	PHYSICAL = 1,
	DATA_TRACK = 4,
	FRAMES_PER_SECOND = 75,
	LEAD_IN = 150,
	START_STOP = 0x1B,
	READ_SUBCHANNEL = 0x42,
	READ_TOC = 0x43,
	PLAY_AUDIO = 0x45,
	PLAY_MSF = 0x47,
	PLAY_AUDIO_12 = 0xa5,
	PAUSE_RESUME = 0x4B,
	STOP_AUDIO = 0x4E
};

_Static_assert(OPTICAL_REPLY <= (int)IDE_CD_REPLY_SIZE,
			   "Optical reply exceeds IDE buffer");
_Static_assert(OPTICAL_LATER == (int)IDE_CD_LATER,
			   "Optical and IDE disagree on a read that answers later");
static OpticalMedia disc;
static uint32_t position;
static bool stop_at_track;

static void controls(const uint8_t* page) {
	stop_at_track = page && (page[2] & 2);
	cdda_controls(page);
}

static uint32_t be32(const uint8_t* bytes) {
	return ((uint32_t)bytes[0] << 24) | ((uint32_t)bytes[1] << 16) |
		   ((uint32_t)bytes[2] << 8) | bytes[3];
}

static uint16_t be16(const uint8_t* bytes) {
	return (uint16_t)((bytes[0] << 8) | bytes[1]);
}

static void address(uint8_t* bytes, uint32_t lba, bool msf) {
	if (msf) {
		bytes[0] = 0;
		bytes[1] = lba / (60 * FRAMES_PER_SECOND);
		bytes[2] = lba / FRAMES_PER_SECOND % 60;
		bytes[3] = lba % FRAMES_PER_SECOND;
	} else {
		bytes[0] = lba >> 24;
		bytes[1] = lba >> 16;
		bytes[2] = lba >> 8;
		bytes[3] = lba;
	}
}

static uint32_t sector(const uint8_t* msf) {
	if (msf[1] >= 60 || msf[2] >= FRAMES_PER_SECOND) {
		return UINT32_MAX;
	}
	return (msf[0] * 60U + msf[1]) * FRAMES_PER_SECOND + msf[2] - LEAD_IN;
}

static int read_info(const uint8_t* cmd, uint8_t* reply, unsigned offset,
					 uint8_t length) {
	uint8_t cdb[12] = {0};
	memcpy(cdb, cmd, length);
	unsigned size = be16(cdb + offset);
	if (size > OPTICAL_REPLY) {
		size = OPTICAL_REPLY;
	}
	cdb[offset] = size >> 8;
	cdb[offset + 1] = size;
	cdb[length - 1] = 0;
	if (cmd[0] == READ_TOC) {
		cdb[2] = cmd[2] & 15;
		if (!cdb[2]) {
			cdb[2] = cmd[9] >> 6;
		}
		if (cdb[2] == 1) {
			cdb[6] = 0;
		}
	}
	return optical_query(disc.generation, cdb, length, reply, size);
}

static unsigned track_at(uint32_t lba) {
	unsigned i = 0;
	while (i + 1 < disc.count && disc.tracks[i + 1].lba <= lba) {
		i++;
	}
	return i;
}

static unsigned binary(uint8_t bcd) { return (bcd >> 4) * 10 + (bcd & 15); }

static int subchannel(const uint8_t* cmd, uint8_t* reply) {
	uint32_t lba = 0;
	reply[0] = 0;
	reply[1] = cdda_position(&lba);
	if (reply[1] == 0x15) {
		lba = position;
	}
	reply[2] = 0;
	reply[3] = 0;
	if (!(cmd[2] & 0x40)) {
		return 4;
	}
	if (cmd[3] == 2 || cmd[3] == 3) {
		int n = read_info(cmd, reply, 7, 10);
		if (n >= 2) {
			reply[1] = cdda_position(&lba);
		}
		return n;
	}
	if (cmd[3] != 1) {
		return IDE_CD_INVALID;
	}
	const OpticalTrack* track = &disc.tracks[track_at(lba)];
	const bool msf = (cmd[1] & 2) != 0;
	reply[3] = 12;
	reply[4] = 1;
	reply[5] = 0x10 | track->control;
	reply[6] = track->number;
	reply[7] = 1;
	address(reply + 8, lba + (msf ? LEAD_IN : 0), msf);
	if (lba < track->lba) {
		reply[7] = 0;
	}
	address(reply + 12,
			msf && lba < track->lba ? track->lba - lba : lba - track->lba, msf);
	if (reply[1] != 0x11 && reply[1] != 0x12 && disc.profile < 0x10 &&
		lba < disc.blocks) {
		const uint8_t q_read[12] = {0xbe,     0,   lba >> 24, lba >> 16,
									lba >> 8, lba, [8] = 1,   [10] = 2};
		uint8_t q[16];
		if (optical_query(disc.generation, q_read, 12, q, sizeof(q)) == 16 &&
			(q[0] & 15) == 1) {
			reply[5] = (q[0] << 4) | (q[0] >> 4);
			reply[6] = binary(q[1]);
			reply[7] = binary(q[2]);
			unsigned relative =
				(binary(q[3]) * 60 + binary(q[4])) * 75 + binary(q[5]);
			address(reply + 12, msf || reply[7] ? relative : 0U - relative,
					msf);
		}
	}
	return 16;
}

static int play(const uint8_t* cmd) {
	const bool msf = cmd[0] == PLAY_MSF;
	uint32_t start = msf ? sector(cmd + 3) : be32(cmd + 2);
	if ((msf && cmd[3] == 255 && cmd[4] == 255 && cmd[5] == 255) ||
		(!msf && start == UINT32_MAX)) {
		if (cdda_position(&start) == 0x15) {
			start = position;
		}
	}
	const uint32_t count =
		cmd[0] == PLAY_AUDIO_12 ? be32(cmd + 6) : be16(cmd + 7);
	uint64_t end = msf ? sector(cmd + 6) : (uint64_t)start + count;
	if (start == end && start <= disc.blocks) {
		return 0;
	}
	if (start >= disc.blocks || end > disc.blocks) {
		return -0x052100;
	}
	if (start > end) {
		return IDE_CD_INVALID;
	}
	const unsigned first = track_at(start);
	if (stop_at_track && end > disc.tracks[first + 1].lba) {
		end = disc.tracks[first + 1].lba;
	}
	for (unsigned i = first; i < disc.count && disc.tracks[i].lba < end; i++) {
		if (disc.tracks[i].control & DATA_TRACK) {
			return i == first ? -0x056400 : -0x056300;
		}
	}
	return cdda_play(disc.generation, start, (uint32_t)end) ? 0 : IDE_CD_EMPTY;
}

static int packet(void* context, const uint8_t* cmd, uint8_t* reply) {
	(void)context;
	switch (cmd[0]) {
		case 0x1e:
		case START_STOP: {
			uint8_t cdb[6] = {cmd[0], cmd[1] & 1, 0, 0, cmd[4], 0};
			int result = optical_query(disc.generation, cdb, 6, NULL, 0);
			if (!result && cmd[0] == START_STOP && !(cmd[4] & 3)) {
				cdda_stop();
			}
			return result;
		}
		case STOP_AUDIO:
			cdda_stop();
			return 0;
		case PAUSE_RESUME:
			return cdda_pause(!(cmd[8] & 1)) ? 0 : -0x052c00;
		case PLAY_MSF:
		case PLAY_AUDIO:
		case PLAY_AUDIO_12:
			return disc.count ? play(cmd) : IDE_CD_EMPTY;
		case 0x2b:
			if (be32(cmd + 2) < disc.blocks) {
				position = be32(cmd + 2);
				cdda_stop();
			}
			return IDE_CD_DEFAULT;
		case READ_SUBCHANNEL: {
			if (!disc.count && (cmd[2] & 0x40)) {
				return IDE_CD_EMPTY;
			}
			const int n = subchannel(cmd, reply);
			const int limit = be16(cmd + 7);
			return n < limit ? n : limit;
		}
		case READ_TOC:
			if (!disc.count) {
				return IDE_CD_EMPTY;
			}
			return read_info(cmd, reply, 7, 10);
		case 0x25:
			if (!cmd[8] && !be32(cmd + 2)) {
				return IDE_CD_DEFAULT;
			}
			return optical_query(disc.generation, cmd, 10, reply, 8);
		case 0x2f:
			if (cmd[1] & 6) {
				return IDE_CD_INVALID;
			}
			return optical_query(disc.generation, cmd, 10, NULL, 0);
		case 0x28:
		case 0xa8: {
			if (!(cmd[1] & 0x18) && !(cmd[0] == 0xa8 && (cmd[10] & 0x80))) {
				return IDE_CD_DEFAULT;
			}
			unsigned length = cmd[0] == 0x28 ? 10 : 12;
			int n = optical_query(disc.generation, cmd, length, reply, 2048);
			if (n == 2048) {
				position = be32(cmd + 2);
			}
			return n < 0 || n == 2048 ? n : -0x031100;
		}
		case 0x23:
		case 0x44:
		case 0x51:
		case 0x52:
			return read_info(cmd, reply, 7, 10);
		case 0xad:
			return read_info(cmd, reply, 8, 12);
		case 0xbe: {
			if (!disc.count) {
				return IDE_CD_EMPTY;
			}
			uint8_t cdb[12];
			memcpy(cdb, cmd, sizeof(cdb));
			cdb[11] = 0;
			unsigned bytes = 2744;
			if ((cmd[9] & 0xfe) == 0xf8 && !(cmd[10] & 7)) {
				bytes = 2352;
			} else if (cmd[9] == 0x10 && !(cmd[10] & 7)) {
				switch ((cmd[1] >> 2) & 7) {
					case 1:
						bytes = 2352;
						break;
					case 2:
					case 4:
						bytes = 2048;
						break;
					case 3:
						bytes = 2336;
						break;
					case 5:
						bytes = 2324;
						break;
					default:
						break;
				}
			}
			const int n = optical_query(disc.generation, cdb, 12, reply, bytes);
			if (n > 0) {
				position = be32(cmd + 2);
			}
			return n;
		}
		case 0xbb: {
			uint8_t speed[12] = {0xbb, cmd[1] & 3, cmd[2], cmd[3], 255, 255};
			return optical_query(disc.generation, speed, 12, NULL, 0);
		}
		default:
			return IDE_CD_DEFAULT;
	}
}

static int read_data(void* context, uint32_t lba, uint8_t* data,
					 uint32_t count) {
	(void)context;
	int rc = optical_read(disc.generation, lba, data, count);
	if (!rc) {
		position = lba;
	}
	return rc;
}

void optical_drive_update(IDEIFState* ide) {
	if (disc.generation == optical_generation()) {
		ide_resume_cd(ide, PHYSICAL);
		return;
	}
	OpticalMedia next;
	optical_media(&next);
	int rc = next.blocks ? ide_change_cd_reader(ide, PHYSICAL, read_data, NULL,
												next.blocks)
						 : ide_change_cd(ide, PHYSICAL, NULL);
	if (!rc) {
		disc = next;
		position = 0;
		ide_set_cd_profile(ide, PHYSICAL, disc.profile);
	}
	ide_resume_cd(ide, PHYSICAL);
}

void optical_drive_attach(IDEIFState* ide) {
	disc = (OpticalMedia){0};
	position = 0;
	if (ide_attach_cd(ide, PHYSICAL, NULL) != 0 ||
		ide_set_cd_packet(ide, PHYSICAL, packet, NULL, optical_locked) != 0) {
		machine_core_abort();
	}
	ide_set_cd_unlock_retry(ide, PHYSICAL, optical_retry_unlock);
	optical_drive_update(ide);
	ide_set_cd_audio(ide, PHYSICAL, controls);
}
