#define _POSIX_C_SOURCE 200809L
#ifdef __APPLE__
#define _DARWIN_C_SOURCE
#endif
#include <errno.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "storage-io.h"

enum {
	ROOT,
	DISC,
	NESTED,
	EMPTY,
	FILE_ONE,
	FILE_TWO,
	NEW_FILE,
	NEW_FOLDER,
	SIBLING,
	SIBLING_FILE,
	MOVED,
	LINK_IN,
	LINK_NEW,
	HARDLINK,
	EXTERNAL,
	LINK_OUT,
	EXTRA,
	EXTRA_FILE,
	LINK_EXTRA,
	LINK_EXTRA_NEW,
	EXTRA_NEW,
	ISO,
	PATH_COUNT,
	PATH_SIZE = 2048,
};

static char paths[PATH_COUNT][PATH_SIZE];

static void require(bool valid, const char* message) {
	if (!valid) {
		(void)fprintf(stderr, "FAIL storage hold: %s (%s)\n", message,
					  strerror(errno));
		exit(1);
	}
}

static void seed(int path) {
	FILE* file = fopen(paths[path], "wb");
	require(file != NULL, "open fixture");
	require(fwrite("disc\n", 1, 5, file) == 5 && fclose(file) == 0,
			"write fixture");
}

static void readable(int path) {
	FILE* file = fopen(paths[path], "rb");
	char text[5];
	require(file != NULL, "open held content for reading");
	require(fread(text, 1, sizeof(text), file) == sizeof(text) &&
				memcmp(text, "disc\n", sizeof(text)) == 0 && fclose(file) == 0,
			"read held bytes");
}

static void writer_prevents_hold(int path) {
	FILE* writer = fopen(paths[path], "r+b");
	require(writer != NULL, "open writer before hold");
	errno = 0;
	require(storage_hold(paths[DISC]) == NULL && errno == EBUSY,
			"existing writer accepted a conflicting hold");
	require(fwrite("disc\n", 1, 5, writer) == 5 && fclose(writer) == 0,
			"rejected hold broke existing writer");
}

static void blocked_write(int path) {
	errno = 0;
	FILE* file = fopen(paths[path], "wb");
	if (file != NULL || errno != EBUSY) {
		(void)fprintf(stderr, "Held write path: %s\n", paths[path]);
	}
	require(file == NULL && errno == EBUSY, "held path accepted fopen write");
	errno = 0;
	require(open(paths[path], O_WRONLY | O_CREAT | O_TRUNC, 0600) == -1 &&
				errno == EBUSY,
			"held path accepted descriptor write");
}

static void* contender(void* unused) {
	(void)unused;
	blocked_write(FILE_TWO);
	errno = 0;
	require(unlink(paths[FILE_ONE]) == -1 && errno == EBUSY,
			"another task deleted held file");
	return NULL;
}

