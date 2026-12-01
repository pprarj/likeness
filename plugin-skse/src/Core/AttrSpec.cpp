#include "AttrSpec.h"

#include <algorithm>
#include <format>

namespace Likeness::AttrSpec
{
    namespace
    {
        double ClampedNumber(const Json& a_value, double a_lo, double a_hi, double a_fallback)
        {
            if (!a_value.is_number()) {
                return a_fallback;
            }
            return std::clamp(a_value.get<double>(), a_lo, a_hi);
        }

        std::vector<std::string> StringList(const Json& a_value, std::vector<std::string>& a_warnings,
            const std::string& a_where)
        {
            std::vector<std::string> out;
            if (!a_value.is_array()) {
                a_warnings.push_back(a_where + ": expected an array of strings");
                return out;
            }
            for (const auto& item : a_value) {
                if (item.is_string()) {
                    out.push_back(item.get<std::string>());
                } else {
                    a_warnings.push_back(a_where + ": non-string entry skipped");
                }
            }
            return out;
        }

        TintRequest ParseTintRequest(const Json& a_value, std::vector<std::string>& a_warnings,
            const std::string& a_where)
        {
            TintRequest out;
            if (!a_value.is_object()) {
                a_warnings.push_back(a_where + ": expected an object");
                return out;
            }
            if (a_value.contains("color") && a_value["color"].is_string()) {
                out.color = a_value["color"].get<std::string>();
            }
            if (a_value.contains("intensity")) {
                out.intensity = ClampedNumber(a_value["intensity"], 0.0, 1.0, 0.0);
            }
            if (a_value.contains("keywords")) {
                out.keywords = StringList(a_value["keywords"], a_warnings, a_where + ".keywords");
            }
            return out;
        }

        void ParseNumberMap(const Json& a_value, std::map<std::string, double>& a_out,
            double a_lo, double a_hi, std::vector<std::string>& a_warnings, const std::string& a_where)
        {
            if (!a_value.is_object()) {
                a_warnings.push_back(a_where + ": expected an object");
                return;
            }
            for (const auto& [key, value] : a_value.items()) {
                if (value.is_number()) {
                    a_out[key] = std::clamp(value.get<double>(), a_lo, a_hi);
                } else {
                    a_warnings.push_back(std::format("{}.{}: non-number value skipped", a_where, key));
                }
            }
        }
    }

