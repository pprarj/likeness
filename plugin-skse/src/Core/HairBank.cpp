#include "HairBank.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <filesystem>
#include <format>
#include <fstream>
#include <mutex>
#include <sstream>

namespace Likeness::HairBank
{
    namespace
    {
        // ------------------------------------------------------------------
        // Phrase tables. The stage-name phrases restate the YPS legend
        // (read from the installed bank files themselves - every
        // "*.esp.json" carries it as a trailing comment block, e.g.
        // "KS Hairdo's.esp.json" lines 72-103). The synonyms are Likeness
        // design content (the backlog B2: "very long" ~ 12-15,
        // "long" ~ 10+, "short" ~ 4-6), same adjustable class as the rule
        // parser's lexicons.
        // ------------------------------------------------------------------
        struct LengthPhrase
        {
            const char* phrase;
            int         minStage;
            int         maxStage;
        };
        constexpr std::array<LengthPhrase, 26> kLengthPhrases = { {
            { "bald", 1, 1 },
            { "short stubbles", 2, 2 },
            { "long stubbles", 3, 3 },
            { "cropped", 4, 4 },
            { "ear length", 5, 5 },
            { "chin length", 6, 6 },
            { "neck length", 7, 7 },
            { "shoulder length", 8, 8 },
            { "armpit length", 9, 9 },
            { "bra strap length", 10, 10 },
            { "mid back length", 11, 11 },
            { "waist length", 12, 12 },
            { "hip length", 13, 13 },
            { "tailbone length", 14, 14 },
            { "classic length", 15, 15 },
            { "mid thigh length", 16, 16 },  // legend spells "mid-thigh"
            { "knee length", 17, 17 },
            { "calf length", 18, 18 },
            { "ankle length", 19, 19 },
            { "floor length", 20, 20 },
            { "rapunzel length", 21, 21 },
            { "rapunzel", 21, 21 },
            { "very long", 12, 15 },
            { "long", 10, 21 },
            { "medium length", 7, 9 },
            { "short", 4, 6 },
        } };

        // Style-category phrases -> bank category codes (legend read from
        // ypsFashion/ypsHairgrowthDatabase.json lines 116-123 of the
        // installed mod; NOT guessed - "bu" is buzzed nape, not bun, and
        // "bm" is broad mohawk, not male).
        struct CategoryPhrase
        {
            const char* phrase;
            const char* categories[3];  // nullptr-terminated (max 2 codes)
        };
        constexpr std::array<CategoryPhrase, 14> kCategoryPhrases = { {
            { "straight", { "st", nullptr } },
            { "curly", { "pe", nullptr } },
            { "permed", { "pe", nullptr } },
            { "perm", { "pe", nullptr } },
            { "braided", { "br", nullptr } },
            { "braids", { "br", nullptr } },
            { "braid", { "br", nullptr } },
            { "ponytails", { "po", nullptr } },
            { "ponytail", { "po", nullptr } },
            { "pinned up", { "po", nullptr } },
            { "buzzed nape", { "bu", nullptr } },
            { "broad mohawk", { "bm", nullptr } },
            { "narrow mohawk", { "nm", nullptr } },
            { "mohawk", { "bm", "nm" } },
        } };

        const std::set<std::string> kKnownCategories{
            "st", "pe", "br", "po", "bu", "bm", "nm"
        };

