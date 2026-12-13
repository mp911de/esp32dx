#include <stdio.h>
#include <string.h>
#include <sys/stat.h>

#include "archive.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "internal.h"
#include "priority.h"

enum { STACK = 24576, ERROR = 192, FOLDER_MODE = 0775 };

typedef enum { ZIP, UNZIP } Action;
typedef enum { IDLE, RUNNING, DONE, FAILED } State;

static const char* const ACTIONS[] = {"zip", "unzip"};
static const char* const STATES[] = {"idle", "running", "done", "failed"};

static SemaphoreHandle_t lock;
static TaskHandle_t worker;
static Action action;
static State state;
static char path[SERVICE_QUERY];
static char result[SERVICE_QUERY];
static char source[SERVICE_PATH];
static char target[SERVICE_PATH];
static char error[ERROR];

static void work(void* unused) {
	(void)unused;
	for (;;) {
		ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
		char problem[ERROR] = "";
		const int failed =
			action == ZIP
				? archive_zip(source, target, problem, sizeof(problem))
				: archive_unzip(source, target, problem, sizeof(problem));
		xSemaphoreTake(lock, portMAX_DELAY);
		(void)snprintf(error, sizeof(error), "%s", problem);
		state = failed ? FAILED : DONE;
		xSemaphoreGive(lock);
	}
}

static esp_err_t report(httpd_req_t* request) {
	char shown[SERVICE_QUERY * 2];
	char made[SERVICE_QUERY * 2];
	char problem[ERROR * 2];
	xSemaphoreTake(lock, portMAX_DELAY);
	service_json_escape(shown, sizeof(shown), path);
	service_json_escape(made, sizeof(made), result);
	service_json_escape(problem, sizeof(problem), error);
	const State now = state;
	const Action what = action;
	xSemaphoreGive(lock);
	static char json[SERVICE_QUERY * 4 + ERROR * 2 + 96];
	(void)snprintf(json, sizeof(json),
				   "{\"action\":\"%s\",\"state\":\"%s\",\"path\":\"%s\","
				   "\"result\":\"%s\",\"error\":\"%s\"}",
				   ACTIONS[what], STATES[now], shown, made, problem);
	return service_reply_json(request, json);
}

static bool present(const char* file) {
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
		(size_t)written - prefix >= sizeof(result) ||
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
	const bool free_target =
		!present(output) && (wanted == ZIP || mkdir(output, FOLDER_MODE) == 0);
	if (free_target) {
		(void)snprintf(source, sizeof(source), "%s", from);
		memcpy(target, output, (size_t)written + 1);
		memcpy(result, output + prefix, (size_t)written - prefix + 1);
		(void)snprintf(path, sizeof(path), "%s", asked);
		error[0] = '\0';
		action = wanted;
		state = RUNNING;
	}
	xSemaphoreGive(lock);
	if (!free_target) {
		return httpd_resp_send_custom_err(
			request, "409 Conflict",
			"The result already exists. Rename or delete it first.");
	}
	xTaskNotifyGive(worker);
	return report(request);
}

static esp_err_t zip(httpd_req_t* request) { return start(request, ZIP); }

static esp_err_t unzip(httpd_req_t* request) { return start(request, UNZIP); }

esp_err_t service_jobs_register(void) {
	if (service_config->storage_root == NULL) {
		return ESP_OK;
	}
	lock = xSemaphoreCreateMutex();
	if (lock == NULL || xTaskCreate(work, "service jobs", STACK, NULL,
									PRIORITY_SERVICE_JOBS, &worker) != pdPASS) {
		return ESP_ERR_NO_MEM;
	}
	esp_err_t registered =
		service_register("/api/v1/files/job", HTTP_GET, report);
	if (registered == ESP_OK) {
		registered = service_register("/api/v1/files/zip", HTTP_POST, zip);
	}
	if (registered == ESP_OK) {
		registered = service_register("/api/v1/files/unzip", HTTP_POST, unzip);
	}
	return registered;
}
