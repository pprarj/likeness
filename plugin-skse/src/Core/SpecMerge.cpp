#include "SpecMerge.h"

#include <algorithm>
#include <set>
#include <string>
#include <vector>

namespace Likeness::SpecMerge
{
    namespace
    {
        [[nodiscard]] double Clamp11(double a_value)
        {
            // std::clamp, not std::max(std::min(...)): the latter's bare
            // "max"/"min" tokens collide with the Windows.h macros pulled
            // in transitively by PCH.h for this target, expanding into
            // invalid syntax at the "std::" call site.
            return std::clamp(a_value, -1.0, 1.0);
        }

        // json::value(key, default) REQUIRES the json it is called on to be
        // an object - calling it on any other type (a bare string, for
        // instance) throws type_error.306 unconditionally, before key
        // lookup even happens. Confirmed 2026-08-10 (the decision log
        // D033) as a real in-game crash: RuleParser emits an UNREQUESTED
        // parts.<slot> as the bare string "" (its "no preference" shape),
        // and a delta filling that same slot made
        // `baseSlot.value("keywords", ...)` throw on that string - an
        // uncaught C++ exception inside the SKSE task queue, which crashes
        // the whole game, not just this feature. Every place this module
        // treats a JSON value as an object it did not just construct itself
        // goes through this guard first.
        [[nodiscard]] Json AsObject(const Json& a_value)
        {
            return a_value.is_object() ? a_value : Json::object();
        }

        // Union of two "keywords" arrays (arrays of strings): base first,
        // then new delta entries, deduplicated. Non-array / non-string
        // inputs are treated as absent - this module never throws.
        [[nodiscard]] Json UnionKeywords(const Json& a_base, const Json& a_delta)
        {
            std::vector<std::string> ordered;
            std::set<std::string>    seen;
            const auto add = [&](const Json& a_array) {
                if (!a_array.is_array()) {
                    return;
                }
                for (const auto& item : a_array) {
                    if (!item.is_string()) {
                        continue;
                    }
                    auto value = item.get<std::string>();
                    if (seen.insert(value).second) {
                        ordered.push_back(std::move(value));
                    }
                }
            };
            add(a_base);
            add(a_delta);
            return Json(ordered);
        }

        // Sets a_result[key] for every key present in a_delta (object).
        // Keys present only in a_result are left untouched.
        void OverrideKeys(Json& a_result, const Json& a_delta)
        {
            if (!a_delta.is_object()) {
                return;
            }
            for (auto it = a_delta.begin(); it != a_delta.end(); ++it) {
                a_result[it.key()] = it.value();
            }
        }
    }

