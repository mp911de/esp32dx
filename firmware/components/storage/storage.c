#define _POSIX_C_SOURCE 200809L
#ifdef __APPLE__
#define _DARWIN_C_SOURCE
#endif
#define STORAGE_IO_IMPLEMENTATION
#include <errno.h>
#include <limits.h>
#include <stdatomic.h>
#ifdef STORAGE_FREERTOS
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#else
#include <pthread.h>
#include <time.h>
#endif
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#include "storage-io.h"

enum {
	HOLD_ALIAS_DEPTH = 64,
	RECORD_BYTES = 256,
	RECORD_PATH = 128,
	CARD_ATTEMPTS = 3
};

typedef struct File {
	struct File* next;
	char* path;
	FILE* stream;
	int descriptor;
	bool writable;
	struct File* backend;
	void* image;
	off_t offset;
	unsigned readers;
#ifdef STORAGE_DEVICE
	uint32_t last_read_end;
#endif
	bool owner_closed;
} File;

struct StorageReader {
	struct StorageReader* next;
	char* path;
	int descriptor;
	off_t position;
};

struct StorageHold {
	struct StorageHold* next;
	char* path;
	bool exclusive;
};

#ifdef STORAGE_FREERTOS
static StaticSemaphore_t semaphore;
static SemaphoreHandle_t mutex;
#ifdef STORAGE_DEVICE
static portMUX_TYPE initialization = portMUX_INITIALIZER_UNLOCKED;
#else
static const int initialization = 0;
#endif
#else
static pthread_once_t once = PTHREAD_ONCE_INIT;
static pthread_mutex_t mutex;
#endif
static File* files;
static StorageHold* holds;
static StorageReader* readers;
static char* root;
static atomic_bool available = true;
static const char* sentence = "Storage: Ready";
static StorageStats statistics;
static atomic_bool touched;
static struct {
	atomic_uint retries;
	atomic_uint saved_reads;
	atomic_uint failures;
	atomic_uint last_code;
	atomic_uint last_sector;
	atomic_uint last_uptime_ms;
} card_errors;

#ifdef STORAGE_DEVICE
uint32_t storage_device_offset(void* image);
bool storage_device_present(void);
bool storage_device_inserted(void);
bool storage_device_path(const char* relative);
void storage_device_space(uint64_t* total_bytes, uint64_t* free_bytes);
FILE* storage_device_fopen(const char* path, const char* relative,
						   const char* mode, void** image);
ssize_t storage_device_transfer(void* image, void* data, size_t size,
								bool writing);
off_t storage_device_seek(void* image, off_t offset, int whence);
#else
#include <sys/statvfs.h>
#endif

#ifdef STORAGE_FREERTOS
void storage_lock(void) {
	portENTER_CRITICAL(&initialization);
	if (mutex == NULL) {
		mutex = xSemaphoreCreateRecursiveMutexStatic(&semaphore);
	}
	portEXIT_CRITICAL(&initialization);
	(void)xSemaphoreTakeRecursive(mutex, portMAX_DELAY);
}

static bool storage_try_lock(void) {
	return mutex != NULL && xSemaphoreTakeRecursive(mutex, 0) == pdTRUE;
}

void storage_unlock(void) { (void)xSemaphoreGiveRecursive(mutex); }
#else
static void initialize(void) {
	pthread_mutexattr_t attributes;
	(void)pthread_mutexattr_init(&attributes);
	(void)pthread_mutexattr_settype(&attributes, PTHREAD_MUTEX_RECURSIVE);
	(void)pthread_mutex_init(&mutex, &attributes);
	(void)pthread_mutexattr_destroy(&attributes);
}

void storage_lock(void) {
	(void)pthread_once(&once, initialize);
	(void)pthread_mutex_lock(&mutex);
}

static bool storage_try_lock(void) {
	(void)pthread_once(&once, initialize);
	return pthread_mutex_trylock(&mutex) == 0;
}

void storage_unlock(void) { (void)pthread_mutex_unlock(&mutex); }
#endif

static bool ready(void) {
#ifdef STORAGE_DEVICE
	if (available && !storage_device_present()) {
		available = false;
		sentence = "The SD card was removed. Reinsert it and reboot.";
	}
#endif
	if (!available) {
		errno = ENODEV;
	}
	return available;
}

int storage_init(const char* path) {
	storage_lock();
	char* copy = path != NULL ? strdup(path) : NULL;
	if (path != NULL && copy == NULL) {
		storage_unlock();
		return -1;
	}
	free(root);
	root = copy;
	struct stat details;
	available =
		path != NULL && stat(path, &details) == 0 && S_ISDIR(details.st_mode);
	sentence = available
				   ? "Storage: Ready"
				   : "Storage is unavailable. Insert a FAT SD card and reboot.";
	storage_unlock();
	return available ? 0 : -1;
}

const char* storage_root(void) { return root; }

bool storage_available(void) {
	if (!storage_try_lock()) {
		return atomic_load(&available);
	}
	const bool result = ready();
	storage_unlock();
	return result;
}

int storage_retry(void) {
	storage_lock();
	int result = 0;
	if (!ready()) {
#ifdef STORAGE_DEVICE
		result = storage_device_inserted() ? storage_device_start() : -1;
#else
		char* path = root != NULL ? strdup(root) : NULL;
		result = path != NULL ? storage_init(path) : -1;
		free(path);
#endif
	}
	storage_unlock();
	return result;
}

static bool record_path(char* path, size_t capacity, const char* suffix) {
	return root != NULL && snprintf(path, capacity, "%s/images/.active%s", root,
									suffix) < (int)capacity;
}

