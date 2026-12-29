#include "input-queue.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static InputMessage messages[INPUT_SLOTS];
static InputQueue queue;
static char events[65536];
static char answers[4096];
static uint64_t now_ms;
static bool open;
static bool absolute;
static int moved_x;
static int moved_y;
static int pieces;

static void add_text(char* log, size_t size, const char* text) {
	const size_t used = strlen(log);
	(void)snprintf(log + used, size - used, "%s%s", used > 0 ? " " : "", text);
}

static void event(const char* text) {
	char line[96];
	(void)snprintf(line, sizeof(line), "%s@%llu", text,
				   (unsigned long long)now_ms);
	add_text(events, sizeof(events), line);
}

static bool key(int code, bool down) {
	char text[32];
	(void)snprintf(text, sizeof(text), "%s%d", down ? "+" : "-", code);
	if (open) {
		event(text);
	}
	return open;
}

static bool mouse(int dx, int dy, int wheel, unsigned buttons) {
	char text[64];
	(void)snprintf(text, sizeof(text), "m%d,%d,%d,%u", dx, dy, wheel, buttons);
	if (open) {
		event(text);
		moved_x += dx;
		moved_y += dy;
		pieces++;
	}
	return open;
}

static InputResult point(int x, int y) {
	char text[32];
	if (!absolute) {
		return INPUT_RELATIVE_ONLY;
	}
	if (x >= 640 || y >= 480) {
		return INPUT_OUTSIDE;
	}
	(void)snprintf(text, sizeof(text), "p%d,%d", x, y);
	if (open) {
		event(text);
		pieces++;
	}
	return open ? INPUT_TAKEN : INPUT_LATER;
}

static const InputPort port = {.key = key, .mouse = mouse, .point = point};

static void expect(int line, const char* found, const char* wanted) {
	if (strcmp(found, wanted) != 0) {
		(void)printf("line %d\n  wanted %s\n  found  %s\n", line, wanted,
					 found);
		exit(1);
	}
}

static void check(int line, bool holds) {
	if (!holds) {
		(void)printf("line %d does not hold\n", line);
		exit(1);
	}
}

#define EXPECT(found, wanted) expect(__LINE__, found, wanted)
#define CHECK(condition) check(__LINE__, condition)

static void begin(void) {
	memset(&queue, 0, sizeof(queue));
	queue.messages = messages;
	now_ms = 0;
	open = absolute = true;
	moved_x = moved_y = pieces = 0;
	events[0] = answers[0] = '\0';
}

static void answer(uint64_t id, const char* error) {
	char line[160];
	(void)snprintf(line, sizeof(line), "%llu:%s", (unsigned long long)id,
				   error != NULL ? error : "done");
	add_text(answers, sizeof(answers), line);
}

static void send(const char* text) {
	InputMessage* message = input_queue_draft(&queue);
	switch (input_message_read(message, text, strlen(text))) {
		case INPUT_REQUEST_INVALID:
			answer(message->id, message->error);
			break;
		case INPUT_REQUEST_CANCEL:
			input_queue_cancel(&queue);
			break;
		case INPUT_REQUEST_STEPS:
			if (!input_queue_add(&queue)) {
				answer(message->id, "full");
			}
			break;
	}
}

static void collect(void) {
	const InputMessage* message = NULL;
	while ((message = input_queue_answer(&queue)) != NULL) {
		answer(message->id, message->error);
	}
}

static void run_until(uint64_t end_ms) {
	for (; now_ms <= end_ms; now_ms++) {
		input_queue_run(&queue, &port, now_ms * 1000);
		collect();
	}
}

static void order(void) {
	begin();
	send("{\"id\":1,\"do\":[{\"press\":[29,46]},{\"wheel\":-1}]}");
	send(" { \"do\" : [ {\"down\":[106]} ] , \"id\" : 9007199254740991 } ");
	send("{\"id\":3,\"do\":[{\"up\":[106]},{\"up\":[106]}]}");
	run_until(0);
	EXPECT(events, "+29@0 +46@0 -46@0 -29@0 m0,0,-1,0@0 +106@0 -106@0");
	EXPECT(answers, "1:done 9007199254740991:done 3:done");
}