static void held_operations(void) {
	const int protected[] = {FILE_ONE, FILE_TWO,   NEW_FILE,
							 LINK_IN,  LINK_NEW,   HARDLINK,
							 EXTERNAL, EXTRA_FILE, LINK_EXTRA_NEW};
	for (size_t i = 0; i < sizeof(protected) / sizeof(*protected); i++) {
		blocked_write(protected[i]);
	}
	errno = 0;
	require(mkdir(paths[NEW_FOLDER], 0700) == -1 && errno == EBUSY,
			"created folder inside hold");
	errno = 0;
	require(unlink(paths[FILE_ONE]) == -1 && errno == EBUSY,
			"deleted file inside hold");
	errno = 0;
	require(remove(paths[FILE_TWO]) == -1 && errno == EBUSY,
			"removed file inside hold");
	errno = 0;
	require(remove(paths[EMPTY]) == -1 && errno == EBUSY,
			"removed folder inside hold");
	errno = 0;
	require(rmdir(paths[EMPTY]) == -1 && errno == EBUSY,
			"deleted empty folder inside hold");
	errno = 0;
	require(rmdir(paths[DISC]) == -1 && errno == EBUSY,
			"folder removal did not report EBUSY");
	errno = 0;
	require(rmdir(paths[ROOT]) == -1 && errno == EBUSY,
			"parent removal did not report EBUSY");
	errno = 0;
	require(rename(paths[FILE_ONE], paths[MOVED]) == -1 && errno == EBUSY,
			"renamed file out of hold");
	errno = 0;
	require(
		rename(paths[SIBLING_FILE], paths[NEW_FILE]) == -1 && errno == EBUSY,
		"renamed file into hold");
	errno = 0;
	require(rename(paths[DISC], paths[MOVED]) == -1 && errno == EBUSY,
			"renamed held folder");
	errno = 0;
	require(rename(paths[ROOT], paths[MOVED]) == -1 && errno == EBUSY,
			"renamed parent of held folder");
	errno = 0;
	require(utime(paths[FILE_ONE], NULL) == -1 && errno == EBUSY,
			"changed held file metadata");
	readable(FILE_ONE);
	readable(FILE_TWO);
	readable(HARDLINK);
	readable(EXTERNAL);
	DIR* listing = opendir(paths[DISC]);
	require(
		listing != NULL && readdir(listing) != NULL && closedir(listing) == 0,
		"held folder cannot be listed");
	pthread_t thread;
	require(pthread_create(&thread, NULL, contender, NULL) == 0 &&
				pthread_join(thread, NULL) == 0,
			"run hold contender");
	seed(SIBLING_FILE);
	require(rename(paths[SIBLING_FILE], paths[MOVED]) == 0 &&
				rename(paths[MOVED], paths[SIBLING_FILE]) == 0,
			"hold blocked sibling with common path prefix");
}

static void fixture(const char* work) {
	const int written =
		snprintf(paths[ROOT], sizeof(paths[ROOT]), "%s/hold-XXXXXX", work);
	require(written > 0 && (size_t)written < sizeof(paths[ROOT]),
			"fixture root path too long");
	require(mkdtemp(paths[ROOT]) != NULL, "create fixture root");
	char* resolved = realpath(paths[ROOT], NULL);
	require(resolved != NULL && strlen(resolved) < sizeof(paths[ROOT]),
			"resolve fixture root");
	(void)strcpy(paths[ROOT], resolved);
	free(resolved);
	const char* suffixes[] = {
		"disc",
		"disc/nested",
		"disc/empty",
		"disc/ONE.TXT",
		"disc/nested/TWO.TXT",
		"disc/nested/NEW.TXT",
		"disc/new-folder",
		"disc-other",
		"disc-other/free.txt",
		"moved",
		"incoming",
		"incoming/new.txt",
		"hardlink.txt",
		"external.txt",
		"disc/outgoing",
		"extra",
		"extra/existing.txt",
		"disc/linked",
		"disc/linked/new.txt",
		"extra/new.txt",
		"disc.iso",
	};
	for (int i = DISC; i < PATH_COUNT; i++) {
		const int length = snprintf(paths[i], sizeof(paths[i]), "%s/%s",
									paths[ROOT], suffixes[i - 1]);
		require(length > 0 && (size_t)length < sizeof(paths[i]),
				"fixture child path too long");
	}
	require(storage_init(paths[ROOT]) == 0, "initialize storage");
	const int folders[] = {DISC, NESTED, EMPTY, SIBLING, EXTRA};
	for (size_t i = 0; i < sizeof(folders) / sizeof(*folders); i++) {
		require(mkdir(paths[folders[i]], 0700) == 0, "create fixture folder");
	}
	seed(FILE_ONE);
	seed(FILE_TWO);
	seed(SIBLING_FILE);
	seed(EXTERNAL);
	seed(EXTRA_FILE);
	seed(ISO);
	require(symlink(paths[DISC], paths[LINK_IN]) == 0 &&
				link(paths[FILE_ONE], paths[HARDLINK]) == 0 &&
				symlink(paths[EXTERNAL], paths[LINK_OUT]) == 0 &&
				symlink(paths[EXTRA], paths[LINK_EXTRA]) == 0,
			"create alias fixtures");
}

