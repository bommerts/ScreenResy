#pragma once

#include <windows.h>

// Keep the replacements confined to the test executable. All other Win32
// calls, including the dialog controls and resource templates, are real.
#define GetDisplayConfigBufferSizes FakeBufferSizes
#define QueryDisplayConfig FakeQuery
#define DisplayConfigGetDeviceInfo FakeGetInfo
#define DisplayConfigSetDeviceInfo FakeSetInfo
#define EnumDisplaySettingsExW FakeEnum
#define ChangeDisplaySettingsExW FakeChange
#define DialogBoxParamW FakeDialog
#define EndDialog FakeEndDialog
#define MessageBoxW FakeMessage
#define SetTimer FakeTimer
#define GetTickCount64 FakeClock

LONG FakeBufferSizes(UINT32 flags, UINT32 *paths, UINT32 *modes);
LONG FakeQuery(UINT32 flags, UINT32 *count, DISPLAYCONFIG_PATH_INFO *paths,
    UINT32 *modes, DISPLAYCONFIG_MODE_INFO *info, DISPLAYCONFIG_TOPOLOGY_ID *topology);
LONG FakeGetInfo(DISPLAYCONFIG_DEVICE_INFO_HEADER *request);
LONG FakeSetInfo(DISPLAYCONFIG_DEVICE_INFO_HEADER *request);
BOOL FakeEnum(LPCWSTR name, DWORD index, DEVMODEW *mode, DWORD flags);
LONG FakeChange(LPCWSTR name, DEVMODEW *mode, HWND window, DWORD flags, LPVOID extra);
INT_PTR FakeDialog(HINSTANCE instance, LPCWSTR resource, HWND owner, DLGPROC proc, LPARAM param);
BOOL FakeEndDialog(HWND window, INT_PTR answer);
int FakeMessage(HWND window, LPCWSTR message, LPCWSTR caption, UINT flags);
UINT_PTR FakeTimer(HWND window, UINT_PTR id, UINT ms, TIMERPROC proc);
ULONGLONG FakeClock(void);