static void timing(void) {
	begin();
	send(
		"{\"id\":1,\"do\":[{\"press\":[29,46],\"hold\":50,\"repeat\":2,"
		"\"interval\":100}]}");
	run_until(199);
	EXPECT(answers, "");
	run_until(300);
	EXPECT(events, "+29@0 +46@0 -46@50 -29@50 +29@150 +46@150 -46@200 -29@200");
	EXPECT(answers, "1:done");
	begin();
	send(
		"{\"id\":2,\"do\":[{\"button\":1,\"hold\":5,\"repeat\":2,"
		"\"interval\":120},{\"button\":2,\"state\":\"down\"}]}");
	run_until(300);
	EXPECT(events,
		   "m0,0,0,1@0 m0,0,0,0@5 m0,0,0,1@125 m0,0,0,0@130 m0,0,0,2@130");
	send(
		"{\"id\":3,\"do\":[{\"button\":7,\"state\":\"up\"},"
		"{\"button\":7,\"state\":\"up\"}]}");
	run_until(301);
	CHECK(strstr(events, "m0,0,0,2@130 m0,0,0,0@301") != NULL);
	CHECK(pieces == 6);
}

static void held_key(void) {
	begin();
	send("{\"id\":1,\"do\":[{\"down\":[42]},{\"press\":[42]},{\"up\":[42]}]}");
	run_until(0);
	EXPECT(events, "+42@0 +42@0 -42@0");
	EXPECT(answers, "1:done");
}

static void movement(void) {
	begin();
	send("{\"id\":1,\"do\":[{\"move\":[-32768,101],\"over\":300}]}");
	run_until(299);
	CHECK(pieces > 100 && moved_x > -32768 && moved_y < 101);
	EXPECT(answers, "");
	run_until(300);
	CHECK(moved_x == -32768 && moved_y == 101);
	EXPECT(answers, "1:done");
	begin();
	send("{\"id\":1,\"do\":[{\"move\":[32767,-7],\"over\":60000}]}");
	for (; now_ms < 70000; now_ms += 1) {
		open = now_ms % 7 == 0;
		input_queue_run(&queue, &port, now_ms * 1000);
	}
	collect();
	CHECK(moved_x == 32767 && moved_y == -7);
	EXPECT(answers, "1:done");
}

static void points(void) {
	begin();
	send(
		"{\"id\":1,\"do\":[{\"to\":[10,20],\"over\":3},"
		"{\"to\":[13,20],\"over\":3},{\"to\":[13,20]}]}");
	run_until(6);
	EXPECT(events, "p10,20@0 p10,20@3 p11,20@4 p12,20@5 p13,20@6 p13,20@6");
	EXPECT(answers, "1:done");
	begin();
	send("{\"id\":1,\"do\":[{\"to\":[640,0]},{\"press\":[1]}]}");
	send("{\"id\":2,\"do\":[{\"press\":[2]}]}");
	run_until(0);
	absolute = false;
	send("{\"id\":3,\"do\":[{\"to\":[1,1]}]}");
	run_until(1);
	EXPECT(events, "+2@0 -2@0");
	EXPECT(answers,
		   "1:The point is outside the Guest picture. 2:done "
		   "3:The Guest mouse takes relative movement only.");
}

static void cancel(void) {
	begin();
	send("{\"id\":1,\"do\":[{\"down\":[42]}]}");
	send("{\"id\":2,\"do\":[{\"button\":1,\"hold\":1000}]}");
	send("{\"id\":3,\"do\":[{\"press\":[30]}]}");
	run_until(5);
	send("{\"cancel\":true}");
	send("{\"cancel\":true}");
	send("{\"id\":4,\"do\":[{\"press\":[31]}]}");
	open = false;
	run_until(7);
	EXPECT(answers, "1:done");
	open = true;
	run_until(8);
	EXPECT(events, "+42@0 m0,0,0,1@0 m0,0,0,0@8 -42@8 +31@8 -31@8");
	EXPECT(answers, "1:done 2:Cancelled. 3:Cancelled. 4:done");
	send("{\"id\":5,\"do\":[{\"down\":[42]}]}");
	run_until(9);
	send("{\"cancel\":true}");
	run_until(10);
	CHECK(strstr(events, "+42@9 -42@10") != NULL);
}

