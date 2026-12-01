#pragma once

// Fase 7 - LLM parser backend, PURE half.
//
// Everything about the LLM call that does not need a network: the privacy
// gate (SPEC section 2 / the project rules: no data leaves the machine unless the
// author explicitly enables external mode), the prompt (ATTRIBUTE_SPEC
// contract + catalog vocabulary as context), and the response validation
// (fence stripping, JSON parse, normalization through the tolerant
// AttrSpec parse). The network half lives in LlmTransport (runtime only).
//
// Pure logic, no engine includes - compiles in the offline test harness.

#include "ParserVocab.h"

#include <optional>
#include <string>
#include <vector>

#include <nlohmann/json.hpp>

namespace Likeness::LlmCore
{
    using Json = nlohmann::json;

    // True only for loopback endpoints (127.0.0.0/8, localhost, [::1]).
    // Anything else is "external" and requires the explicit opt-in flag.
    // This is THE privacy gate - unit-tested, never bypassed by transport.
    [[nodiscard]] bool IsLoopbackEndpoint(const std::string& a_url);

    struct EndpointDecision
    {
        bool        allowed{ false };
        std::string reason;  // logged and surfaced to the UI when refused
    };

    [[nodiscard]] EndpointDecision GateEndpoint(const std::string& a_url,
                                                bool a_allowExternal);

    // OpenAI-compatible /v1/chat/completions request body. The system
    // prompt embeds the spec contract and the installed-catalog vocabulary
    // (SPEC: the parser receives the catalog as context - the T007 lesson).
    [[nodiscard]] Json BuildRequestBody(const std::string& a_model,
                                        const std::string& a_description,
                                        const ParserVocab::Vocabulary& a_vocab);

    // Delta variant: the input is a short adjustment phrase against an
    // EXISTING spec, so the current spec rides along as context and the
    // model is told to emit only a minimal fragment of changed keys.
    // Without that context the model treats "big mouth" as a brand-new
    // character and hallucinates identity keys (in-game round 2026-08-09:
    // the merged spec flipped sex to male).
    [[nodiscard]] Json BuildDeltaRequestBody(const std::string& a_model,
                                             const std::string& a_adjustment,
                                             const std::string& a_baseSpecJson,
                                             const ParserVocab::Vocabulary& a_vocab);

    // Deterministic guard applied to an llm delta fragment AFTER
    // validation: identity keys survive only when the adjustment text
    // itself mentions them - the same contract the rule parser already
    // enforces by construction (RuleParser only emits identity from
    // words in the text). Dropped keys are reported in a_notes.
    // The identity part of that guard, alone: identity.sex, identity.race
    // and identity.weight survive only when a_text mentions them. Runs on
    // the full parse too - "weight changes only with a weight word" (D095).
    // a_label prefixes the drop notes ("delta sanitizer", "identity
    // sanitizer").
    [[nodiscard]] Json SanitizeIdentity(const Json& a_fragment,
                                        const std::string& a_text,
                                        const char* a_label,
                                        std::vector<std::string>& a_notes);

    [[nodiscard]] Json SanitizeDeltaFragment(const Json& a_fragment,
                                             const std::string& a_adjustment,
                                             std::vector<std::string>& a_notes);

    // Deterministic reinforcement for llm deltas (T011: "big mouth" came
    // back as lipstick, no shape at all): every top-level category the
    // rule parser derived from the same adjustment text that the llm
    // fragment LACKS is adopted wholesale. The rule parser only emits
    // what the text literally says, so this can only add signal - it
    // never overrides a category the llm did produce.
    [[nodiscard]] Json AdoptMissingCategories(const Json& a_fragment,
                                              const Json& a_rulesSpec,
                                              std::vector<std::string>& a_notes);

    // K10b E1: the removal sign (parts.scar|facial_hair.remove) in an llm
    // spec or fragment. The rule parser's reading of the same text is the
    // arbiter: an explicit "no <part>" it found becomes the sign (and drops
    // any keywords the model put beside it); a sign only the model made
    // survives just when the text has a part word AND an absence cue;
    // "remove" on any other slot is dropped. Never throws.
    [[nodiscard]] Json ReconcileRemovals(const Json& a_spec,
                                         const Json& a_rulesSpec,
                                         const std::string& a_text,
                                         std::vector<std::string>& a_notes);

    // K10b E3: the "unmatched" words (display only). Taken from the rule
    // parser's reading, minus any word the model used as a keyword; the model
    // itself is never trusted to supply them.
    [[nodiscard]] Json ReconcileUnmatched(const Json& a_spec, const Json& a_rulesSpec);

    // Observed 2026-08-10: a model can glue the slot name onto the
    // descriptor word instead of copying it verbatim from the vocabulary
    // ("blue eyes" -> keyword "eyesblue" instead of "blue"), which then
    // matches nothing in the catalog and silently falls back to the race
    // default. Strips a literal leading or trailing occurrence of the
    // slot's own name from each parts.*.keywords entry, on both a full
    // spec and a delta fragment (same shape). Only ever removes the exact
    // slot key text, never an arbitrary substring - does not reopen the
    // raw-substring false positives fixed on the catalog side (D032).
    [[nodiscard]] Json NormalizePartsKeywords(const Json& a_spec,
                                              std::vector<std::string>& a_notes);

    struct ValidatedResponse
    {
        bool                     ok{ false };
        Json                     spec;      // normalized spec (when ok)
        std::string              error;     // when not ok
        std::vector<std::string> warnings;  // tolerant-parse warnings
    };

    // Takes the raw completion text (choices[0].message.content already
    // extracted, or a full response body - both accepted), strips code
    // fences, parses, and normalizes through AttrSpec's tolerant parse so
    // the resolver only ever sees a well-formed spec. Never throws.
    [[nodiscard]] ValidatedResponse ValidateCompletion(const std::string& a_raw);

    // Pulls choices[0].message.content out of a chat-completions response
    // body. Empty optional when the shape does not match.
    [[nodiscard]] std::optional<std::string> ExtractContent(const std::string& a_body);
}
