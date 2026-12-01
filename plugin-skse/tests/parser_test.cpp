// Offline unit tests for the Fase 7 deliverable: the description parser.
//
// Covers the catalog-derived vocabulary (the T007/T008 lesson: part keywords
// only ever come from installed content), the deterministic rule parser, and
// the PURE half of the llm backend - most importantly the privacy gate
// (SPEC: nothing leaves the machine without explicit opt-in).
//
// Usage: parser_tests [path-to-Likeness_Catalog.json]
//   The optional argument runs an extra integration pass against the real
//   Fase 1 dump; without it only the self-contained unit tests run.

#include "Core/AttrSpec.h"
#include "Core/CatalogModel.h"
#include "Core/LlmCore.h"
#include "Core/ParserVocab.h"
#include "Core/RuleParser.h"

#include <algorithm>
#include <fstream>
#include <iostream>
#include <string>
#include <vector>

using Likeness::CatalogModel::Catalog;
using Likeness::CatalogModel::ColorEntry;
using Likeness::CatalogModel::HeadPartEntry;
using Likeness::CatalogModel::PartType;
using Likeness::CatalogModel::RaceEntry;
using Json = nlohmann::json;

namespace
{
    int g_failures = 0;
    int g_checks   = 0;

    void Check(bool a_ok, const std::string& a_label)
    {
        ++g_checks;
        std::cout << (a_ok ? "  PASS  " : "  FAIL  ") << a_label << "\n";
        if (!a_ok) {
            ++g_failures;
        }
    }

    template <typename T>
    bool VecContains(const std::vector<T>& a_vec, const T& a_value)
    {
        return std::find(a_vec.begin(), a_vec.end(), a_value) != a_vec.end();
    }

    Catalog FakeCatalog()
    {
        Catalog out;

        const auto part = [](const char* a_id, const char* a_edid,
                              PartType a_type) {
            HeadPartEntry entry;
            entry.formIdentifier = a_id;
            entry.editorID       = a_edid;
            entry.name           = a_edid;
            entry.type           = a_type;
            entry.playable       = true;
            entry.female         = true;
            entry.male           = true;
            return entry;
        };

        out.headParts.push_back(part("KS.esp|000001", "0TifaLong", PartType::kHair));
        // The T009 leak reproducers: hair entries whose names contain an eye
        // color word and the race word.
        out.headParts.push_back(part("KS.esp|000006", "0Bluebird", PartType::kHair));
        out.headParts.push_back(part("Skyrim.esm|000002", "HairFemaleNord04", PartType::kHair));
        // T009 round 3 reproducer: a hair entry whose name contains a COLOR
        // word ("blond" is also in colors.hair's lexicon) - must not leak
        // into parts.hair.keywords even though it is a real vocab token.
        out.headParts.push_back(part("KS.esp|000007", "BlondBraid01", PartType::kHair));
        out.headParts.push_back(part("Skyrim.esm|000003", "FemaleEyesHumanDarkBlue", PartType::kEyes));
        out.headParts.push_back(part("Brows.esp|000004", "CUFemaleBrows09", PartType::kEyebrows));

        // Non-playable entry: its exclusive token must NOT enter the vocab.
        auto hidden = part("Skyrim.esm|000005", "HairSecretUnplayable", PartType::kHair);
        hidden.playable = false;
        out.headParts.push_back(hidden);

        ColorEntry blond;
        blond.formIdentifier = "Skyrim.esm|000010";
        blond.name           = "Dark Blond";
        blond.playable       = true;
        out.colors.push_back(blond);

        RaceEntry nord;
        nord.formIdentifier = "Skyrim.esm|000020";
        nord.editorID       = "NordRace";
        nord.name           = "Nord";
        nord.playable       = true;
        out.races.push_back(nord);

        RaceEntry beast;
        beast.formIdentifier = "Skyrim.esm|000021";
        beast.editorID       = "DragonRace";
        beast.name           = "Dragon";
        beast.playable       = false;
        out.races.push_back(beast);

        return out;
    }
}