static bool read_record(const char* path, char* name, size_t capacity) {
	FILE* file = fopen(path, "r");
	if (file == NULL) {
		return false;
	}
	char record[RECORD_BYTES];
	const size_t length = fread(record, 1, sizeof(record) - 1, file);
	record[length] = '\0';
	(void)fclose(file);
	char* end = strpbrk(record, "\r\n");
	if (end != NULL) {
		*end = '\0';
	}
	(void)snprintf(name, capacity, "%s", record);
	return true;
}

bool storage_active(char* name, size_t capacity) {
	char path[RECORD_PATH];
	name[0] = '\0';
	storage_lock();
	const bool found = ready() && ((record_path(path, sizeof(path), "") &&
									read_record(path, name, capacity)) ||
								   (record_path(path, sizeof(path), ".new") &&
									read_record(path, name, capacity)));
	storage_unlock();
	return found;
}

int storage_choose(const char* name) {
	char pending[RECORD_PATH];
	char path[RECORD_PATH];
	storage_lock();
	bool saved = ready() && record_path(pending, sizeof(pending), ".new") &&
				 record_path(path, sizeof(path), "");
	FILE* file = saved ? fopen(pending, "w") : NULL;
	saved = file != NULL && fprintf(file, "%s\n", name) > 0 &&
			fflush(file) == 0 && fsync(fileno(file)) == 0;
	if (file != NULL) {
		saved = fclose(file) == 0 && saved;
	}
	if (saved) {
		(void)unlink(path);
		saved = rename(pending, path) == 0;
	}
	storage_unlock();
	return saved ? 0 : -1;
}

StorageCard storage_card(uint64_t* total_bytes, uint64_t* free_bytes) {
	*total_bytes = 0;
	*free_bytes = 0;
	storage_lock();
	StorageCard card = STORAGE_CARD_READY;
#ifdef STORAGE_DEVICE
	if (ready()) {
		storage_device_space(total_bytes, free_bytes);
	} else {
		card = storage_device_inserted() ? STORAGE_CARD_UNREADABLE
										 : STORAGE_CARD_ABSENT;
	}
#else
	struct statvfs volume;
	struct stat details;
	if (ready()) {
		if (statvfs(root, &volume) == 0) {
			*total_bytes = (uint64_t)volume.f_blocks * volume.f_frsize;
			*free_bytes = (uint64_t)volume.f_bavail * volume.f_frsize;
		}
	} else {
		card = root != NULL && stat(root, &details) == 0
				   ? STORAGE_CARD_UNREADABLE
				   : STORAGE_CARD_ABSENT;
	}
#endif
	storage_unlock();
	return card;
}

const char* storage_status(void) {
	storage_lock();
	(void)ready();
	const char* result = sentence;
	storage_unlock();
	return result;
}

void storage_unavailable(const char* problem) {
	storage_lock();
	available = false;
	sentence = problem;
	storage_unlock();
}

StorageStats storage_stats(void) {
	storage_lock();
	const StorageStats result = statistics;
	storage_unlock();
	return result;
}

StorageErrors storage_errors(void) {
	return (StorageErrors){
		.retries = atomic_load(&card_errors.retries),
		.saved_reads = atomic_load(&card_errors.saved_reads),
		.failures = atomic_load(&card_errors.failures),
		.last_code = atomic_load(&card_errors.last_code),
		.last_sector = atomic_load(&card_errors.last_sector),
		.last_uptime_ms = atomic_load(&card_errors.last_uptime_ms)};
}

static uint32_t uptime_ms(void) {
#ifdef STORAGE_FREERTOS
	return (uint32_t)pdTICKS_TO_MS(xTaskGetTickCount());
#else
	struct timespec now;
	(void)clock_gettime(CLOCK_MONOTONIC, &now);
	return (uint32_t)(now.tv_sec * 1000 + now.tv_nsec / 1000000);
#endif
}

int storage_card_transfer(StorageAttempt* attempt, void* context,
						  uint32_t sector, bool writing) {
	for (unsigned tries = 1;; tries++) {
		const int code = attempt(context);
		if (code == 0) {
			if (tries > 1 && !writing) {
				atomic_fetch_add(&card_errors.saved_reads, 1U);
			}
			return 0;
		}
#ifdef STORAGE_DEVICE
		if (!storage_device_present()) {
			return code;
		}
#endif
		atomic_store(&card_errors.last_code, (unsigned)code);
		atomic_store(&card_errors.last_sector, sector);
		atomic_store(&card_errors.last_uptime_ms, uptime_ms());
		const bool last = tries == CARD_ATTEMPTS;
		(void)fprintf(stderr,
					  "SD card: %s at sector %lu failed with 0x%X. %s\n",
					  writing ? "Write" : "Read", (unsigned long)sector,
					  (unsigned)code, last ? "No retry is left." : "Retry.");
		if (last) {
			atomic_fetch_add(&card_errors.failures, 1U);
			return code;
		}
		atomic_fetch_add(&card_errors.retries, 1U);
	}
}

bool storage_accessed(void) {
	return atomic_exchange_explicit(&touched, false, memory_order_relaxed);
}

static void record(bool owned, size_t bytes) {
	if (owned) {
		atomic_store_explicit(&touched, true, memory_order_relaxed);
	}
	statistics.operations++;
	statistics.bytes += bytes;
	if (bytes > statistics.largest_io) {
		statistics.largest_io = (uint32_t)bytes;
	}
}

static bool child(const char* path, const char* parent) {
	const size_t length = strlen(parent);
#ifdef STORAGE_DEVICE
	const bool prefix = strncasecmp(path, parent, length) == 0;
#else
	const bool prefix = strncmp(path, parent, length) == 0;
#endif
	return prefix && (path[length] == '\0' || path[length] == '/' ||
					  (length == 1 && parent[0] == '/'));
}

