#include "RuleParser.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <format>
#include <map>
#include <optional>
#include <set>
#include <string_view>

namespace Likeness::RuleParser
{
    namespace
    {
        // ------------------------------------------------------------------
        // Lexicons. Design content (adjustable, same class as the resolver's
        // named-color table D009.7), NOT engine facts. English only - the UI
        // and the spec contract are EN/ASCII (the project rules).
        // ------------------------------------------------------------------

        struct WeightWord { const char* word; double weight; };
        constexpr std::array<WeightWord, 8> kWeightWords{ {
            { "skinny", 15.0 }, { "slim", 25.0 }, { "slender", 25.0 },
            { "thin", 25.0 }, { "athletic", 60.0 }, { "muscular", 85.0 },
            { "heavy", 85.0 }, { "stocky", 75.0 },
        } };

        // Words accepted as color values (passed through to the resolver,
        // whose own color table does the RGB mapping / name matching).
        constexpr std::array<const char*, 18> kColorWords{
            "black", "brown", "blond", "blonde", "red", "ginger", "auburn",
            "white", "grey", "gray", "silver", "blue", "green", "hazel",
            "amber", "dark", "light", "golden"
        };

        constexpr std::array<const char*, 6> kSkinWords{
            "pale", "fair", "tan", "tanned", "dark", "dusky"
        };

        // Shape phrases -> descriptor contributions. Descriptor names are
        // the resolver's kDescriptorTable names (the attribute spec 2.3);
        // signs share that table's ASSUMPTION status (calibration T006).
        struct ShapePhrase { const char* phrase; const char* descriptor; double value; };
        constexpr std::array<ShapePhrase, 64> kShapePhrases{ {
            { "big mouth", "mouth_height", 0.5 },
            { "big mouth", "lip_fullness", 0.3 },
            { "big mouth", "mouth_width", 0.6 },
            { "small mouth", "mouth_height", -0.4 },
            { "small mouth", "mouth_width", -0.4 },
            { "wide mouth", "mouth_height", 0.4 },
            { "wide mouth", "mouth_width", 0.7 },
            { "narrow mouth", "mouth_width", -0.6 },
            { "strong jaw", "jaw_strength", 0.6 },
            { "square jaw", "jaw_strength", 0.5 },
            { "marked jaw", "jaw_strength", 0.5 },
            { "soft jaw", "jaw_strength", -0.4 },
            { "wide jaw", "jaw_width", 0.5 },
            { "narrow jaw", "jaw_width", -0.5 },
            { "high cheekbones", "cheekbone_height", 0.6 },
            { "prominent cheekbones", "cheekbone_prominence", 0.5 },
            { "sunken eyes", "eye_depth", 0.5 },
            { "deep set eyes", "eye_depth", 0.5 },
            { "full lips", "lip_fullness", 0.5 },
            { "thin lips", "lip_fullness", -0.5 },
            { "long nose", "nose_length", 0.5 },
            { "small nose", "nose_length", -0.4 },
            { "long chin", "chin_length", 0.4 },
            { "wide chin", "chin_width", 0.4 },
            // D047 - corpus-backed extended descriptors (CORPUS_ANALYSIS).
            // Same substring-match exposure as the rest of the table
            // ("small eyes" also hits "small eyeshadow"): accepted, matches
            // the existing "sunken eyes"/"deep set eyes" precedent.
            { "wide nose", "nose_width", 0.6 },
            { "broad nose", "nose_width", 0.6 },
            { "narrow nose", "nose_width", -0.6 },
            { "thin nose", "nose_width", -0.5 },
            { "hooked nose", "nose_hook", 0.6 },
            { "aquiline nose", "nose_hook", 0.6 },
            { "roman nose", "nose_hook", 0.5 },
            { "upturned nose", "nose_hook", -0.5 },
            { "button nose", "nose_length", -0.5 },
            { "button nose", "nose_hook", -0.4 },
            { "big eyes", "eye_size", 0.5 },
            { "large eyes", "eye_size", 0.5 },
            { "small eyes", "eye_size", -0.4 },
            { "almond eyes", "eye_shape", 0.5 },
            { "narrow eyes", "eye_shape", 0.6 },
            { "round eyes", "eye_shape", -0.5 },
            { "hooded eyes", "eyelid_droop", 0.6 },
            { "droopy eyes", "eyelid_droop", 0.5 },
            { "sleepy eyes", "eyelid_droop", 0.4 },
            { "thick eyebrows", "brow_thickness", 0.6 },
            { "bushy eyebrows", "brow_thickness", 0.7 },
            { "thin eyebrows", "brow_thickness", -0.5 },
            { "thick brows", "brow_thickness", 0.6 },
            { "bushy brows", "brow_thickness", 0.7 },
            { "thin brows", "brow_thickness", -0.5 },
            { "arched eyebrows", "brow_arch", 0.6 },
            { "arched brows", "brow_arch", 0.6 },
            { "sunken cheeks", "cheek_hollow", 0.6 },
            { "hollow cheeks", "cheek_hollow", 0.6 },
            { "gaunt face", "cheek_hollow", 0.6 },
            { "chubby cheeks", "cheek_hollow", -0.5 },
            { "full cheeks", "cheek_hollow", -0.4 },
            { "pointed chin", "chin_point", 0.6 },
            { "pointy chin", "chin_point", 0.6 },
            { "round chin", "chin_point", -0.4 },
            { "long face", "face_length", 0.5 },
            { "round face", "face_length", -0.4 },
            { "round face", "cheek_hollow", -0.3 },
            { "cupid's bow", "cupids_bow", 0.5 },
            { "cupids bow", "cupids_bow", 0.5 },
        } };