    Json Merge(const Json& a_base, const Json& a_delta) try
    {
        Json result = a_base.is_object() ? a_base : Json::object();
        const Json delta = a_delta.is_object() ? a_delta : Json::object();

        result["spec"] =
            (result.contains("spec") && result["spec"].is_number())
                ? result["spec"].get<int>()
                : 1;

        // -------------------------------------------------------- identity
        if (delta.contains("identity")) {
            Json identity = AsObject(result.value("identity", Json::object()));
            OverrideKeys(identity, delta["identity"]);
            result["identity"] = identity;
        }

        // ------------------------------------------------------------ shape
        if (delta.contains("shape") && delta["shape"].is_object()) {
            Json shape = AsObject(result.value("shape", Json::object()));
            Json deltaShape = delta["shape"];
            const bool hasAxes = deltaShape.contains("axes") &&
                                  deltaShape["axes"].is_object();
            const bool hasDescriptors = deltaShape.contains("descriptors") &&
                                         deltaShape["descriptors"].is_object();
            if (!hasAxes && !hasDescriptors && !deltaShape.empty()) {
                // Same tolerant fallback as AttrSpec::Spec::Parse: a flat
                // {name: value} shape object (missing the "descriptors"
                // wrapper) is treated as descriptors instead of being
                // silently dropped from the delta.
                deltaShape = Json{ { "descriptors", deltaShape } };
            }
            for (const char* layer : { "axes", "descriptors" }) {
                if (!deltaShape.contains(layer) ||
                    !deltaShape[layer].is_object()) {
                    continue;
                }
                Json layerJson = AsObject(shape.value(layer, Json::object()));
                for (auto it = deltaShape[layer].begin();
                     it != deltaShape[layer].end(); ++it) {
                    if (!it.value().is_number()) {
                        continue;
                    }
                    const double base = layerJson.value(it.key(), 0.0);
                    layerJson[it.key()] =
                        Clamp11(base + it.value().get<double>());
                }
                shape[layer] = layerJson;
            }
            result["shape"] = shape;
        }

        // ------------------------------------------------------------ parts
        if (delta.contains("parts") && delta["parts"].is_object()) {
            Json parts = AsObject(result.value("parts", Json::object()));
            for (auto it = delta["parts"].begin(); it != delta["parts"].end(); ++it) {
                const Json& deltaSlot = it.value();
                // The confirmed 2026-08-10 crash: a base slot the rule
                // parser never touched is a bare string "" (its "no
                // preference" shape), not an object - AsObject turns that
                // into "no prior keywords" instead of throwing.
                Json baseSlot  = AsObject(parts.value(it.key(), Json::object()));
                Json mergedSlot = baseSlot;
                if (deltaSlot.is_object() && deltaSlot.contains("keywords")) {
                    mergedSlot["keywords"] = UnionKeywords(
                        baseSlot.value("keywords", Json::array()),
                        deltaSlot["keywords"]);
                }
                if (deltaSlot.is_object()) {
                    for (auto k = deltaSlot.begin(); k != deltaSlot.end(); ++k) {
                        if (k.key() != "keywords") {
                            mergedSlot[k.key()] = k.value();
                        }
                    }
                    // K10b E1: a later "a long beard" takes back an earlier
                    // "no beard". The sign is a separate key (keywords only
                    // ever union), so the delta's own sign wins, and a delta
                    // that asks for a part without saying `remove` clears it.
                    if (!deltaSlot.contains("remove") &&
                        deltaSlot.contains("keywords") &&
                        deltaSlot["keywords"].is_array() &&
                        !deltaSlot["keywords"].empty() &&
                        mergedSlot.contains("remove")) {
                        mergedSlot["remove"] = false;
                    }
                    // K10q (D133): show and remove are the two opposite
                    // signs; the delta's sign takes back the other one.
                    const auto isTrue = [&](const char* a_key) {
                        return deltaSlot.contains(a_key) && deltaSlot[a_key].is_boolean() &&
                               deltaSlot[a_key].get<bool>();
                    };
                    if (isTrue("show") && !deltaSlot.contains("remove") &&
                        mergedSlot.contains("remove")) {
                        mergedSlot["remove"] = false;
                    }
                    if (isTrue("remove") && !deltaSlot.contains("show") &&
                        mergedSlot.contains("show")) {
                        mergedSlot["show"] = false;
                    }
                }
                parts[it.key()] = mergedSlot;
            }
            result["parts"] = parts;
        }

        // ----------------------------------------------------------- colors
        if (delta.contains("colors")) {
            Json colors = AsObject(result.value("colors", Json::object()));
            OverrideKeys(colors, delta["colors"]);
            result["colors"] = colors;
        }

        // ----------------------------------------------------------- makeup
        if (delta.contains("makeup") && delta["makeup"].is_object()) {
            Json makeup = AsObject(result.value("makeup", Json::object()));
            for (auto it = delta["makeup"].begin(); it != delta["makeup"].end(); ++it) {
                makeup[it.key()] = it.value();  // whole-category replace
            }
            result["makeup"] = makeup;
        }

        // ------------------------------------------------------------ marks
        if (delta.contains("marks") && delta["marks"].is_object()) {
            Json marks = AsObject(result.value("marks", Json::object()));
            for (auto it = delta["marks"].begin(); it != delta["marks"].end(); ++it) {
                const Json& deltaCategory = it.value();
                if (it.key() == "warpaint" && deltaCategory.is_object()) {
                    Json warpaint = AsObject(marks.value("warpaint", Json::object()));
                    if (deltaCategory.contains("keywords")) {
                        warpaint["keywords"] = UnionKeywords(
                            warpaint.value("keywords", Json::array()),
                            deltaCategory["keywords"]);
                    }
                    for (auto k = deltaCategory.begin(); k != deltaCategory.end(); ++k) {
                        if (k.key() != "keywords") {
                            warpaint[k.key()] = k.value();
                        }
                    }
                    marks["warpaint"] = warpaint;
                } else {
                    marks[it.key()] = deltaCategory;  // whole-category replace
                }
            }
            result["marks"] = marks;
        }

        // ------------------------------------------------------- unmatched
        // K10b E3: words the description did not match. Union like keywords,
        // so a refinement adds its own and keeps the earlier ones.
        if (delta.contains("unmatched")) {
            result["unmatched"] = UnionKeywords(
                result.value("unmatched", Json::array()), delta["unmatched"]);
        }

        // Any other top-level key present only in the delta is adopted
        // as-is - never silently dropped (project rule: never discard).
        static const std::set<std::string> kHandled{
            "spec", "identity", "shape", "parts", "colors", "makeup", "marks", "unmatched"
        };
        for (auto it = delta.begin(); it != delta.end(); ++it) {
            if (!kHandled.contains(it.key())) {
                result[it.key()] = it.value();
            }
        }

        return result;
    }
    // Last-resort safety net, not the primary correctness mechanism (the
    // AsObject guards above are): this module runs inside an SKSE task
    // queue callback (Overlay.cpp OnJsDelta) with no engine-side exception
    // boundary above it - ANY uncaught exception here crashes the whole
    // game process, not just this feature (confirmed 2026-08-10, D033). A
    // shape neither this module's author nor the caller anticipated should
    // degrade to "this delta did not apply" (the base spec, unchanged),
    // never to a crash.
    catch (const std::exception&) {
        return a_base.is_object() ? a_base : Json::object();
    }
}