static bool public_path(const char* path) {
	if (root == NULL || path == NULL || !child(path, root)) {
		return false;
	}
	char* copy = strdup(path);
	if (copy == NULL) {
		return false;
	}
	bool valid = true;
	bool temporary = false;
	for (char* part = copy + strlen(root); valid && *part != '\0';) {
		if (*part == '/') {
			part++;
			continue;
		}
		char* end = part + strcspn(part, "/");
		const char saved = *end;
		*end = '\0';
		valid = part[0] != '.' && end[-1] != '.' && end[-1] != ' ' &&
				strpbrk(part, "\\:") == NULL &&
				!(temporary && strcasecmp(part, "http") == 0) &&
				strcasecmp(part, "EDXWORK") != 0 &&
				strcasecmp(part, "ESP386.TMP") != 0 &&
				strcasecmp(part, "ESP386.BAK") != 0;
		temporary = strspn(copy + strlen(root), "/") ==
						(size_t)(part - copy) - strlen(root) &&
					strcasecmp(part, "temp") == 0;
#ifndef STORAGE_DEVICE
		struct stat details;
		if (valid && lstat(copy, &details) == 0) {
			valid = !S_ISLNK(details.st_mode) &&
					(!S_ISREG(details.st_mode) || details.st_nlink == 1);
		} else if (valid) {
			valid = errno == ENOENT;
		}
#endif
		*end = saved;
		part = end;
	}
	free(copy);
#ifdef STORAGE_DEVICE
	valid = valid && storage_device_path(path + strlen(root));
#endif
	return valid;
}

bool storage_public_path(const char* path) {
	storage_lock();
	const bool valid = public_path(path);
	storage_unlock();
	return valid;
}

static char* resolve_path(const char* path) {
	char* resolved = realpath(path, NULL);
	if (resolved != NULL) {
		return resolved;
	}
	char* copy = strdup(path);
	if (copy == NULL) {
		return NULL;
	}
	char* slash = strrchr(copy, '/');
	const char* name = slash != NULL ? slash + 1 : path;
	if (slash != NULL) {
		*slash = '\0';
	}
	char* parent = realpath(slash == copy   ? "/"
							: slash != NULL ? copy
											: ".",
							NULL);
	if (parent != NULL) {
		const size_t length = strlen(parent) + strlen(name) + 2;
		resolved = malloc(length);
		if (resolved != NULL) {
			(void)snprintf(resolved, length, "%s/%s", parent, name);
		}
	}
	free(parent);
	free(copy);
	return resolved;
}

static char* canonical(const char* path) {
	char* resolved = resolve_path(path);
#ifdef STORAGE_DEVICE
	if (resolved != NULL && root != NULL && child(resolved, root) &&
		!storage_device_path(resolved + strlen(root))) {
		free(resolved);
		errno = EBUSY;
		return NULL;
	}
#endif
	return resolved;
}

bool storage_same_name(const char* a, const char* b) {
	const char* first = strrchr(a, '/');
	const char* second = strrchr(b, '/');
	return strcasecmp(first != NULL ? first + 1 : a,
					  second != NULL ? second + 1 : b) == 0;
}

bool storage_same_path(const char* a, const char* b) {
	storage_lock();
	char* first = canonical(a);
	char* second = canonical(b);
	bool same = first != NULL && second != NULL && child(first, second) &&
				child(second, first);
#ifndef STORAGE_DEVICE
	struct stat left;
	struct stat right;
	if (!same && stat(a, &left) == 0 && stat(b, &right) == 0) {
		same = left.st_dev == right.st_dev && left.st_ino == right.st_ino;
	}
#endif
	free(first);
	free(second);
	storage_unlock();
	return same;
}

static int backend_stat(const File* backend, struct stat* details) {
	if (backend->image != NULL) {
		return stat(backend->path, details);
	}
	return fstat(
		backend->stream != NULL ? fileno(backend->stream) : backend->descriptor,
		details);
}

#ifndef STORAGE_DEVICE
static bool same_inode(const File* file, const struct stat* candidate) {
	struct stat details;
	const File* backend = file->backend != NULL ? file->backend : file;
	return backend_stat(backend, &details) == 0 &&
		   details.st_dev == candidate->st_dev &&
		   details.st_ino == candidate->st_ino;
}
#endif

static bool paths_overlap(const char* first, const char* second) {
	return child(first, second) || child(second, first);
}

#ifndef STORAGE_DEVICE
static bool held_alias(const char* folder, const char* path,
					   const struct stat* candidate, unsigned depth) {
	char* resolved = realpath(folder, NULL);
	if (resolved == NULL) {
		return depth != HOLD_ALIAS_DEPTH || errno != ENOENT;
	}
	const bool overlap = paths_overlap(resolved, path);
	free(resolved);
	if (overlap) {
		return true;
	}
	struct stat details;
	if (stat(folder, &details) != 0) {
		return true;
	}
	if (candidate != NULL && details.st_dev == candidate->st_dev &&
		details.st_ino == candidate->st_ino) {
		return true;
	}
	if (!S_ISDIR(details.st_mode)) {
		return false;
	}
	if (depth == 0) {
		return true;
	}
	DIR* directory = opendir(folder);
	if (directory == NULL) {
		return true;
	}
	bool found = false;
	errno = 0;
	for (const struct dirent* item = readdir(directory); item != NULL;
		 item = readdir(directory)) {
		if (strcmp(item->d_name, ".") == 0 || strcmp(item->d_name, "..") == 0) {
			continue;
		}
		const size_t length = strlen(folder) + strlen(item->d_name) + 2;
		char* name = malloc(length);
		if (name == NULL) {
			found = true;
			break;
		}
		(void)snprintf(name, length, "%s/%s", folder, item->d_name);
		found = held_alias(name, path, candidate, depth - 1);
		free(name);
		if (found) {
			break;
		}
		errno = 0;
	}
	if (errno != 0) {
		found = true;
	}
	(void)closedir(directory);
	return found;
}
#endif

