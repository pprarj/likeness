#pragma once

// Engine side of the plugin API (api/LikenessAPI.h): the interface object, the
// SKSE message that hands it out, readiness, the host and the self-test probe.
// The pure parts (JSON response, settings) live in Api/ApiCore.*.

#include <cstdint>
#include <optional>

namespace SKSE
{
    class LoadInterface;
}

namespace Likeness::Api
{
    // Keeps SKSE's load interface for RegisterListeners. SKSE hands every
    // plugin the same static object, so the pointer outlives the load call.
    // Call from SKSEPluginLoad.
    void RememberLoadInterface(const SKSE::LoadInterface* a_skse);

    // Registers the listeners that receive RequestPluginInterface from the
    // plugins that are known to ask: Likeness itself (the probe) always, the
    // Lifecast only when SKSE has it loaded, and one info line saying which
    // (D108). The "SKSE" sender is covered by plugin.cpp's own listener, which
    // forwards the message to HandleRequestMessage. Call at kPostLoad: every
    // plugin is loaded by then, so the answer does not depend on load order,
    // and it is still before kPostPostLoad, where the Lifecast asks.
    void RegisterListeners();

    // The SKSE message type of RequestPluginInterface.
    [[nodiscard]] std::uint32_t RequestMessageType();

    // Handles a RequestPluginInterface message. Safe on any data: a short or
    // foreign payload is refused and logged.
    void HandleRequestMessage(const char* a_sender, const void* a_data, std::uint32_t a_dataLen);

    // kDataLoaded: Likeness becomes ready, listeners are told, and the
    // apiSelfTest probe runs when the setting is on.
    void OnDataLoaded();

    // The registered host shows its Likeness section. nullopt = no host
    // registered; otherwise what IHost::ShowSection() returned.
    [[nodiscard]] std::optional<bool> TryShowHostSection();
}
