#pragma once

// Fase 7 - the parser facade the rest of the plugin talks to.
//
// SPEC section 2: the parser is the ONLY piece that may use an LLM, it is
// isolated behind its own interface, and it is swappable - the overlay and
// the applier never know which backend produced the spec. Two backends:
//
//   "rules" (default) - Core/RuleParser: deterministic, offline, instant.
//   "llm"             - Core/LlmCore + LlmTransport: OpenAI-compatible
//                       chat-completions endpoint. Loopback by default;
//                       a non-loopback endpoint is REFUSED unless the
//                       author sets parserAllowExternal=true (privacy gate,
//                       unit-tested in LlmCore).
//
// The LLM call runs on a worker thread; the callback is always delivered on
// the game's main thread via the SKSE task queue.

#include <functional>
#include <string>
#include <vector>

namespace Likeness::Core::Parser
{
    struct Outcome
    {
        bool                     ok{ false };
        std::string              mode;      // "rules" | "llm"
        std::string              specJson;  // pretty-printed spec (when ok)
        std::vector<std::string> notes;
        std::string              error;     // when !ok
    };

    using Callback = std::function<void(Outcome)>;

    // Parses a free-text description into a spec using the configured
    // backend. Call from the main thread (it builds the live catalog).
    // The callback runs later on the main thread - possibly within the same
    // call for the instant rules backend.
    void ParseDescriptionAsync(const std::string& a_description, Callback a_callback);

    // Parses a short adjustment phrase into a spec FRAGMENT (Fase 8 delta
    // loop). Same backends and threading contract as ParseDescriptionAsync,
    // but the llm path receives the current spec as context and its result
    // goes through the identity sanitizer (LlmCore::SanitizeDeltaFragment)
    // so a hallucinated identity key can never flip race/sex on merge.
    // The caller still merges the fragment (SpecMerge) - this only parses.
    void ParseDeltaAsync(const std::string& a_adjustment,
                         const std::string& a_baseSpecJson,
                         Callback a_callback);

    // "Random preset" (idea from Nexus feedback, 2026-08-11): no text input
    // at all - Core/RandomSpec samples a spec from the same catalog/pools
    // the resolver already understands, so it is always at least as
    // resolvable as the built-in sample spec. Synchronous (pure logic, no
    // network) but delivered through the same Callback/Outcome shape as the
    // text parsers - outcome.mode is "random" - so the overlay does not
    // need a new payload contract.
    void GenerateRandomSpec(Callback a_callback);

    // Configured mode ("rules"/"llm") - for log/UI labels.
    [[nodiscard]] std::string Mode();
}