static void public_paths(void) {
	require(storage_public_path(paths[ROOT]) &&
				storage_public_path(paths[FILE_TWO]) &&
				storage_public_path(paths[NEW_FILE]),
			"public path denied");
	require(!storage_public_path(paths[LINK_IN]) &&
				!storage_public_path(paths[LINK_NEW]) &&
				!storage_public_path(paths[HARDLINK]) &&
				!storage_public_path("/"),
			"alias or outside path allowed");
	const char* hidden[] = {".active",    "sub/.inserted",     "EdXwOrK/file",
							"ESP386.tmp", "nested/esp386.BAK", "../outside",
							"sub\\file",  "ESP386.TMP. ",      "name:stream"};
	for (size_t i = 0; i < sizeof(hidden) / sizeof(*hidden); i++) {
		char path[PATH_SIZE];
		const int size =
			snprintf(path, sizeof(path), "%s/%s", paths[ROOT], hidden[i]);
		require(size > 0 && (size_t)size < sizeof(path) &&
					!storage_public_path(path),
				"private path allowed");
	}
	require(storage_same_path(paths[DISC], paths[LINK_IN]) &&
				storage_same_path(paths[FILE_ONE], paths[HARDLINK]) &&
				!storage_same_path(paths[DISC], paths[SIBLING]),
			"backing path identity");
}

static void reservations(void) {
	StorageHold* shared = storage_hold(paths[DISC]);
	require(shared != NULL && !storage_reserve(paths[NESTED]) &&
				errno == EBUSY && !storage_reserve(paths[ROOT]) &&
				errno == EBUSY && !storage_reserve(paths[HARDLINK]) &&
				errno == EBUSY,
			"exclusive backing overlapped shared hold");
	bool replaced = false;
	require(storage_publish(shared, paths[SIBLING], paths[MOVED], &replaced) ==
					-1 &&
				errno == EINVAL && !storage_open_reserved(shared, "r+b"),
			"shared hold acted as exclusive owner");
	storage_release(shared);
	StorageHold* owner = storage_reserve(paths[DISC]);
	require(owner != NULL && !storage_hold(paths[NESTED]) && errno == EBUSY &&
				!storage_hold(paths[ROOT]) && errno == EBUSY &&
				!storage_reserve(paths[LINK_IN]) && errno == EBUSY,
			"shared or exclusive hold overlapped writable backing");
	blocked_write(HARDLINK);
	FILE* reader = fopen(paths[FILE_TWO], "rb");
	require(reader != NULL &&
				storage_publish(owner, paths[SIBLING], paths[MOVED],
								&replaced) == -1 &&
				errno == EBUSY && fclose(reader) == 0,
			"published over an open file");
	require(
		storage_publish(owner, paths[SIBLING], paths[ISO], &replaced) == -1 &&
			errno == EEXIST,
		"overwrote a recovery copy");
	readable(FILE_TWO);
	require(
		storage_publish(owner, paths[SIBLING], paths[MOVED], &replaced) == 0 &&
			replaced && access(paths[FILE_TWO], F_OK) == -1,
		"publish complete replacement directory");
	blocked_write(FILE_ONE);
	require(storage_restore(owner, paths[SIBLING], paths[MOVED], replaced) == 0,
			"restore prior directory");
	readable(FILE_TWO);
	blocked_write(FILE_ONE);
	storage_release(owner);

	owner = storage_reserve(paths[MOVED]);
	require(owner != NULL, "reserve missing image");
	blocked_write(MOVED);
	seed(SIBLING_FILE);
	require(storage_publish(owner, paths[SIBLING_FILE], paths[NEW_FILE],
							&replaced) == 0 &&
				!replaced,
			"publish first image");
	FILE* writer = storage_open_reserved(owner, "r+b");
	require(writer != NULL && fwrite("fork\n", 1, 5, writer) == 5,
			"write through reservation");
	int reader_fd = open(paths[MOVED], O_RDONLY);
	char data[5];
	require(
		reader_fd >= 0 && read(reader_fd, data, sizeof(data)) == sizeof(data) &&
			memcmp(data, "fork\n", sizeof(data)) == 0 &&
			close(reader_fd) == 0 && ftell(writer) == 5 && fclose(writer) == 0,
		"read attached snapshot without disturbing owner");
	blocked_write(MOVED);
	require(storage_restore(owner, paths[SIBLING_FILE], paths[NEW_FILE],
							replaced) == 0 &&
				access(paths[MOVED], F_OK) == -1,
			"undo first publication");
	blocked_write(MOVED);
	storage_release(owner);
	seed(SIBLING_FILE);
}

