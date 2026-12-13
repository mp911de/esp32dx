#include <windows.h>

int PASCAL WinMain(HINSTANCE instance, HINSTANCE previous, LPSTR line, int show) {
	(void)instance;
	(void)previous;
	SetCaretBlinkTime(65535U);
	return WinExec(line, show) < 32;
}
