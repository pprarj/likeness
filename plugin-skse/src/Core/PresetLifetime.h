#pragma once

// Which presets Likeness wrote on its own and may take away again (D111).
//
// Two kinds of file land in CharGen\Presets:
//   passage - written without the player naming it: the panel's Generate
//             (Likeness_Resolved), the hotkey path, and every plugin API
//             answer (the Likeness_Lifecast_N ring). They are for loading in
//             the same RaceMenu session and are deleted when it closes.
//   player  - the panel's Save as, with a name the player chose. Never
//             deleted by Likeness.
//
// The ledger remembers each passage file with the size and modification time
// it had right after the write. On close a file is deleted only while both
// still match: a file that differs was written again by someone else (the
// player saving over it from RaceMenu's own preset list) and stays.
//
// A passage write never lands on a file that is not Likeness's own (D135):
// a name is FREE when no file has it, or when the ledger of this menu session
// holds it with the stamp the disk has now. Anything else - a preset the
// player saved, a file left by an older game session or a crash, a passage
// file the player saved over - is someone else's, and the write takes the
// next free name instead.
//
// Pure logic, no engine and no filesystem: the caller passes what the disk
// says. Compiled into the plugin and into preset_lifetime_tests.

#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace Likeness::Core::PresetLifetime
{
    // What the file looked like right after the write.
    struct Stamp
    {
        std::uintmax_t size{ 0 };
        std::int64_t   mtime{ 0 };  // filesystem clock ticks; only compared for equality

        friend bool operator==(const Stamp&, const Stamp&) = default;
    };

    // What the disk says now about one preset name.
    struct FileState
    {
        bool  exists{ false };
        Stamp stamp{};
    };

    enum class Outcome
    {
        kDelete,       // still exactly what Likeness wrote: delete it
        kKeptChanged,  // written again since (size or time differ): keep it
        kAlreadyGone,  // nothing to delete
    };

    struct Step
    {
        std::string name;  // as written, without folder or extension
        Outcome     outcome{ Outcome::kAlreadyGone };
    };

    using StatFn = std::function<FileState(const std::string& a_name)>;

    class Ledger
    {
    public:
        // A passage file was written (again): remember it with its stamp.
        void WrotePassage(const std::string& a_name, const Stamp& a_stamp);

        // The player saved under this name: it is theirs now, even when
        // Likeness had written a passage file of the same name before.
        void WrotePlayer(const std::string& a_name);

        // What closing the menu does to each remembered name, in name order.
        // Does not change the ledger.
        [[nodiscard]] std::vector<Step> PlanClose(const StatFn& a_stat) const;

        // D135: may a passage write go to this name? Yes when the disk has no
        // file by that name, or when this ledger holds the name with exactly
        // the stamp the disk reports (Likeness wrote it in this menu session
        // and nobody touched it since). Letter case does not matter.
        [[nodiscard]] bool IsFree(const std::string& a_name, const FileState& a_disk) const;

        void Clear() { entries_.clear(); }

        [[nodiscard]] std::size_t Size() const { return entries_.size(); }

    private:
        struct Entry
        {
            std::string name;
            Stamp       stamp;
        };

        // Keyed by the lowercase name: the presets folder is on a
        // case-insensitive filesystem, so "likeness_resolved" saved by the
        // player is the same file as "Likeness_Resolved".
        std::map<std::string, Entry> entries_;
    };

    // Lowercase ASCII, the ledger's key.
    [[nodiscard]] std::string Key(const std::string& a_name);

    // ------------------------------------------------- passage names (D135)

    // The plugin API's ring: kRingPrefix + 1..kRingSize, then past the ring
    // up to kLastNumber when every ring name is someone else's.
    inline constexpr auto          kRingPrefix = "Likeness_Lifecast_";
    inline constexpr std::uint32_t kRingSize   = 16;
    // The panel's Generate and the hotkey: kResolvedName, then
    // kResolvedName + "_2" up to "_" + kLastNumber.
    inline constexpr auto          kResolvedName = "Likeness_Resolved";
    inline constexpr std::uint32_t kLastNumber   = 99;

    // Ring names in the order they are tried for request a_id: the id's own
    // slot ((a_id - 1) % kRingSize + 1; id 0 is slot 1), round the ring once,
    // then kRingSize + 1 .. kLastNumber.
    [[nodiscard]] std::vector<std::string> RingCandidates(std::uint32_t a_id);

    // kResolvedName, kResolvedName_2 .. kResolvedName_<kLastNumber>.
    [[nodiscard]] std::vector<std::string> ResolvedCandidates();

    // What choosing a name found.
    struct Choice
    {
        std::optional<std::string> name;     // the first free candidate; unset = none free
        std::size_t                skipped{ 0 };  // candidates passed over before it
    };

    // The first candidate IsFree says yes to, asking a_stat for each.
    [[nodiscard]] Choice ChooseFree(const std::vector<std::string>& a_candidates,
        const Ledger& a_ledger, const StatFn& a_stat);

    // Save as: a name that already exists in the presets folder is written
    // only after the player confirmed overwriting it on the page.
    [[nodiscard]] constexpr bool NeedsOverwriteConfirm(bool a_exists, bool a_confirmed)
    {
        return a_exists && !a_confirmed;
    }
}
