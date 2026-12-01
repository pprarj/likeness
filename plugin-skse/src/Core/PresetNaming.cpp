#include "PresetNaming.h"

#include <algorithm>
#include <cctype>

namespace Likeness::PresetNaming
{
    namespace
    {
        constexpr auto kFallback = "Likeness_Saved";

        [[nodiscard]] bool IsAllowed(unsigned char a_c)
        {
            return std::isalnum(a_c) || a_c == ' ' || a_c == '-' || a_c == '_';
        }
    }

    std::string Sanitize(const std::string& a_name, std::size_t a_maxLength)
    {
        std::string kept;
        kept.reserve(a_name.size());
        for (const char c : a_name) {
            const auto uc = static_cast<unsigned char>(c);
            if (IsAllowed(uc)) {
                kept.push_back(c);
            }
            // Everything else (including '.', '/', '\', control chars, any
            // byte >= 0x80) is dropped - not replaced with a placeholder,
            // so accented/unicode input degrades to the ASCII letters it
            // still contains rather than filling up with underscores.
        }

        // Collapse runs of whitespace, trim ends.
        std::string collapsed;
        collapsed.reserve(kept.size());
        bool lastWasSpace = false;
        for (const char c : kept) {
            const bool isSpace = (c == ' ');
            if (isSpace && (lastWasSpace || collapsed.empty())) {
                continue;
            }
            collapsed.push_back(c);
            lastWasSpace = isSpace;
        }
        while (!collapsed.empty() && collapsed.back() == ' ') {
            collapsed.pop_back();
        }

        if (collapsed.size() > a_maxLength) {
            collapsed.resize(a_maxLength);
            while (!collapsed.empty() && collapsed.back() == ' ') {
                collapsed.pop_back();
            }
        }

        if (collapsed.empty() || collapsed[0] == '.' ||
            collapsed.find_first_not_of('-') == std::string::npos) {
            // Empty, would-be-hidden (leading '.' - unreachable today since
            // '.' is filtered above, kept as a defensive check), or nothing
            // but dashes (a name of just "---" is not a useful identifier).
            return kFallback;
        }

        return collapsed;
    }
}