static void full(void) {
	char text[64];
	begin();
	for (int id = 1; id <= 9; id++) {
		(void)snprintf(text, sizeof(text),
					   "{\"id\":%d,\"do\":[{\"press\":[30],\"hold\":9}]}", id);
		send(text);
	}
	EXPECT(answers, "9:full");
	answers[0] = '\0';
	send("{\"cancel\":true}");
	send("{\"id\":10,\"do\":[{\"wheel\":1}]}");
	run_until(0);
	EXPECT(answers,
		   "1:Cancelled. 2:Cancelled. 3:Cancelled. 4:Cancelled. "
		   "5:Cancelled. 6:Cancelled. 7:Cancelled. 8:Cancelled. 10:done");
	EXPECT(events, "m0,0,1,0@0");
	begin();
	for (int round = 0; round < 100; round++) {
		send("{\"cancel\":true}");
		send("{\"id\":1,\"do\":[{\"wheel\":1}]}");
	}
	run_until(0);
	begin();
	for (int id = 1; id <= 1000; id++) {
		(void)snprintf(text, sizeof(text), "{\"id\":%d,\"do\":[{\"wheel\":1}]}",
					   id);
		send(text);
		answers[0] = '\0';
		run_until(now_ms);
		(void)snprintf(text, sizeof(text), "%d:done", id);
		EXPECT(answers, text);
	}
}

