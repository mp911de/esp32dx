#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "archive.h"
#include "esp_attr.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "internal.h"
#include "priority.h"
#include "psram.h"
#include "task-stacks.h"

enum { ERROR = 192, FOLDER_MODE = 0775, CREATE_CHUNK = 16384 };

typedef enum { ZIP, UNZIP, CREATE } Action;
typedef enum { IDLE, RUNNING, DONE, FAILED } State;

static const char* const ACTIONS[] = {"zip", "unzip", "create"};
static const char* const STATES[] = {"idle", "running", "done", "failed"};

static SemaphoreHandle_t lock;
static Action action;
static State state;
static unsigned serial;
static char source[SERVICE_PATH];
static char target[SERVICE_PATH];
static char error[ERROR];
static int megabytes;

#ifndef CONFIG_IDF_TARGET_LINUX
static TaskHandle_t worker;
static StackType_t* worker_stack;
#endif

static int create(char* problem, size_t capacity) {
	storage_lock();
	const int file = open(target, O_WRONLY);
	storage_unlock();
	EXT_RAM_BSS_ATTR static char zeros[CREATE_CHUNK];
	const long long size = (long long)megabytes * 1024 * 1024;
	bool complete = file >= 0;
	for (long long done = 0; complete && done < size; done += CREATE_CHUNK) {
		storage_lock();
		complete = write(file, zeros, CREATE_CHUNK) == CREATE_CHUNK;
		storage_unlock();
		vTaskDelay(1);
	}
	if (file >= 0) {
		storage_lock();
		complete = close(file) == 0 && complete;
		storage_unlock();
	}
	if (!complete) {
		storage_lock();
		(void)unlink(target);
		storage_unlock();
		(void)snprintf(problem, capacity,
					   "The Disk image could not be written in full. It was "
					   "removed.");
	}
	return complete ? 0 : -1;
}

static void archive_worker(void* unused) {
	(void)unused;
	char problem[ERROR] = "";
	const int failed =
		action == CREATE ? create(problem, sizeof(problem))
		: action == ZIP
			? archive_zip(source, target, problem, sizeof(problem))
			: archive_unzip(source, target, problem, sizeof(problem));
	xSemaphoreTake(lock, portMAX_DELAY);
	(void)snprintf(error, sizeof(error), "%s", problem);
	state = failed ? FAILED : DONE;
	xSemaphoreGive(lock);
#ifdef CONFIG_IDF_TARGET_LINUX
	vTaskDelete(NULL);
#else
	vTaskSuspend(NULL);
#endif
}

#ifndef CONFIG_IDF_TARGET_LINUX
static void release_worker(void) {
	if (worker != NULL && state != RUNNING) {
		vTaskDelete(worker);
		worker = NULL;
		psram_give(PSRAM_ARCHIVE, worker_stack);
		worker_stack = NULL;
		if (action != CREATE) {
			psram_return();
		}
	}
}

void service_archive_poll(void) {
	if (lock != NULL && xSemaphoreTake(lock, 0) == pdTRUE) {
		release_worker();
		xSemaphoreGive(lock);
	}
}
#endif

static bool start_worker(void) {
#ifdef CONFIG_IDF_TARGET_LINUX
	return xTaskCreate(archive_worker, "service jobs", STACK_SERVICE_JOBS, NULL,
					   PRIORITY_SERVICE_JOBS, NULL) == pdPASS;
#else
	static StaticTask_t control;
	worker_stack = psram_take(PSRAM_ARCHIVE, STACK_SERVICE_JOBS);
	if (worker_stack == NULL) {
		return false;
	}
	worker = xTaskCreateStaticPinnedToCore(
		archive_worker, "service jobs", STACK_SERVICE_JOBS, NULL,
		PRIORITY_SERVICE_JOBS, worker_stack, &control, CORE_DEVICES);
	if (worker == NULL) {
		psram_give(PSRAM_ARCHIVE, worker_stack);
		worker_stack = NULL;
	}
	return worker != NULL;
#endif
}

size_t service_job_json(char* json, size_t capacity) {
	char shown[SERVICE_QUERY * 2];
	char made[SERVICE_QUERY * 2];
	char problem[ERROR * 2];
	xSemaphoreTake(lock, portMAX_DELAY);
	const size_t prefix = strlen(service_config->storage_root);
	service_json_escape(shown, sizeof(shown), source + prefix);
	service_json_escape(made, sizeof(made), target + prefix);
	service_json_escape(problem, sizeof(problem), error);
	const State now = state;
	const Action what = action;
	const unsigned started = serial;
	xSemaphoreGive(lock);
	const size_t used = service_json_append(
		json, capacity, 0,
		"{\"action\":\"%s\",\"state\":\"%s\",\"path\":\"%s\","
		"\"result\":\"%s\",\"error\":\"%s\",\"serial\":%u}",
		ACTIONS[what], STATES[now], shown, made, problem, started);
	return used < capacity ? used : 0;
}

static esp_err_t send_job_status(httpd_req_t* request) {
	EXT_RAM_BSS_ATTR static char json[SERVICE_QUERY * 4 + ERROR * 2 + 96];
	(void)service_job_json(json, sizeof(json));
	return service_reply_json(request, json);
}

static bool path_exists(const char* file) {
	struct stat details;
	return stat(file, &details) == 0;
}