int main(int a_argc, char** a_argv)
{
    using namespace Likeness;

    // ------------------------------------------------------------ tokenizer
    std::cout << "[1] tokenizer\n";
    Check(ParserVocab::Tokenize("0TifaLong") ==
              std::vector<std::string>({ "0", "tifa", "long" }),
        "0TifaLong -> 0/tifa/long");
    Check(ParserVocab::Tokenize("HairFemaleNord04") ==
              std::vector<std::string>({ "hair", "female", "nord", "04" }),
        "HairFemaleNord04 -> hair/female/nord/04");
    Check(ParserVocab::Tokenize("CUFemaleBrows09") ==
              std::vector<std::string>({ "cu", "female", "brows", "09" }),
        "CUFemaleBrows09 -> cu/female/brows/09");
    Check(ParserVocab::Tokenize("Dark Blond") ==
              std::vector<std::string>({ "dark", "blond" }),
        "separator split");

    // ----------------------------------------------------------- vocabulary
    std::cout << "[2] vocabulary\n";
    const auto fake = FakeCatalog();
    const auto vocab = ParserVocab::Build(fake);
    Check(vocab.SlotHasToken("hair", "long"), "hair vocab has 'long' (KS entry)");
    Check(vocab.SlotHasToken("hair", "tifa"), "hair vocab has 'tifa'");
    Check(vocab.SlotHasToken("eyes", "blue"), "eyes vocab has 'blue'");
    Check(vocab.SlotHasToken("brows", "09"), "brows vocab keeps digit token '09'");
    Check(!vocab.SlotHasToken("hair", "female"), "stop token filtered");
    Check(!vocab.SlotHasToken("hair", "secret"), "non-playable entry excluded");
    Check(vocab.raceWords.contains("nord") || vocab.raceWords.contains("nordrace"),
        "race words include nord");
    Check(!vocab.raceWords.contains("dragon"), "non-playable race excluded");
    Check(vocab.hairColorNames.contains("dark blond"), "hair color names lowercased");
    const auto context = ParserVocab::ContextBlock(vocab, 10);
    Check(context.find("hair:") != std::string::npos &&
              context.find("tifa") != std::string::npos,
        "context block lists hair tokens");

    // ---------------------------------------------------------- rule parser
    std::cout << "[3] rule parser\n";
    const auto parsed = RuleParser::Parse(
        "A nord woman, long blond hair, blue eyes, strong jaw, pale skin, "
        "light freckles and black eyeliner",
        vocab);
    const auto& spec = parsed.spec;
    Check(spec.value("spec", 0) == 1, "spec version emitted");
    Check(spec.contains("identity") &&
              spec["identity"].value("sex", "") == "female",
        "sex female from 'woman'");
    Check(spec.contains("identity") &&
              spec["identity"].value("race", "").find("nord") == 0,
        "race nord recognized");
    Check(spec.contains("colors") &&
              spec["colors"].value("hair", "") == "blond",
        "hair color 'blond' before 'hair'");
    Check(spec.contains("colors") &&
              spec["colors"].value("skin", "") == "pale",
        "skin 'pale' before 'skin'");
    Check(spec.contains("parts") && spec["parts"].contains("hair") &&
              VecContains(spec["parts"]["hair"]["keywords"]
                              .get<std::vector<std::string>>(),
                  std::string("long")),
        "hair keyword 'long' (exists in catalog vocab)");
    Check(spec.contains("parts") && spec["parts"].contains("eyes") &&
              VecContains(spec["parts"]["eyes"]["keywords"]
                              .get<std::vector<std::string>>(),
                  std::string("blue")),
        "eyes keyword 'blue'");
    Check(spec.contains("shape") &&
              spec["shape"]["descriptors"].value("jaw_strength", 0.0) > 0.0,
        "descriptor jaw_strength from 'strong jaw'");
    Check(spec.contains("marks") && spec["marks"].contains("freckles") &&
              spec["marks"]["freckles"].value("intensity", 0.0) < 0.2,
        "light freckles -> low intensity");
    Check(spec.contains("makeup") && spec["makeup"].contains("eyeliner"),
        "eyeliner detected");

    // 2026-08-10: "dark brown"/"light brown" are real compound colors with
    // their own distinct RGB in Resolver.cpp's kNamedColors - the parser
    // used to drop the "dark"/"light" modifier and pass through "brown"
    // alone, losing the qualifier before it ever reached the resolver.
    {
        const auto darkBrown = RuleParser::Parse(
            "a nord woman with dark brown hair", vocab);
        Check(darkBrown.spec["colors"].value("hair", "") == "dark brown",
            "'dark brown hair' keeps the modifier, not just 'brown'");
        const auto lightBrown = RuleParser::Parse(
            "a nord woman with light brown hair", vocab);
        Check(lightBrown.spec["colors"].value("hair", "") == "light brown",
            "'light brown hair' keeps the modifier, not just 'brown'");
        // Regression guard: a bare color word (no adjacent modifier) is
        // untouched, and "dark"/"light" used alone still works as before.
        const auto plainBlond = RuleParser::Parse(
            "a nord woman with blond hair", vocab);
        Check(plainBlond.spec["colors"].value("hair", "") == "blond",
            "plain 'blond hair' unaffected by the modifier combiner");
        const auto darkAlone = RuleParser::Parse(
            "a nord woman with dark hair", vocab);
        Check(darkAlone.spec["colors"].value("hair", "") == "dark",
            "'dark hair' alone (no base color word) still just 'dark'");
    }

    // T009 regression: slot attribution by proximity. "blue" belongs to the
    // eyes (it precedes "eyes"), and "nord" is the race - neither may leak
    // into hair keywords even though both exist in the hair vocabulary
    // (0Bluebird / HairFemaleNord04).
    {
        const auto hairKeywords =
            spec["parts"]["hair"]["keywords"].get<std::vector<std::string>>();
        Check(!VecContains(hairKeywords, std::string("blue")),
            "T009: eye color does not leak into hair keywords");
        Check(!VecContains(hairKeywords, std::string("nord")),
            "T009: race word does not leak into hair keywords");
        const auto eyeKeywords =
            spec["parts"]["eyes"]["keywords"].get<std::vector<std::string>>();
        Check(!VecContains(eyeKeywords, std::string("light")),
            "T009: 'light' from 'light freckles' does not leak into eyes");
    }

    // T009 round 3 regression: color words never leak into parts.hair even
    // when a real installed hair name contains one ("BlondBraid01" put
    // "blond" in the hair vocabulary on purpose - D016).
    {
        Check(vocab.SlotHasToken("hair", "blond"),
            "sanity: 'blond' IS a real hair vocab token (BlondBraid01)");
        const auto hairKeywordsNow =
            spec["parts"]["hair"]["keywords"].get<std::vector<std::string>>();
        Check(!VecContains(hairKeywordsNow, std::string("blond")),
            "T009 round 3: color word 'blond' does not leak into "
            "parts.hair.keywords despite being a real vocab token");
        Check(spec["colors"].value("hair", "") == "blond",
            "T009 round 3: 'blond' still resolves via colors.hair");
    }

    // The invented word must NOT become a keyword (not in any slot vocab).
    const auto invented = RuleParser::Parse("hair with quantum flux styling", vocab);
    const bool inventedLeaked = invented.spec.contains("parts") &&
        invented.spec["parts"].contains("hair") &&
        (VecContains(invented.spec["parts"]["hair"]["keywords"]
                         .get<std::vector<std::string>>(),
             std::string("quantum")) ||
            VecContains(invented.spec["parts"]["hair"]["keywords"]
                            .get<std::vector<std::string>>(),
                std::string("flux")));
    Check(!inventedLeaked, "words absent from catalog never become keywords");

    // Determinism: same text, same catalog -> byte-identical spec.
    const auto again = RuleParser::Parse(
        "A nord woman, long blond hair, blue eyes, strong jaw, pale skin, "
        "light freckles and black eyeliner",
        vocab);
    Check(again.spec.dump() == spec.dump(), "deterministic output");

    // Output is consumable by the tolerant spec parse without surprises.
    const auto normalized = AttrSpec::Spec::Parse(spec);
    Check(normalized.parseWarnings.empty(), "spec parses with zero warnings");

    // ------------------------------------ B2: hair bank phrases in parsing
    // The set is filled by the runtime from HairBank::ServablePhrases when
    // the YPS banks are installed; here it is set by hand - the rule parser
    // only cares that the phrases exist in the vocabulary.
    std::cout << "[3b] hair bank phrases (B2)\n";
    {
        auto bankVocab = vocab;
        bankVocab.hairBankPhrases = { "shoulder length", "very long", "long",
            "short", "curly", "mohawk" };

        const auto lengths = RuleParser::Parse(
            "a woman with shoulder length hair", bankVocab);
        Check(lengths.spec.contains("parts") &&
                  lengths.spec["parts"].contains("hair") &&
                  VecContains(lengths.spec["parts"]["hair"]["keywords"]
                                  .get<std::vector<std::string>>(),
                      std::string("shoulder length")),
            "multi-word length phrase emitted whole as a hair keyword");

        const auto veryLong =
            RuleParser::Parse("very long red hair", bankVocab);
        Check(veryLong.spec.contains("parts") &&
                  VecContains(veryLong.spec["parts"]["hair"]["keywords"]
                                  .get<std::vector<std::string>>(),
                      std::string("very long")),
            "'very long' phrase emitted from the window before 'hair'");

        // K10j (D116): the round sentence. "blonde" is the hair color, "long" the
        // length; with the phrase served (the table, no bank) "long" reaches
        // parts.hair whole and is not reported as unmatched.
        const auto round = RuleParser::Parse(
            "Young nord female, blonde long hair, no scars, pale skin", bankVocab);
        const bool roundLong = round.spec.contains("parts") &&
            round.spec["parts"].contains("hair") &&
            round.spec["parts"]["hair"]["keywords"].get<std::vector<std::string>>() ==
                std::vector<std::string>{ "long" };
        const bool roundUnmatchedLong = round.spec.contains("unmatched") &&
            VecContains(round.spec["unmatched"].get<std::vector<std::string>>(),
                std::string("long"));
        Check(roundLong && !roundUnmatchedLong,
            "K10j round sentence: parts.hair keywords are exactly ['long']");

        const auto noNoun =
            RuleParser::Parse("a shoulder length dress", bankVocab);
        Check(!noNoun.spec.contains("parts"),
            "phrase without a hair noun nearby emits nothing");

        const auto without =
            RuleParser::Parse("a woman with shoulder length hair", vocab);
        const bool leaked = without.spec.contains("parts") &&
            without.spec["parts"].contains("hair");
        Check(!leaked,
            "no bank -> no phrase set -> pre-B2 behavior unchanged");

        const auto bankBody =
            LlmCore::BuildRequestBody("test-model", "x", bankVocab);
        const std::string bankPrompt =
            bankBody["messages"][0].value("content", "");
        Check(bankPrompt.find("shoulder length") != std::string::npos &&
                  bankPrompt.find("measured hair length") != std::string::npos,
            "llm prompt advertises the bank phrases");
        const auto plainBody =
            LlmCore::BuildRequestBody("test-model", "x", vocab);
        const std::string plainPrompt =
            plainBody["messages"][0].value("content", "");
        Check(plainPrompt.find("curated length") == std::string::npos,
            "llm prompt omits the bank line when no bank is installed");
    }

    // -------------------------------------------------- llm core: privacy
    // ------------------------------------------------ K10b E1: remove sign
    std::cout << "[3c] removal sign (K10b E1)\n";
    {
        const auto removed = [&](const char* a_text, const char* a_slot) {
            const auto result = RuleParser::Parse(a_text, vocab);
            return result.spec.contains("parts") && result.spec["parts"].contains(a_slot) &&
                   result.spec["parts"][a_slot].value("remove", false) &&
                   !result.spec["parts"][a_slot].contains("keywords");
        };
        Check(removed("a nord woman with no scars", "scar"), "'no scars' -> scar remove");
        Check(removed("a nord woman with no scar", "scar"), "'no scar' -> scar remove");
        Check(removed("a nord woman without scars", "scar"), "'without scars' -> scar remove");
        Check(removed("a nord woman without a scar", "scar"), "'without a scar' -> scar remove");
        Check(removed("a nord woman with no visible scars", "scar"),
            "'no visible scars' -> scar remove (filler allowed)");
        Check(removed("a scarless nord woman", "scar"), "'scarless' -> scar remove");
        Check(removed("a nord man, clean shaven", "facial_hair"), "'clean shaven' -> facial_hair remove");
        Check(removed("a nord man, clean-shaven", "facial_hair"), "'clean-shaven' -> facial_hair remove");
        Check(removed("a nord man with no beard", "facial_hair"), "'no beard' -> facial_hair remove");
        Check(removed("a nord man, beardless", "facial_hair"), "'beardless' -> facial_hair remove");
        Check(removed("a nord man with no mustache", "facial_hair"), "'no mustache' -> facial_hair remove");
        Check(removed("a nord man with no moustache", "facial_hair"), "'no moustache' -> facial_hair remove");

        // The negator must be right next to the noun.
        Check(!removed("a nord woman with a scar", "scar"), "a plain 'scar' is not a removal");
        Check(!removed("no one has a scar", "scar"), "'no' far from the noun is not a removal");
        Check(!removed("a nord man with a beard, no hair", "facial_hair"),
            "'no hair' does not remove the beard");
        {
            const auto both = RuleParser::Parse("no beard but a mustache", vocab);
            Check(!both.spec.contains("parts") || !both.spec["parts"].contains("facial_hair"),
                "'no beard but a mustache' names the slot both ways: nothing is removed");
            // K10c (B13 item 3): the words that matched nothing are shown whole.
            const auto words = both.spec.contains("unmatched") ? both.spec["unmatched"] : Json::array();
            const auto listed = [&](const char* a_word) {
                return std::find(words.begin(), words.end(), Json(a_word)) != words.end();
            };
            Check(listed("but") && listed("mustache"),
                "'no beard but a mustache': unmatched lists both 'but' and 'mustache'");
            const auto plain = RuleParser::Parse("no beard", vocab);
            Check(!plain.spec.contains("unmatched"), "a plain 'no beard' lists no unmatched word");
        }
        {
            const auto mixed = RuleParser::Parse("no scars, clean shaven, long blond hair", vocab);
            Check(mixed.spec["parts"]["scar"].value("remove", false) &&
                      mixed.spec["parts"]["facial_hair"].value("remove", false) &&
                      mixed.spec["parts"].contains("hair"),
                "removals and a style in one description");
            Check(!mixed.spec["parts"]["hair"].contains("remove"), "hair never carries remove");
            Check(!mixed.spec.contains("unmatched"),
                "the words of a removal phrase are not 'unmatched'");
        }

        // The sign survives the tolerant spec parse and a bad value warns.
        const auto parsedRemove = AttrSpec::Spec::Parse(
            Json::parse(R"({"parts":{"scar":{"remove":true},"facial_hair":{"remove":"yes"}}})"));
        Check(parsedRemove.parts.at("scar").remove && parsedRemove.parts.at("scar").keywords.empty(),
            "AttrSpec reads parts.scar.remove");
        Check(!parsedRemove.parts.at("facial_hair").remove && parsedRemove.parseWarnings.size() == 1,
            "a non-boolean remove is ignored with one warning");
    }

    // --------------------------------------------- K10q E1: show sign (D133)
    std::cout << "[3c2] show sign: a plain scar or beard (K10q, D133)\n";
    {
        const auto partOf = [&](const char* a_text, const char* a_slot,
                                const ParserVocab::Vocabulary& a_vocab) {
            const auto result = RuleParser::Parse(a_text, a_vocab);
            return (result.spec.contains("parts") && result.spec["parts"].contains(a_slot))
                       ? result.spec["parts"][a_slot]
                       : Json();
        };
        const Json show = Json::parse(R"({"show":true})");
        Check(partOf("khajiit man with a scar", "scar", vocab) == show,
            "'khajiit man with a scar' -> parts.scar = {show:true} (LK10-06)");
        Check(partOf("a nord woman with scars", "scar", vocab) == show,
            "'with scars' -> parts.scar = {show:true}");
        Check(partOf("nord man with a beard", "facial_hair", vocab) == show,
            "'nord man with a beard' -> parts.facial_hair = {show:true}");
        {
            const auto both = RuleParser::Parse("a nord man with a scar and no beard", vocab);
            Check(both.spec.contains("parts") && both.spec["parts"].value("scar", Json()) == show &&
                      both.spec["parts"].value("facial_hair", Json()) == Json::parse(R"({"remove":true})"),
                "'a scar and no beard': scar shows, facial_hair is removed");
        }
        // Unchanged by K10q: removals, the both-ways sentence, the mustache.
        Check(partOf("a nord man with no beard", "facial_hair", vocab) ==
                  Json::parse(R"({"remove":true})"),
            "'no beard' is still only remove");
        Check(partOf("no beard but a mustache", "facial_hair", vocab).is_null(),
            "'no beard but a mustache' still emits no facial_hair");
        Check(partOf("nord man with a mustache", "facial_hair", vocab).is_null(),
            "'with a mustache' emits nothing (the mustache is 1.4, BACKLOG)");
        Check(partOf("nord man with a moustache", "facial_hair", vocab).is_null(),
            "'with a moustache' emits nothing");
        Check(partOf("a scarless nord woman", "scar", vocab) == Json::parse(R"({"remove":true})"),
            "'scarless' is still only remove");

        // A style word the catalog knows: keywords, as before, never show.
        auto braidedCatalog = FakeCatalog();
        HeadPartEntry braided;
        braided.formIdentifier = "Beards.esp|000030";
        braided.editorID       = "BeardBraided01";
        braided.name           = "BeardBraided01";
        braided.type           = PartType::kFacialHair;
        braided.playable       = true;
        braided.male           = true;
        braidedCatalog.headParts.push_back(braided);
        const auto braidedVocab = ParserVocab::Build(braidedCatalog);
        Check(braidedVocab.SlotHasToken("facial_hair", "braided"),
            "control: the braided vocab has 'braided' for facial_hair");
        Check(partOf("a nord man with a braided beard", "facial_hair", braidedVocab) ==
                  Json::parse(R"({"keywords":["braided"]})"),
            "'a braided beard' with 'braided' installed -> keywords, no show");
        {
            const auto plain = RuleParser::Parse("a nord man with a braided beard", vocab);
            Check(partOf("a nord man with a braided beard", "facial_hair", vocab) == show,
                "'a braided beard' with no braided beard installed -> show");
            const auto words = plain.spec.contains("unmatched") ? plain.spec["unmatched"] : Json::array();
            Check(std::find(words.begin(), words.end(), Json("braided")) != words.end(),
                "... and 'braided' is still reported as not matched");
        }

        // AttrSpec reads show: boolean only.
        const auto parsedShow = AttrSpec::Spec::Parse(
            Json::parse(R"({"parts":{"scar":{"show":true},"facial_hair":{"show":"yes"}}})"));
        Check(parsedShow.parts.at("scar").show && !parsedShow.parts.at("scar").remove &&
                  parsedShow.parts.at("scar").keywords.empty(),
            "AttrSpec reads parts.scar.show");
        Check(!parsedShow.parts.at("facial_hair").show && parsedShow.parseWarnings.size() == 1,
            "a non-boolean show is ignored with one warning");
    }

    // ------------------------------------------- K10b E2: weight word edges
    std::cout << "[3d] weight words outside feature phrases (K10b E2)\n";
    {
        const auto weightOf = [&](const char* a_text) -> double {
            const auto result = RuleParser::Parse(a_text, vocab);
            return result.spec.contains("identity") && result.spec["identity"].contains("weight")
                       ? result.spec["identity"]["weight"].get<double>()
                       : -1.0;
        };
        Check(weightOf("a nord woman with thin lips") < 0.0, "'thin lips' does not move the weight");
        Check(weightOf("a nord woman with thin eyebrows and a thin nose") < 0.0,
            "'thin eyebrows' and 'thin nose' do not move the weight");
        Check(weightOf("a nord woman with thin hair") < 0.0, "'thin hair' (feature noun) does not either");
        Check(weightOf("a nord woman with heavy freckles") < 0.0, "'heavy freckles' does not");
        Check(weightOf("a thin nord woman") == 25.0, "bare 'thin' still sets the weight");
        Check(weightOf("a thin nord woman with thin lips") == 25.0,
            "the body 'thin' counts even when a feature 'thin' is also there");
        Check(weightOf("a nord woman with thin lips and a muscular build") == 85.0,
            "another body word beside a feature phrase still counts");
        Check(weightOf("a heavy nord man") == 85.0, "'heavy' as a body word");
        Check(RuleParser::HasBodyWeightWord("slender build"), "HasBodyWeightWord: a body word");
        Check(!RuleParser::HasBodyWeightWord("full thin lips"), "HasBodyWeightWord: a feature phrase");
        Check(RuleParser::HasBodyWeightWord("slimmer"), "HasBodyWeightWord keeps the substring hints");

        // The shape descriptor of the phrase is untouched.
        const auto lips = RuleParser::Parse("thin lips", vocab);
        Check(lips.spec["shape"]["descriptors"].value("lip_fullness", 0.0) < 0.0,
            "'thin lips' still sets lip_fullness");
    }

    // ------------------------------------ K10b E2: neighbouring spellings
    std::cout << "[3e] neighbouring spellings (K10b E2)\n";
    {
        Check(ParserVocab::Canon("wavey") == ParserVocab::Canon("wavy"), "wavey ~ wavy");
        Check(ParserVocab::Canon("scars") == ParserVocab::Canon("scar"), "scars ~ scar");
        Check(ParserVocab::Canon("curlies") == ParserVocab::Canon("curly"), "curlies ~ curly");
        Check(ParserVocab::Canon("braids") == ParserVocab::Canon("braid"), "braids ~ braid");
        Check(ParserVocab::Canon("wave") != ParserVocab::Canon("wavy"), "wave is not wavy");
        Check(ParserVocab::Canon("waves") != ParserVocab::Canon("wavy"), "waves is not wavy");
        Check(ParserVocab::Canon("navy") != ParserVocab::Canon("wavy"), "navy is not wavy");
        Check(ParserVocab::Canon("grey") != ParserVocab::Canon("gray"), "no guessing between grey and gray");
        Check(ParserVocab::Canon("ass") == "ass" && ParserVocab::Canon("his") == "his",
            "short words and -ss/-is endings are left alone");

        auto catalog = FakeCatalog();
        HeadPartEntry wavey;
        wavey.formIdentifier = "BDO.esp|000001";
        wavey.editorID       = "_BDO_Wavey";
        wavey.name           = "_BDO_Wavey";
        wavey.type           = PartType::kHair;
        wavey.playable       = true;
        wavey.female         = true;
        wavey.male           = true;
        catalog.headParts.push_back(wavey);
        const auto spellVocab = ParserVocab::Build(catalog);
        Check(spellVocab.SlotHasToken("hair", "wavey"), "the vocab holds the catalog spelling");
        Check(spellVocab.SlotHasToken("hair", "wavy"), "SlotHasToken finds the neighbouring spelling");
        Check(!spellVocab.SlotHasToken("hair", "wave"), "and not a different word");
        const auto wavy = RuleParser::Parse("a nord woman with wavy hair", spellVocab);
        Check(wavy.spec.contains("parts") && wavy.spec["parts"].contains("hair") &&
                  VecContains(wavy.spec["parts"]["hair"]["keywords"].get<std::vector<std::string>>(),
                      std::string("wavy")),
            "'wavy hair' becomes a hair keyword against _BDO_Wavey");
        Check(!wavy.spec.contains("unmatched"), "and is not reported as unmatched");
    }

    // ------------------------------------------ K10b E3: unmatched words
    std::cout << "[3f] words that matched nothing (K10b E3)\n";
    {
        const auto unmatchedOf = [&](const char* a_text) {
            const auto result = RuleParser::Parse(a_text, vocab);
            return result.spec.contains("unmatched")
                       ? result.spec["unmatched"].get<std::vector<std::string>>()
                       : std::vector<std::string>{};
        };
        Check(unmatchedOf("a nord woman with wavy hair") == std::vector<std::string>({ "wavy" }),
            "'wavy hair' with no wavy hair installed -> unmatched wavy");
        Check(unmatchedOf("a nord woman with long hair").empty(), "a matched word is not reported");
        Check(unmatchedOf("a nord woman with long blond hair and blue eyes").empty(),
            "a hair color before 'hair' and a matched eye color are not reported");
        Check(unmatchedOf("a nord woman with blond hair and green eyes") ==
                  std::vector<std::string>({ "green" }),
            "the hair color word 'blond' is explained; 'green' eyes with no green eye part is not");
        Check(unmatchedOf("a thin nord woman with thin brows").empty(),
            "a weight word and a shape-phrase word are not reported");
        Check(unmatchedOf("tall nord woman").empty(), "no slot noun, nothing to judge");
        Check(unmatchedOf("nord woman, no scars").empty(), "a removal is not 'unmatched'");
        Check(RuleParser::Parse("a nord woman with quantum flux hair", vocab).spec.contains("unmatched"),
            "invented words are reported (and still never become keywords)");

        const auto parsedSpec = AttrSpec::Spec::Parse(
            Json::parse(R"({"unmatched":["wavy","  "]})"));
        Check(parsedSpec.unmatched.size() >= 1 && parsedSpec.unmatched[0] == "wavy" &&
                  parsedSpec.parseWarnings.empty(),
            "AttrSpec carries unmatched without a warning");
    }

    // ------------------------------------------- K10b: llm side reconcilers
    std::cout << "[3g] llm removal, weight and unmatched (K10b)\n";
    {
        std::vector<std::string> notes;
        const auto rules = RuleParser::Parse("a nord man with no scars, clean shaven", vocab).spec;

        // The rules saw an explicit "no <part>": the sign is set and the
        // model's keywords for the slot go.
        const auto llm = Json::parse(
            R"({"spec":1,"parts":{"facial_hair":{"keywords":["no","beard"]},"hair":{"keywords":["long"]}}})");
        const auto fixed = LlmCore::ReconcileRemovals(llm, rules,
            "a nord man with no scars, clean shaven", notes);
        Check(fixed["parts"]["facial_hair"] == Json::parse(R"({"remove":true})"),
            "rules removal replaces the model's keywords for the slot");
        Check(fixed["parts"]["scar"] == Json::parse(R"({"remove":true})"),
            "a removal only the rules saw is added");
        Check(fixed["parts"]["hair"]["keywords"][0] == "long", "other slots are untouched");

        // A model-made sign needs a part word and an absence cue in the text.
        notes.clear();
        const auto modelOnly = Json::parse(R"({"parts":{"scar":{"remove":true}}})");
        const auto kept = LlmCore::ReconcileRemovals(modelOnly, Json::object(),
            "a face without any scarring", notes);
        Check(kept["parts"]["scar"].value("remove", false), "model remove kept when the text supports it");
        notes.clear();
        const auto invented = LlmCore::ReconcileRemovals(modelOnly, Json::object(),
            "a nord woman with blue eyes", notes);
        Check(!invented.contains("parts"), "model remove with no support in the text is dropped");
        Check(!notes.empty(), "and the drop is noted");
        const auto wrongSlot = LlmCore::ReconcileRemovals(
            Json::parse(R"({"parts":{"hair":{"remove":true}}})"), Json::object(), "no hair", notes);
        Check(!(wrongSlot.contains("parts") && wrongSlot["parts"].contains("hair") &&
                    wrongSlot["parts"]["hair"].contains("remove")),
            "remove on hair is dropped");

        // Weight: only a body word lets the model's identity.weight stand.
        notes.clear();
        const auto weightLlm = Json::parse(R"({"identity":{"weight":25}})");
        Check(!LlmCore::SanitizeIdentity(weightLlm, "a woman with thin lips", "t", notes)
                   .contains("identity"),
            "llm identity.weight is dropped for 'thin lips'");
        Check(LlmCore::SanitizeIdentity(weightLlm, "a thin woman", "t", notes).contains("identity"),
            "and kept for 'thin'");

        // Unmatched: the rules' words minus what the model turned into keywords.
        const auto rulesWords = RuleParser::Parse("a nord woman with wavy hair and green eyes", vocab).spec;
        const auto withWords = LlmCore::ReconcileUnmatched(
            Json::parse(R"({"parts":{"hair":{"keywords":["wavy"]}},"unmatched":["fake"]})"), rulesWords);
        Check(withWords.contains("unmatched") &&
                  withWords["unmatched"] == Json::parse(R"(["green"])"),
            "the model's keyword counts as matched; its own 'unmatched' is never taken");
        Check(!LlmCore::ReconcileUnmatched(Json::parse(R"({"unmatched":["x"]})"), Json::object())
                   .contains("unmatched"),
            "no rules words, no unmatched key");

        // The request tells the model about the sign.
        const auto body = LlmCore::BuildRequestBody("m", "x", vocab).dump();
        Check(body.find("remove") != std::string::npos, "the schema block names the remove sign");
    }

    std::cout << "[4] llm privacy gate\n";
    Check(LlmCore::IsLoopbackEndpoint("http://127.0.0.1:11434/v1/chat/completions"),
        "127.0.0.1 is loopback");
    Check(LlmCore::IsLoopbackEndpoint("http://localhost:8080/v1"),
        "localhost is loopback");
    Check(LlmCore::IsLoopbackEndpoint("http://[::1]:8080/v1"),
        "[::1] is loopback");
    Check(!LlmCore::IsLoopbackEndpoint("https://api.example.com/v1"),
        "remote host is not loopback");
    Check(!LlmCore::IsLoopbackEndpoint("https://127.0.0.1.evil.com/v1"),
        "127.0.0.1-prefixed hostname is NOT loopback");
    Check(!LlmCore::IsLoopbackEndpoint("ftp://127.0.0.1/x"),
        "unknown scheme is not loopback");
    Check(LlmCore::GateEndpoint("http://127.0.0.1:11434/v1", false).allowed,
        "local endpoint allowed without opt-in");
    Check(!LlmCore::GateEndpoint("https://api.example.com/v1", false).allowed,
        "external endpoint REFUSED without opt-in");
    Check(LlmCore::GateEndpoint("https://api.example.com/v1", true).allowed,
        "external endpoint allowed only with explicit opt-in");

    // ------------------------------------------- llm core: request body
    std::cout << "[5] llm request body\n";
    const auto body = LlmCore::BuildRequestBody("test-model", "a nord woman", vocab);
    Check(body.value("model", "") == "test-model", "model set");
    Check(body.value("stream", true) == false,
        "T009b: request is non-streaming (one full response, not chunked)");
    Check(body.contains("max_tokens") && body["max_tokens"].is_number(),
        "Tarefa 3 gap: max_tokens present (Anthropic's /v1/messages behind "
        "the OpenAI-compat layer requires it; harmless for ollama/OpenAI)");
    Check(body["messages"].size() == 2, "system + user messages");
    const std::string systemPrompt = body["messages"][0].value("content", "");
    Check(systemPrompt.find("tifa") != std::string::npos,
        "system prompt embeds catalog vocabulary");
    Check(systemPrompt.find("NEVER add a key with an empty string") !=
              std::string::npos,
        "T009b: prompt forbids placeholder/empty-string keys");
    Check(systemPrompt.find("MUST be an object") != std::string::npos,
        "T009b: prompt requires makeup/marks entries to be objects");
    Check(systemPrompt.find("NEVER inside parts.hair.keywords") !=
              std::string::npos,
        "T009 round 3: prompt forbids color words in parts.hair.keywords");
    Check(systemPrompt.find("no \"colors.eyes\" key") != std::string::npos,
        "T009 round 3: prompt clarifies there is no colors.eyes field");
    Check(systemPrompt.find("never drop a stated color") != std::string::npos,
        "round 2026-08-09: prompt requires colors.hair/skin when stated");
    Check(body["messages"][1].value("content", "") == "a nord woman",
        "user message is the description");

    // ------------------------------------------- llm core: delta fragment
    // In-game round 2026-08-09: the llm parsed the delta "big mouth" with
    // no context and hallucinated identity.sex=male, which the merge then
    // honored. Two defenses tested here: the delta request carries the
    // current spec, and the sanitizer drops identity keys the adjustment
    // text never mentions (the same contract RuleParser enforces by
    // construction).
    std::cout << "[5b] llm delta request + sanitizer\n";
    const auto deltaBody = LlmCore::BuildDeltaRequestBody(
        "test-model", "big mouth", R"({"identity":{"sex":"female"}})", vocab);
    const std::string deltaSystem = deltaBody["messages"][0].value("content", "");
    Check(deltaSystem.find("ADJUSTMENT") != std::string::npos,
        "delta prompt frames the input as an adjustment");
    Check(deltaSystem.find(R"({"identity":{"sex":"female"}})") !=
              std::string::npos,
        "delta prompt embeds the current spec as context");
    Check(deltaSystem.find("NEVER emit \"identity\"") != std::string::npos,
        "delta prompt forbids unsolicited identity");
    Check(deltaSystem.find("OFFSETS") != std::string::npos,
        "delta prompt declares shape values as offsets");
    Check(deltaBody["messages"][1].value("content", "") == "big mouth",
        "user message is the adjustment");

    {
        std::vector<std::string> notes;
        const auto fragment = Json::parse(
            R"({"identity":{"sex":"male","race":"nord","weight":50},)"
            R"("shape":{"descriptors":{"mouth_height":0.4}}})");
        const auto clean =
            LlmCore::SanitizeDeltaFragment(fragment, "big mouth", notes);
        Check(!clean.contains("identity"),
            "hallucinated identity dropped when 'big mouth' never mentions it");
        Check(clean["shape"]["descriptors"].value("mouth_height", 0.0) == 0.4,
            "non-identity keys pass through untouched");
        Check(notes.size() == 3, "one note per dropped identity key");
    }
    {
        // D095: the full llm parse keeps identity only from words in the
        // text, like the delta - weight changes only with a weight word.
        std::vector<std::string> notes;
        const auto fragment = Json::parse(
            R"({"identity":{"sex":"female","race":"nord","weight":50},)"
            R"("parts":{"hair":{"keywords":["braid"]}}})");
        const auto clean = LlmCore::SanitizeIdentity(
            fragment, "a woman with a braid", "identity sanitizer", notes);
        Check(clean["identity"].value("sex", "") == "female", "full parse: sex kept (woman)");
        Check(!clean["identity"].contains("weight"), "full parse: weight dropped without a weight word");
        Check(!clean["identity"].contains("race"), "full parse: race dropped when never named");
        Check(clean.contains("parts"), "full parse: other categories untouched");
        Check(notes.size() == 2 && notes[0].rfind("identity sanitizer:", 0) == 0,
            "one 'identity sanitizer' note per dropped key");
        std::vector<std::string> notes2;
        const auto athletic = LlmCore::SanitizeIdentity(
            Json::parse(R"({"identity":{"weight":60}})"), "an athletic man",
            "identity sanitizer", notes2);
        Check(athletic["identity"].value("weight", 0.0) == 60.0, "full parse: 'athletic' keeps the weight");
    }
    {
        std::vector<std::string> notes;
        const auto fragment =
            Json::parse(R"({"identity":{"sex":"female","weight":50}})");
        const auto clean = LlmCore::SanitizeDeltaFragment(
            fragment, "make her a woman", notes);
        Check(clean["identity"].value("sex", "") == "female",
            "identity.sex kept when the adjustment mentions it");
        Check(!clean["identity"].contains("weight"),
            "identity.weight still dropped (not mentioned)");
    }
    {
        std::vector<std::string> notes;
        const auto fragment =
            Json::parse(R"({"identity":{"race":"dark elf"}})");
        const auto clean = LlmCore::SanitizeDeltaFragment(
            fragment, "turn her into a dark elf", notes);
        Check(clean["identity"].value("race", "") == "dark elf",
            "identity.race kept when its value appears in the adjustment");
        Check(notes.empty(), "no note when nothing is dropped");
    }
    {
        std::vector<std::string> notes;
        const auto fragment = Json::parse(R"({"colors":{"hair":"red"}})");
        const auto clean = LlmCore::SanitizeDeltaFragment(
            fragment, "redder hair", notes);
        Check(clean == fragment, "fragment without identity is untouched");
    }
    {
        // D030 (2026-08-10): the delta "no scars" made llama3.1 return
        // colors.hair="blond" out of nowhere - colors is override-by-key
        // in SpecMerge, so this silently destroyed a correct base color
        // with no guard catching it (SanitizeDeltaFragment only covered
        // identity at the time). Same risk class as D019's identity fix.
        std::vector<std::string> notes;
        const auto fragment = Json::parse(
            R"({"colors":{"hair":"blond"},)"
            R"("parts":{"facial_hair":{"keywords":["mustache"]}}})");
        const auto clean =
            LlmCore::SanitizeDeltaFragment(fragment, "no scars", notes);
        Check(!clean.contains("colors"),
            "hallucinated colors.hair dropped when 'no scars' never "
            "mentions it (D030)");
        Check(clean["parts"]["facial_hair"]["keywords"][0] == "mustache",
            "sanitizer only touches identity/colors - other hallucinated "
            "keys pass through unexamined (a separate, known residual risk)");
        Check(!notes.empty() &&
                  notes.back().find("colors.hair") != std::string::npos,
            "dropped color is reported in notes");
    }
    {
        std::vector<std::string> notes;
        const auto fragment = Json::parse(
            R"({"colors":{"hair":"blond","skin":"pale"}})");
        const auto clean = LlmCore::SanitizeDeltaFragment(
            fragment, "make the hair blond", notes);
        Check(clean["colors"].value("hair", "") == "blond",
            "colors.hair kept when the adjustment text names it");
        Check(!clean["colors"].contains("skin"),
            "colors.skin dropped - adjustment never mentions 'pale' (D030)");
    }
    {
        // Observed 2026-08-10 (gpt-4o-mini, delta "blue eyes"): the model
        // fused the slot name onto the color word instead of copying it
        // verbatim from the vocabulary - "eyesblue" never matches anything
        // in the catalog, and the eye silently fell back to the race
        // default with no error surfaced.
        std::vector<std::string> notes;
        const auto spec =
            Json::parse(R"({"parts":{"eyes":{"keywords":["eyesblue"]}}})");
        const auto clean = LlmCore::NormalizePartsKeywords(spec, notes);
        Check(clean["parts"]["eyes"]["keywords"][0] == "blue",
            "leading slot-name fusion stripped: eyesblue -> blue");
        Check(!notes.empty() &&
                  notes.back().find("eyesblue") != std::string::npos,
            "normalization is reported in notes");
    }
    {
        std::vector<std::string> notes;
        const auto spec =
            Json::parse(R"({"parts":{"brows":{"keywords":["archedbrows"]}}})");
        const auto clean = LlmCore::NormalizePartsKeywords(spec, notes);
        Check(clean["parts"]["brows"]["keywords"][0] == "arched",
            "trailing slot-name fusion stripped too: archedbrows -> arched");
    }
    {
        std::vector<std::string> notes;
        const auto spec =
            Json::parse(R"({"parts":{"eyes":{"keywords":["blue","green"]}}})");
        const auto clean = LlmCore::NormalizePartsKeywords(spec, notes);
        Check(clean == spec,
            "keywords already clean of the slot name pass through untouched");
        Check(notes.empty(), "no note when nothing was normalized");
    }
    {
        // "nogash" (D035-adjacent, same test round): no case-boundary
        // signal survives lowercasing, and the fused word is not even the
        // slot's own name ("scar"), so this normalization cannot recover
        // it - documented residual gap, not a regression this fix claims
        // to close (V027/B4 - no removal vocabulary at all yet).
        std::vector<std::string> notes;
        const auto spec =
            Json::parse(R"({"parts":{"scar":{"keywords":["nogash"]}}})");
        const auto clean = LlmCore::NormalizePartsKeywords(spec, notes);
        Check(clean["parts"]["scar"]["keywords"][0] == "nogash",
            "fused words that do not contain the slot name are left alone "
            "(out of scope for this fix - see V027/B4)");
    }

    // T011 round 2: "big mouth" came back from the llm as lipstick with no
    // shape at all. The rules backend reads the same text; categories the
    // llm fragment lacks are adopted, never overridden.
    {
        const auto rules = RuleParser::Parse("big mouth", vocab);
        Check(rules.spec.contains("shape") &&
                  rules.spec["shape"]["descriptors"].value("mouth_height", 0.0) > 0.0 &&
                  rules.spec["shape"]["descriptors"].value("lip_fullness", 0.0) > 0.0,
            "rules map 'big mouth' to mouth/lip descriptors");
        // D022: width is a real degree of freedom now (extended sliders).
        Check(rules.spec["shape"]["descriptors"].value("mouth_width", 0.0) > 0.0,
            "rules map 'big mouth' to mouth_width too (D022)");
        const auto wide = RuleParser::Parse("wide mouth", vocab);
        Check(wide.spec["shape"]["descriptors"].value("mouth_width", 0.0) > 0.0,
            "rules map 'wide mouth' to mouth_width (D022)");

        // D047: corpus-backed descriptor vocabulary
        const auto corpus = RuleParser::Parse(
            "hooded eyes, wide nose, pointed chin, sunken cheeks, "
            "arched brows, long face", vocab);
        const auto& d = corpus.spec["shape"]["descriptors"];
        Check(d.value("eyelid_droop", 0.0) > 0.0 &&
                  d.value("nose_width", 0.0) > 0.0 &&
                  d.value("chin_point", 0.0) > 0.0 &&
                  d.value("cheek_hollow", 0.0) > 0.0 &&
                  d.value("brow_arch", 0.0) > 0.0 &&
                  d.value("face_length", 0.0) > 0.0,
            "rules map the D047 phrases to the new descriptors");
        const auto hooked = RuleParser::Parse("aquiline nose", vocab);
        Check(hooked.spec["shape"]["descriptors"].value("nose_hook", 0.0) > 0.0,
            "rules map 'aquiline nose' to nose_hook");
        const auto roundFace = RuleParser::Parse("round face", vocab);
        Check(roundFace.spec["shape"]["descriptors"].value("face_length", 0.0) < 0.0 &&
                  roundFace.spec["shape"]["descriptors"].value("cheek_hollow", 0.0) < 0.0,
            "'round face' shortens the face AND fills the cheeks");

        std::vector<std::string> notes;
        const auto llmFragment =
            Json::parse(R"({"makeup":{"lips":{"color":"red","intensity":0.5}}})");
        const auto adopted = LlmCore::AdoptMissingCategories(
            llmFragment, rules.spec, notes);
        Check(adopted.contains("shape") && adopted.contains("makeup"),
            "missing shape adopted from rules, llm makeup kept");
        Check(!notes.empty() && notes.front().find("shape") != std::string::npos,
            "adoption is reported in notes");

        const auto llmWithShape =
            Json::parse(R"({"shape":{"descriptors":{"mouth_height":0.2}}})");
        std::vector<std::string> notes2;
        const auto untouched = LlmCore::AdoptMissingCategories(
            llmWithShape, rules.spec, notes2);
        Check(untouched["shape"]["descriptors"].value("mouth_height", 0.0) == 0.2,
            "llm-provided category is never overridden by rules");
    }

    // --------------------------------------- llm core: response validation
    std::cout << "[6] llm response validation\n";
    const std::string goodSpec = R"({"spec":1,"identity":{"race":"nord"}})";
    Check(LlmCore::ValidateCompletion(goodSpec).ok, "bare JSON accepted");
    Check(LlmCore::ValidateCompletion(
              "```json\n" + goodSpec + "\n```").ok,
        "fenced JSON accepted");
    Check(LlmCore::ValidateCompletion(
              "Here is the spec:\n" + goodSpec + "\nEnjoy!").ok,
        "prose-wrapped JSON accepted (outermost braces)");
    Check(!LlmCore::ValidateCompletion("no json here at all").ok,
        "no JSON -> rejected with error");
    Check(!LlmCore::ValidateCompletion("{ broken json").ok,
        "broken JSON -> rejected");
    const std::string fullBody = Json{
        { "choices", Json::array({ Json{
            { "message", Json{ { "role", "assistant" },
                               { "content", goodSpec } } } } }) }
    }.dump();
    Check(LlmCore::ValidateCompletion(fullBody).ok,
        "full chat-completions body accepted (content extracted)");

    // 2026-08-10 in-game round: llama3.1 emitted shape descriptor values
    // FLAT under "shape" (skipping the required "descriptors" wrapper) -
    // {"shape":{"jaw_strength":1,"lip_fullness":1}} instead of
    // {"shape":{"descriptors":{...}}}. AttrSpec::Spec::Parse used to drop
    // the entire "shape" block silently (no warning), and
    // AdoptMissingCategories cannot rescue it because "shape" IS present
    // in the llm fragment, just malformed - the category-presence guard
    // never fires. Confirmed by reading Likeness.log from that session
    // (shape lost, zero morphs written, zero warning shown).
    {
        const std::string flatShape =
            R"({"spec":1,"shape":{"jaw_strength":1,"lip_fullness":1}})";
        const auto validated = LlmCore::ValidateCompletion(flatShape);
        Check(validated.ok,
            "flat shape (missing descriptors wrapper) still normalizes ok");
        Check(!validated.warnings.empty() &&
                  validated.warnings.front().find("descriptors") !=
                      std::string::npos,
            "flat shape normalization is reported as a warning, not silent");
        const auto reparsed = AttrSpec::Spec::Parse(Json::parse(flatShape));
        Check(reparsed.descriptors.count("jaw_strength") &&
                  reparsed.descriptors.at("jaw_strength") == 1.0,
            "flat shape.jaw_strength recovered into descriptors");
        Check(reparsed.descriptors.count("lip_fullness") &&
                  reparsed.descriptors.at("lip_fullness") == 1.0,
            "flat shape.lip_fullness recovered into descriptors (the "
            "exact symptom from the in-game round)");
    }
    {
        // A properly-wrapped shape must NOT trigger the flat fallback -
        // regression guard so the tolerant path never double-counts or
        // shadows the normal one.
        const auto wrapped = AttrSpec::Spec::Parse(Json::parse(
            R"({"shape":{"descriptors":{"jaw_strength":0.4}}})"));
        Check(wrapped.descriptors.size() == 1 &&
                  wrapped.descriptors.at("jaw_strength") == 0.4,
            "properly-wrapped shape.descriptors is untouched by the fallback");
    }
    {
        // Prompt reinforcement (defense in depth alongside the tolerant
        // parse, same doctrine as every other llm schema violation on
        // this project): the model is told explicitly what shape of
        // shape.descriptors' nesting.
        const auto body = LlmCore::BuildRequestBody("test-model", "x", vocab);
        const std::string system = body["messages"][0].value("content", "");
        Check(system.find("descriptor names placed directly under") !=
                  std::string::npos,
            "prompt warns against flat shape (2026-08-10 finding)");
    }

    // --------------------------------------------- integration (real dump)
    if (a_argc > 1) {
        std::cout << "[7] integration: real catalog dump\n";
        std::ifstream stream(a_argv[1], std::ios::binary);
        if (stream) {
            const auto dump = Json::parse(stream);
            const auto real = CatalogModel::LoadFromDumpJson(dump);
            const auto realVocab = ParserVocab::Build(real);
            Check(!realVocab.slots.empty(), "real vocab built");
            Check(realVocab.raceWords.contains("nordrace") ||
                      realVocab.raceWords.contains("nord"),
                "real vocab has nord race");
            const auto realParsed = RuleParser::Parse(
                "nord woman with long hair and blue eyes", realVocab);
            Check(realParsed.spec.contains("parts") &&
                      realParsed.spec["parts"].contains("eyes"),
                "real dump: eyes keywords matched");
            const bool hairLongInVocab = realVocab.SlotHasToken("hair", "long");
            const bool hairEmitted = realParsed.spec.contains("parts") &&
                realParsed.spec["parts"].contains("hair");
            Check(hairEmitted == hairLongInVocab,
                hairLongInVocab
                    ? "real dump: 'long' in vocab -> hair keywords emitted"
                    : "real dump: 'long' absent -> no hair keywords (vanilla case)");
        } else {
            std::cout << "  (dump not readable - skipped)\n";
        }
    } else {
        std::cout << "[7] integration: no dump path given - skipped\n";
    }

    // ------------------------------------------------------------- K10h
    std::cout << "[K10h] age words, unmet hair words, filler words\n";
    {
        // The Lifecast round (D109): no installed hair carries "long".
        auto noLongCatalog = FakeCatalog();
        std::erase_if(noLongCatalog.headParts, [](const HeadPartEntry& a_part) {
            return a_part.editorID == "0TifaLong";
        });
        const auto noLong = ParserVocab::Build(noLongCatalog);
        const auto round = RuleParser::Parse(
            "Young nord female, blonde long hair, no scars, pale skin", noLong).spec;
        Check(round.contains("identity") && round["identity"].value("age", "") == "young",
            "'Young nord female' -> identity.age young");
        Check(round.contains("colors") && round["colors"].value("hair", "") == "blonde",
            "'blonde long hair' -> colors.hair blonde");
        Check(round.contains("unmatched") &&
                  VecContains(round["unmatched"].get<std::vector<std::string>>(), std::string("long")),
            "'long' with no long hair installed -> listed as not matched");
        Check(!round.contains("unmatched") ||
                  !VecContains(round["unmatched"].get<std::vector<std::string>>(), std::string("young")),
            "'young' is understood, never listed as not matched");

        const auto ageOf = [&](const char* a_text) {
            const auto spec = RuleParser::Parse(a_text, vocab).spec;
            return spec.contains("identity") ? spec["identity"].value("age", "") : std::string();
        };
        Check(ageOf("an old woman") == "old", "'old' -> old");
        Check(ageOf("an elderly man") == "old", "'elderly' -> old");
        Check(ageOf("a middle-aged nord") == "middle", "'middle-aged' -> middle, not old");
        Check(ageOf("a mature woman") == "middle", "'mature' -> middle");
        Check(ageOf("a weathered face") == "weathered", "'weathered' -> weathered");
        Check(ageOf("a youthful elf") == "young", "'youthful' -> young");
        Check(ageOf("a woman 30 years old").empty(), "'30 years old' is a number, not a look");
        Check(ageOf("an old scar on the cheek").empty(), "'old scar' describes the scar");
        Check(ageOf("a nord woman").empty(), "no age word -> no identity.age");
        Check(RuleParser::AgeFromText("young and pretty") == std::optional<std::string>("young"),
            "AgeFromText shares the table");

        // "Pure and Fresh": a hair whose name has the token "and".
        auto andCatalog = FakeCatalog();
        HeadPartEntry pure;
        pure.formIdentifier = "KS.esp|012695";
        pure.editorID       = "0PureandFresh";
        pure.name           = "Pure and Fresh";
        pure.type           = PartType::kHair;
        pure.playable       = true;
        pure.female         = true;
        pure.male           = true;
        andCatalog.headParts.push_back(pure);
        const auto andVocab = ParserVocab::Build(andCatalog);
        const auto andSpec = RuleParser::Parse("black and long hair", andVocab).spec;
        const auto hairKeywords = andSpec.contains("parts") && andSpec["parts"].contains("hair")
            ? andSpec["parts"]["hair"].value("keywords", std::vector<std::string>{})
            : std::vector<std::string>{};
        Check(!VecContains(hairKeywords, std::string("and")),
            "'and' never becomes a hair keyword, even with 'Pure and Fresh' installed");
        Check(VecContains(hairKeywords, std::string("long")), "'long' still does");

        // The identity.age contract.
        const auto parsedAge = AttrSpec::Spec::Parse(Json::parse(R"({"identity":{"age":"old"}})"));
        Check(parsedAge.age && *parsedAge.age == "old", "AttrSpec reads identity.age");
        const auto badAge = AttrSpec::Spec::Parse(Json::parse(R"({"identity":{"age":"ancient"}})"));
        Check(!badAge.age && !badAge.parseWarnings.empty(), "an unknown age value is a warning");
    }

    std::cout << (g_failures == 0 ? "ALL PASS" : "FAILURES") << " ("
              << (g_checks - g_failures) << "/" << g_checks << " checks)\n";
    return g_failures == 0 ? 0 : 1;
}
