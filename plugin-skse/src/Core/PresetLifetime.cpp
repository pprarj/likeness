#include "PresetLifetime.h"

#include <algorithm>
#include <cctype>

namespace Likeness::Core::PresetLifetime
{
    std::string Key(const std::string& a_name)
    {
        std::string key = a_name;
        std::transform(key.begin(), key.end(), key.begin(),
            [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        return key;
    }

    void Ledger::WrotePassage(const std::string& a_name, const Stamp& a_stamp)
    {
        entries_[Key(a_name)] = Entry{ a_name, a_stamp };
    }

    void Ledger::WrotePlayer(const std::string& a_name)
    {
        entries_.erase(Key(a_name));
    }

    bool Ledger::IsFree(const std::string& a_name, const FileState& a_disk) const
    {
        if (!a_disk.exists) {
            return true;
        }
        const auto it = entries_.find(Key(a_name));
        return it != entries_.end() && it->second.stamp == a_disk.stamp;
    }

    std::vector<std::string> RingCandidates(std::uint32_t a_id)
    {
        const std::uint32_t start = a_id == 0 ? 1u : ((a_id - 1) % kRingSize) + 1;
        std::vector<std::string> names;
        names.reserve(kLastNumber);
        for (std::uint32_t i = 0; i < kRingSize; ++i) {
            const auto slot = ((start - 1 + i) % kRingSize) + 1;
            names.push_back(std::string(kRingPrefix) + std::to_string(slot));
        }
        for (std::uint32_t n = kRingSize + 1; n <= kLastNumber; ++n) {
            names.push_back(std::string(kRingPrefix) + std::to_string(n));
        }
        return names;
    }

    std::vector<std::string> ResolvedCandidates()
    {
        std::vector<std::string> names;
        names.reserve(kLastNumber);
        names.emplace_back(kResolvedName);
        for (std::uint32_t n = 2; n <= kLastNumber; ++n) {
            names.push_back(std::string(kResolvedName) + "_" + std::to_string(n));
        }
        return names;
    }

    Choice ChooseFree(const std::vector<std::string>& a_candidates, const Ledger& a_ledger,
        const StatFn& a_stat)
    {
        Choice choice;
        for (const auto& name : a_candidates) {
            const auto state = a_stat ? a_stat(name) : FileState{};
            if (a_ledger.IsFree(name, state)) {
                choice.name = name;
                return choice;
            }
            ++choice.skipped;
        }
        return choice;
    }

    std::vector<Step> Ledger::PlanClose(const StatFn& a_stat) const
    {
        std::vector<Step> steps;
        steps.reserve(entries_.size());
        for (const auto& [key, entry] : entries_) {
            Step step;
            step.name = entry.name;
            const auto state = a_stat ? a_stat(entry.name) : FileState{};
            if (!state.exists) {
                step.outcome = Outcome::kAlreadyGone;
            } else if (state.stamp == entry.stamp) {
                step.outcome = Outcome::kDelete;
            } else {
                step.outcome = Outcome::kKeptChanged;
            }
            steps.push_back(std::move(step));
        }
        return steps;
    }
}