static void refused(void) {
	static const char* const MESSAGES[] = {
		"{\"id\":7,\"do\":[{\"press\":[30]},{\"press\":[0]}]}",
		"{\"id\":7,\"do\":[{\"press\":[256]}]}",
		"{\"id\":7,\"do\":[{\"press\":[1.5]}]}",
		"{\"id\":7,\"do\":[{\"press\":[1e2]}]}",
		"{\"id\":7,\"do\":[{\"press\":[]}]}",
		"{\"id\":7,\"do\":[{\"press\":[1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1]}]}",
		"{\"id\":7,\"do\":[{\"press\":30}]}",
		"{\"id\":7,\"do\":[{\"press\":[30],\"hold\":60001}]}",
		"{\"id\":7,\"do\":[{\"press\":[30],\"hold\":-1}]}",
		"{\"id\":7,\"do\":[{\"press\":[30],\"hold\":\"5\"}]}",
		"{\"id\":7,\"do\":[{\"press\":[30],\"repeat\":0}]}",
		"{\"id\":7,\"do\":[{\"press\":[30],\"repeat\":1001}]}",
		"{\"id\":7,\"do\":[{\"press\":[30],\"over\":1}]}",
		"{\"id\":7,\"do\":[{\"press\":[30],\"more\":{\"a\":[[],{},1]}}]}",
		"{\"id\":7,\"do\":[{\"press\":[30],\"wheel\":1}]}",
		"{\"id\":7,\"do\":[{\"down\":[30],\"hold\":1}]}",
		"{\"id\":7,\"do\":[{\"button\":0}]}",
		"{\"id\":7,\"do\":[{\"button\":8}]}",
		"{\"id\":7,\"do\":[{\"button\":1,\"state\":\"left\"}]}",
		"{\"id\":7,\"do\":[{\"button\":1,\"state\":\"up\",\"hold\":1}]}",
		"{\"id\":7,\"do\":[{\"state\":\"up\"}]}",
		"{\"id\":7,\"do\":[{\"move\":[1]}]}",
		"{\"id\":7,\"do\":[{\"move\":[1,2,3]}]}",
		"{\"id\":7,\"do\":[{\"move\":[32768,0]}]}",
		"{\"id\":7,\"do\":[{\"to\":[-1,0]}]}",
		"{\"id\":7,\"do\":[{\"wheel\":null}]}",
		"{\"id\":7,\"do\":[{}]}",
		"{\"id\":7,\"do\":[1]}",
		"{\"id\":7,\"do\":[]}",
		"{\"id\":7,\"do\":{}}",
		"{\"id\":7}",
		"{\"id\":7,\"do\":[{\"wheel\":1}],\"more\":true}",
		"{\"id\":7,\"do\":[{\"wheel\":1}],\"cancel\":true}",
		"{\"do\":[{\"press\":[0]}],\"id\":7}",
		"{\"id\":7,\"do\":[{\"wheel\":1}]",
		"{\"id\":7,\"do\":[{\"wheel\":1},]}",
		"{\"id\":7,\"do\":[{\"wheel\":1}]} x"};
	static const char* const NAMELESS[] = {
		"",
		"[]",
		"{}",
		"x",
		"{\"id\":",
		"{\"id\"",
		"{\"id\":0,\"do\":[{\"wheel\":1}]}",
		"{\"id\":-1,\"do\":[{\"wheel\":1}]}",
		"{\"id\":\"7\",\"do\":[{\"wheel\":1}]}",
		"{\"id\":99999999999999999999999,\"do\":[]}",
		"{\"do\":[{\"wheel\":1}]}",
		"{\"cancel\":false}",
		"{\"a\":[[[[[[[[[[[[1]]]]]]]]]]]]}"};
	for (size_t i = 0; i < sizeof(MESSAGES) / sizeof(MESSAGES[0]); i++) {
		begin();
		send(MESSAGES[i]);
		run_until(100);
		EXPECT(events, "");
		if (strncmp(answers, "7:", 2) != 0 || strstr(answers, "done") != NULL) {
			(void)printf("%s\n  %s\n", MESSAGES[i], answers);
			exit(1);
		}
	}
	for (size_t i = 0; i < sizeof(NAMELESS) / sizeof(NAMELESS[0]); i++) {
		begin();
		send(NAMELESS[i]);
		run_until(0);
		EXPECT(events, "");
		if (strncmp(answers, "0:", 2) != 0) {
			(void)printf("%s\n  %s\n", NAMELESS[i], answers);
			exit(1);
		}
	}
	char text[2048] = "{\"id\":7,\"do\":[{\"wheel\":1}";
	begin();
	for (int step = 1; step < INPUT_STEPS; step++) {
		(void)strcat(text, ",{\"wheel\":1}");
	}
	const size_t length = strlen(text);
	(void)strcat(text, "]}");
	send(text);
	run_until(0);
	EXPECT(answers, "7:done");
	CHECK(pieces == INPUT_STEPS);
	(void)strcpy(text + length, ",{\"wheel\":1}]}");
	send(text);
	run_until(0);
	EXPECT(answers, "7:done 7:do lists 1 to 64 steps.");
	CHECK(pieces == INPUT_STEPS);
}

static void disconnect(void) {
	begin();
	send(
		"{\"id\":1,\"do\":[{\"down\":[29,42]},"
		"{\"button\":5,\"state\":\"down\"},{\"press\":[30],\"hold\":99}]}");
	send("{\"id\":2,\"do\":[{\"press\":[31]}]}");
	run_until(3);
	input_queue_close(&queue);
	send("{\"id\":1,\"do\":[{\"press\":[32]}]}");
	run_until(4);
	EXPECT(events,
		   "+29@0 +42@0 m0,0,0,5@0 +30@0 m0,0,0,0@4 -29@4 -30@4 -42@4 "
		   "+32@4 -32@4");
	EXPECT(answers, "1:done");
}

static void stopped(void) {
	begin();
	send("{\"id\":1,\"do\":[{\"press\":[30],\"hold\":1000}]}");
	send("{\"id\":2,\"do\":[{\"press\":[31]}]}");
	run_until(3);
	input_queue_stop(&queue, "The Guest does not run.");
	run_until(4);
	EXPECT(events, "+30@0 -30@4");
	EXPECT(answers, "1:The Guest does not run. 2:The Guest does not run.");
	send("{\"id\":3,\"do\":[{\"press\":[32]}]}");
	run_until(5);
	CHECK(strstr(answers, "3:done") != NULL);
}

int main(void) {
	order();
	timing();
	held_key();
	movement();
	points();
	cancel();
	full();
	refused();
	disconnect();
	stopped();
	(void)printf("input queue passed\n");
	return 0;
}