int main(int argc, char** argv) {
	require(argc == 2, "usage: storage-hold-test WORK_DIRECTORY");
	fixture(argv[1]);
	public_paths();
	reservations();
	errno = 0;
	require(storage_hold(paths[NEW_FILE]) == NULL && errno == ENOENT,
			"missing folder hold did not report ENOENT");
	errno = 0;
	require(storage_hold(paths[FILE_ONE]) == NULL && errno == ENOTDIR,
			"file accepted a folder hold");
	writer_prevents_hold(FILE_ONE);
	writer_prevents_hold(HARDLINK);
	writer_prevents_hold(EXTERNAL);
	writer_prevents_hold(EXTRA_FILE);
	const int writer = open(paths[FILE_TWO], O_RDWR);
	require(writer >= 0, "open descriptor writer before hold");
	errno = 0;
	require(storage_hold(paths[DISC]) == NULL && errno == EBUSY &&
				close(writer) == 0,
			"existing descriptor writer accepted a conflicting hold");
	FILE* reader = fopen(paths[FILE_ONE], "rb");
	require(reader != NULL, "open reader before hold");
	StorageHold* hold = storage_hold(paths[DISC]);
	require(hold != NULL, "acquire folder hold");
	StorageHold* second = storage_hold(paths[DISC]);
	require(second != NULL, "acquire second read-only hold");
	storage_release(second);
	held_operations();
	char content[5];
	require(fread(content, 1, sizeof(content), reader) == sizeof(content) &&
				memcmp(content, "disc\n", sizeof(content)) == 0 &&
				fclose(reader) == 0,
			"hold invalidated existing reader");
	storage_release(hold);
	seed(FILE_ONE);
	seed(NEW_FILE);
	seed(HARDLINK);
	seed(EXTERNAL);
	seed(LINK_EXTRA_NEW);
	require(mkdir(paths[NEW_FOLDER], 0700) == 0 &&
				rmdir(paths[NEW_FOLDER]) == 0 && rmdir(paths[EMPTY]) == 0 &&
				unlink(paths[FILE_TWO]) == 0 && remove(paths[NEW_FILE]) == 0 &&
				rename(paths[DISC], paths[MOVED]) == 0 &&
				rename(paths[MOVED], paths[DISC]) == 0 &&
				utime(paths[FILE_ONE], NULL) == 0,
			"released hold still blocks mutations");
	FILE* iso = fopen(paths[ISO], "rb");
	require(iso != NULL, "insert ISO file");
	blocked_write(ISO);
	errno = 0;
	require(unlink(paths[ISO]) == -1 && errno == EBUSY,
			"inserted ISO file can be deleted");
	errno = 0;
	require(rename(paths[ISO], paths[MOVED]) == -1 && errno == EBUSY,
			"inserted ISO file can be renamed");
	require(fclose(iso) == 0, "eject ISO file");
	seed(ISO);
	require(unlink(paths[ISO]) == 0, "released ISO file cannot be deleted");
	(void)puts(
		"PASS storage hold: folder mutations and aliases return EBUSY, "
		"reads and siblings remain available, release restores writes, "
		"open ISO files reject deletion and overwrite.");
	return 0;
}
