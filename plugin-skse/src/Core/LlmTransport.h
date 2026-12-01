#pragma once

// Fase 7 - LLM parser backend, TRANSPORT half (runtime only).
//
// One synchronous HTTPS/HTTP POST via WinHTTP (Windows SDK - no new vcpkg
// dependency), meant to be called from a worker thread, never from the game
// thread. The privacy gate (LlmCore::GateEndpoint) runs BEFORE anything is
// handed to this module; transport never re-decides policy.

#include <string>

namespace Likeness::LlmTransport
{
    struct Response
    {
        bool          ok{ false };
        std::uint32_t status{ 0 };
        std::string   body;   // response body (when ok or when HTTP error carried one)
        std::string   error;  // transport-level error description (when !ok)
    };

    // POSTs a_jsonBody to a_url with Content-Type: application/json and, if
    // a_bearerToken is non-empty, Authorization: Bearer <token>. Blocking -
    // worker thread only.
    [[nodiscard]] Response PostJson(const std::string& a_url,
                                    const std::string& a_jsonBody,
                                    const std::string& a_bearerToken,
                                    std::uint32_t a_timeoutMs);
}
