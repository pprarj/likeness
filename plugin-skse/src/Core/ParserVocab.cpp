#include "ParserVocab.h"

#include <algorithm>
#include <cctype>
#include <sstream>
#include <string_view>

namespace Likeness::ParserVocab
{
    namespace
    {
        [[nodiscard]] std::string ToLower(std::string a_text)
        {
            std::transform(a_text.begin(), a_text.end(), a_text.begin(),
                [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
            return a_text;
        }

        [[nodiscard]] const char* SlotForType(CatalogModel::PartType a_type)
        {
            using enum CatalogModel::PartType;
            switch (a_type) {
                case kHair:       return "hair";
                case kEyes:       return "eyes";
                case kEyebrows:   return "brows";
                case kScar:       return "scar";
                case kFacialHair: return "facial_hair";
                default:          return nullptr;  // face/mouth/misc: race-default slots
            }
        }
    }

    std::vector<std::string> Tokenize(const std::string& a_identifier)
    {
        std::vector<std::string> tokens;
        std::string current;

        const auto flush = [&]() {
            if (!current.empty()) {
                tokens.push_back(ToLower(current));
                current.clear();
            }
        };

        for (std::size_t i = 0; i < a_identifier.size(); ++i) {
            const unsigned char c = static_cast<unsigned char>(a_identifier[i]);
            if (!std::isalnum(c)) {
                flush();
                continue;
            }
            if (!current.empty()) {
                const unsigned char prev =
                    static_cast<unsigned char>(current.back());
                const bool caseBoundary =
                    std::islower(prev) && std::isupper(c);
                const bool digitBoundary =
                    (std::isdigit(prev) != 0) != (std::isdigit(c) != 0);
                // Acronym boundary: "CUFemale" -> "CU" + "Female" (the last
                // upper of an uppercase run starts the next word when a
                // lowercase follows it).
                const bool acronymBoundary =
                    std::islower(c) && std::isupper(prev) &&
                    current.size() >= 2 &&
                    std::isupper(static_cast<unsigned char>(
                        current[current.size() - 2]));
                if (acronymBoundary) {
                    const char lastUpper = current.back();
                    current.pop_back();
                    flush();
                    current.push_back(lastUpper);
                } else if (caseBoundary || digitBoundary) {
                    flush();
                }
            }
            current.push_back(static_cast<char>(c));
        }
        flush();
        return tokens;
    }

    bool IsStopToken(const std::string& a_token)
    {
        // Structural words present across whole slots - they say which slot
        // an entry is, never which entry. Digits are NOT stopped (the T007
        // spec matched brows "09" on purpose).
        static const std::set<std::string> kStop{
            "hair", "hairline", "female", "male", "human", "humanoid",
            "head", "part", "eyes", "eye", "brow", "brows", "eyebrow",
            "eyebrows", "scar", "beard", "argonian", "khajiit", "elf",
            "orc", "cu", "ks"
        };
        if (a_token.size() < 2) {
            return true;
        }
        return kStop.contains(a_token);
    }

    std::string Canon(const std::string& a_word)
    {
        std::string word = ToLower(a_word);
        if (word.size() <= 3) {
            return word;
        }
        const auto endsWith = [&](const char* a_suffix) {
            const std::string_view suffix(a_suffix);
            return word.size() >= suffix.size() &&
                   word.compare(word.size() - suffix.size(), suffix.size(), suffix) == 0;
        };
        if (endsWith("ies")) {
            word.replace(word.size() - 3, 3, "y");
        } else if (endsWith("s") && !endsWith("ss") && !endsWith("us") && !endsWith("is")) {
            word.pop_back();
        }
        if (word.size() > 3 && endsWith("ey")) {
            word.replace(word.size() - 2, 2, "y");
        }
        return word;
    }

    bool Vocabulary::SlotHasToken(const std::string& a_slot,
                                  const std::string& a_token) const
    {
        const auto it = slots.find(a_slot);
        if (it == slots.end()) {
            return false;
        }
        if (it->second.tokens.contains(a_token)) {
            return true;
        }
        const auto wanted = Canon(a_token);
        return std::any_of(it->second.tokens.begin(), it->second.tokens.end(),
            [&](const auto& a_entry) { return Canon(a_entry.first) == wanted; });
    }

    Vocabulary Build(const CatalogModel::Catalog& a_catalog)
    {
        Vocabulary vocab;

        for (const auto& part : a_catalog.headParts) {
            if (!part.playable || part.extraPart) {
                continue;
            }
            const char* slot = SlotForType(part.type);
            if (!slot) {
                continue;
            }
            std::set<std::string> seen;  // count each token once per entry
            for (const auto& source : { part.editorID, part.name }) {
                for (const auto& token : Tokenize(source)) {
                    if (!IsStopToken(token)) {
                        seen.insert(token);
                    }
                }
            }
            for (const auto& token : seen) {
                ++vocab.slots[slot].tokens[token];
            }
        }

        for (const auto& color : a_catalog.colors) {
            if (!color.name.empty()) {
                vocab.hairColorNames.insert(ToLower(color.name));
            }
        }

        for (const auto& race : a_catalog.races) {
            if (!race.playable) {
                continue;
            }
            if (!race.editorID.empty()) {
                vocab.raceWords.insert(ToLower(race.editorID));
            }
            if (!race.name.empty()) {
                vocab.raceWords.insert(ToLower(race.name));
            }
        }

        return vocab;
    }

    std::string ContextBlock(const Vocabulary& a_vocab,
                             std::size_t a_maxTokensPerSlot)
    {
        std::ostringstream out;
        for (const auto& [slot, slotVocab] : a_vocab.slots) {
            // Rarest first: rare tokens are the distinguishing ones. Ties
            // alphabetical - fully deterministic for a given catalog.
            std::vector<std::pair<std::string, int>> ranked(
                slotVocab.tokens.begin(), slotVocab.tokens.end());
            std::sort(ranked.begin(), ranked.end(),
                [](const auto& a, const auto& b) {
                    if (a.second != b.second) {
                        return a.second < b.second;
                    }
                    return a.first < b.first;
                });
            out << slot << ":";
            std::size_t emitted = 0;
            for (const auto& [token, count] : ranked) {
                if (emitted >= a_maxTokensPerSlot) {
                    break;
                }
                out << ' ' << token;
                ++emitted;
            }
            out << '\n';
        }
        return out.str();
    }
}