static bool held(const StorageHold* hold, const char* path) {
	if (paths_overlap(hold->path, path)) {
		return true;
	}
#ifndef STORAGE_DEVICE
	struct stat candidate;
	const bool present = stat(path, &candidate) == 0;
	return held_alias(hold->path, path, present ? &candidate : NULL,
					  HOLD_ALIAS_DEPTH);
#else
	return false;
#endif
}

static bool can_hold(const StorageHold* hold) {
	struct stat details;
	if (stat(hold->path, &details) != 0) {
		if (!hold->exclusive || errno != ENOENT) {
			return false;
		}
	} else if (!S_ISDIR(details.st_mode) &&
			   !(hold->exclusive && S_ISREG(details.st_mode))) {
		errno = ENOTDIR;
		return false;
	}
	for (const File* file = files; file != NULL; file = file->next) {
		if (file->writable && held(hold, file->path)) {
			errno = EBUSY;
			return false;
		}
	}
	for (const StorageHold* other = holds; other != NULL; other = other->next) {
		if ((hold->exclusive || other->exclusive) &&
			(held(other, hold->path) || held(hold, other->path))) {
			errno = EBUSY;
			return false;
		}
	}
	return true;
}

static StorageHold* acquire(const char* path, bool exclusive) {
	storage_lock();
	StorageHold* hold = ready() ? calloc(1, sizeof(*hold)) : NULL;
	if (hold != NULL) {
		hold->exclusive = exclusive;
		hold->path = canonical(path);
		if (hold->path == NULL || !can_hold(hold)) {
			free(hold->path);
			free(hold);
			hold = NULL;
		} else {
			hold->next = holds;
			holds = hold;
		}
	}
	storage_unlock();
	return hold;
}

StorageHold* storage_hold(const char* path) { return acquire(path, false); }

StorageHold* storage_reserve(const char* path) { return acquire(path, true); }

static bool reserved(const StorageHold* owner) {
	for (const StorageHold* hold = holds; hold != NULL; hold = hold->next) {
		if (hold == owner && hold->exclusive) {
			return true;
		}
	}
	errno = EINVAL;
	return false;
}

void storage_release(StorageHold* hold) {
	storage_lock();
	for (StorageHold** next = &holds; *next != NULL; next = &(*next)->next) {
		if (*next == hold) {
			*next = hold->next;
			free(hold->path);
			free(hold);
			break;
		}
	}
	storage_unlock();
}

static bool conflicts(const char* resolved, bool writable,
					  const StorageHold* owner) {
	for (const StorageHold* hold = holds; writable && hold != NULL;
		 hold = hold->next) {
		if (hold != owner && held(hold, resolved)) {
			errno = EBUSY;
			return true;
		}
	}
#ifndef STORAGE_DEVICE
	struct stat candidate;
	const bool present = stat(resolved, &candidate) == 0;
#endif
	for (const File* file = files; file != NULL; file = file->next) {
		bool matches = child(file->path, resolved);
#ifndef STORAGE_DEVICE
		matches = matches || (present && same_inode(file, &candidate));
#endif
		if (matches && (writable || file->writable)) {
			errno = EBUSY;
			return true;
		}
	}
	return false;
}

static bool busy(const char* path, bool writable) {
	char* resolved = canonical(path);
	const bool conflict =
		resolved == NULL || conflicts(resolved, writable, NULL);
	free(resolved);
	return conflict;
}

static File* reserve(const char* path, bool writable,
					 const StorageHold* owner) {
	char* resolved = ready() ? canonical(path) : NULL;
	if (resolved == NULL || conflicts(resolved, writable, owner)) {
		free(resolved);
		return NULL;
	}
	File* file = calloc(1, sizeof(*file));
	if (file != NULL) {
		file->path = resolved;
		file->writable = writable;
		file->descriptor = -1;
	} else {
		free(resolved);
	}
	return file;
}

static void release(FILE* stream, int descriptor) {
	for (File** next = &files; *next != NULL; next = &(*next)->next) {
		File* file = *next;
		if (stream != NULL ? file->stream == stream
						   : file->descriptor == descriptor) {
			*next = file->next;
			free(file->path);
			free(file);
			return;
		}
	}
}

static File* stream_file(FILE* stream) {
	for (File* file = files; file != NULL; file = file->next) {
		if (file->stream == stream) {
			return file;
		}
	}
	return NULL;
}

static File* descriptor_file(int descriptor) {
	for (File* file = files; file != NULL; file = file->next) {
		if (file->descriptor == descriptor) {
			return file;
		}
	}
	return NULL;
}

static File* writable_backend(const char* path) {
	char* resolved = canonical(path);
	if (resolved == NULL) {
		return NULL;
	}
	File* result = NULL;
#ifndef STORAGE_DEVICE
	struct stat candidate;
	const bool present = stat(resolved, &candidate) == 0;
#endif
	for (File* file = files; file != NULL; file = file->next) {
#ifdef STORAGE_DEVICE
		const bool matches = strcasecmp(file->path, resolved) == 0;
#else
		const bool matches = strcmp(file->path, resolved) == 0 ||
							 (present && same_inode(file, &candidate));
#endif
		if (file->backend == NULL && file->writable && matches) {
			result = file;
			break;
		}
	}
	free(resolved);
	return result;
}

