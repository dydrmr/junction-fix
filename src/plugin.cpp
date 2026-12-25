// junction-fix: gets the traffic lights at Thompson Ave and D St going again when they stick. ViceHook 0.32.0.
#include <windows.h>

#include "main.h"
#include "mod.h"

namespace {

HMODULE g_module;
Mod g_mod;

void onKey(DWORD key, WORD, BYTE, BOOL, BOOL, BOOL wasDownBefore, BOOL isUpNow) {
    if (!wasDownBefore && !isUpNow) g_mod.onKey(key);
}

void onUnload() { g_mod.unload(); }

void scriptMain() {
    const std::string missing = game::missingNatives();
    if (!missing.empty()) {
        modLog(("off, this game build lacks" + missing).c_str());
        logLine(("junction-fix: off, this game build lacks" + missing).c_str());
        for (;;) WAIT(1000);
    }
    g_mod.start(g_module);
    unloadHandlerRegister(g_module, onUnload);
    for (;;) {
        g_mod.frame();
        WAIT(0);
    }
}

}  // namespace

BOOL APIENTRY DllMain(HMODULE module, DWORD reason, LPVOID) {
    if (reason == DLL_PROCESS_ATTACH) {
        g_module = module;
        scriptRegister(module, scriptMain);
        keyboardHandlerRegister(onKey);
    } else if (reason == DLL_PROCESS_DETACH) {
        keyboardHandlerUnregister(onKey);
        scriptUnregister(module);
    }
    return TRUE;
}
