#pragma once

// Fase 7 - catalog-derived parser vocabulary.
//
// The T007/T008 rounds proved the design rule the SPEC anticipated: part
// keywords must come from the names actually installed (vanilla hair has no
// style word, so "long" matches nothing; with KS Hairdo's installed,
// "0TifaLong" matches it). This module turns the installed catalog into the
// per-slot token vocabulary both parser backends consume: the rule parser
// matches description words against it, and the LLM prompt embeds it as
// context (SPEC: "recebe o catalogo como contexto").
//
// Pure logic, no engine includes - compiles in the offline test harness.

#include "CatalogModel.h"

#include <map>
#include <set>
#include <string>
#include <vector>

namespace Likeness::ParserVocab
{
    // Splits an identifier into lowercase tokens on case boundaries, digit
    // runs and separators: "0TifaLong" -> {"0", "tifa", "long"},
    // "HairFemaleNord04" -> {"hair", "female", "nord", "04"},
    // "CUFemaleBrows09" -> {"cu", "female", "brows", "09"}.
    [[nodiscard]] std::vector<std::string> Tokenize(const std::string& a_identifier);

    // Tokens that appear in nearly every entry of a slot and carry no
    // distinguishing power ("hair", "female", "male", pure digits are kept -
    // the T007 spec used brows "09" successfully).
    [[nodiscard]] bool IsStopToken(const std::string& a_token);

    // K10b E2: the canonical form two neighbouring spellings share, so a
    // description word finds a catalog name spelled a little differently.
    // THREE rules, nothing else: lowercase; a plural "s" is dropped ("scars"
    // -> "scar", "curlies" -> "curly"); a final "ey" becomes "y" ("wavey" ->
    // "wavy"). Words of three letters or fewer are left alone. It is NOT a
    // fuzzy match: "wave", "navy" and "waves" stay different from "wavy", so
    // a near name never casts as a wrong one.
    [[nodiscard]] std::string Canon(const std::string& a_word);

    struct SlotVocabulary
    {
        // token -> how many catalog entries of this slot contain it. The
        // count lets consumers rank tokens (rare = more distinguishing).
        std::map<std::string, int> tokens;
    };

    struct Vocabulary
    {
        // Keyed by spec slot name: "hair", "eyes", "brows", "scar",
        // "facial_hair" (same slots the resolver matches by keyword).
        std::map<std::string, SlotVocabulary> slots;

        // Lowercase hair-color CLFM names as installed ("dark blond", ...).
        std::set<std::string> hairColorNames;

        // Lowercase playable race editorIDs and names ("nord", "nordrace",
        // "dark elf", ...).
        std::set<std::string> raceWords;

        // Hair length/style phrases the installed hairs can serve
        // ("shoulder length", "very long", "curly", "mohawk"...): styles from
        // the YPS bank, lengths from the bank, the measured table or the
        // names (K10j). Build() never fills this; the runtime sets it from
        // HairLength::ServablePhrases (keeps this module bank-agnostic).
        // Both parser backends treat these as valid parts.hair keywords.
        std::set<std::string> hairBankPhrases;

        [[nodiscard]] bool SlotHasToken(const std::string& a_slot,
                                        const std::string& a_token) const;
    };

    // Builds the vocabulary from playable, sex-agnostic catalog content.
    // Deterministic for a given catalog (maps/sets are ordered).
    [[nodiscard]] Vocabulary Build(const CatalogModel::Catalog& a_catalog);

    // Renders the per-slot vocabulary as a compact context block for the LLM
    // prompt: one line per slot with up to a_maxTokensPerSlot tokens, rarest
    // first (ties broken alphabetically - deterministic).
    [[nodiscard]] std::string ContextBlock(const Vocabulary& a_vocab,
                                           std::size_t a_maxTokensPerSlot);
}
