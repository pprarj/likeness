#pragma once

#include <cstdint>
#include <string>

// Fase 6 - Prisma UI overlay bridge (the design spec "Fase 6").
//
// Drives the Likeness view (PrismaUI/views/Likeness/index.html) over the
// RaceMenu. Pattern read from the living reference the project contract
// names (Prisma UI Add Item Menu, src/PrismaBridge.cpp, GitHub main):
//   - RequestPluginAPI at kPostLoad (cheap - GetProcAddress + cast);
//   - CreateView DEFERRED to the first hotkey press: at kPostLoad time
//     PrismaUI's D3D device / Ultralight renderer does not exist yet and
//     CreateView would queue forever or block the load chain;
//   - OnDomReady callback as the local "safe to send data" signal (V007:
//     kPostLoadGame is NOT a framework rule);
//   - open = Show + Focus, close = Unfocus + Hide (view kept alive);
//   - JS listener callbacks arrive OFF the main thread - game-state work is
//     wrapped in SKSE::GetTaskInterface()->AddTask.
//
// The overlay only opens while RaceSexMenu is on screen (SPEC Fase 6;
// configurable). Focus(pauseGame, disableFocusMenu) is the V008 test point -
// both flags load from Likeness.jsonc so the in-game round can flip them
// without a rebuild.

namespace Likeness::Core::Overlay
{
    // kPostLoad: load the config and acquire the PrismaUI API pointer.
    // Idempotent; logs and returns false when PrismaUI.dll is not installed
    // (that backend stays off, the rest of the plugin is unaffected).
    bool InitializeApi();

    // kInputLoaded: register with Magelight UI, when it is installed.
    void StartMagelight();

    // kDataLoaded: pick the framework that draws the panel (config key
    // "backend": auto | prisma | magelight) and log which one won and why.
    void ChooseBackend();

    // kDataLoaded: register the MenuOpenCloseEvent sink that closes the
    // overlay when RaceSexMenu closes underneath it.
    void InstallMenuSink();

    // Hotkey: open (only while RaceSexMenu is open, unless configured
    // otherwise) or close if already open.
    void Toggle();

    // What the input sink saw of the configured hotkey (keyboard only, game
    // thread). The panel opens on the key UP and closes on the key DOWN
    // (Core/HotkeyGate.h, D104); each also logs the engine's key state
    // ("[hotkey] ..." lines, the B14 probe).
    void OnHotkeyDown();
    void OnHotkeyUp();

    // Every input poll (game thread): while the panel is open on a framework
    // that does not say when a view loses the focus, read it now and then
    // (Panel/FocusWatch.h) and close the panel when it is gone.
    void OnInputPoll();

    void Close();
    [[nodiscard]] bool IsOpen();

    // Configured overlay hotkey (DirectInput scancode) - read by the input
    // sink in plugin.cpp.
    [[nodiscard]] std::uint32_t HotkeyScancode();

    // Display name of the configured hotkey ("Numpad 2", "F10"), for the
    // startup log line. Falls back to "scancode 0x.." for a code with no
    // name in Core/KeyNames.
    [[nodiscard]] std::string ConfiguredHotkeyName();
}
