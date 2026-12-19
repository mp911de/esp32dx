#include "claude.h"

#include <string.h>
#include <windows.h>

#include "chat.h"
#include "gateway.h"
#include "session.h"
#include "store.h"
#include "talk.h"

enum {
	TITLE_MAX = 48,
	SIDE_WIDTH = 168,
	GAP = 6,
	BUTTON_HEIGHT = 24,
	ENTRY_HEIGHT = 44,
	SEND_WIDTH = 78,
	SEND_HEIGHT = 26,
	STATUS_HEIGHT = 20
};

#define GRAY RGB(128, 128, 128)

static HINSTANCE instance;
static HWND frame, new_button, list, talk, entry, send_button, last_focus;
static FARPROC entry_default, entry_hook;
static int entry_empty = 1;
static char status_text[ERROR_MAX + 40];
static char model[MODEL_MAX];
static char typed[MESSAGE_MAX + 2];

static void set_status(const char* text) {
	RECT area;
	lstrcpy(status_text, text);
	GetClientRect(frame, &area);
	area.top = area.bottom - STATUS_HEIGHT;
	InvalidateRect(frame, &area, TRUE);
}

static void chat_title(const Chat* source, char* title) {
	unsigned length = 0;
	if (source->count == 0) {
		lstrcpy(title, "(unlesbar)");
		return;
	}
	while (length < source->message[0].length && length < TITLE_MAX &&
		   chat_text(source, 0)[length] != '\n') {
		title[length] = chat_text(source, 0)[length];
		length++;
	}
	title[length] = '\0';
}

static void show_title(void) {
	char title[TITLE_MAX + 16];
	char name[TITLE_MAX + 1];
	if (!session_current()->number) {
		SetWindowText(frame, "Claude");
		return;
	}
	chat_title(&session_current()->chat, name);
	wsprintf(title, "Claude - %s", (LPSTR)name);
	SetWindowText(frame, title);
}

static int list_insert(unsigned number, const Chat* source, int index) {
	char title[TITLE_MAX + 1];
	chat_title(source, title);
	index =
		(int)SendMessage(list, LB_INSERTSTRING, index, (LPARAM)(LPSTR)title);
	if (index < 0) {
		return 0;
	}
	if (SendMessage(list, LB_SETITEMDATA, index, number) == LB_ERR) {
		SendMessage(list, LB_DELETESTRING, index, 0);
		return 0;
	}
	return 1;
}

static void list_append(unsigned number, const Chat* source) {
	list_insert(number, source, -1);
}

LRESULT CALLBACK __export entry_proc(HWND window, UINT message, WPARAM w,
									 LPARAM l) {
	if (message == WM_CHAR && w == '\r' && GetKeyState(VK_SHIFT) >= 0) {
		PostMessage(frame, WM_COMMAND, ID_SEND, 0);
		return 0;
	}
	if (message == WM_PAINT && GetWindowTextLength(window) == 0) {
		LRESULT result = CallWindowProc(entry_default, window, message, w, l);
		const char* hint = session_current()->number
							   ? "Antworten"
							   : "Wie kann ich dir heute helfen?";
		RECT area;
		HDC dc = GetDC(window);
		SendMessage(window, EM_GETRECT, 0, (LPARAM)(LPRECT)&area);
		HideCaret(window);
		SetBkMode(dc, TRANSPARENT);
		SetTextColor(dc, GRAY);
		TextOut(dc, area.left, area.top, hint, lstrlen(hint));
		ShowCaret(window);
		ReleaseDC(window, dc);
		return result;
	}
	return CallWindowProc(entry_default, window, message, w, l);
}

static char FAR* clipboard_buffer(HGLOBAL* memory, DWORD size) {
	char FAR* out;
	*memory = GlobalAlloc(GMEM_MOVEABLE | GMEM_DDESHARE, size);
	if (!*memory) {
		return NULL;
	}
	out = GlobalLock(*memory);
	if (!out) {
		GlobalFree(*memory);
	}
	return out;
}

static int clipboard_publish(HGLOBAL memory) {
	int copied = 0;
	GlobalUnlock(memory);
	if (OpenClipboard(frame)) {
		copied = EmptyClipboard() && SetClipboardData(CF_TEXT, memory);
		CloseClipboard();
	}
	if (!copied) {
		GlobalFree(memory);
	}
	return copied;
}

