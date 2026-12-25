// Just enough of windows.h to compile the mod on the build machine for tests/mod_test.cpp.
#pragma once
#include <cstdint>
#define __declspec(x)
#define APIENTRY
typedef void* HMODULE;
typedef void* HWND;
typedef uint32_t DWORD;
typedef uint16_t WORD;
typedef uint8_t BYTE;
typedef int16_t SHORT;
struct RECT { int32_t left, top, right, bottom; };
HWND GetForegroundWindow();
DWORD GetWindowThreadProcessId(HWND window, DWORD* process);
DWORD GetCurrentProcessId();
int GetClientRect(HWND window, RECT* rect);
SHORT GetKeyState(int key);
#define VK_CLEAR 0x0C
#define VK_PRIOR 0x21
#define VK_NUMPAD0 0x60
#define VK_NUMPAD2 0x62
#define VK_NUMPAD4 0x64
#define VK_NUMPAD5 0x65
#define VK_NUMPAD6 0x66
#define VK_NUMPAD8 0x68
#define VK_NUMPAD9 0x69
#define VK_NUMLOCK 0x90