bool storage_writing(const char* path) {
	storage_lock();
	const bool writing = ready() && writable_backend(path) != NULL;
	storage_unlock();
	return writing;
}

#ifndef STORAGE_DEVICE
typedef struct {
	FILE* stream;
	void* data;
	size_t size;
	size_t done;
	off_t start;
	bool writing;
} StreamTransfer;

static int stream_attempt(void* context) {
	StreamTransfer* part = context;
	clearerr(part->stream);
	if (ftello(part->stream) != part->start &&
		fseeko(part->stream, part->start, SEEK_SET) != 0) {
		return errno;
	}
	errno = 0;
	part->done = part->writing ? fwrite(part->data, 1, part->size, part->stream)
							   : fread(part->data, 1, part->size, part->stream);
	if (!ferror(part->stream)) {
		return 0;
	}
	return errno != 0 ? errno : EIO;
}
#endif

static ssize_t stream_transfer(const File* file, void* data, size_t size,
							   bool writing) {
#ifdef STORAGE_DEVICE
	if (file->image != NULL) {
		return storage_device_transfer(file->image, data, size, writing);
	}
	const size_t count = writing ? fwrite(data, 1, size, file->stream)
								 : fread(data, 1, size, file->stream);
	return count == 0 && ferror(file->stream) ? -1 : (ssize_t)count;
#else
	StreamTransfer part = {.stream = file->stream,
						   .data = data,
						   .size = size,
						   .start = ftello(file->stream),
						   .writing = writing};
	return storage_card_transfer(stream_attempt, &part,
								 (uint32_t)(part.start / 512), writing) != 0
			   ? -1
			   : (ssize_t)part.done;
#endif
}

static off_t stream_seek(const File* file, off_t offset, int whence) {
#ifdef STORAGE_DEVICE
	if (file->image != NULL) {
		return storage_device_seek(file->image, offset, whence);
	}
#endif
	return fseeko(file->stream, offset, whence) == 0 ? ftello(file->stream)
													 : -1;
}

static ssize_t shared_read(File* reader, void* data, size_t size) {
	File* backend = reader->backend;
	struct stat details;
	if (backend_stat(backend, &details) != 0) {
		return -1;
	}
	if (reader->offset >= details.st_size) {
		return 0;
	}
	const off_t remaining = details.st_size - reader->offset;
	if ((uint64_t)remaining < size) {
		size = (size_t)remaining;
	}
	const off_t saved = backend->stream != NULL
							? stream_seek(backend, 0, SEEK_CUR)
							: lseek(backend->descriptor, 0, SEEK_CUR);
	if (saved < 0) {
		return -1;
	}
	const off_t positioned =
		backend->stream != NULL
			? stream_seek(backend, reader->offset, SEEK_SET)
			: lseek(backend->descriptor, reader->offset, SEEK_SET);
	if (positioned < 0) {
		return -1;
	}
	ssize_t got = 0;
	if (backend->stream != NULL) {
		got = stream_transfer(backend, data, size, false);
	} else {
		got = read(backend->descriptor, data, size);
	}
	const off_t restored = backend->stream != NULL
							   ? stream_seek(backend, saved, SEEK_SET)
							   : lseek(backend->descriptor, saved, SEEK_SET);
	if (restored < 0) {
		return -1;
	}
	if (got > 0) {
		reader->offset += got;
	}
	return got;
}

static int reader_read(void* context, char* data, int length) {
	File* reader = context;
	storage_lock();
	const size_t wanted =
		(size_t)length < STORAGE_IO_CHUNK ? (size_t)length : STORAGE_IO_CHUNK;
	const ssize_t result = ready() ? shared_read(reader, data, wanted) : -1;
	storage_unlock();
	return (int)result;
}

static fpos_t reader_seek(void* context, fpos_t offset, int whence) {
	File* reader = context;
	storage_lock();
	off_t base = 0;
	if (whence == SEEK_CUR) {
		base = reader->offset;
	} else if (whence == SEEK_END) {
		struct stat details;
		if (backend_stat(reader->backend, &details) != 0) {
			storage_unlock();
			return -1;
		}
		base = details.st_size;
	} else if (whence != SEEK_SET) {
		errno = EINVAL;
		storage_unlock();
		return -1;
	}
	if ((offset > 0 && (int64_t)base > INT64_MAX - offset) ||
		(offset < 0 && (int64_t)base < INT64_MIN - offset)) {
		errno = EOVERFLOW;
		storage_unlock();
		return -1;
	}
	const int64_t next = (int64_t)base + offset;
	if (next < 0 || (int64_t)(off_t)next != next) {
		errno = EINVAL;
		storage_unlock();
		return -1;
	}
	reader->offset = (off_t)next;
	storage_unlock();
	return (fpos_t)next;
}

static int reader_close(void* context) {
	File* reader = context;
	storage_lock();
	File* backend = reader->backend;
	release(reader->stream, -1);
	backend->readers--;
	int result = 0;
	if (backend->owner_closed && backend->readers == 0) {
		if (backend->stream != NULL) {
			FILE* stream = backend->stream;
			release(stream, -1);
			result = fclose(stream);
		} else {
			const int descriptor = backend->descriptor;
			release(NULL, descriptor);
			result = close(descriptor);
		}
	}
	storage_unlock();
	return result;
}

static FILE* shared_stream(File* backend) {
	File* reader = calloc(1, sizeof(*reader));
	if (reader == NULL) {
		return NULL;
	}
	reader->path = strdup(backend->path);
	reader->descriptor = -1;
	reader->backend = backend;
	if (reader->path == NULL) {
		free(reader);
		return NULL;
	}
	reader->stream =
		funopen(reader, reader_read, NULL, reader_seek, reader_close);
	if (reader->stream == NULL) {
		free(reader->path);
		free(reader);
		return NULL;
	}
	(void)setvbuf(reader->stream, NULL, _IONBF, 0);
	backend->readers++;
	reader->next = files;
	files = reader;
	return reader->stream;
}

