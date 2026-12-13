#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "session.h"
#include "store.h"

#define CHECK(condition)                                            \
	do {                                                            \
		if (!(condition)) {                                         \
			fprintf(stderr, "Line %d: %s\n", __LINE__, #condition); \
			exit(EXIT_FAILURE);                                     \
		}                                                           \
	} while (0)

static unsigned loads;

unsigned store_next(void) { return 3; }

int store_load(unsigned number, Chat* chat) {
	loads++;
	chat_clear(chat);
	CHECK(number == 1 || number == 2);
	CHECK(!chat_add(chat, ROLE_USER, number == 1 ? "A" : "B", 1));
	return chat_add(chat, ROLE_ASSISTANT, "ok", 2);
}

void store_list(void (*visit)(unsigned, const Chat*), Chat* scratch) {
	CHECK(!store_load(1, scratch));
	visit(1, scratch);
}

static void listed(unsigned number, const Chat* chat) {
	CHECK(number == 1 && chat->count == 2);
}

static void switch_chat(int return_to_sender, int success) {
	char draft[MESSAGE_MAX + 1];
	int created;
	CHECK(!session_open(1));
	const Conversation* sender = session_current();
	CHECK(!session_begin("one\ntwo", 7));
	CHECK(session_busy());
	CHECK(!session_open(2));
	const Conversation* other = session_current();
	CHECK(other != sender && other->chat.count == 2);
	CHECK(session_begin("busy", 4) != 0);
	unsigned before = loads;
	if (return_to_sender) {
		CHECK(!session_open(1));
		CHECK(session_current() == sender && sender->chat.count == 3);
	}
	if (success) {
		CHECK(session_complete("reply", 5, &created) == sender);
		CHECK(!created && sender->chat.count == 4);
		CHECK(!strcmp(chat_text(&sender->chat, 2), "one\ntwo"));
		CHECK(!strcmp(chat_text(&sender->chat, 3), "reply"));
	} else {
		CHECK(session_cancel(draft) == return_to_sender);
		CHECK(!strcmp(draft, "one\ntwo") && sender->chat.count == 2);
	}
	CHECK(!session_busy() && loads == before);
	CHECK(session_current() == (return_to_sender ? sender : other));
	CHECK(other->chat.count == 2 && !strcmp(chat_text(&other->chat, 0), "B"));
}

int main(void) {
	int created;
	session_init(listed);
	switch_chat(0, 1);
	switch_chat(1, 1);
	switch_chat(0, 0);
	switch_chat(1, 0);
	CHECK(!session_open(0));
	const Conversation* sender = session_current();
	CHECK(!session_begin("new", 3));
	CHECK(!session_open(0));
	CHECK(session_complete("reply", 5, &created) == sender);
	CHECK(created && sender->number == 3 && sender->chat.count == 2);
	CHECK(!session_current()->number && !session_current()->chat.count);
	puts("claude-session-test passed");
	return EXIT_SUCCESS;
}