        // K10b E2: a weight word names the BODY. Followed by one of these it
        // names a feature or a cosmetic instead ("thin lips", "heavy
        // freckles", "thin hair"), so it must not move the weight. The shape
        // phrases above already cover the common ones; this list catches the
        // rest of the same shape without listing every adjective + noun.
        constexpr std::array<const char*, 24> kFeatureNouns{
            "lips", "lip", "nose", "eyebrows", "eyebrow", "brows", "brow",
            "eyes", "eye", "hair", "face", "jaw", "chin", "cheeks", "cheek",
            "mouth", "beard", "mustache", "moustache", "eyelashes", "freckles",
            "eyeliner", "makeup", "forehead"
        };

        // K10b E1: the removal sign. "no"/"without" before a scar or facial
        // hair noun, with only these fillers between ("without a scar",
        // "no visible facial scars").
        constexpr std::array<const char*, 2> kNegators{ "no", "without" };
        constexpr std::array<const char*, 6> kNegationFillers{
            "a", "an", "any", "facial", "visible", "noticeable"
        };

        // K10b E3: words that never name anything in the catalog, so they
        // are not worth a "not matched" line.
        constexpr std::array<const char*, 24> kFillerWords{
            "a", "an", "the", "with", "and", "of", "her", "his", "their",
            "its", "she", "he", "they", "has", "have", "had", "is", "are",
            "was", "very", "quite", "rather", "really", "skin"
        };

