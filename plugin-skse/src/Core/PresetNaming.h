#pragma once

// Fase 8 - filesystem-safe preset names ("save as", the design spec Fase 8).
// Pure logic, no engine includes - compiles in the offline test harness.

#include <string>

namespace Likeness::PresetNaming
{
    // Turns a player-typed preset name into a filesystem-safe basename (no
    // extension, no path separators): keeps letters, digits, space, dash,
    // underscore; everything else (including '.', '/', '\') is dropped;
    // leading/trailing/collapsed whitespace trimmed; truncated to
    // a_maxLength. Falls back to "Likeness_Saved" when the result would be
    // empty, all-dots (would resolve to "." or ".." once combined with an
    // extension), or the input itself is empty/whitespace-only. Never
    // returns a name starting with '.' (would be a hidden file on most
    // filesystems, and easy to mistake for a typo).
    [[nodiscard]] std::string Sanitize(const std::string& a_name,
                                       std::size_t a_maxLength = 64);
}