        [[nodiscard]] std::string ToLower(std::string a_text)
        {
            std::transform(a_text.begin(), a_text.end(), a_text.begin(),
                [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
            return a_text;
        }

        // Lowercase alphanumeric word list, order preserved (same shape as
        // RuleParser's tokenizer - phrases are matched word by word, never
        // by substring, so "long" cannot fire inside "length").
        [[nodiscard]] std::vector<std::string> WordsOf(const std::string& a_text)
        {
            std::vector<std::string> words;
            std::string current;
            for (const char raw : a_text) {
                const unsigned char c = static_cast<unsigned char>(raw);
                if (std::isalnum(c)) {
                    current.push_back(static_cast<char>(std::tolower(c)));
                } else if (!current.empty()) {
                    words.push_back(current);
                    current.clear();
                }
            }
            if (!current.empty()) {
                words.push_back(current);
            }
            return words;
        }

        // "<stage><category>" key -> entry parts. Anything else (the yps
        // folder reuses the stringList shape for color and config lists)
        // returns false and is skipped.
        [[nodiscard]] bool ParseBankKey(const std::string& a_key, int& a_stage,
            std::string& a_category)
        {
            std::size_t i = 0;
            while (i < a_key.size() &&
                   std::isdigit(static_cast<unsigned char>(a_key[i]))) {
                ++i;
            }
            if (i == 0 || i == a_key.size()) {
                return false;
            }
            const int stage = std::stoi(a_key.substr(0, i));
            const auto category = ToLower(a_key.substr(i));
            if (stage < 1 || stage > 21 || !kKnownCategories.contains(category)) {
                return false;
            }
            a_stage = stage;
            a_category = category;
            return true;
        }

        [[nodiscard]] std::string Trimmed(const std::string& a_text)
        {
            const auto first = a_text.find_first_not_of(" \t\r\n");
            if (first == std::string::npos) {
                return {};
            }
            const auto last = a_text.find_last_not_of(" \t\r\n");
            return a_text.substr(first, last - first + 1);
        }

        // The real bank files carry a ';'-comment block AFTER the closing
        // brace (read in "KS Hairdo's.esp.json" lines 65-110) - a strict
        // parse of the whole file fails on that trailing text. Cut the text
        // down to the first balanced top-level object before parsing.
        // Brace counting skips string literals (and their escapes).
        [[nodiscard]] std::string TopLevelObjectOf(const std::string& a_text)
        {
            const auto start = a_text.find('{');
            if (start == std::string::npos) {
                return {};
            }
            int  depth = 0;
            bool inString = false;
            for (std::size_t i = start; i < a_text.size(); ++i) {
                const char c = a_text[i];
                if (inString) {
                    if (c == '\\') {
                        ++i;
                    } else if (c == '"') {
                        inString = false;
                    }
                    continue;
                }
                if (c == '"') {
                    inString = true;
                } else if (c == '{') {
                    ++depth;
                } else if (c == '}') {
                    if (--depth == 0) {
                        return a_text.substr(start, i - start + 1);
                    }
                }
            }
            return {};
        }

        [[nodiscard]] std::string PluginOfFormIdentifier(
            const std::string& a_formIdentifier)
        {
            const auto bar = a_formIdentifier.find('|');
            return bar == std::string::npos ? a_formIdentifier
                                            : a_formIdentifier.substr(0, bar);
        }

        // Collects every distinct stage/category the bank assigns to the
        // installed catalog's hairs (the coverage ServablePhrases advertises).
        void CoveredLabels(const Bank& a_bank,
            const CatalogModel::Catalog& a_catalog, std::set<int>& a_stages,
            std::set<std::string>& a_categories)
        {
            for (const auto& part : a_catalog.headParts) {
                if (part.type != CatalogModel::PartType::kHair ||
                    part.extraPart || !part.playable) {
                    continue;
                }
                if (const auto label =
                        Lookup(a_bank, part.formIdentifier, part.editorID)) {
                    a_stages.insert(label->stages.begin(), label->stages.end());
                    a_categories.insert(label->categories.begin(),
                        label->categories.end());
                }
            }
        }
    }

    std::size_t Bank::EntryCount() const
    {
        std::size_t count = 0;
        for (const auto& [plugin, entries] : plugins) {
            count += entries.size();
        }
        return count;
    }

    void AddBankJson(Bank& a_bank, const std::string& a_pluginFileName,
        const Json& a_document)
    {
        if (!a_document.is_object() || !a_document.contains("stringList") ||
            !a_document["stringList"].is_object()) {
            a_bank.loadLog.push_back(std::format(
                "{}: no stringList object - skipped", a_pluginFileName));
            return;
        }

        std::vector<Entry> entries;
        for (const auto& [key, value] : a_document["stringList"].items()) {
            int         stage = 0;
            std::string category;
            if (!ParseBankKey(key, stage, category) || !value.is_array()) {
                continue;  // color/config lists share the shape - not ours
            }
            for (const auto& item : value) {
                if (!item.is_string()) {
                    continue;
                }
                const auto prefix = ToLower(Trimmed(item.get<std::string>()));
                if (!prefix.empty()) {
                    entries.push_back({ prefix, stage, category });
                }
            }
        }

        if (entries.empty()) {
            a_bank.loadLog.push_back(std::format(
                "{}: no hair length entries - skipped", a_pluginFileName));
            return;
        }
        auto& bucket = a_bank.plugins[ToLower(a_pluginFileName)];
        bucket.insert(bucket.end(), entries.begin(), entries.end());
        ++a_bank.fileCount;
        a_bank.loadLog.push_back(std::format("{}: {} entries",
            a_pluginFileName, entries.size()));
    }

    Bank LoadFromDirectory(const std::string& a_directory)
    {
        Bank bank;

        std::error_code errorCode;
        if (!std::filesystem::is_directory(a_directory, errorCode)) {
            bank.loadLog.push_back(std::format(
                "{} not found - YPS hair bank disabled, name matching only",
                a_directory));
            return bank;
        }

        // Sorted for a deterministic loadLog / entry order.
        std::vector<std::filesystem::path> files;
        for (const auto& dirEntry :
             std::filesystem::directory_iterator(a_directory, errorCode)) {
            if (!dirEntry.is_regular_file()) {
                continue;
            }
            const auto lowered = ToLower(dirEntry.path().filename().string());
            if (lowered.ends_with(".esp.json") ||
                lowered.ends_with(".esm.json") ||
                lowered.ends_with(".esl.json")) {
                files.push_back(dirEntry.path());
            }
        }
        std::sort(files.begin(), files.end());

        for (const auto& file : files) {
            std::ifstream stream(file, std::ios::binary);
            if (!stream) {
                bank.loadLog.push_back(std::format(
                    "{}: cannot open - skipped", file.filename().string()));
                continue;
            }
            std::ostringstream text;
            text << stream.rdbuf();

            const auto object = TopLevelObjectOf(text.str());
            const auto parsed = Json::parse(object, nullptr, false, true);
            if (parsed.is_discarded()) {
                bank.loadLog.push_back(std::format(
                    "{}: not valid JSON - skipped", file.filename().string()));
                continue;
            }

            // "KS Hairdo's.esp.json" -> plugin "KS Hairdo's.esp"
            auto plugin = file.filename().string();
            plugin.resize(plugin.size() - 5);
            AddBankJson(bank, plugin, parsed);
        }

        return bank;
    }

    const Bank& RuntimeBank()
    {
        static Bank           bank;
        static std::once_flag once;
        std::call_once(once, []() {
            bank = LoadFromDirectory("Data/SKSE/Plugins/ypsFashion");
        });
        return bank;
    }

    std::optional<Label> Lookup(const Bank& a_bank,
        const std::string& a_formIdentifier, const std::string& a_editorID)
    {
        const auto plugin =
            ToLower(PluginOfFormIdentifier(a_formIdentifier));
        const auto it = a_bank.plugins.find(plugin);
        if (it == a_bank.plugins.end()) {
            return std::nullopt;
        }

        const auto editor = ToLower(a_editorID);
        std::size_t bestLength = 0;
        for (const auto& entry : it->second) {
            if (entry.prefixLower.size() > bestLength &&
                editor.starts_with(entry.prefixLower)) {
                bestLength = entry.prefixLower.size();
            }
        }
        if (bestLength == 0) {
            return std::nullopt;
        }

        Label label;
        for (const auto& entry : it->second) {
            if (entry.prefixLower.size() == bestLength &&
                editor.starts_with(entry.prefixLower)) {
                label.stages.insert(entry.stage);
                label.categories.insert(entry.category);
            }
        }
        return label;
    }

    std::vector<LengthPhraseInfo> LengthPhrases()
    {
        std::vector<LengthPhraseInfo> out;
        for (const auto& phrase : kLengthPhrases) {
            out.push_back({ phrase.phrase, phrase.minStage, phrase.maxStage });
        }
        return out;
    }

    Request ExtractRequest(std::vector<std::string>& a_keywords,
        std::vector<std::string>& a_notes, bool a_withStyles)
    {
        Request request;

        // Flatten the keywords into one ordered word list so a phrase split
        // across keywords (["shoulder", "length"]) still matches.
        struct Word
        {
            std::string text;
            std::size_t keywordIndex;
            bool        consumed{ false };
        };
        std::vector<Word> words;
        for (std::size_t k = 0; k < a_keywords.size(); ++k) {
            for (auto& word : WordsOf(a_keywords[k])) {
                words.push_back({ std::move(word), k, false });
            }
        }

        // Longest phrase first so "very long" beats "long" and
        // "broad mohawk" beats "mohawk". Both tables are scanned over the
        // word list as contiguous unconsumed runs.
        struct Candidate
        {
            std::vector<std::string> tokens;
            const LengthPhrase*      length;
            const CategoryPhrase*    category;
        };
        std::vector<Candidate> candidates;
        for (const auto& phrase : kLengthPhrases) {
            candidates.push_back({ WordsOf(phrase.phrase), &phrase, nullptr });
        }
        if (a_withStyles) {
            for (const auto& phrase : kCategoryPhrases) {
                candidates.push_back({ WordsOf(phrase.phrase), nullptr, &phrase });
            }
        }
        std::stable_sort(candidates.begin(), candidates.end(),
            [](const Candidate& a_lhs, const Candidate& a_rhs) {
                return a_lhs.tokens.size() > a_rhs.tokens.size();
            });

        std::string firstLengthPhrase;
        for (const auto& candidate : candidates) {
            const auto size = candidate.tokens.size();
            for (std::size_t at = 0; at + size <= words.size(); ++at) {
                bool match = true;
                for (std::size_t j = 0; j < size && match; ++j) {
                    match = !words[at + j].consumed &&
                            words[at + j].text == candidate.tokens[j];
                }
                if (!match) {
                    continue;
                }
                for (std::size_t j = 0; j < size; ++j) {
                    words[at + j].consumed = true;
                }

                if (candidate.length) {
                    const int lo = candidate.length->minStage;
                    const int hi = candidate.length->maxStage;
                    if (!request.HasLength()) {
                        request.minStage = lo;
                        request.maxStage = hi;
                        request.phrases.push_back(candidate.length->phrase);
                        firstLengthPhrase = candidate.length->phrase;
                    } else {
                        // Parenthesized: Windows.h min/max macros leak into
                        // the main target's PCH (known trap, handoff).
                        const int newLo = (std::max)(request.minStage, lo);
                        const int newHi = (std::min)(request.maxStage, hi);
                        if (newLo <= newHi) {
                            request.minStage = newLo;
                            request.maxStage = newHi;
                            request.phrases.push_back(candidate.length->phrase);
                        } else {
                            a_notes.push_back(std::format(
                                "parts.hair: length phrase '{}' conflicts "
                                "with '{}' - keeping the first",
                                candidate.length->phrase, firstLengthPhrase));
                        }
                    }
                } else {
                    for (const char* const* code = candidate.category->categories;
                         *code; ++code) {
                        request.categories.insert(*code);
                    }
                    request.phrases.push_back(candidate.category->phrase);
                }
            }
        }

        if (!request.Active()) {
            return request;
        }

        // Rebuild the keyword list without the consumed words: they are
        // filter constraints now, not name-substring material.
        std::vector<std::string> remaining;
        for (std::size_t k = 0; k < a_keywords.size(); ++k) {
            std::string rebuilt;
            for (const auto& word : words) {
                if (word.keywordIndex == k && !word.consumed) {
                    if (!rebuilt.empty()) {
                        rebuilt.push_back(' ');
                    }
                    rebuilt += word.text;
                }
            }
            if (!rebuilt.empty()) {
                remaining.push_back(std::move(rebuilt));
            }
        }
        a_keywords = std::move(remaining);
        return request;
    }

    std::set<std::string> ServablePhrases(const Bank& a_bank,
        const CatalogModel::Catalog& a_catalog)
    {
        std::set<std::string> phrases;
        if (!a_bank.Loaded()) {
            return phrases;
        }

        std::set<int>         stages;
        std::set<std::string> categories;
        CoveredLabels(a_bank, a_catalog, stages, categories);

        for (const auto& phrase : kLengthPhrases) {
            const bool covered = std::any_of(stages.begin(), stages.end(),
                [&](int a_stage) {
                    return a_stage >= phrase.minStage &&
                           a_stage <= phrase.maxStage;
                });
            if (covered) {
                phrases.insert(phrase.phrase);
            }
        }
        for (const auto& phrase : kCategoryPhrases) {
            for (const char* const* code = phrase.categories; *code; ++code) {
                if (categories.contains(*code)) {
                    phrases.insert(phrase.phrase);
                    break;
                }
            }
        }
        return phrases;
    }
}
