#include "Applier.h"

#include "ActorSliders.h"
#include "HairBank.h"
#include "Jslot.h"
#include "KeepCurrent.h"
#include "LiveCatalog.h"
#include "Log.h"
#include "PresetExport.h"
#include "PresetFiles.h"
#include "PresetLifetime.h"
#include "PresetNaming.h"
#include "ResultPayload.h"
#include "Resolver.h"

#include <algorithm>
#include <filesystem>
#include <format>
#include <fstream>
#include <mutex>
#include <sstream>

namespace Likeness::Core::Applier
{
    namespace
    {
        // Tier 2 (live apply) stays OFF until the commit/regen gap resolves
        // (FaceGenApplyMorph address - verification item V011). When it lands,
        // this flag gates the new backend; the .jslot path below remains the
        // fallback either way (SPEC 2.1).
        constexpr bool kLiveApplyEnabled = false;

        constexpr auto kSpecPath    = "Data/SKSE/Plugins/Likeness_Spec.json";
        constexpr auto kPresetDir   = "Data/SKSE/Plugins/CharGen/Presets";

        // Passage or player (Core/PresetLifetime, D111): a passage file is
        // deleted when RaceMenu closes, a player preset never.
        enum class Kind
        {
            kPassage,
            kPlayer,
        };

        // Passage files written since RaceMenu last closed. Written by the
        // pipeline on the game thread, read on close by the menu sink.
        std::mutex             g_ledgerMutex;
        PresetLifetime::Ledger g_ledger;

        // D135: choosing a free name and writing it happen under one lock, so
        // no other write can take the same name in between. Every caller runs
        // on the game thread today (SKSE task queue); the lock keeps the rule
        // true if that ever changes.
        std::mutex g_writeMutex;

        std::filesystem::path PresetPath(const std::string& a_baseName)
        {
            return std::filesystem::path(kPresetDir) / (a_baseName + ".jslot");
        }

        PresetLifetime::FileState StatPreset(const std::string& a_baseName)
        {
            return PresetFiles::Stat(PresetPath(a_baseName));
        }

        void RecordWrite(const std::string& a_baseName, Kind a_kind)
        {
            if (a_kind == Kind::kPlayer) {
                {
                    std::lock_guard lock(g_ledgerMutex);
                    g_ledger.WrotePlayer(a_baseName);
                }
                spdlog::info("[preset] wrote player preset '{}' - it is the player's and stays",
                    a_baseName);
                return;
            }
            const auto state = StatPreset(a_baseName);
            if (!state.exists) {
                spdlog::warn("[preset] wrote passage preset '{}' but cannot read its size and time "
                             "back - it will not be deleted when RaceMenu closes",
                    a_baseName);
                return;
            }
            {
                std::lock_guard lock(g_ledgerMutex);
                g_ledger.WrotePassage(a_baseName, state.stamp);
            }
            spdlog::info("[preset] wrote passage preset '{}' ({} bytes) - deleted when RaceMenu "
                         "closes, unless it is written over before that",
                a_baseName, state.stamp.size);
        }

        bool PresetExists(const std::string& a_baseName)
        {
            std::error_code ec;
            return std::filesystem::exists(PresetPath(a_baseName), ec) && !ec;
        }

        // Save as on a name that is already in the presets folder, without the
        // player's confirmation: nothing is written, the page asks (D111).
        std::string ExistsPayload(const std::string& a_baseName)
        {
            Jslot::Json payload;
            payload["ok"]      = false;
            payload["stage"]   = "exists";
            payload["name"]    = a_baseName;
            payload["message"] = std::format("A preset named '{}' already exists.", a_baseName);
            return payload.dump();
        }

        // UI payload for a failure. `stage` names the pipeline step so the
        // overlay can say where it stopped (contract: the view's
        // LikenessOnResult).
        std::string FailurePayload(const std::string& a_stage, const std::string& a_message)
        {
            Jslot::Json payload;
            payload["ok"]      = false;
            payload["stage"]   = a_stage;
            payload["message"] = a_message;
            return payload.dump();
        }