static void restore_pending(void) {
	static char text[2 * MESSAGE_MAX + 3];
	unsigned length = 0;
	unsigned i;
	int visible = session_cancel(typed);
	unsigned existing = GetWindowTextLength(entry);
	if (visible) {
		talk_show(&session_current()->chat);
	}
	for (i = 0; typed[i]; i++) {
		if (typed[i] == '\n') {
			text[length++] = '\r';
		}
		text[length++] = typed[i];
	}
	if (!visible || length + (existing ? existing + 2 : 0) > MESSAGE_MAX) {
		const char* question =
			"Entwurf in die Zwischenablage kopieren?\n"
			"Nein verwirft den Entwurf.";
		text[length] = '\0';
		while (MessageBox(frame, question, "Claude",
						  MB_YESNO | MB_ICONQUESTION) == IDYES) {
			HGLOBAL memory;
			char FAR* out = clipboard_buffer(&memory, length + 1);
			if (out) {
				lstrcpy(out, text);
				if (clipboard_publish(memory)) {
					break;
				}
			}
			question =
				"Kopieren fehlgeschlagen. Noch einmal versuchen?\n"
				"Nein verwirft den Entwurf.";
		}
		return;
	}
	if (existing) {
		text[length++] = '\r';
		text[length++] = '\n';
	}
	text[length] = '\0';
	SendMessage(entry, EM_SETSEL, 0, MAKELONG(0, 0));
	SendMessage(entry, EM_REPLACESEL, 0, (LPARAM)(LPSTR)text);
}

static void reply_store(const Reply* reply) {
	int created;
	int result;
	Conversation* done =
		session_complete(reply->content, reply->length, &created);
	if (!done) {
		restore_pending();
		set_status(created ? "Keine freie Chatnummer."
						   : "Die Antwort passt nicht mehr in diesen Chat.");
		return;
	}
	while ((result = store_save(done->number, &done->chat, created)) != 0) {
		if (result == -2 ||
			MessageBox(frame,
					   "Speichern fehlgeschlagen. Abbrechen verwirft "
					   "die Antwort und stellt die Eingabe wieder her.",
					   "Claude",
					   MB_RETRYCANCEL | MB_ICONEXCLAMATION) != IDRETRY) {
			session_unsaved(done, created);
			restore_pending();
			set_status(result == -2 ? "Alter Chat als .BAK gesichert."
									: "Chat nicht gespeichert.");
			return;
		}
		if (created) {
			done->number = store_next();
		}
	}
	set_status("Bereit");
	if (created) {
		int listed = list_insert(done->number, &done->chat, 0);
		if (!listed) {
			set_status("Chat gespeichert, aber nicht aufgelistet.");
		}
		if (done == session_current()) {
			SendMessage(list, LB_SETCURSEL, listed ? 0 : (WPARAM)-1, 0);
			show_title();
		}
	}
	if (reply->model[0]) {
		lstrcpy(model, reply->model);
		store_model(model);
	}
	if (done == session_current()) {
		talk_show(&done->chat);
		InvalidateRect(entry, NULL, TRUE);
	}
	MessageBeep(0);
}

static void gateway_update(GatewayEvent event, const char* text,
						   const Reply* reply) {
	char sentence[80];
	if (event == GATEWAY_PROGRESS) {
		set_status(text);
		return;
	}
	EnableWindow(send_button, TRUE);
	EnableMenuItem(GetMenu(frame), ID_SEND, MF_ENABLED);
	if (event == GATEWAY_FAILURE) {
		restore_pending();
		set_status(text);
		return;
	}
	if (reply->kind != REPLY_OK) {
		restore_pending();
	}
	switch (reply->kind) {
		case REPLY_OK:
			reply_store(reply);
			break;
		case REPLY_ERROR:
			if (reply->error[0]) {
				set_status(reply->error);
			} else {
				wsprintf(sentence, "Das Gateway meldet Fehler %u.",
						 reply->status);
				set_status(sentence);
			}
			break;
		case REPLY_INCOMPLETE:
			set_status("Die Antwort kam unvollst\xe4ndig an.");
			break;
		default:
			set_status("Die Antwort des Gateways ist unlesbar.");
			break;
	}
}

static void show_chat(unsigned number) {
	if (session_open(number)) {
		SendMessage(list, LB_SETCURSEL, (WPARAM)-1, 0);
		set_status("Dieser Chat ist unlesbar.");
	} else if (!session_busy()) {
		set_status("Bereit");
	}
	if (number == 0) {
		SendMessage(list, LB_SETCURSEL, (WPARAM)-1, 0);
	}
	show_title();
	talk_show(&session_current()->chat);
	InvalidateRect(entry, NULL, TRUE);
}

