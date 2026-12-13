#include "session.h"

#include <string.h>

#include "store.h"

static Conversation first;
static Conversation second;
static Conversation* current = &first;
static Conversation* pending;

void session_init(void (*visit)(unsigned, const Chat*)) {
	store_list(visit, &second.chat);
}

const Conversation* session_current(void) { return current; }

int session_open(unsigned number) {
	if (pending && number && pending->number == number) {
		current = pending;
		return 0;
	}
	current = pending == &first ? &second : &first;
	current->number = number;
	if (!number) {
		chat_clear(&current->chat);
	} else if (store_load(number, &current->chat)) {
		current->number = 0;
		return -1;
	}
	return 0;
}

int session_busy(void) { return pending != NULL; }

int session_begin(const char* text, unsigned length) {
	Chat* chat = &current->chat;
	if (pending || !chat_room(chat, text, length) ||
		chat_add(chat, ROLE_USER, text, length)) {
		return -1;
	}
	pending = current;
	return 0;
}

Conversation* session_complete(const char* text, unsigned length, int* created) {
	Conversation* done = pending;
	*created = 0;
	if (!done || chat_add(&done->chat, ROLE_ASSISTANT, text, length)) {
		return NULL;
	}
	*created = !done->number;
	if (*created) {
		done->number = store_next();
		if (done->number == STORE_NO_ID) {
			chat_undo(&done->chat);
			return NULL;
		}
	}
	pending = NULL;
	return done;
}

void session_unsaved(Conversation* done, int created) {
	chat_undo(&done->chat);
	if (created) {
		done->number = 0;
	}
	pending = done;
}

int session_cancel(char* draft) {
	int visible = current == pending;
	Chat* chat = &pending->chat;
	strcpy(draft, chat_text(chat, chat->count - 1));
	chat_undo(chat);
	pending = NULL;
	return visible;
}