        // The whole spec-text -> resolver -> .jslot pipeline, parameterized
        // by the preset's base filename (no extension). a_kind says whether
        // the file is passage or the player's. A player preset (Save as) has
        // one name, the sanitized one the player typed. A passage file has a
        // list of candidates (D135): Generate and the hotkey pass
        // Likeness_Resolved, _2 .. _99; the plugin API its ring. The first
        // name that is free - no file, or this menu session's own unchanged
        // write - is written; none free, nothing is written.
        // a_sliders: the character's extended sliders as ActorSliders read
        // them, when this call asked for them (the async entry points).
        // Unset (the hotkey, the API) or not ok: the preset gets only the
        // described sliders, and the note says so.
        std::string RunPipeline(const std::string& a_specJson,
                                 const std::vector<std::string>& a_names,
                                 Kind a_kind,
                                 const std::optional<KeepCurrent::SliderRead>& a_sliders = std::nullopt)
        {
            // K10j (B19): the log is complete when Generate, Random, Save as
            // or the API's preset returns, on every path.
            const Likeness::Core::Log::FlushAtExit flushAtExit;
            spdlog::info("[applier] pipeline start - spec text -> resolver -> preset");

        // ---------------------------------------------------------- spec text
        AttrSpec::Spec spec;
        try {
            spec = AttrSpec::Spec::Parse(Jslot::Json::parse(a_specJson));
        } catch (const std::exception& e) {
            spdlog::error("[applier] spec is not valid JSON: {}", e.what());
            return FailurePayload("spec-parse",
                std::format("spec is not valid JSON: {}", e.what()));
        }
        for (const auto& warning : spec.parseWarnings) {
            spdlog::warn("[applier] spec warning: {}", warning);
        }

        // ------------------------------------------------------- live catalog
        const auto catalog = LiveCatalog::Build();
        if (catalog.races.empty()) {
            spdlog::error("[applier] live catalog has no playable race - aborting");
            return FailurePayload("catalog", "live catalog has no playable race");
        }

        // ------------------------------------------------------------ resolve
        // Optional YPS hair bank (B2): loaded once per process from
        // Data/SKSE/Plugins/ypsFashion. Absent = nullptr = the resolver
        // behaves exactly as before the integration existed.
        const auto& hairBank = HairBank::RuntimeBank();
        static std::once_flag bankLogOnce;
        std::call_once(bankLogOnce, [&]() {
            for (const auto& line : hairBank.loadLog) {
                spdlog::debug("[applier] hair bank: {}", line);
            }
            spdlog::info(
                "[applier] YPS hair bank: {} file(s), {} entries - length/"
                "style phrases {}",
                hairBank.fileCount, hairBank.EntryCount(),
                hairBank.Loaded() ? "enabled" : "disabled (bank not found)");
        });
        // Descriptor packs (B6): same load-once rule. A missing or invalid
        // pack file is an error with its path; the resolver then answers the
        // descriptors it cannot know as unresolved.
        const auto& packs = Packs::RuntimePacks();
        static std::once_flag packsLogOnce;
        std::call_once(packsLogOnce, [&]() {
            for (const auto& line : packs.loadLog) {
                if (packs.Loaded() && line.find("pack '") != std::string::npos) {
                    spdlog::info("[applier] packs: {}", line);
                } else {
                    spdlog::error("[applier] packs: {}", line);
                }
            }
            if (!packs.Loaded()) {
                spdlog::error("[applier] no descriptor pack loaded - shape "
                              "descriptors will not resolve");
            }
            spdlog::info("[applier] hair length table: {} measured hair(s); a hair "
                         "outside it is judged by its name{}",
                packs.HairLengthCount(),
                hairBank.Loaded() ? " (the YPS bank wins where it labels)" : "");
        });
        // What the description does not cite stays as it is on the
        // character (D094): the identity it leaves out is filled from the
        // player before resolving, and everything else it leaves out is put
        // back from the player after. Without a player (main menu) the race
        // defaults fill the gaps, as before.
        auto actor = PresetExport::ReadPlayerFace();
        if (actor && a_sliders && a_sliders->ok) {
            actor->customSliders = a_sliders->sliders;
        }
        std::vector<std::string> identityNotes;
        AttrSpec::Spec resolvedSpec = spec;
        if (actor) {
            resolvedSpec = KeepCurrent::FillIdentity(spec, *actor, catalog, identityNotes);
        } else {
            spdlog::warn("[applier] no player to read - what the description leaves "
                         "out comes from the race defaults");
        }
        auto face = Resolver::Resolve(resolvedSpec, catalog,
            hairBank.Loaded() ? &hairBank : nullptr);
        face.notes.insert(face.notes.begin(), identityNotes.begin(), identityNotes.end());
        if (actor) {
            face = KeepCurrent::Merge(spec, face, *actor, catalog);
        }

        spdlog::info("[applier] resolved: race={} ({}), sex={}, weight={}",
            face.raceEditorID, face.raceIdentifier,
            face.female ? "female" : "male", face.weight);
        for (const auto& part : face.headParts) {
            spdlog::info("[applier]   part {}: {} ({}) [{}]",
                part.slot, part.editorID, part.formIdentifier, part.source);
        }
        // K10j (B19): one line per slot the description asked for, with the
        // candidates and their scores; a hair under a length request also
        // carries its class and where the length came from.
        for (const auto& [slot, request] : spec.parts) {
            if (request.keywords.empty()) {
                continue;
            }
            std::string asked;
            for (const auto& word : request.keywords) {
                asked += (asked.empty() ? "'" : ", '") + word + "'";
            }
            const auto part = std::find_if(face.headParts.begin(), face.headParts.end(),
                [&](const Resolver::ResolvedPart& a_part) { return a_part.slot == slot; });
            if (part == face.headParts.end()) {
                spdlog::info("[applier]   slot {} asked {}: nothing chosen", slot, asked);
                continue;
            }
            std::string candidates;
            for (const auto& candidate : part->candidates) {
                candidates += std::format("{}{}={}{}{}", candidates.empty() ? "" : " | ",
                    candidate.editorID, candidate.score, candidate.length.empty() ? "" : " ",
                    candidate.length);
            }
            spdlog::info("[applier]   slot {} asked {}: {} [{}]; candidates: {}", slot, asked,
                part->editorID, part->source, candidates.empty() ? "none scored" : candidates);
        }
        if (face.hairColorIdentifier) {
            spdlog::info("[applier]   hair color: '{}' {} (#{:06X})",
                face.hairColorName, *face.hairColorIdentifier,
                face.hairColorRGB.value_or(0));
        }
        for (std::size_t i = 0; i < 18; ++i) {
            if (face.morphs[i] != 0.0f) {
                spdlog::info("[applier]   morph[{}] = {:.3f}", i, face.morphs[i]);
            }
        }
        for (const auto& morph : face.customMorphs) {
            spdlog::info("[applier]   custom morph {} = {:.3f} (extended "
                         "slider, applies on RaceMenu preset load){}{}",
                morph.slider, morph.value,
                ResultPayload::MorphLabel(morph).empty() ? "" : " - ",
                ResultPayload::MorphLabel(morph));
        }
        for (const auto& tint : face.tints) {
            spdlog::info("[applier]   tint {}: index={} color={:08X} ({})",
                tint.category, tint.index, tint.colorARGB, tint.texture);
        }
        for (const auto& note : face.notes) {
            spdlog::info("[applier]   note: {}", note);
        }
        for (const auto& item : face.unresolved) {
            spdlog::warn("[applier]   UNRESOLVED {}: {}", item.attribute, item.reason);
        }

        // ------------------------------------- race validity (RNAM, D009.6)
        const auto rnamWarnings = Resolver::RaceValidityWarnings(face, catalog);
        for (const auto& warning : rnamWarnings) {
            spdlog::warn("[applier]   RNAM warning: {}", warning);
        }

        // ------------------------------------------------- write the preset
        if (face.headParts.empty()) {
            spdlog::error("[applier] resolver produced no head parts - preset not written");
            return FailurePayload("resolve", "resolver produced no head parts");
        }
        const auto choices = Resolver::ToWriterChoices(face);
        const auto preset  = Jslot::BuildPreset(choices);

        // Every loaded head part and texture set: the preset may name the
        // character's own parts and head texture, which the live catalog
        // (playable, race-valid parts only) does not list.
        const auto index = PresetExport::BuildInstalledIndex();
        const auto unresolvedRefs = Jslot::FindUnresolvedReferences(preset, index);
        if (!unresolvedRefs.empty()) {
            for (const auto& reference : unresolvedRefs) {
                spdlog::error("[applier] UNRESOLVED reference: {}", reference);
            }
            spdlog::error("[applier] preset NOT written (resolvability gate)");
            return FailurePayload("gate",
                std::format("{} unresolved reference(s) - preset not written "
                            "(see Likeness.log)", unresolvedRefs.size()));
        }

        if (a_names.empty()) {
            spdlog::error("[applier] no preset name to write under - preset not written");
            return FailurePayload("name", "no preset name to write under");
        }
        std::lock_guard writeLock(g_writeMutex);
        std::string     presetBaseName = a_names.front();
        if (a_kind == Kind::kPassage) {
            PresetLifetime::Choice choice;
            {
                std::lock_guard lock(g_ledgerMutex);
                choice = PresetLifetime::ChooseFree(a_names, g_ledger, &StatPreset);
            }
            if (!choice.name) {
                spdlog::error("[preset] '{}' .. '{}': all {} names are presets that are not from "
                              "this menu session - preset not written",
                    a_names.front(), a_names.back(), a_names.size());
                return FailurePayload("name",
                    std::format("Every preset name Likeness can use ('{}' to '{}') is already taken "
                                "by a preset that is not from this RaceMenu session. Nothing was "
                                "saved. Delete or rename some of them in RaceMenu's preset list "
                                "and try again.",
                        a_names.front(), a_names.back()));
            }
            presetBaseName = *choice.name;
            if (choice.skipped > 0) {
                spdlog::info("[preset] '{}' exists and is not from this menu session - using '{}'",
                    a_names.front(), presetBaseName);
            }
        }

        const std::filesystem::path target = PresetPath(presetBaseName);
        std::error_code errorCode;
        std::filesystem::create_directories(target.parent_path(), errorCode);
        if (errorCode) {
            spdlog::error("[applier] create_directories failed: {}", errorCode.message());
            return FailurePayload("write",
                std::format("create_directories failed: {}", errorCode.message()));
        }
        const auto text = preset.ToText();
        std::ofstream outStream(target, std::ios::binary | std::ios::trunc);
        if (!outStream) {
            spdlog::error("[applier] cannot open {} for writing", target.string());
            return FailurePayload("write",
                std::format("cannot open {} for writing", target.string()));
        }
        outStream << text;
        outStream.close();
        RecordWrite(presetBaseName, a_kind);

        spdlog::info(
            "[applier] wrote {} bytes to {} - load '{}' from RaceMenu's "
            "preset list. Live apply is {} (pending a commit/regen address "
            "for in-chargen live preview).",
            text.size(), target.string(), presetBaseName,
            kLiveApplyEnabled ? "ENABLED" : "disabled");

        // -------------------------------------------------------- UI payload
        Jslot::Json payload = ResultPayload::FromFace(face, spec.parseWarnings, rnamWarnings);
        payload["ok"]      = true;
        payload["stage"]   = "done";
        payload["message"] = a_kind == Kind::kPlayer
            ? std::format("Saved as '{}' ({} bytes).", presetBaseName, text.size())
            : std::format("Preset written ({} bytes).", text.size());

        payload["preset"]     = presetBaseName;
        payload["presetPath"] = target.generic_string();
        payload["bytes"]      = text.size();
        return payload.dump();
    }
    }  // namespace

