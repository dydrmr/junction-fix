#pragma once
#include "types.h"

// Types used by the shared Mod declaration. No Win32 functions are needed.
using HMODULE = void*;
using DWORD = uint32_t;

void modLog(const char* text);
bool nativeExists(uint64_t id);
void nativeInit(uint64_t id);
void nativePush64(uint64_t value);
uint64_t* nativeCall();
