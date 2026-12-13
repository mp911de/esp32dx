#include "talk.h"

enum { TALK_MARGIN = 12 };

#define GRAY RGB(128, 128, 128)
#define SILVER RGB(192, 192, 192)
#define MAROON RGB(128, 0, 0)

static const signed char star_x[16] = {100,  92,  71,  38,  0, -38, -71, -92,
									   -100, -92, -71, -38, 0, 38,  71,  92};
static const signed char star_y[16] = {0, 38,  71,  92,  100,  92,  71,  38,
									   0, -38, -71, -92, -100, -92, -71, -38};

static HFONT greeting_font;
static int scroll_top;
static HWND talk;
static const Chat* transcript;

static void draw_star(HDC dc, int x, int y, int inner, int outer) {
	POINT points[16];
	int k;
	HPEN pen = SelectObject(dc, CreatePen(PS_SOLID, 1, MAROON));
	HBRUSH brush = SelectObject(dc, CreateSolidBrush(MAROON));
	for (k = 0; k < 16; k++) {
		int radius = k & 1 ? inner : outer;
		points[k].x = x + star_x[k] * radius / 100;
		points[k].y = y + star_y[k] * radius / 100;
	}
	Polygon(dc, points, 16);
	DeleteObject(SelectObject(dc, brush));
	DeleteObject(SelectObject(dc, pen));
}

static int talk_layout(HDC dc, int width, int top, int paint) {
	int y = top + 10;
	unsigned i;
	int line = HIWORD(GetTextExtent(dc, "X", 1));
	SetBkMode(dc, TRANSPARENT);
	for (i = 0; i < transcript->count; i++) {
		const char* text = chat_text(transcript, i);
		int length = (int)transcript->message[i].length;
		RECT box;
		if (transcript->message[i].role == ROLE_USER) {
			SetRect(&box, 0, 0, width * 2 / 3 - 16, 0);
			DrawText(dc, text, length, &box,
					 DT_CALCRECT | DT_WORDBREAK | DT_NOPREFIX);
			OffsetRect(&box, width - TALK_MARGIN - box.right - 8, y + 3);
			if (paint) {
				HPEN pen = SelectObject(dc, CreatePen(PS_SOLID, 1, GRAY));
				HBRUSH brush = SelectObject(dc, CreateSolidBrush(SILVER));
				Rectangle(dc, box.left - 8, box.top - 3, box.right + 8,
						  box.bottom + 3);
				DeleteObject(SelectObject(dc, brush));
				DeleteObject(SelectObject(dc, pen));
				SetTextColor(dc, RGB(0, 0, 0));
				DrawText(dc, text, length, &box, DT_WORDBREAK | DT_NOPREFIX);
			}
			y = box.bottom + 3 + TALK_MARGIN;
		} else {
			if (paint) {
				draw_star(dc, TALK_MARGIN + line / 2, y + line / 2, line / 5,
						  line / 2 - 1);
				SetTextColor(dc, MAROON);
				TextOut(dc, TALK_MARGIN + line + 2, y, "Claude", 6);
			}
			y += line;
			SetRect(&box, 0, 0, (width - 2 * TALK_MARGIN) * 4 / 5, 0);
			DrawText(dc, text, length, &box,
					 DT_CALCRECT | DT_WORDBREAK | DT_NOPREFIX);
			OffsetRect(&box, TALK_MARGIN, y);
			if (paint) {
				SetTextColor(dc, RGB(0, 0, 0));
				DrawText(dc, text, length, &box, DT_WORDBREAK | DT_NOPREFIX);
			}
			y = box.bottom + TALK_MARGIN;
		}
	}
	return y - top;
}

static void draw_greeting(HDC dc, const RECT* area) {
	static const char greeting[] = "Abendgedanken";
	RECT text;
	int center = (area->left + area->right) / 2;
	int middle = (area->top + area->bottom) / 2;
	HFONT font = SelectObject(dc, greeting_font);
	draw_star(dc, center, middle - 18, 4, 11);
	SetRect(&text, area->left, middle - 4, area->right, middle + 26);
	SetBkMode(dc, TRANSPARENT);
	SetTextColor(dc, RGB(0, 0, 0));
	DrawText(dc, greeting, sizeof greeting - 1, &text,
			 DT_CENTER | DT_SINGLELINE | DT_NOPREFIX);
	SelectObject(dc, font);
}