static void send_typed(void) {
	unsigned length = 0;
	unsigned start = 0;
	int count = GetWindowText(entry, typed, sizeof typed);
	int i;
	if (session_busy()) {
		MessageBeep(0);
		return;
	}
	for (i = 0; i < count; i++) {
		if (typed[i] != '\r') {
			typed[length++] = typed[i];
		}
	}
	while (start < length && (typed[start] == ' ' || typed[start] == '\n')) {
		start++;
	}
	while (length > start &&
		   (typed[length - 1] == ' ' || typed[length - 1] == '\n')) {
		length--;
	}
	if (length == start) {
		MessageBeep(0);
		return;
	}
	if (session_begin(typed + start, length - start)) {
		set_status(
			"Dieser Chat ist voll. Bitte mit + Neu einen neuen beginnen.");
		return;
	}
	SetWindowText(entry, "");
	talk_show(&session_current()->chat);
	EnableWindow(send_button, FALSE);
	EnableMenuItem(GetMenu(frame), ID_SEND, MF_GRAYED);
	gateway_start(frame, &session_current()->chat, gateway_update);
}

static const char* speaker(Role role) {
	return role == ROLE_USER ? "Du:\r\n" : "Claude:\r\n";
}

static void copy_chat(void) {
	const Chat* chat = &session_current()->chat;
	long size = 1;
	unsigned i;
	HGLOBAL memory;
	char FAR* out;
	for (i = 0; i < chat->count; i++) {
		const Message* message = &chat->message[i];
		const char* text = chat_text(chat, i);
		unsigned k;
		size += lstrlen(speaker(message->role)) + 4L + message->length;
		for (k = 0; k < message->length; k++) {
			size += text[k] == '\n';
		}
	}
	if (chat->count == 0 || size > 65000L) {
		set_status(chat->count ? "Der Chat ist zu lang zum Kopieren."
							   : "Der Chat ist leer.");
		return;
	}
	out = clipboard_buffer(&memory, (DWORD)size);
	if (!out) {
		set_status("Zu wenig Speicher zum Kopieren.");
		return;
	}
	for (i = 0; i < chat->count; i++) {
		const char* text = chat_text(chat, i);
		unsigned k;
		lstrcpy(out, speaker(chat->message[i].role));
		out += lstrlen(out);
		for (k = 0; k < chat->message[i].length; k++) {
			if (text[k] == '\n') {
				*out++ = '\r';
			}
			*out++ = text[k];
		}
		lstrcpy(out, "\r\n\r\n");
		out += 4;
	}
	*out = '\0';
	set_status(clipboard_publish(memory) ? "Chat kopiert."
										 : "Kopieren fehlgeschlagen.");
}

static void focus_next(HWND from, int backwards) {
	HWND order[5];
	int count = sizeof order / sizeof order[0];
	int at = 0;
	int step;
	order[0] = new_button;
	order[1] = list;
	order[2] = talk;
	order[3] = entry;
	order[4] = send_button;
	while (at < count && order[at] != from) {
		at++;
	}
	for (step = 1; step <= count; step++) {
		HWND next = order[(at + (backwards ? count - step : step)) % count];
		if (IsWindowEnabled(next)) {
			SetFocus(next);
			return;
		}
	}
}

static void layout(int width, int height) {
	int bottom = height - STATUS_HEIGHT - GAP;
	int left = SIDE_WIDTH + GAP;
	int entry_top = bottom - ENTRY_HEIGHT;
	MoveWindow(new_button, GAP, GAP, SIDE_WIDTH - 2 * GAP, BUTTON_HEIGHT, TRUE);
	MoveWindow(list, GAP, GAP + BUTTON_HEIGHT + 24, SIDE_WIDTH - 2 * GAP,
			   bottom - GAP - BUTTON_HEIGHT - 24, TRUE);
	MoveWindow(talk, left, GAP, width - left - GAP, entry_top - 2 * GAP, TRUE);
	MoveWindow(entry, left, entry_top, width - left - 2 * GAP - SEND_WIDTH,
			   ENTRY_HEIGHT, TRUE);
	MoveWindow(send_button, width - GAP - SEND_WIDTH, entry_top, SEND_WIDTH,
			   SEND_HEIGHT, TRUE);
}