void* storage_startup_checkpoint(void) {
	storage_lock();
	void* checkpoint = files;
	storage_unlock();
	return checkpoint;
}

void storage_startup_rollback(void* checkpoint) {
	storage_lock();
	while (files != checkpoint && files != NULL) {
		File* file = files;
		if (file->stream != NULL) {
			(void)storage_fclose(file->stream);
		} else {
			(void)storage_close(file->descriptor);
		}
	}
	storage_unlock();
}

static void stop_readers(const char* path) {
	char* resolved = readers != NULL ? canonical(path) : NULL;
	for (StorageReader* reader = readers; resolved != NULL && reader != NULL;
		 reader = reader->next) {
		if (reader->descriptor >= 0 && child(reader->path, resolved)) {
			(void)storage_close(reader->descriptor);
			reader->descriptor = -1;
		}
	}
	free(resolved);
}

static FILE* open_stream(const char* path, const char* mode,
						 const StorageHold* owner) {
	const bool writable = mode[0] != 'r' || strchr(mode, '+') != NULL;
	if (writable) {
		stop_readers(path);
	}
	File* backend = !writable && ready() ? writable_backend(path) : NULL;
	if (backend != NULL) {
		return shared_stream(backend);
	}
	File* file = reserve(path, writable, owner);
#ifdef STORAGE_DEVICE
	FILE* stream = file != NULL
					   ? storage_device_fopen(path, file->path + strlen(root),
											  mode, &file->image)
					   : NULL;
#else
	FILE* stream = file != NULL ? fopen(path, mode) : NULL;
#endif
	if (stream != NULL) {
		(void)setvbuf(stream, NULL, _IONBF, 0);
		file->stream = stream;
		file->next = files;
		files = file;
	} else if (file != NULL) {
		free(file->path);
		free(file);
	}
	record(true, 0);
	return stream;
}

FILE* storage_fopen(const char* path, const char* mode) {
	storage_lock();
	FILE* stream = open_stream(path, mode, NULL);
	storage_unlock();
	return stream;
}

FILE* storage_open_reserved(StorageHold* owner, const char* mode) {
	if (mode == NULL || mode[0] != 'r') {
		errno = EINVAL;
		return NULL;
	}
	storage_lock();
	FILE* stream =
		reserved(owner) ? open_stream(owner->path, mode, owner) : NULL;
	storage_unlock();
	return stream;
}

FILE* storage_freopen(const char* path, const char* mode, FILE* stream) {
	storage_lock();
	const int closed = storage_fclose(stream);
	FILE* result = closed == 0 ? storage_fopen(path, mode) : NULL;
	storage_unlock();
	return result;
}

int storage_fclose(FILE* stream) {
	storage_lock();
	File* file = stream_file(stream);
	int result = 0;
	if (file != NULL && file->backend != NULL) {
		result = fclose(stream);
	} else if (file != NULL && file->readers != 0) {
		file->owner_closed = true;
		result = 0;
	} else {
		release(stream, -1);
		result = fclose(stream);
	}
	record(file != NULL, 0);
	storage_unlock();
	return result;
}

#ifdef STORAGE_DEVICE
bool storage_last_read(const char* disk, uint32_t* lba) {
	bool found = false;
	storage_lock();
	for (const File* file = files; file != NULL; file = file->next) {
		if (file->last_read_end && strcasecmp(file->path, disk) == 0) {
			*lba = (file->last_read_end - 1) / 512;
			found = true;
			break;
		}
	}
	storage_unlock();
	return found;
}
#endif

static size_t transfer(void* data, size_t size, size_t count, FILE* file,
					   bool writing) {
	if (size == 0 || count == 0) {
		return 0;
	}
	if (count > SIZE_MAX / size) {
		errno = EOVERFLOW;
		return 0;
	}
	const size_t total = size * count;
	size_t done = 0;
	while (done < total) {
		const size_t wanted =
			total - done < STORAGE_IO_CHUNK ? total - done : STORAGE_IO_CHUNK;
		storage_lock();
		File* reader = stream_file(file);
		size_t got = 0;
		if (ready()) {
			if (reader != NULL && reader->backend != NULL) {
				if (writing) {
					errno = EBADF;
				} else {
					const ssize_t result =
						shared_read(reader, (char*)data + done, wanted);
					got = result > 0 ? (size_t)result : 0;
				}
			} else {
				const ssize_t result = stream_transfer(
					reader != NULL ? reader : &(File){.stream = file},
					(char*)data + done, wanted, writing);
				got = result > 0 ? (size_t)result : 0;
			}
		}
#ifdef STORAGE_DEVICE
		if (!writing && got && reader && reader->image && reader->writable) {
			reader->last_read_end = storage_device_offset(reader->image);
		}
#endif
		record(reader != NULL, got);
		storage_unlock();
		done += got;
		if (got != wanted) {
			break;
		}
	}
	return done / size;
}

size_t storage_fread(void* data, size_t size, size_t count, FILE* file) {
	return transfer(data, size, count, file, false);
}

size_t storage_fwrite(const void* data, size_t size, size_t count, FILE* file) {
	return transfer((void*)data, size, count, file, true);
}

int storage_fseek(FILE* file, long offset, int whence) {
	return storage_fseeko(file, (off_t)offset, whence);
}