static esp_err_t start(httpd_req_t* request, Action wanted) {
	char asked[SERVICE_QUERY];
	char from[SERVICE_PATH];
	struct stat details;
	if (!service_storage_target(request, "path", asked, from) ||
		strcmp(from, service_config->storage_root) == 0) {
		return service_storage_bad_path(request);
	}
	if (stat(from, &details) != 0) {
		return httpd_resp_send_err(request, HTTPD_404_NOT_FOUND,
								   "There is no such file or folder.");
	}
	const size_t length = strlen(from);
	const bool zipped = length > 4 && strcmp(from + length - 4, ".zip") == 0;
	if (wanted == UNZIP && (!zipped || !S_ISREG(details.st_mode))) {
		return httpd_resp_send_err(request, HTTPD_400_BAD_REQUEST,
								   "Unzip takes a file ending in .zip.");
	}
	char output[SERVICE_PATH];
	const size_t prefix = strlen(service_config->storage_root);
	const int written = snprintf(output, sizeof(output), "%.*s%s",
								 (int)length - (wanted == ZIP ? 0 : 4), from,
								 wanted == ZIP ? ".zip" : "");
	if (written <= 0 || (size_t)written >= sizeof(output) ||
		(size_t)written - prefix >= SERVICE_QUERY ||
		!storage_public_path(output)) {
		return service_storage_bad_path(request);
	}
	xSemaphoreTake(lock, portMAX_DELAY);
	if (state == RUNNING) {
		xSemaphoreGive(lock);
		return httpd_resp_send_custom_err(
			request, "409 Conflict",
			"Another file job is running. Wait until it is done.");
	}
#ifndef CONFIG_IDF_TARGET_LINUX
	release_worker();
	const PsramLoan loan = psram_borrow();
	if (loan != PSRAM_LOAN_GIVEN) {
		xSemaphoreGive(lock);
		return httpd_resp_send_custom_err(
			request,
			loan == PSRAM_LOAN_BUSY ? "409 Conflict"
									: "503 Service Unavailable",
			loan == PSRAM_LOAN_BUSY ? "A screenshot is being made. Try again."
									: "No memory for the archive.");
	}
#endif
	const bool free_target = !path_exists(output) &&
							 (wanted == ZIP || mkdir(output, FOLDER_MODE) == 0);
	if (free_target) {
		(void)snprintf(source, sizeof(source), "%s", from);
		memcpy(target, output, (size_t)written + 1);
		error[0] = '\0';
		action = wanted;
		state = RUNNING;
		serial++;
		if (!start_worker()) {
			state = FAILED;
#ifndef CONFIG_IDF_TARGET_LINUX
			psram_return();
#endif
			(void)snprintf(error, sizeof(error),
						   "No memory for the archive worker.");
			if (wanted == UNZIP) {
				(void)rmdir(output);
			}
			xSemaphoreGive(lock);
			return httpd_resp_send_custom_err(request,
											  "503 Service Unavailable", error);
		}
	}
#ifndef CONFIG_IDF_TARGET_LINUX
	if (!free_target) {
		psram_return();
	}
#endif
	xSemaphoreGive(lock);
	if (!free_target) {
		return httpd_resp_send_custom_err(
			request, "409 Conflict",
			"The result already exists. Rename or delete it first.");
	}
	return send_job_status(request);
}

esp_err_t service_create_image(httpd_req_t* request, const char* path,
							   int size_mb) {
	xSemaphoreTake(lock, portMAX_DELAY);
	const bool busy = state == RUNNING;
	bool begun = false;
	if (!busy) {
#ifndef CONFIG_IDF_TARGET_LINUX
		release_worker();
#endif
		(void)snprintf(source, sizeof(source), "%s", path);
		(void)snprintf(target, sizeof(target), "%s", path);
		megabytes = size_mb;
		error[0] = '\0';
		action = CREATE;
		state = RUNNING;
		serial++;
		begun = start_worker();
		if (!begun) {
			state = FAILED;
			(void)snprintf(error, sizeof(error), "No memory for the worker.");
		}
	}
	xSemaphoreGive(lock);
	if (begun) {
		return send_job_status(request);
	}
	storage_lock();
	(void)unlink(path);
	storage_unlock();
	return httpd_resp_send_custom_err(
		request, busy ? "409 Conflict" : "503 Service Unavailable",
		busy ? "Another file job is running. Wait until it is done."
			 : "No memory for the worker.");
}

static esp_err_t zip(httpd_req_t* request) { return start(request, ZIP); }

static esp_err_t unzip(httpd_req_t* request) { return start(request, UNZIP); }

esp_err_t service_archive_jobs_register(void) {
	if (service_config->storage_root == NULL) {
		return ESP_OK;
	}
	lock = xSemaphoreCreateMutex();
	if (lock == NULL) {
		return ESP_ERR_NO_MEM;
	}
	esp_err_t registered =
		service_register("/api/v1/files/job", HTTP_GET, send_job_status);
	if (registered == ESP_OK) {
		registered = service_register("/api/v1/files/zip", HTTP_POST, zip);
	}
	if (registered == ESP_OK) {
		registered = service_register("/api/v1/files/unzip", HTTP_POST, unzip);
	}
	return registered;
}