static void sunken(HDC dc, const RECT* box) {
	HPEN pen = SelectObject(dc, CreatePen(PS_SOLID, 1, GRAY));
	MoveTo(dc, box->left, box->bottom - 1);
	LineTo(dc, box->left, box->top);
	LineTo(dc, box->right, box->top);
	DeleteObject(SelectObject(dc, GetStockObject(WHITE_PEN)));
	MoveTo(dc, box->right - 1, box->top + 1);
	LineTo(dc, box->right - 1, box->bottom - 1);
	LineTo(dc, box->left, box->bottom - 1);
	SelectObject(dc, pen);
}

static void status_pane(HDC dc, int left, int right, int bottom,
						const char* text) {
	RECT pane;
	SetRect(&pane, left, bottom - STATUS_HEIGHT + 3, right, bottom - 2);
	sunken(dc, &pane);
	InflateRect(&pane, -6, 0);
	DrawText(dc, text, -1, &pane,
			 DT_LEFT | DT_SINGLELINE | DT_VCENTER | DT_NOPREFIX);
}

static void paint_frame(HWND window) {
	PAINTSTRUCT paint;
	RECT area;
	RECT pane;
	HDC dc = BeginPaint(window, &paint);
	const char* shown_model = model[0] ? model : "-";
	int model_width;
	GetClientRect(window, &area);
	SetBkMode(dc, TRANSPARENT);
	SetRect(&pane, GAP, GAP + BUTTON_HEIGHT + 4, SIDE_WIDTH - GAP,
			GAP + BUTTON_HEIGHT + 24);
	DrawText(dc, "&Letzte Chats", -1, &pane, DT_LEFT | DT_SINGLELINE);
	SelectObject(dc, CreatePen(PS_SOLID, 1, GRAY));
	MoveTo(dc, SIDE_WIDTH - 1, 0);
	LineTo(dc, SIDE_WIDTH - 1, area.bottom - STATUS_HEIGHT);
	DeleteObject(SelectObject(dc, GetStockObject(BLACK_PEN)));
	MoveTo(dc, 0, area.bottom - STATUS_HEIGHT);
	LineTo(dc, area.right, area.bottom - STATUS_HEIGHT);
	model_width =
		LOWORD(GetTextExtent(dc, shown_model, lstrlen(shown_model))) + 14;
	if (model_width < 100) {
		model_width = 100;
	}
	if (model_width > area.right / 2) {
		model_width = area.right / 2;
	}
	status_pane(dc, area.right - GAP - model_width, area.right - GAP,
				area.bottom, shown_model);
	status_pane(dc, GAP, area.right - 2 * GAP - model_width, area.bottom,
				status_text);
	EndPaint(window, &paint);
}

static HWND child(const char* kind, const char* text, DWORD style, int id) {
	return CreateWindow(kind, text, WS_CHILD | WS_VISIBLE | WS_TABSTOP | style,
						0, 0, 0, 0, frame, (HMENU)id, instance, NULL);
}

static void create_children(void) {
	new_button = child("BUTTON", "+ &Neu", BS_PUSHBUTTON, ID_NEW);
	list = child("LISTBOX", "",
				 WS_BORDER | WS_VSCROLL | LBS_NOTIFY | LBS_NOINTEGRALHEIGHT |
					 LBS_DISABLENOSCROLL,
				 ID_LIST);
	talk = child("ClaudeTalk", "", WS_BORDER | WS_VSCROLL, ID_TALK);
	entry =
		child("EDIT", "", WS_BORDER | ES_MULTILINE | ES_AUTOVSCROLL, ID_ENTRY);
	send_button = child("BUTTON", "&Senden", BS_DEFPUSHBUTTON, ID_SEND);
	SendMessage(entry, EM_LIMITTEXT, MESSAGE_MAX, 0);
	entry_hook = MakeProcInstance((FARPROC)entry_proc, instance);
	entry_default =
		(FARPROC)SetWindowLong(entry, GWL_WNDPROC, (LONG)entry_hook);
}