int storage_fseeko(FILE* file, off_t offset, int whence) {
	storage_lock();
	File* reader = stream_file(file);
	int result = -1;
	if (ready()) {
		if (reader != NULL && reader->backend != NULL) {
			result = reader_seek(reader, (fpos_t)offset, whence) < 0 ? -1 : 0;
			if (result == 0) {
				clearerr(file);
			}
		} else {
			result =
				stream_seek(reader != NULL ? reader : &(File){.stream = file},
							offset, whence) < 0
					? -1
					: 0;
		}
	}
	record(reader != NULL, 0);
	storage_unlock();
	return result;
}

long storage_ftell(FILE* file) { return (long)storage_ftello(file); }

off_t storage_ftello(FILE* file) {
	storage_lock();
	File* reader = stream_file(file);
	const off_t result = !ready() ? (off_t)-1
						 : reader != NULL && reader->backend != NULL
							 ? reader->offset
						 : reader != NULL ? stream_seek(reader, 0, SEEK_CUR)
										  : ftello(file);
	record(reader != NULL, 0);
	storage_unlock();
	return result;
}

int storage_fflush(FILE* file) {
	storage_lock();
	const int result = ready() ? fflush(file) : -1;
	record(stream_file(file) != NULL, 0);
	storage_unlock();
	return result;
}

int storage_open_existing(const char* path, int flags) {
	return storage_open(path, flags, 0);
}

int storage_open(const char* path, int flags, mode_t mode) {
	storage_lock();
	File* backend = (flags & O_ACCMODE) == O_RDONLY &&
							(flags & (O_CREAT | O_TRUNC)) == 0 && ready()
						? writable_backend(path)
						: NULL;
	if (backend != NULL) {
		FILE* stream = shared_stream(backend);
		int descriptor = -1;
		if (stream != NULL) {
			descriptor = INT_MAX;
			while (descriptor > 0 && descriptor_file(descriptor) != NULL) {
				descriptor--;
			}
			if (descriptor == 0) {
				(void)storage_fclose(stream);
				errno = EMFILE;
				descriptor = -1;
			} else {
				stream_file(stream)->descriptor = descriptor;
			}
		}
		storage_unlock();
		return descriptor;
	}
	File* file = reserve(
		path,
		(flags & O_ACCMODE) != O_RDONLY || (flags & (O_CREAT | O_TRUNC)) != 0,
		NULL);
	const int descriptor = file != NULL ? open(path, flags, mode) : -1;
	if (descriptor >= 0) {
		file->descriptor = descriptor;
		file->next = files;
		files = file;
	} else if (file != NULL) {
		free(file->path);
		free(file);
	}
	record(true, 0);
	storage_unlock();
	return descriptor;
}

int storage_close(int descriptor) {
	storage_lock();
	File* file = descriptor_file(descriptor);
	int result = 0;
	if (file != NULL && file->backend != NULL) {
		result = storage_fclose(file->stream);
	} else if (file != NULL && file->readers != 0) {
		file->owner_closed = true;
		result = 0;
	} else {
		release(NULL, descriptor);
		result = close(descriptor);
	}
	record(file != NULL, 0);
	storage_unlock();
	return result;
}

ssize_t storage_read(int descriptor, void* data, size_t size) {
	storage_lock();
	const size_t wanted = size < STORAGE_IO_CHUNK ? size : STORAGE_IO_CHUNK;
	File* reader = descriptor_file(descriptor);
	const ssize_t result = !ready() ? -1
						   : reader != NULL && reader->backend != NULL
							   ? shared_read(reader, data, wanted)
							   : read(descriptor, data, wanted);
	record(reader != NULL, result > 0 ? (size_t)result : 0);
	storage_unlock();
	return result;
}

ssize_t storage_write(int descriptor, const void* data, size_t size) {
	storage_lock();
	const size_t wanted = size < STORAGE_IO_CHUNK ? size : STORAGE_IO_CHUNK;
	File* reader = descriptor_file(descriptor);
	ssize_t result = -1;
	if (reader != NULL && reader->backend != NULL) {
		errno = EBADF;
	} else if (ready()) {
		result = write(descriptor, data, wanted);
	}
	record(reader != NULL, result > 0 ? (size_t)result : 0);
	storage_unlock();
	return result;
}

off_t storage_lseek(int descriptor, off_t offset, int whence) {
	storage_lock();
	File* reader = descriptor_file(descriptor);
	const off_t result =
		!ready() ? (off_t)-1
		: reader != NULL && reader->backend != NULL
			? (off_t)reader_seek(reader, (fpos_t)offset, whence)
			: lseek(descriptor, offset, whence);
	record(reader != NULL, 0);
	storage_unlock();
	return result;
}

int storage_fstat(int descriptor, struct stat* details) {
	storage_lock();
	File* reader = descriptor_file(descriptor);
	const int result = !ready() ? -1
					   : reader != NULL && reader->backend != NULL
						   ? backend_stat(reader->backend, details)
						   : fstat(descriptor, details);
	record(reader != NULL, 0);
	storage_unlock();
	return result;
}

int storage_ftruncate(int descriptor, off_t length) {
	storage_lock();
	const int result = ready() ? ftruncate(descriptor, length) : -1;
	record(true, 0);
	storage_unlock();
	return result;
}

int storage_fsync(int descriptor) {
	storage_lock();
	const int result = ready() ? fsync(descriptor) : -1;
	record(true, 0);
	storage_unlock();
	return result;
}

StorageReader* storage_reader_open(const char* path) {
	storage_lock();
	StorageReader* reader = calloc(1, sizeof(*reader));
	if (reader != NULL) {
		reader->path = canonical(path);
		reader->descriptor =
			reader->path != NULL ? storage_open(path, O_RDONLY, 0) : -1;
		if (reader->descriptor < 0) {
			const int reason = errno;
			free(reader->path);
			free(reader);
			errno = reason;
			reader = NULL;
		} else {
			reader->next = readers;
			readers = reader;
		}
	}
	storage_unlock();
	return reader;
}

