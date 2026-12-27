#pragma once
#include <windows.h>
#include <string>

HWND createQrWindow(HINSTANCE inst, HWND parent, const std::wstring& url, int64_t expiresAt);
void updateQrWindow(HWND wnd, const std::wstring& url, int64_t expiresAt);