    Spec Spec::Parse(const Json& a_root)
    {
        if (!a_root.is_object()) {
            throw std::runtime_error("attribute spec: root must be a JSON object");
        }

        Spec out;

        for (const auto& [key, value] : a_root.items()) {
            if (key == "spec") {
                if (value.is_number_integer()) {
                    out.specVersion = value.get<int>();
                }
            } else if (key == "identity") {
                if (value.is_object()) {
                    if (value.contains("race") && value["race"].is_string()) {
                        out.race = value["race"].get<std::string>();
                    }
                    if (value.contains("sex") && value["sex"].is_string()) {
                        out.sex = value["sex"].get<std::string>();
                    }
                    if (value.contains("weight")) {
                        out.weight = ClampedNumber(value["weight"], 0.0, 100.0, 50.0);
                    }
                    if (value.contains("age")) {
                        const auto& age = value["age"];
                        const std::string text = age.is_string() ? age.get<std::string>() : "";
                        if (text == "young" || text == "middle" || text == "weathered" ||
                            text == "old") {
                            out.age = text;
                        } else {
                            out.parseWarnings.push_back(
                                "identity.age: expected young, middle, weathered or old - ignored");
                        }
                    }
                }
            } else if (key == "shape") {
                if (value.is_object()) {
                    const bool hasAxes = value.contains("axes");
                    const bool hasDescriptors = value.contains("descriptors");
                    if (hasAxes) {
                        ParseNumberMap(value["axes"], out.axes, -1.0, 1.0,
                            out.parseWarnings, "shape.axes");
                    }
                    if (hasDescriptors) {
                        ParseNumberMap(value["descriptors"], out.descriptors, -1.0, 1.0,
                            out.parseWarnings, "shape.descriptors");
                    }
                    if (!hasAxes && !hasDescriptors && !value.empty()) {
                        // Tolerant fallback (observed 2026-08-10): an llm
                        // response emitted shape as a flat {name: value}
                        // map directly, skipping the required
                        // "descriptors" wrapper - shape.descriptors is the
                        // only form the llm prompt ever asks for, so a
                        // flat shape object can only plausibly mean that.
                        // AdoptMissingCategories cannot rescue this (the
                        // "shape" category IS present, just malformed), so
                        // silently dropping it here would lose real
                        // signal the model did provide. Recover it and
                        // say so, instead of a silent full-category loss.
                        out.parseWarnings.push_back(
                            "shape: missing 'descriptors'/'axes' wrapper - "
                            "values placed directly under shape were "
                            "treated as descriptors");
                        ParseNumberMap(value, out.descriptors, -1.0, 1.0,
                            out.parseWarnings, "shape.descriptors");
                    }
                }
            } else if (key == "base") {
                if (value.is_string() && value.get<std::string>() == "new") {
                    out.newFace = true;
                } else if (!value.is_string() || value.get<std::string>() != "current") {
                    out.parseWarnings.push_back(
                        "base: expected \"current\" or \"new\" - \"current\" used");
                }
            } else if (key == "parts") {
                if (value.is_object()) {
                    for (const auto& [slot, request] : value.items()) {
                        PartRequest part;
                        if (request.is_object() && request.contains("keywords")) {
                            part.keywords = StringList(request["keywords"],
                                out.parseWarnings, "parts." + slot + ".keywords");
                        }
                        if (request.is_object() && request.contains("pick")) {
                            const auto& pick = request["pick"];
                            if (pick.is_number_integer() && pick.get<long long>() >= 0 &&
                                pick.get<long long>() < 1000) {
                                part.pick = static_cast<int>(pick.get<long long>());
                            } else {
                                out.parseWarnings.push_back("parts." + slot +
                                    ".pick: expected an integer from 0 to 999 - ignored");
                            }
                        }
                        if (request.is_object() && request.contains("remove")) {
                            if (request["remove"].is_boolean()) {
                                part.remove = request["remove"].get<bool>();
                            } else {
                                out.parseWarnings.push_back("parts." + slot +
                                    ".remove: expected true or false - ignored");
                            }
                        }
                        // K10q (D133): the slot check (scar and facial_hair
                        // only) is the resolver's, as for remove.
                        if (request.is_object() && request.contains("show")) {
                            if (request["show"].is_boolean()) {
                                part.show = request["show"].get<bool>();
                            } else {
                                out.parseWarnings.push_back("parts." + slot +
                                    ".show: expected true or false - ignored");
                            }
                        }
                        out.parts[slot] = std::move(part);
                    }
                }
            } else if (key == "unmatched") {
                out.unmatched = StringList(value, out.parseWarnings, "unmatched");
            } else if (key == "colors") {
                if (value.is_object()) {
                    if (value.contains("hair") && value["hair"].is_string()) {
                        out.hairColor = value["hair"].get<std::string>();
                    }
                    if (value.contains("skin") && value["skin"].is_string()) {
                        out.skinColor = value["skin"].get<std::string>();
                    }
                }
            } else if (key == "makeup") {
                if (value.is_object()) {
                    for (const auto& [category, request] : value.items()) {
                        out.makeup[category] =
                            ParseTintRequest(request, out.parseWarnings, "makeup." + category);
                    }
                }
            } else if (key == "marks") {
                if (value.is_object()) {
                    for (const auto& [category, request] : value.items()) {
                        out.marks[category] =
                            ParseTintRequest(request, out.parseWarnings, "marks." + category);
                    }
                }
            } else {
                out.parseWarnings.push_back("unknown top-level key: " + key);
            }
        }

        return out;
    }
}