int storage_reader_stat(StorageReader* reader, struct stat* details) {
	storage_lock();
	struct stat listed;
	const bool found = reader->descriptor >= 0 &&
					   storage_fstat(reader->descriptor, details) == 0 &&
					   stat(reader->path, &listed) == 0;
	if (found) {
		details->st_mtime = listed.st_mtime;
	}
	storage_unlock();
	return found ? 0 : -1;
}

ssize_t storage_reader_read(StorageReader* reader, off_t offset, void* data,
							size_t size) {
	storage_lock();
	ssize_t result = -1;
	if (reader->descriptor < 0) {
		errno = ECANCELED;
	} else if (offset == reader->position ||
			   storage_lseek(reader->descriptor, offset, SEEK_SET) == offset) {
		result = storage_read(reader->descriptor, data, size);
		reader->position = result < 0 ? -1 : offset + result;
	}
	storage_unlock();
	return result;
}

void storage_reader_close(StorageReader* reader) {
	storage_lock();
	if (reader->descriptor >= 0) {
		(void)storage_close(reader->descriptor);
	}
	for (StorageReader** next = &readers; *next != NULL;
		 next = &(*next)->next) {
		if (*next == reader) {
			*next = reader->next;
			break;
		}
	}
	free(reader->path);
	free(reader);
	storage_unlock();
}

int storage_stat(const char* path, struct stat* details) {
	storage_lock();
	const int result = ready() ? stat(path, details) : -1;
	record(true, 0);
	storage_unlock();
	return result;
}

int storage_unlink(const char* path) {
	storage_lock();
	const int result = ready() && !busy(path, true) ? unlink(path) : -1;
	record(true, 0);
	storage_unlock();
	return result;
}

int storage_remove(const char* path) {
	storage_lock();
	const int result = ready() && !busy(path, true) ? remove(path) : -1;
	record(true, 0);
	storage_unlock();
	return result;
}

int storage_rename(const char* from, const char* to) {
	storage_lock();
	const int result =
		ready() && !busy(from, true) && !busy(to, true) ? rename(from, to) : -1;
	record(true, 0);
	storage_unlock();
	return result;
}

static int replace_reserved(StorageHold* owner, const char* incoming,
							const char* outgoing, bool* replaced) {
	if (!ready() || !reserved(owner) || conflicts(owner->path, true, owner) ||
		busy(outgoing, true) || (incoming != NULL && busy(incoming, true))) {
		return -1;
	}
	struct stat prior;
	if (stat(outgoing, &prior) == 0) {
		errno = EEXIST;
		return -1;
	}
	if (errno != ENOENT) {
		return -1;
	}
	const bool exists = stat(owner->path, &prior) == 0;
	if (!exists && (errno != ENOENT || replaced == NULL)) {
		return -1;
	}
	if (incoming != NULL) {
		struct stat candidate;
		if (stat(incoming, &candidate) != 0) {
			return -1;
		}
		if (exists && S_ISDIR(prior.st_mode) != S_ISDIR(candidate.st_mode)) {
			errno = EINVAL;
			return -1;
		}
	}
	if (exists && rename(owner->path, outgoing) != 0) {
		return -1;
	}
	if (incoming != NULL && rename(incoming, owner->path) != 0) {
		const int error = errno;
		if (exists && rename(outgoing, owner->path) != 0) {
			return -2;
		}
		errno = error;
		return -1;
	}
	if (replaced != NULL) {
		*replaced = exists;
	}
	return 0;
}

int storage_publish(StorageHold* owner, const char* stage, const char* backup,
					bool* replaced) {
	if (stage == NULL || backup == NULL || replaced == NULL) {
		errno = EINVAL;
		return -1;
	}
	storage_lock();
	const int result = replace_reserved(owner, stage, backup, replaced);
	record(true, 0);
	storage_unlock();
	return result;
}

int storage_restore(StorageHold* owner, const char* stage, const char* backup,
					bool replaced) {
	if (stage == NULL || (replaced && backup == NULL)) {
		errno = EINVAL;
		return -1;
	}
	storage_lock();
	const int result =
		replace_reserved(owner, replaced ? backup : NULL, stage, NULL);
	record(true, 0);
	storage_unlock();
	return result;
}

int storage_mkdir(const char* path, mode_t mode) {
	storage_lock();
	const int result = ready() && !busy(path, true) ? mkdir(path, mode) : -1;
	record(true, 0);
	storage_unlock();
	return result;
}

int storage_rmdir(const char* path) {
	storage_lock();
	const int result = ready() && !busy(path, true) ? rmdir(path) : -1;
	record(true, 0);
	storage_unlock();
	return result;
}

int storage_utime(const char* path, const struct utimbuf* times) {
	storage_lock();
	const int result = ready() && !busy(path, true) ? utime(path, times) : -1;
	record(true, 0);
	storage_unlock();
	return result;
}

DIR* storage_opendir(const char* path) {
	storage_lock();
	DIR* result = ready() ? opendir(path) : NULL;
	record(true, 0);
	storage_unlock();
	return result;
}

struct dirent* storage_readdir(DIR* folder) {
	storage_lock();
	struct dirent* result = ready() ? readdir(folder) : NULL;
	record(true, 0);
	storage_unlock();
	return result;
}

int storage_closedir(DIR* folder) {
	storage_lock();
	const int result = closedir(folder);
	record(true, 0);
	storage_unlock();
	return result;
}
