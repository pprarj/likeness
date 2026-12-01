#include "LlmCore.h"

#include "AttrSpec.h"
#include "RuleParser.h"

#include <algorithm>
#include <cctype>
#include <format>
#include <set>

namespace Likeness::LlmCore
{
    namespace
    {
        [[nodiscard]] std::string ToLower(std::string a_text)
        {
            std::transform(a_text.begin(), a_text.end(), a_text.begin(),
                [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
            return a_text;
        }

        // Host part of an http(s) URL, lowercased, without port/userinfo.
        [[nodiscard]] std::string HostOf(const std::string& a_url)
        {
            const std::string lowered = ToLower(a_url);
            std::size_t start = 0;
            if (lowered.starts_with("http://")) {
                start = 7;
            } else if (lowered.starts_with("https://")) {
                start = 8;
            } else {
                return {};  // unknown scheme: treated as NOT loopback
            }
            std::size_t end = lowered.find_first_of("/?#", start);
            std::string authority = lowered.substr(
                start, end == std::string::npos ? std::string::npos : end - start);
            if (const auto at = authority.rfind('@'); at != std::string::npos) {
                authority = authority.substr(at + 1);  // drop userinfo
            }
            if (authority.starts_with('[')) {  // bracketed IPv6
                const auto close = authority.find(']');
                return close == std::string::npos
                    ? std::string{}
                    : authority.substr(0, close + 1);
            }
            if (const auto colon = authority.find(':'); colon != std::string::npos) {
                authority = authority.substr(0, colon);  // drop port
            }
            return authority;
        }
    }

    bool IsLoopbackEndpoint(const std::string& a_url)
    {
        const std::string host = HostOf(a_url);
        if (host.empty()) {
            return false;
        }
        if (host == "localhost" || host == "[::1]") {
            return true;
        }
        // 127.0.0.0/8: "127." prefix with digits/dots only.
        if (host.starts_with("127.")) {
            return std::all_of(host.begin(), host.end(),
                [](unsigned char c) { return std::isdigit(c) || c == '.'; });
        }
        return false;
    }

    EndpointDecision GateEndpoint(const std::string& a_url, bool a_allowExternal)
    {
        if (a_url.empty()) {
            return { false, "parser endpoint is empty" };
        }
        if (IsLoopbackEndpoint(a_url)) {
            return { true, "loopback endpoint (local mode)" };
        }
        if (a_allowExternal) {
            return { true,
                "EXTERNAL endpoint explicitly allowed by config "
                "(parserAllowExternal=true) - description text will leave "
                "this machine" };
        }
        return { false,
            "endpoint is not loopback and parserAllowExternal is false - "
            "refusing to send anything off the machine (SPEC privacy rule). "
            "Point parserEndpoint at a local server (e.g. ollama on "
            "http://127.0.0.1:11434) or explicitly opt in." };
    }

    namespace
    {
        // Compact restatement of the attribute spec, shared by the
        // describe and delta prompts. The vocabulary block is the T007
        // lesson: part keywords must be words that exist in the INSTALLED
        // catalog, so the model picks from what is there.
        [[nodiscard]] std::string SchemaBlock()
        {
            return
            "Schema (all keys optional):\n"
            "{\"spec\":1,"
            "\"identity\":{\"race\":str,\"sex\":\"male\"|\"female\","
            "\"weight\":0-100,\"age\":\"young\"|\"middle\"|\"weathered\"|\"old\"},"
            "\"shape\":{\"descriptors\":{name:-1..1}},"
            "\"parts\":{\"hair\"|\"eyes\"|\"brows\"|\"scar\"|\"facial_hair\":"
            "{\"keywords\":[str]}|{\"remove\":true}},"
            "\"colors\":{\"hair\":str,\"skin\":str},"
            "\"makeup\":{\"lips\"|\"cheeks\"|\"eyeliner\"|\"eyesocket_upper\"|"
            "\"eyesocket_lower\":{\"color\":str,\"intensity\":0-1}},"
            "\"marks\":{\"freckles\"|\"dirt\":{\"intensity\":0-1},"
            "\"warpaint\":{\"keywords\":[str],\"color\":str,"
            "\"intensity\":0-1}}}\n"
            "Descriptor names: jaw_strength, jaw_width, cheekbone_height, "
            "cheekbone_prominence, eye_depth, brow_height, brow_prominence, "
            "lip_fullness, mouth_height, mouth_width, chin_width, "
            "chin_length, overbite, nose_length, nose_height, nose_width, "
            "nose_hook (+1 hooked/aquiline, -1 upturned), eye_size, "
            "eye_shape (+1 narrow/almond, -1 round), eyelid_droop "
            "(+1 hooded/sleepy), brow_thickness, brow_width, brow_arch, "
            "cheek_hollow (+1 sunken/gaunt, -1 chubby), chin_point "
            "(+1 pointed, -1 round), face_length, cupids_bow.\n"
            "CRITICAL: shape descriptor values MUST be nested one level "
            "deeper than you might expect: "
            "{\"shape\":{\"descriptors\":{\"jaw_strength\":0.6}}} is "
            "correct; {\"shape\":{\"jaw_strength\":0.6}} (descriptor names "
            "placed directly under \"shape\", skipping \"descriptors\") is "
            "WRONG and will be discarded.\n"
            "CRITICAL: parts.*.keywords MUST be chosen from the installed "
            "content vocabulary below (these are the only words that match "
            "anything). Omit a part rather than inventing keywords.\n"
            "CRITICAL: to REMOVE a scar or facial hair (\"no scars\", "
            "\"without a scar\", \"clean shaven\", \"no beard\", \"beardless\", "
            "\"no mustache\") emit {\"parts\":{\"scar\"|\"facial_hair\":"
            "{\"remove\":true}}} and NO keywords for that part - never put "
            "\"no\", \"none\" or \"without\" in keywords. \"remove\" is "
            "only for scar and facial_hair, never for hair, eyes or brows, "
            "and only when the text says the part is absent.\n"
            "CRITICAL: identity.weight is only for the BODY (\"thin\", "
            "\"heavy\", \"muscular\"); \"thin lips\", \"thin nose\" or "
            "\"heavy makeup\" describe a feature, not the weight.\n"
            "CRITICAL: colors.hair and colors.skin are for COLOR words "
            "(blond, red, pale, tan, dark, grey...) - a color word goes "
            "there, NEVER inside parts.hair.keywords or any other "
            "parts.*.keywords. parts.*.keywords are only for STYLE/PATTERN "
            "words (long, braided, mohawk, wavy, ponytail...) picked from "
            "the vocabulary below. When the text states a hair or skin "
            "color word, colors.hair / colors.skin MUST be present with "
            "that word - never drop a stated color. There is no "
            "\"colors.eyes\" key - eye color is not a separate field, it "
            "comes from which eye part is chosen: put an eye-color word in "
            "parts.eyes.keywords instead, and only if that exact word "
            "appears in the eyes vocabulary below (if it does not, omit "
            "parts.eyes entirely - no eye of that color is installed).\n"
            "CRITICAL: copy each parts.*.keywords entry EXACTLY as one "
            "whole word from the vocabulary below - never invent a new "
            "word by gluing the slot name onto it. For \"blue eyes\", "
            "{\"parts\":{\"eyes\":{\"keywords\":[\"blue\"]}}} is correct; "
            "{\"parts\":{\"eyes\":{\"keywords\":[\"eyesblue\"]}}} (the word "
            "\"eyes\" fused onto \"blue\") is WRONG and matches nothing.\n"
            "CRITICAL: every key in the schema is OPTIONAL. Include a key "
            "ONLY when the description gives you something concrete for it. "
            "NEVER add a key with an empty string, an empty object, or any "
            "other placeholder just to look complete - omit it entirely. An "
            "empty section, or no \"makeup\"/\"marks\"/\"shape\" key at all, "
            "is a perfectly valid answer when the description does not "
            "mention them.\n"
            "CRITICAL: every makeup.* and marks.warpaint entry MUST be an "
            "object ({\"color\":str,\"intensity\":0-1}), never a bare "
            "string or number.\n";
        }

        [[nodiscard]] std::string VocabBlock(const ParserVocab::Vocabulary& a_vocab)
        {
            auto block = "Installed vocabulary (slot: tokens, rarest first):\n" +
                ParserVocab::ContextBlock(a_vocab, 40);
            // B2 / K10j: length/style phrases the installed hairs can serve
            // are first-class parts.hair keywords - tell the model they
            // exist, or it will never emit "shoulder length" (no asset name
            // contains it, so it is absent from the token vocabulary).
            if (!a_vocab.hairBankPhrases.empty()) {
                block += "Hair length/style phrases (also valid "
                         "parts.hair.keywords, resolved by the measured hair "
                         "length):";
                for (const auto& phrase : a_vocab.hairBankPhrases) {
                    block += ' ' + phrase + ',';
                }
                block.back() = '\n';
            }
            return block;
        }

        // Anthropic's /v1/messages (the native endpoint behind its
        // OpenAI-compatible /v1/chat/completions layer) requires max_tokens
        // on every request; ollama/LM Studio/llama.cpp and OpenAI itself
        // already default or ignore it, so sending it everywhere is safe.
        // A Likeness spec response is a few hundred tokens at most - this
        // is a cap, not a cost, so the value is generous on purpose.
        constexpr int kMaxCompletionTokens = 2048;

        [[nodiscard]] Json ChatBody(const std::string& a_model,
                                    const std::string& a_system,
                                    const std::string& a_user)
        {
            Json body;
            body["model"] = a_model;
            body["stream"] = false;     // one full response, not chunked events
            body["temperature"] = 0.0;  // determinism as far as the backend allows
            body["max_tokens"] = kMaxCompletionTokens;
            body["messages"] = Json::array({
                Json{ { "role", "system" }, { "content", a_system } },
                Json{ { "role", "user" }, { "content", a_user } },
            });
            return body;
        }
    }

    Json BuildRequestBody(const std::string& a_model,
                          const std::string& a_description,
                          const ParserVocab::Vocabulary& a_vocab)
    {
        const std::string system =
            "You convert a character description into a JSON spec for a "
            "Skyrim face generator. Output ONLY a JSON object, no prose, no "
            "code fences.\n" +
            SchemaBlock() +
            VocabBlock(a_vocab);
        return ChatBody(a_model, system, a_description);
    }

    Json BuildDeltaRequestBody(const std::string& a_model,
                               const std::string& a_adjustment,
                               const std::string& a_baseSpecJson,
                               const ParserVocab::Vocabulary& a_vocab)
    {
        // Compact the base spec so the context stays one line; a spec that
        // fails to parse rides along verbatim rather than being dropped.
        std::string baseCompact = a_baseSpecJson;
        if (const auto parsed = Json::parse(a_baseSpecJson, nullptr, false);
            !parsed.is_discarded()) {
            baseCompact = parsed.dump();
        }

        const std::string system =
            "You refine an existing JSON spec for a Skyrim face generator. "
            "The user input is a SHORT ADJUSTMENT phrase, not a full "
            "character description. Output ONLY a minimal JSON fragment "
            "containing the keys the adjustment changes - no prose, no "
            "code fences.\n" +
            SchemaBlock() +
            "DELTA RULES:\n"
            "- Emit ONLY what the adjustment changes. Do NOT restate or "
            "echo keys from the current spec.\n"
            "- NEVER emit \"identity\" unless the adjustment explicitly "
            "asks to change race, sex or weight.\n"
            "- shape.descriptors values in a fragment are OFFSETS added "
            "to the current value (positive = more, negative = less), "
            "each within -1..1.\n"
            "- parts.*.keywords in a fragment are ADDED to the current "
            "keywords of that part.\n" +
            VocabBlock(a_vocab) +
            "\nCurrent spec (context only - do not echo it back):\n" +
            baseCompact;
        return ChatBody(a_model, system, a_adjustment);
    }

    Json SanitizeIdentity(const Json& a_fragment,
                          const std::string& a_adjustment,
                          const char* a_label,
                          std::vector<std::string>& a_notes)
    {
        if (!a_fragment.is_object()) {
            return a_fragment;
        }

        const std::string lowered = ToLower(a_adjustment);
        const auto mentionsAny = [&](std::initializer_list<const char*> a_words) {
            for (const auto* word : a_words) {
                if (lowered.find(word) != std::string::npos) {
                    return true;
                }
            }
            return false;
        };
        // A string value survives only if it is literally named in the
        // adjustment text - the same contract RuleParser already meets by
        // construction (it only ever emits words that appear in the text).
        const auto valueMentioned = [&](const Json& a_value) {
            if (!a_value.is_string()) {
                return false;
            }
            const auto value = ToLower(a_value.get<std::string>());
            return !value.empty() && lowered.find(value) != std::string::npos;
        };

        Json out = a_fragment;

        if (out.contains("identity") && out["identity"].is_object()) {
            Json identity = Json::object();
            for (auto it = out["identity"].begin(); it != out["identity"].end(); ++it) {
                bool keep = false;
                if (it.key() == "sex") {
                    keep = mentionsAny({ "male", "female", "man", "woman",
                        "boy", "girl", "lady", "guy" });
                } else if (it.key() == "race") {
                    keep = mentionsAny({ "race" }) || valueMentioned(it.value());
                } else if (it.key() == "weight") {
                    // K10b E2: word by word, outside feature phrases -
                    // "thin lips" keeps the character's weight.
                    keep = RuleParser::HasBodyWeightWord(a_adjustment);
                } else if (it.key() == "age") {
                    // K10h: the same age words the rule parser reads.
                    keep = RuleParser::AgeFromText(a_adjustment).has_value();
                }
                if (keep) {
                    identity[it.key()] = it.value();
                } else {
                    a_notes.push_back(std::format(
                        "{}: dropped identity.{} - the text never mentions it",
                        a_label, it.key()));
                }
            }
            if (identity.empty()) {
                out.erase("identity");
            } else {
                out["identity"] = identity;
            }
        }

        return out;
    }

    Json SanitizeDeltaFragment(const Json& a_fragment,
                               const std::string& a_adjustment,
                               std::vector<std::string>& a_notes)
    {
        if (!a_fragment.is_object()) {
            return a_fragment;
        }

        const std::string lowered = ToLower(a_adjustment);
        // A string value survives only if it is literally named in the
        // adjustment text - the same contract RuleParser already meets by
        // construction (it only ever emits words that appear in the text).
        const auto valueMentioned = [&](const Json& a_value) {
            if (!a_value.is_string()) {
                return false;
            }
            const auto value = ToLower(a_value.get<std::string>());
            return !value.empty() && lowered.find(value) != std::string::npos;
        };

        Json out = SanitizeIdentity(a_fragment, a_adjustment, "delta sanitizer", a_notes);

        // colors.* is a full override-by-key merge (SpecMerge::Merge), not
        // additive like parts.*.keywords or shape.descriptors - a
        // hallucinated color silently DESTROYS a previously correct one
        // instead of just adding noise (same risk class as identity, D019).
        // Observed 2026-08-10 (D030): the delta "no
        // scars" made llama3.1 return colors.hair="blond" out of nowhere,
        // overwriting a correct "brown" from the base spec, with no
        // sanitizer catching it because this guard only covered identity.
        if (out.contains("colors") && out["colors"].is_object()) {
            Json colors = Json::object();
            for (auto it = out["colors"].begin(); it != out["colors"].end(); ++it) {
                if (valueMentioned(it.value())) {
                    colors[it.key()] = it.value();
                } else {
                    a_notes.push_back(std::format(
                        "delta sanitizer: dropped colors.{} - the adjustment "
                        "text never mentions that color", it.key()));
                }
            }
            if (colors.empty()) {
                out.erase("colors");
            } else {
                out["colors"] = colors;
            }
        }

        return out;
    }

    Json AdoptMissingCategories(const Json& a_fragment,
                                const Json& a_rulesSpec,
                                std::vector<std::string>& a_notes)
    {
        Json out = a_fragment.is_object() ? a_fragment : Json::object();
        if (!a_rulesSpec.is_object()) {
            return out;
        }
        for (auto it = a_rulesSpec.begin(); it != a_rulesSpec.end(); ++it) {
            if (it.key() == "spec" || out.contains(it.key())) {
                continue;
            }
            out[it.key()] = it.value();
            a_notes.push_back(std::format(
                "delta: '{}' supplied by the rules backend (the llm "
                "fragment lacked it)", it.key()));
        }
        return out;
    }

    Json ReconcileRemovals(const Json& a_spec,
                           const Json& a_rulesSpec,
                           const std::string& a_text,
                           std::vector<std::string>& a_notes)
    {
        Json out = a_spec.is_object() ? a_spec : Json::object();

        // The text must carry BOTH a part word and an absence cue before a
        // model-made "remove" survives - the D030 class (a small model
        // inventing a key the text never asked for) cannot clear a part.
        const std::string lowered = ToLower(a_text);
        const auto has = [&](const char* a_word) {
            return lowered.find(a_word) != std::string::npos;
        };
        const bool partWord = has("scar") || has("beard") || has("mustache") ||
                              has("moustache") || has("shav") || has("stubble");
        std::string padded = " " + lowered + " ";
        for (auto& c : padded) {
            if (!std::isalnum(static_cast<unsigned char>(c))) {
                c = ' ';
            }
        }
        const bool absenceCue = padded.find(" no ") != std::string::npos ||
                                has("without") || has("clean") || has("less") ||
                                has("free") || has("shav") || has("bare") ||
                                has("smooth");

        for (const char* slot : { "scar", "facial_hair" }) {
            const auto ruleSlot = a_rulesSpec.is_object() && a_rulesSpec.contains("parts") &&
                                          a_rulesSpec["parts"].is_object() &&
                                          a_rulesSpec["parts"].contains(slot)
                                      ? a_rulesSpec["parts"][slot]
                                      : Json();
            const bool rulesRemove = ruleSlot.is_object() && ruleSlot.value("remove", false);

            bool llmRemove = false;
            if (out.contains("parts") && out["parts"].is_object() &&
                out["parts"].contains(slot) && out["parts"][slot].is_object() &&
                out["parts"][slot].contains("remove") &&
                out["parts"][slot]["remove"].is_boolean()) {
                llmRemove = out["parts"][slot]["remove"].get<bool>();
            }

            if (rulesRemove) {
                // The rule parser read an explicit "no <part>": that is the
                // sign. Keywords the model also put in the slot would only
                // pick the character a part the text just refused.
                if (!llmRemove) {
                    a_notes.push_back(std::format(
                        "parts.{}: removal read by the rules backend "
                        "(the llm fragment lacked it)", slot));
                }
                out["parts"][slot] = Json{ { "remove", true } };
            } else if (llmRemove) {
                if (partWord && absenceCue) {
                    out["parts"][slot] = Json{ { "remove", true } };
                } else {
                    a_notes.push_back(std::format(
                        "parts.{}: dropped remove - the text never says the "
                        "part is absent", slot));
                    out["parts"][slot].erase("remove");
                    if (out["parts"][slot].empty()) {
                        out["parts"].erase(slot);
                    }
                }
            }
        }
        // remove is never valid on the other slots.
        if (out.contains("parts") && out["parts"].is_object()) {
            for (auto it = out["parts"].begin(); it != out["parts"].end(); ++it) {
                if (it.key() != "scar" && it.key() != "facial_hair" &&
                    it.value().is_object() && it.value().contains("remove")) {
                    a_notes.push_back(std::format(
                        "parts.{}: dropped remove - only scar and facial_hair "
                        "can be removed", it.key()));
                    it.value().erase("remove");
                }
            }
            if (out["parts"].empty()) {
                out.erase("parts");
            }
        }
        return out;
    }

    Json ReconcileUnmatched(const Json& a_spec, const Json& a_rulesSpec)
    {
        Json out = a_spec.is_object() ? a_spec : Json::object();
        out.erase("unmatched");  // not in the llm schema: never taken from the model
        if (!a_rulesSpec.is_object() || !a_rulesSpec.contains("unmatched") ||
            !a_rulesSpec["unmatched"].is_array()) {
            return out;
        }

        // A word the model DID turn into a keyword was matched, by its
        // reading of the vocabulary; only what nothing used is reported.
        std::set<std::string> used;
        if (out.contains("parts") && out["parts"].is_object()) {
            for (const auto& [slot, request] : out["parts"].items()) {
                if (!request.is_object() || !request.contains("keywords") ||
                    !request["keywords"].is_array()) {
                    continue;
                }
                for (const auto& keyword : request["keywords"]) {
                    if (keyword.is_string()) {
                        used.insert(ParserVocab::Canon(keyword.get<std::string>()));
                    }
                }
            }
        }
        Json words = Json::array();
        for (const auto& word : a_rulesSpec["unmatched"]) {
            if (word.is_string() && !used.contains(ParserVocab::Canon(word.get<std::string>()))) {
                words.push_back(word);
            }
        }
        if (!words.empty()) {
            out["unmatched"] = words;
        }
        return out;
    }

    Json NormalizePartsKeywords(const Json& a_spec,
                                std::vector<std::string>& a_notes)
    {
        if (!a_spec.is_object() || !a_spec.contains("parts") ||
            !a_spec["parts"].is_object()) {
            return a_spec;
        }

        Json out = a_spec;
        for (auto slotIt = out["parts"].begin(); slotIt != out["parts"].end();
             ++slotIt) {
            if (!slotIt.value().is_object() ||
                !slotIt.value().contains("keywords") ||
                !slotIt.value()["keywords"].is_array()) {
                continue;
            }
            const auto slotLower = ToLower(slotIt.key());
            for (auto& keyword : slotIt.value()["keywords"]) {
                if (!keyword.is_string()) {
                    continue;
                }
                const auto lowered = ToLower(keyword.get<std::string>());
                if (lowered.size() <= slotLower.size()) {
                    continue;
                }
                std::string stripped;
                if (lowered.compare(0, slotLower.size(), slotLower) == 0) {
                    stripped = lowered.substr(slotLower.size());
                } else if (lowered.compare(
                               lowered.size() - slotLower.size(),
                               slotLower.size(), slotLower) == 0) {
                    stripped = lowered.substr(
                        0, lowered.size() - slotLower.size());
                }
                if (!stripped.empty() && stripped != lowered) {
                    a_notes.push_back(std::format(
                        "parts.{}: keyword '{}' had the slot name fused in "
                        "- normalized to '{}'",
                        slotIt.key(), lowered, stripped));
                    keyword = stripped;
                }
            }
        }
        return out;
    }

    std::optional<std::string> ExtractContent(const std::string& a_body)
    {
        const auto parsed = Json::parse(a_body, nullptr, false);
        if (parsed.is_discarded()) {
            return std::nullopt;
        }
        const auto choices = parsed.find("choices");
        if (choices == parsed.end() || !choices->is_array() || choices->empty()) {
            return std::nullopt;
        }
        const auto& first = choices->front();
        if (!first.contains("message") || !first["message"].contains("content") ||
            !first["message"]["content"].is_string()) {
            return std::nullopt;
        }
        return first["message"]["content"].get<std::string>();
    }

    ValidatedResponse ValidateCompletion(const std::string& a_raw)
    {
        ValidatedResponse result;

        // Accept either the bare completion text or a full response body.
        std::string text = a_raw;
        if (const auto content = ExtractContent(a_raw)) {
            text = *content;
        }

        // Strip markdown code fences if the model added them anyway.
        if (const auto open = text.find("```"); open != std::string::npos) {
            auto start = text.find('\n', open);
            const auto close = text.rfind("```");
            if (start != std::string::npos && close != std::string::npos &&
                close > start) {
                text = text.substr(start + 1, close - start - 1);
            }
        }

        // Some models wrap in prose despite instructions - take the outermost
        // brace span as a last resort.
        const auto first = text.find('{');
        const auto last = text.rfind('}');
        if (first == std::string::npos || last == std::string::npos ||
            last < first) {
            result.error = "completion contains no JSON object";
            return result;
        }
        text = text.substr(first, last - first + 1);

        const auto parsed = Json::parse(text, nullptr, false);
        if (parsed.is_discarded()) {
            result.error = "completion is not valid JSON";
            return result;
        }
        if (!parsed.is_object()) {
            result.error = "completion JSON is not an object";
            return result;
        }

        // Normalize through the tolerant spec parse: clamps ranges, collects
        // unknown keys as warnings, never rejects. What comes out is exactly
        // what the resolver will consume.
        try {
            const auto spec = AttrSpec::Spec::Parse(parsed);
            result.warnings = spec.parseWarnings;
        } catch (const std::exception& e) {
            result.error = std::format("spec normalization failed: {}", e.what());
            return result;
        }

        result.ok = true;
        result.spec = parsed;
        return result;
    }
}