    std::optional<std::string> ReadSpecFileText()
    {
        std::ifstream stream(kSpecPath, std::ios::binary);
        if (!stream) {
            return std::nullopt;
        }
        std::ostringstream text;
        text << stream.rdbuf();
        return text.str();
    }

    std::string ApplySpecJson(const std::string& a_specJson)
    {
        return RunPipeline(a_specJson, PresetLifetime::ResolvedCandidates(), Kind::kPassage);
    }

    std::string ApplySpecJsonPassage(const std::string& a_specJson,
                                     const std::vector<std::string>& a_candidates)
    {
        spdlog::info("[applier] passage preset requested: '{}' first, {} candidate name(s)",
            a_candidates.empty() ? std::string() : a_candidates.front(), a_candidates.size());
        return RunPipeline(a_specJson, a_candidates, Kind::kPassage);
    }

    void ApplySpecJsonAsync(const std::string& a_specJson, std::function<void(std::string)> a_done)
    {
        ActorSliders::Read([specJson = a_specJson, done = std::move(a_done)](KeepCurrent::SliderRead a_read) {
            done(RunPipeline(specJson, PresetLifetime::ResolvedCandidates(), Kind::kPassage,
                std::move(a_read)));
        });
    }

    void ApplySpecJsonNamedAsync(const std::string& a_specJson, const std::string& a_presetName,
                                 bool a_overwrite, std::function<void(std::string)> a_done)
    {
        const auto sanitized = PresetNaming::Sanitize(a_presetName);
        const bool exists    = PresetExists(sanitized);
        spdlog::info("[applier] save-as requested: '{}' -> '{}' (exists {}, overwrite confirmed {})",
            a_presetName, sanitized, exists, a_overwrite);
        if (PresetLifetime::NeedsOverwriteConfirm(exists, a_overwrite)) {
            spdlog::info("[applier] save-as '{}' not written - the page asks the player first",
                sanitized);
            a_done(ExistsPayload(sanitized));
            return;
        }
        ActorSliders::Read([specJson = a_specJson, sanitized, done = std::move(a_done)](
                               KeepCurrent::SliderRead a_read) {
            done(RunPipeline(specJson, std::vector<std::string>{ sanitized }, Kind::kPlayer,
                std::move(a_read)));
        });
    }