static void talk_scroll(int bottom) {
	RECT area;
	HDC dc = GetDC(talk);
	int height;
	int range;
	GetClientRect(talk, &area);
	height =
		transcript && transcript->count ? talk_layout(dc, area.right, 0, 0) : 0;
	ReleaseDC(talk, dc);
	range = height > area.bottom ? height - area.bottom : 0;
	if (bottom || scroll_top > range) {
		scroll_top = range;
	}
	if (scroll_top < 0) {
		scroll_top = 0;
	}
	SetScrollRange(talk, SB_VERT, 0, range ? range : 1, FALSE);
	SetScrollPos(talk, SB_VERT, scroll_top, TRUE);
	EnableScrollBar(talk, SB_VERT, range ? ESB_ENABLE_BOTH : ESB_DISABLE_BOTH);
	InvalidateRect(talk, NULL, TRUE);
}

static void talk_move(WPARAM action, int height) {
	enum { STEP = 16 };
	switch (action) {
		case SB_LINEUP:
			scroll_top -= STEP;
			break;
		case SB_LINEDOWN:
			scroll_top += STEP;
			break;
		case SB_PAGEUP:
			scroll_top -= height - STEP;
			break;
		case SB_PAGEDOWN:
			scroll_top += height - STEP;
			break;
		default:
			return;
	}
	talk_scroll(0);
}

LRESULT CALLBACK __export talk_proc(HWND window, UINT message, WPARAM w,
									LPARAM l) {
	RECT area;
	GetClientRect(window, &area);
	switch (message) {
		case WM_CREATE:
			talk = window;
			greeting_font = CreateFont(
				-20, 0, 0, 0, FW_BOLD, 0, 0, 0, ANSI_CHARSET,
				OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, DEFAULT_QUALITY,
				VARIABLE_PITCH | FF_ROMAN, "Times New Roman");
			return 0;
		case WM_DESTROY:
			DeleteObject(greeting_font);
			return 0;
		case WM_PAINT: {
			PAINTSTRUCT paint;
			HDC dc = BeginPaint(window, &paint);
			if (transcript && transcript->count) {
				talk_layout(dc, area.right, -scroll_top, 1);
			} else {
				draw_greeting(dc, &area);
			}
			if (GetFocus() == window) {
				InflateRect(&area, -2, -2);
				DrawFocusRect(dc, &area);
			}
			EndPaint(window, &paint);
			return 0;
		}
		case WM_SIZE:
			talk_scroll(0);
			return 0;
		case WM_SETFOCUS:
		case WM_KILLFOCUS:
			InvalidateRect(window, NULL, TRUE);
			return 0;
		case WM_LBUTTONDOWN:
			SetFocus(window);
			return 0;
		case WM_VSCROLL:
			if (w == SB_THUMBPOSITION || w == SB_THUMBTRACK) {
				scroll_top = (int)LOWORD(l);
				talk_scroll(0);
			} else {
				talk_move(w, area.bottom);
			}
			return 0;
		case WM_KEYDOWN:
			switch (w) {
				case VK_UP:
					talk_move(SB_LINEUP, area.bottom);
					return 0;
				case VK_DOWN:
					talk_move(SB_LINEDOWN, area.bottom);
					return 0;
				case VK_PRIOR:
					talk_move(SB_PAGEUP, area.bottom);
					return 0;
				case VK_NEXT:
					talk_move(SB_PAGEDOWN, area.bottom);
					return 0;
				case VK_HOME:
					scroll_top = 0;
					talk_scroll(0);
					return 0;
				case VK_END:
					talk_scroll(1);
					return 0;
			}
			break;
	}
	return DefWindowProc(window, message, w, l);
}

void talk_show(const Chat* chat) {
	transcript = chat;
	talk_scroll(1);
}

void talk_register(HINSTANCE instance) {
	WNDCLASS kind = {0};
	kind.hInstance = instance;
	kind.hCursor = LoadCursor(NULL, IDC_ARROW);
	kind.lpfnWndProc = talk_proc;
	kind.hbrBackground = GetStockObject(WHITE_BRUSH);
	kind.lpszClassName = "ClaudeTalk";
	RegisterClass(&kind);
}