static void command(WPARAM id, LPARAM l) {
	switch (id) {
		case ID_NEW:
			show_chat(0);
			SetFocus(entry);
			break;
		case ID_SEND:
			send_typed();
			break;
		case ID_FOCUS_LIST:
			SetFocus(list);
			break;
		case ID_LIST:
			if (HIWORD(l) == LBN_SELCHANGE) {
				int index = (int)SendMessage(list, LB_GETCURSEL, 0, 0);
				if (index != LB_ERR) {
					show_chat(
						(unsigned)SendMessage(list, LB_GETITEMDATA, index, 0));
				}
			}
			break;
		case ID_ENTRY:
			if (HIWORD(l) == EN_MAXTEXT) {
				char sentence[64];
				wsprintf(sentence,
						 "Eine Nachricht hat h\xf6"
						 "chstens %d Zeichen.",
						 MESSAGE_MAX);
				set_status(sentence);
			} else if (HIWORD(l) == EN_CHANGE &&
					   (GetWindowTextLength(entry) == 0) != entry_empty) {
				entry_empty = !entry_empty;
				InvalidateRect(entry, NULL, TRUE);
			}
			break;
		case ID_CUT:
			SendMessage(entry, WM_CUT, 0, 0);
			break;
		case ID_COPY:
			SendMessage(entry, WM_COPY, 0, 0);
			break;
		case ID_PASTE:
			SendMessage(entry, WM_PASTE, 0, 0);
			break;
		case ID_COPY_CHAT:
			copy_chat();
			break;
		case ID_ABOUT:
			MessageBox(
				frame,
				"Claude f\xfcr Windows 3.11\n\n"
				"Eingabe sendet, Umschalt+Eingabe beginnt eine neue Zeile.\n"
				"Host und Port des Gateways stehen in CLAUDE.INI.",
				"Info \xfc"
				"ber Claude",
				MB_OK | MB_ICONINFORMATION);
			break;
		case ID_EXIT:
			DestroyWindow(frame);
			break;
	}
}

LRESULT CALLBACK __export frame_proc(HWND window, UINT message, WPARAM w,
									 LPARAM l) {
	switch (message) {
		case WM_CREATE:
			frame = window;
			create_children();
			session_init(list_append);
			show_chat(0);
			return 0;
		case WM_SIZE:
			layout(LOWORD(l), HIWORD(l));
			InvalidateRect(window, NULL, TRUE);
			return 0;
		case WM_GETMINMAXINFO:
			((MINMAXINFO FAR*)l)->ptMinTrackSize.x = 420;
			((MINMAXINFO FAR*)l)->ptMinTrackSize.y = 300;
			return 0;
		case WM_PAINT:
			paint_frame(window);
			return 0;
		case WM_ACTIVATE:
			if (w == WA_INACTIVE && IsChild(window, GetFocus())) {
				last_focus = GetFocus();
			}
			break;
		case WM_SETFOCUS:
			SetFocus(last_focus ? last_focus : entry);
			return 0;
		case WM_COMMAND:
			command(w, l);
			return 0;
		case WM_SOCKET:
			gateway_event(w, l);
			return 0;
		case WM_TIMER:
			if (w == TIMER_NET) {
				gateway_tick();
			}
			return 0;
		case WM_DESTROY:
			gateway_close();
			PostQuitMessage(0);
			return 0;
	}
	return DefWindowProc(window, message, w, l);
}

int PASCAL WinMain(HINSTANCE current, HINSTANCE previous, LPSTR line,
				   int show) {
	WNDCLASS kind;
	HACCEL keys;
	MSG message;
	(void)line;
	instance = current;
	if (previous) {
		return 0;
	}
	if (store_init((unsigned)current, model)) {
		MessageBox(0, "Ung\xfcltiger Programmpfad.", "Claude",
				   MB_OK | MB_ICONSTOP);
		return 1;
	}
	memset(&kind, 0, sizeof kind);
	kind.lpfnWndProc = frame_proc;
	kind.hInstance = current;
	kind.hIcon = LoadIcon(current, "ClaudeIcon");
	kind.hCursor = LoadCursor(0, IDC_ARROW);
	kind.hbrBackground = (HBRUSH)(COLOR_BTNFACE + 1);
	kind.lpszMenuName = "ClaudeMenu";
	kind.lpszClassName = "ClaudeFrame";
	RegisterClass(&kind);
	talk_register(current);
	keys = LoadAccelerators(current, "ClaudeKeys");
	CreateWindow("ClaudeFrame", "Claude", WS_OVERLAPPEDWINDOW, 14, 12, 612, 452,
				 0, 0, current, NULL);
	ShowWindow(frame, show);
	UpdateWindow(frame);
	SetFocus(entry);
	while (GetMessage(&message, 0, 0, 0)) {
		if (TranslateAccelerator(frame, keys, &message)) {
			continue;
		}
		if (message.message == WM_KEYDOWN && message.wParam == VK_TAB &&
			IsChild(frame, message.hwnd)) {
			focus_next(message.hwnd, GetKeyState(VK_SHIFT) < 0);
			continue;
		}
		TranslateMessage(&message);
		DispatchMessage(&message);
	}
	return (int)message.wParam;
}