    void DeletePassagePresets()
    {
        const Likeness::Core::Log::FlushAtExit flushAtExit;
        std::vector<PresetLifetime::Step> steps;
        {
            std::lock_guard lock(g_ledgerMutex);
            steps = g_ledger.PlanClose(&StatPreset);
            g_ledger.Clear();
        }
        if (steps.empty()) {
            spdlog::info("[preset] RaceMenu closed - no passage preset was written in this session");
            return;
        }
        std::size_t deleted = 0;
        std::size_t kept    = 0;
        std::size_t gone    = 0;
        std::size_t failed  = 0;
        for (const auto& step : steps) {
            switch (step.outcome) {
            case PresetLifetime::Outcome::kDelete: {
                std::error_code ec;
                if (std::filesystem::remove(PresetPath(step.name), ec) && !ec) {
                    ++deleted;
                    spdlog::info("[preset] deleted passage preset '{}'", step.name);
                } else {
                    ++failed;
                    spdlog::warn("[preset] cannot delete passage preset '{}': {}", step.name,
                        ec ? ec.message() : std::string("not removed"));
                }
                break;
            }
            case PresetLifetime::Outcome::kKeptChanged:
                ++kept;
                spdlog::info("[preset] passage preset '{}' kept - it changed after Likeness wrote "
                             "it (saved over from RaceMenu)",
                    step.name);
                break;
            case PresetLifetime::Outcome::kAlreadyGone:
                ++gone;
                break;
            }
        }
        spdlog::info("[preset] RaceMenu closed - passage presets: {} deleted, {} kept (changed), "
                     "{} already gone, {} could not be deleted",
            deleted, kept, gone, failed);
    }

    void RunApplySpec()
    {
        spdlog::info("[applier] hotkey pressed - spec file -> resolver -> preset");

        const auto specText = ReadSpecFileText();
        if (!specText) {
            spdlog::error(
                "[applier] spec file not found: {} - create it (a commented "
                "sample ships with the mod) and press the hotkey again",
                kSpecPath);
            return;
        }
        // The payload is for the overlay; the hotkey path logs everything.
        static_cast<void>(ApplySpecJson(*specText));
    }
}