        [[nodiscard]] std::string ToLower(std::string a_text)
        {
            std::transform(a_text.begin(), a_text.end(), a_text.begin(),
                [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
            return a_text;
        }

        // Lowercase word list, order preserved (positions matter for the
        // color-before-noun heuristic).
        [[nodiscard]] std::vector<std::string> Words(const std::string& a_text)
        {
            std::vector<std::string> words;
            std::string current;
            for (const char raw : a_text) {
                const unsigned char c = static_cast<unsigned char>(raw);
                if (std::isalnum(c)) {
                    current.push_back(
                        static_cast<char>(std::tolower(c)));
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

        template <typename Range>
        [[nodiscard]] bool Contains(const Range& a_range, const std::string& a_word)
        {
            return std::find_if(a_range.begin(), a_range.end(),
                [&](const char* w) { return a_word == w; }) != a_range.end();
        }

        // K10b E2: which word positions sit inside a feature phrase of the
        // shape table ("thin lips" -> both words). Matched word for word,
        // so the table keeps its substring behavior for descriptors only.
        [[nodiscard]] std::vector<bool> ShapePhraseMask(
            const std::vector<std::string>& a_words)
        {
            std::vector<bool> mask(a_words.size(), false);
            for (const auto& entry : kShapePhrases) {
                const auto phraseWords = Words(entry.phrase);
                if (phraseWords.empty() || phraseWords.size() > a_words.size()) {
                    continue;
                }
                for (std::size_t at = 0; at + phraseWords.size() <= a_words.size(); ++at) {
                    if (std::equal(phraseWords.begin(), phraseWords.end(),
                            a_words.begin() + static_cast<std::ptrdiff_t>(at))) {
                        for (std::size_t k = 0; k < phraseWords.size(); ++k) {
                            mask[at + k] = true;
                        }
                    }
                }
            }
            return mask;
        }

        // Nearest color word within a_window positions BEFORE the noun at
        // a_nounIndex ("long blond hair" -> "blond" for noun "hair"). A
        // "dark"/"light" modifier immediately before the matched color word
        // is folded in ("dark brown hair" -> "dark brown", not "brown"
        // alone) - Resolver.cpp's own color table already understands
        // compound names like "dark brown"/"light brown" with distinct RGB
        // values (kNamedColors); the gap was only ever the parser dropping
        // the modifier before it ever reached the resolver. If the
        // resulting compound matches nothing installed, the resolver
        // degrades to UNRESOLVED same as any other color word - never a
        // silent wrong color.
        [[nodiscard]] std::optional<std::string> ColorBefore(
            const std::vector<std::string>& a_words,
            std::size_t a_nounIndex, std::size_t a_window,
            const std::array<const char*, 18>& a_lexicon = kColorWords)
        {
            const std::size_t start =
                a_nounIndex > a_window ? a_nounIndex - a_window : 0;
            for (std::size_t i = a_nounIndex; i-- > start;) {
                if (Contains(a_lexicon, a_words[i])) {
                    if (i > start && a_words[i] != "dark" && a_words[i] != "light" &&
                        (a_words[i - 1] == "dark" || a_words[i - 1] == "light")) {
                        return a_words[i - 1] + " " + a_words[i];
                    }
                    return a_words[i];
                }
            }
            return std::nullopt;
        }

        // K10h (D109): age words -> identity.age. Design content (D109 has
        // the table). "middle aged" is read before "aged" alone.
        struct AgeWord { const char* word; const char* age; };
        constexpr std::array<AgeWord, 11> kAgeWords{ {
            { "young", "young" }, { "youthful", "young" }, { "teen", "young" },
            { "teenage", "young" }, { "teenager", "young" },
            { "mature", "middle" },
            { "weathered", "weathered" },
            { "old", "old" }, { "elderly", "old" }, { "aged", "old" },
            { "elder", "old" },
        } };

        // Nouns that turn an age word into something else ("an old scar",
        // "aged leather"): the word then describes the noun, not the face.
        constexpr std::array<const char*, 6> kAgeBlockingNouns{
            "scar", "scars", "leather", "armor", "armour", "clothes"
        };

        struct AgeHit
        {
            std::string              age;
            std::vector<std::size_t> positions;  // the words that said it
        };

        [[nodiscard]] std::optional<AgeHit> FindAge(const std::vector<std::string>& a_words)
        {
            for (std::size_t i = 0; i < a_words.size(); ++i) {
                const auto& word = a_words[i];
                const bool nextBlocks = i + 1 < a_words.size() &&
                                        Contains(kAgeBlockingNouns, a_words[i + 1]);
                if (word == "middle" && i + 1 < a_words.size() &&
                    (a_words[i + 1] == "aged" || a_words[i + 1] == "age")) {
                    return AgeHit{ "middle", { i, i + 1 } };
                }
                // "30 years old", "a year old" state a number, not a look.
                if (word == "old" && i > 0 &&
                    (a_words[i - 1] == "years" || a_words[i - 1] == "year")) {
                    continue;
                }
                if (nextBlocks) {
                    continue;
                }
                for (const auto& entry : kAgeWords) {
                    if (word == entry.word) {
                        return AgeHit{ entry.age, { i } };
                    }
                }
            }
            return std::nullopt;
        }
    }

    std::optional<std::string> AgeFromText(const std::string& a_text)
    {
        if (const auto hit = FindAge(Words(a_text))) {
            return hit->age;
        }
        return std::nullopt;
    }

    bool HasBodyWeightWord(const std::string& a_text)
    {
        // The substring hints the llm identity sanitizer has always used
        // ("slimmer", "heavyset" still count), now judged word by word so a
        // feature phrase ("thin lips", "heavy eyeliner") does not.
        constexpr std::array<const char*, 10> kHints{
            "weight", "heavy", "muscular", "thin", "slim", "skinny", "frail",
            "slender", "athletic", "stocky"
        };
        const auto words = Words(a_text);
        const auto inShapePhrase = ShapePhraseMask(words);
        for (std::size_t i = 0; i < words.size(); ++i) {
            const bool hinted = std::any_of(kHints.begin(), kHints.end(),
                [&](const char* a_hint) {
                    return words[i].find(a_hint) != std::string::npos;
                });
            if (!hinted) {
                continue;
            }
            const bool featureNext =
                i + 1 < words.size() && Contains(kFeatureNouns, words[i + 1]);
            if (!featureNext && !inShapePhrase[i]) {
                return true;
            }
        }
        return false;
    }

    Result Parse(const std::string& a_description,
                 const ParserVocab::Vocabulary& a_vocab)
    {
        Result result;
        result.spec = Json::object();
        result.spec["spec"] = 1;

        const std::string lowered = ToLower(a_description);
        const auto words = Words(a_description);
        const std::set<std::string> wordSet(words.begin(), words.end());

        // ----------------------------------------------------------- identity
        Json identity = Json::object();

        if (wordSet.contains("female") || wordSet.contains("woman") ||
            wordSet.contains("girl") || wordSet.contains("lady")) {
            identity["sex"] = "female";
        } else if (wordSet.contains("male") || wordSet.contains("man") ||
                   wordSet.contains("guy")) {
            identity["sex"] = "male";
        }

        // Longest race word found as a substring wins ("dark elf" beats
        // "elf"; "nordrace" and "nord" both resolve to the same race later).
        std::string bestRace;
        for (const auto& raceWord : a_vocab.raceWords) {
            if (raceWord.size() > bestRace.size() &&
                lowered.find(raceWord) != std::string::npos) {
                bestRace = raceWord;
            }
        }
        if (!bestRace.empty()) {
            identity["race"] = bestRace;
        }

        // Words that sit inside a feature phrase of the shape table are not
        // body words.
        const std::vector<bool> inShapePhrase = ShapePhraseMask(words);
        const auto isBodyWeightWord = [&](std::size_t a_index) {
            if (inShapePhrase[a_index]) {
                return false;
            }
            return a_index + 1 >= words.size() ||
                   !Contains(kFeatureNouns, words[a_index + 1]);
        };

        for (const auto& [word, weight] : kWeightWords) {
            bool hit = false;
            for (std::size_t i = 0; i < words.size() && !hit; ++i) {
                hit = words[i] == word && isBodyWeightWord(i);
            }
            if (hit) {
                identity["weight"] = weight;
                break;  // first lexicon hit wins - deterministic
            }
        }

        // K10h (D109): age chooses the Complexion in the resolver.
        const auto ageHit = FindAge(words);
        if (ageHit) {
            identity["age"] = ageHit->age;
        }

        if (!identity.empty()) {
            result.spec["identity"] = identity;
        }

        // ------------------------------------------------------------- colors
        Json colors = Json::object();
        for (std::size_t i = 0; i < words.size(); ++i) {
            if (words[i] == "hair") {
                if (const auto color = ColorBefore(words, i, 3)) {
                    colors["hair"] = *color;
                }
            } else if (words[i] == "skin" || words[i] == "complexion") {
                const std::size_t start = i > 3 ? i - 3 : 0;
                for (std::size_t k = i; k-- > start;) {
                    if (Contains(kSkinWords, words[k])) {
                        colors["skin"] = words[k];
                        break;
                    }
                }
            }
        }
        if (!colors.empty()) {
            result.spec["colors"] = colors;
        }

        // -------------------------------------------------------------- parts
        // Two filters, both mandatory:
        // 1. Keywords come ONLY from the installed catalog's vocabulary -
        //    the T007/T008 rule. A description word absent from a slot's
        //    vocabulary is never emitted for that slot.
        // 2. PROXIMITY (T009 lesson): a word only counts for a slot when it
        //    sits within a short window BEFORE that slot's noun in the text
        //    ("long blond hair" -> hair; "blue eyes" -> eyes). Without this,
        //    words leak across slots whenever mod content shares vocabulary
        //    ("blue" is in KS Hairdo's names via 0Bluebird, "nord" is in
        //    vanilla hair editorIDs - the T009 round produced hair keywords
        //    [blue, long, nord] from the eyes color and the race word, and
        //    0Bluebird beat every long hair).
        struct SlotNouns { const char* slot; std::array<const char*, 3> nouns; };
        constexpr std::array<SlotNouns, 5> kSlotNouns{ {
            { "hair",        { "hair", "hairstyle", "haircut" } },
            { "eyes",        { "eyes", "eye", nullptr } },
            { "brows",       { "brows", "eyebrows", "brow" } },
            { "scar",        { "scar", "scars", nullptr } },
            { "facial_hair", { "beard", "mustache", "moustache" } },
        } };
        constexpr std::size_t kKeywordWindow = 3;

        // Positions already explained by something (a removal phrase, a hair
        // bank phrase, a keyword): they never reach the "not matched" line.
        std::vector<bool> consumed(words.size(), false);
        std::set<std::string> unmatched;
        if (ageHit) {
            for (const auto position : ageHit->positions) {
                consumed[position] = true;
            }
        }

        const auto isAnySlotNoun = [&](const std::string& a_word) {
            return std::any_of(kSlotNouns.begin(), kSlotNouns.end(),
                [&](const SlotNouns& a_entry) {
                    return std::any_of(a_entry.nouns.begin(), a_entry.nouns.end(),
                        [&](const char* n) { return n && a_word == n; });
                });
        };

        // K10b E1: "no"/"without" (+ fillers) right before a slot noun.
        // Returns the index of the negator, or npos.
        const auto negatorBefore = [&](std::size_t a_nounIndex) -> std::size_t {
            for (std::size_t back = 1; back <= 3 && back <= a_nounIndex; ++back) {
                const auto& word = words[a_nounIndex - back];
                if (Contains(kNegators, word)) {
                    return a_nounIndex - back;
                }
                if (!Contains(kNegationFillers, word)) {
                    break;
                }
            }
            return std::string::npos;
        };

        Json parts = Json::object();
        for (const auto& [slot, nouns] : kSlotNouns) {
            std::set<std::string> keywords;  // set: sorted, deduplicated
            bool removeSlot = false;
            bool positiveMention = false;  // a noun of the slot NOT negated
            std::vector<std::size_t> positiveNouns;  // where those nouns stand
            bool showNoun = false;  // K10q: "scar", "scars" or "beard" not negated
            const bool isHairSlot = std::string_view(slot) == "hair";
            const bool canRemove = std::string_view(slot) == "scar" ||
                                   std::string_view(slot) == "facial_hair";
            for (std::size_t i = 0; i < words.size(); ++i) {
                const bool isNoun = std::any_of(nouns.begin(), nouns.end(),
                    [&](const char* n) { return n && words[i] == n; });
                if (!isNoun) {
                    continue;
                }
                if (canRemove) {
                    const std::size_t negator = negatorBefore(i);
                    if (negator != std::string::npos) {
                        removeSlot = true;
                        for (std::size_t k = negator; k <= i; ++k) {
                            consumed[k] = true;
                        }
                        continue;  // "no beard" names no beard style
                    }
                    positiveMention = true;
                    positiveNouns.push_back(i);
                    // K10q (D133): the mustache stays out (1.4, BACKLOG).
                    if (words[i] == "scar" || words[i] == "scars" || words[i] == "beard") {
                        showNoun = true;
                    }
                }
                consumed[i] = true;
                const std::size_t start =
                    i > kKeywordWindow ? i - kKeywordWindow : 0;
                for (std::size_t k = start; k < i; ++k) {
                    const auto& word = words[k];
                    // Race words never become part keywords ("nord woman,
                    // ... hair" must not pull HairFemaleNord04 by name).
                    if (a_vocab.raceWords.contains(word)) {
                        continue;
                    }
                    // K10h: a filler word ("and", "with") never names a
                    // style, even when an installed name carries it as a
                    // token ("Pure and Fresh" made "and" a hair keyword,
                    // D109).
                    if (Contains(kFillerWords, word)) {
                        continue;
                    }
                    // Hair has a dedicated colors.hair field (D009.2 - CLFM
                    // tint match); a color word describes TINT, never
                    // head-part STYLE - keep it out of parts.hair.keywords
                    // even if some installed hair name happens to contain
                    // it (mirrors the T009 LLM-mode mistake of putting
                    // "blond" in parts.hair instead of colors.hair - D016).
                    // Not excluded for eyes/brows/scar/facial_hair: those
                    // slots have NO separate color field, so a color word
                    // there (e.g. "blue" for eyes) is legitimately the
                    // part-selection keyword itself.
                    if (isHairSlot && Contains(kColorWords, word)) {
                        continue;
                    }
                    if (a_vocab.SlotHasToken(slot, word)) {
                        keywords.insert(word);
                        consumed[k] = true;
                    }
                }
                // Hair bank phrases (B2): a multi-word length/style phrase
                // ("shoulder length", "very long") in the window before the
                // hair noun is emitted whole - the resolver's bank filter
                // consumes it. The set holds only what installed hairs can
                // serve (YPS bank, measured table or name, K10j), so it adds
                // nothing otherwise. Phrases match word-for-word inside the
                // window, never by substring.
                if (isHairSlot && !a_vocab.hairBankPhrases.empty()) {
                    for (const auto& phrase : a_vocab.hairBankPhrases) {
                        const auto phraseWords = Words(phrase);
                        if (phraseWords.empty() ||
                            phraseWords.size() > i - start) {
                            continue;
                        }
                        for (std::size_t at = start;
                             at + phraseWords.size() <= i; ++at) {
                            if (std::equal(phraseWords.begin(),
                                    phraseWords.end(), words.begin() + at)) {
                                keywords.insert(phrase);
                                for (std::size_t k = 0; k < phraseWords.size(); ++k) {
                                    consumed[at + k] = true;
                                }
                                break;
                            }
                        }
                    }
                }
            }
            if (!keywords.empty()) {
                // A style named for the slot wins over a removal elsewhere
                // in the text ("no beard ... a goatee"): asking for a part
                // is the stronger statement.
                parts[slot] = Json{ { "keywords",
                    std::vector<std::string>(keywords.begin(), keywords.end()) } };
            } else if (removeSlot && !positiveMention) {
                parts[slot] = Json{ { "remove", true } };
            } else if (showNoun && !removeSlot) {
                // K10q (D133): "with a scar", "with a beard" and no style
                // word: ask for a part that shows. Not a keyword "scar" -
                // most scar names never carry the word (...LeftGash).
                parts[slot] = Json{ { "show", true } };
            } else if (removeSlot) {
                // "no beard but a mustache" names the slot both ways: with
                // no style to pick and no certainty, the character's stays.
                // The positive noun ("mustache") is the part of the sentence
                // that wanted something, so it is reported as a word that
                // matched nothing (B13 item 3) - picking a mustache from the
                // description is outside 1.3.
                for (const auto index : positiveNouns) {
                    unmatched.insert(words[index]);
                }
            }
        }

        // K10b E1: one-word and two-word removal forms with no noun to
        // anchor on ("beardless", "scarless", "clean shaven").
        for (std::size_t i = 0; i < words.size(); ++i) {
            const bool facialHairOut =
                words[i] == "beardless" ||
                (words[i] == "clean" && i + 1 < words.size() &&
                 (words[i + 1] == "shaven" || words[i + 1] == "shaved"));
            const bool scarOut = words[i] == "scarless";
            if (facialHairOut && !parts.contains("facial_hair")) {
                parts["facial_hair"] = Json{ { "remove", true } };
            }
            if (scarOut && !parts.contains("scar")) {
                parts["scar"] = Json{ { "remove", true } };
            }
            if (facialHairOut || scarOut) {
                consumed[i] = true;
                if (words[i] == "clean") {
                    consumed[i + 1] = true;
                }
            }
        }

        if (!parts.empty()) {
            result.spec["parts"] = parts;
        }

        // -------------------------------------------------------------- shape
        Json descriptors = Json::object();
        for (const auto& [phrase, descriptor, value] : kShapePhrases) {
            if (lowered.find(phrase) != std::string::npos) {
                descriptors[descriptor] = value;
            }
        }
        if (!descriptors.empty()) {
            result.spec["shape"] = Json{ { "descriptors", descriptors } };
        }

        // ------------------------------------------------------------- makeup
        Json makeup = Json::object();
        for (std::size_t i = 0; i < words.size(); ++i) {
            if (words[i] == "lipstick" || words[i] == "lips") {
                if (const auto color = ColorBefore(words, i, 2)) {
                    makeup["lips"] = Json{ { "color", *color },
                                           { "intensity", 0.5 } };
                }
            } else if (words[i] == "eyeliner") {
                const auto color = ColorBefore(words, i, 2);
                makeup["eyeliner"] = Json{ { "color", color.value_or("black") },
                                           { "intensity", 0.8 } };
            } else if (words[i] == "blush") {
                makeup["cheeks"] = Json{ { "color", "red" },
                                         { "intensity", 0.3 } };
            }
        }
        if (!makeup.empty()) {
            result.spec["makeup"] = makeup;
        }

        // -------------------------------------------------------------- marks
        Json marks = Json::object();
        if (wordSet.contains("freckles") || wordSet.contains("freckled")) {
            double intensity = 0.3;
            if (lowered.find("light freckles") != std::string::npos) {
                intensity = 0.15;
            } else if (lowered.find("heavy freckles") != std::string::npos) {
                intensity = 0.6;
            }
            marks["freckles"] = Json{ { "intensity", intensity } };
        }
        if (lowered.find("warpaint") != std::string::npos ||
            lowered.find("war paint") != std::string::npos) {
            Json warpaint = Json::object();
            warpaint["intensity"] = 0.8;
            for (std::size_t i = 0; i < words.size(); ++i) {
                if (words[i] == "warpaint" || words[i] == "paint") {
                    if (const auto color = ColorBefore(words, i, 3)) {
                        warpaint["color"] = *color;
                    }
                }
            }
            marks["warpaint"] = warpaint;
        }
        if (!marks.empty()) {
            result.spec["marks"] = marks;
        }

        // K10b E3: what stood in front of a slot noun and matched nothing.
        // Only the window before a noun is judged - the same window the
        // keyword harvest reads - so "wavy hair" with no wavy hair
        // installed says so, and a bare adjective elsewhere in the text
        // does not.
        // A color word the spec already carries (colors.hair, colors.skin, a
        // makeup or marks color) was understood even when it sits in front
        // of another slot's noun ("blond hair, blue eyes").
        std::set<std::string> explainedColor;
        const auto addColorWords = [&](const Json& a_value) {
            if (a_value.is_string()) {
                for (const auto& colorWord : Words(a_value.get<std::string>())) {
                    explainedColor.insert(colorWord);
                }
            }
        };
        if (result.spec.contains("colors")) {
            for (const auto& [key, value] : result.spec["colors"].items()) {
                addColorWords(value);
            }
        }
        for (const char* group : { "makeup", "marks" }) {
            if (!result.spec.contains(group)) {
                continue;
            }
            for (const auto& [key, value] : result.spec[group].items()) {
                if (value.is_object() && value.contains("color")) {
                    addColorWords(value["color"]);
                }
            }
        }

        for (const auto& [slot, nouns] : kSlotNouns) {
            const bool isHairSlot = std::string_view(slot) == "hair";
            for (std::size_t i = 0; i < words.size(); ++i) {
                const bool isNoun = std::any_of(nouns.begin(), nouns.end(),
                    [&](const char* n) { return n && words[i] == n; });
                if (!isNoun || negatorBefore(i) != std::string::npos) {
                    continue;
                }
                const std::size_t start =
                    i > kKeywordWindow ? i - kKeywordWindow : 0;
                for (std::size_t k = start; k < i; ++k) {
                    const auto& word = words[k];
                    if (consumed[k] || inShapePhrase[k] || word.size() < 3 ||
                        !std::isalpha(static_cast<unsigned char>(word[0])) ||
                        a_vocab.raceWords.contains(word) ||
                        explainedColor.contains(word) ||
                        Contains(kFillerWords, word) || Contains(kNegators, word) ||
                        Contains(kNegationFillers, word) || isAnySlotNoun(word) ||
                        (isHairSlot && Contains(kColorWords, word)) ||
                        a_vocab.SlotHasToken(slot, word)) {
                        continue;
                    }
                    const bool isWeight = std::any_of(kWeightWords.begin(),
                        kWeightWords.end(), [&](const WeightWord& a_entry) {
                            return word == a_entry.word;
                        });
                    const bool isSex = word == "female" || word == "woman" ||
                        word == "girl" || word == "lady" || word == "male" ||
                        word == "man" || word == "guy";
                    if (!isWeight && !isSex) {
                        unmatched.insert(word);
                    }
                }
            }
        }
        if (!unmatched.empty()) {
            result.spec["unmatched"] =
                std::vector<std::string>(unmatched.begin(), unmatched.end());
        }

        // -------------------------------------------------------------- notes
        result.notes.push_back(std::format(
            "rule parser: {} word(s) read, {} spec section(s) emitted",
            words.size(),
            result.spec.size() - 1 - (result.spec.contains("unmatched") ? 1 : 0)));
        if (!result.spec.contains("parts")) {
            result.notes.push_back(
                "no part keywords matched the installed catalog - slots will "
                "fall back to race defaults (install content packs or name "
                "styles that exist, e.g. from the vocabulary)");
        }

        return result;
    }
}
