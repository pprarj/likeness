#include "ResultPayload.h"

#include <format>

namespace Likeness::ResultPayload
{
    std::string MorphLabel(const Resolver::ResolvedCustomMorph& a_morph)
    {
        if (a_morph.estimated && a_morph.atLimit) {
            return "estimated, at limit";
        }
        if (a_morph.estimated) {
            return "estimated";
        }
        if (a_morph.atLimit) {
            return "at limit";
        }
        return {};
    }

    Json FromFace(const Resolver::ResolvedFace& a_face,
        const std::vector<std::string>& a_specWarnings,
        const std::vector<std::string>& a_rnamWarnings)
    {
        Json payload;
        payload["race"]   = a_face.raceEditorID;
        payload["sex"]    = a_face.female ? "female" : "male";
        payload["weight"] = a_face.weight;

        auto& parts = payload["parts"] = Json::array();
        for (const auto& part : a_face.headParts) {
            Json entry{ { "slot", part.slot },
                        { "editorID", part.editorID },
                        { "source", part.source } };
            // Candidates that scored, best first; "chosen" indexes into them.
            // Fewer than two = nothing to cycle, so the panel shows no button.
            // K10r (D134): a part asked to show ("with a scar") has no keyword
            // to score; its whole list is the walk of parts.<slot>.pick in the
            // resolver, so all of it is published, score 0 included.
            const bool wholeList = part.source == "asked-to-show";
            auto& candidates = entry["candidates"] = Json::array();
            for (const auto& candidate : part.candidates) {
                if (wholeList || candidate.score > 0) {
                    candidates.push_back({ { "editorID", candidate.editorID },
                                           { "score", candidate.score } });
                }
            }
            entry["chosen"] = part.chosenIndex;
            parts.push_back(std::move(entry));
        }

        if (a_face.hairColorIdentifier) {
            payload["hairColor"] = {
                { "name", a_face.hairColorName },
                { "rgb", std::format("{:06X}", a_face.hairColorRGB.value_or(0)) }
            };
        }

        auto& morphs = payload["morphs"] = Json::array();
        for (std::size_t i = 0; i < 18; ++i) {
            if (a_face.morphs[i] != 0.0f) {
                morphs.push_back({ { "i", i }, { "v", a_face.morphs[i] } });
            }
        }

        auto& customMorphs = payload["customMorphs"] = Json::array();
        for (const auto& morph : a_face.customMorphs) {
            customMorphs.push_back({ { "slider", morph.slider },
                                     { "v", morph.value },
                                     { "origin", morph.origin },
                                     { "estimated", morph.estimated },
                                     { "atLimit", morph.atLimit } });
        }

        auto& tints = payload["tints"] = Json::array();
        for (const auto& tint : a_face.tints) {
            tints.push_back({ { "category", tint.category },
                              { "index", tint.index },
                              { "argb", std::format("{:08X}", tint.colorARGB) } });
        }

        // K10b E1 / E3 (appended): the slots the description removed (the
        // blank variant is in `parts` with source "blank") and the words it
        // used that matched nothing. The panel shows each as one line.
        payload["removed"]   = a_face.removed;
        payload["unmatched"] = a_face.unmatched;

        payload["specWarnings"] = a_specWarnings;
        payload["notes"]        = a_face.notes;
        payload["rnamWarnings"] = a_rnamWarnings;

        auto& unresolved = payload["unresolved"] = Json::array();
        for (const auto& item : a_face.unresolved) {
            unresolved.push_back({ { "attribute", item.attribute },
                                   { "reason", item.reason } });
        }
        return payload;
    }
}
