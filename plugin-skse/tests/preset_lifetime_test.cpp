// Offline tests for Core/PresetLifetime - which presets Likeness deletes when
// RaceMenu closes, and when Save as must ask before overwriting (D111); which
// name a passage write takes so it never lands on a file that is not its own
// (D135), including one case end to end on real files in a temporary folder.

#include "Core/PresetFiles.h"
#include "Core/PresetLifetime.h"

#include <chrono>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <map>
#include <set>
#include <sstream>
#include <string>

namespace
{
    namespace PL = Likeness::Core::PresetLifetime;

    int g_failures = 0;

    void Check(bool a_ok, const std::string& a_label)
    {
        std::cout << (a_ok ? "  PASS  " : "  FAIL  ") << a_label << "\n";
        if (!a_ok) {
            ++g_failures;
        }
    }

    // A fake presets folder: lowercase name -> what is on disk.
    struct Disk
    {
        std::map<std::string, PL::Stamp> files;

        void Put(const std::string& a_name, PL::Stamp a_stamp) { files[PL::Key(a_name)] = a_stamp; }
        void Remove(const std::string& a_name) { files.erase(PL::Key(a_name)); }

        PL::StatFn Stat() const
        {
            return [this](const std::string& a_name) {
                const auto it = files.find(PL::Key(a_name));
                if (it == files.end()) {
                    return PL::FileState{};
                }
                return PL::FileState{ true, it->second };
            };
        }
    };

    PL::Outcome OutcomeOf(const std::vector<PL::Step>& a_steps, const std::string& a_name)
    {
        for (const auto& step : a_steps) {
            if (PL::Key(step.name) == PL::Key(a_name)) {
                return step.outcome;
            }
        }
        return static_cast<PL::Outcome>(-1);
    }

    bool Listed(const std::vector<PL::Step>& a_steps, const std::string& a_name)
    {
        for (const auto& step : a_steps) {
            if (PL::Key(step.name) == PL::Key(a_name)) {
                return true;
            }
        }
        return false;
    }

    void TestPassageDeleted()
    {
        std::cout << "passage files written this session are deleted\n";
        PL::Ledger ledger;
        Disk       disk;
        disk.Put("Likeness_Lifecast_1", { 900, 111 });
        disk.Put("Likeness_Resolved", { 800, 222 });
        ledger.WrotePassage("Likeness_Lifecast_1", { 900, 111 });
        ledger.WrotePassage("Likeness_Resolved", { 800, 222 });
        const auto steps = ledger.PlanClose(disk.Stat());
        Check(steps.size() == 2, "two names planned");
        Check(OutcomeOf(steps, "Likeness_Lifecast_1") == PL::Outcome::kDelete, "ring file: delete");
        Check(OutcomeOf(steps, "Likeness_Resolved") == PL::Outcome::kDelete, "Likeness_Resolved: delete");
        Check(steps[0].name == "Likeness_Lifecast_1", "the name keeps the case it was written with");
    }

    void TestOnlyWhatWasWritten()
    {
        std::cout << "a passage-looking file not written this session is never listed\n";
        PL::Ledger ledger;
        Disk       disk;
        disk.Put("Likeness_Lifecast_7", { 900, 1 });  // left by an older game session
        disk.Put("Likeness_Lifecast_1", { 900, 2 });
        ledger.WrotePassage("Likeness_Lifecast_1", { 900, 2 });
        const auto steps = ledger.PlanClose(disk.Stat());
        Check(steps.size() == 1, "one name planned");
        Check(!Listed(steps, "Likeness_Lifecast_7"), "Likeness_Lifecast_7 not listed");
    }

    void TestRewriteUpdatesStamp()
    {
        std::cout << "the ring writing the same name again keeps the newest stamp\n";
        PL::Ledger ledger;
        Disk       disk;
        ledger.WrotePassage("Likeness_Lifecast_3", { 900, 10 });
        ledger.WrotePassage("Likeness_Lifecast_3", { 950, 20 });
        disk.Put("Likeness_Lifecast_3", { 950, 20 });
        const auto steps = ledger.PlanClose(disk.Stat());
        Check(ledger.Size() == 1, "one entry");
        Check(OutcomeOf(steps, "Likeness_Lifecast_3") == PL::Outcome::kDelete, "delete on the newest stamp");
    }

    void TestChangedKept()
    {
        std::cout << "a passage file written again by the player is kept\n";
        PL::Ledger ledger;
        Disk       disk;
        ledger.WrotePassage("Likeness_Resolved", { 800, 222 });
        ledger.WrotePassage("Likeness_Lifecast_2", { 900, 333 });
        disk.Put("Likeness_Resolved", { 1200, 222 });    // size differs
        disk.Put("Likeness_Lifecast_2", { 900, 444 });   // time differs
        const auto steps = ledger.PlanClose(disk.Stat());
        Check(OutcomeOf(steps, "Likeness_Resolved") == PL::Outcome::kKeptChanged, "size differs: kept");
        Check(OutcomeOf(steps, "Likeness_Lifecast_2") == PL::Outcome::kKeptChanged, "time differs: kept");
    }

    void TestAlreadyGone()
    {
        std::cout << "a passage file removed by someone else is not an error\n";
        PL::Ledger ledger;
        Disk       disk;
        ledger.WrotePassage("Likeness_Lifecast_4", { 900, 5 });
        const auto steps = ledger.PlanClose(disk.Stat());
        Check(OutcomeOf(steps, "Likeness_Lifecast_4") == PL::Outcome::kAlreadyGone, "already gone");
    }

    void TestPlayerNeverDeleted()
    {
        std::cout << "a player preset is never deleted\n";
        PL::Ledger ledger;
        Disk       disk;
        disk.Put("My Nord", { 700, 9 });
        ledger.WrotePlayer("My Nord");
        Check(ledger.PlanClose(disk.Stat()).empty(), "player save alone: nothing planned");

        // The player saves over a name Likeness had used for a passage file,
        // in any letter case: from then on it is theirs.
        ledger.WrotePassage("Likeness_Resolved", { 800, 1 });
        disk.Put("Likeness_Resolved", { 800, 1 });
        ledger.WrotePlayer("likeness_resolved");
        const auto steps = ledger.PlanClose(disk.Stat());
        Check(!Listed(steps, "Likeness_Resolved"), "Save as over a passage name: not listed");
        Check(ledger.Size() == 0, "ledger empty");
    }

    void TestPlanDoesNotChangeLedger()
    {
        std::cout << "planning reads the ledger; Clear empties it\n";
        PL::Ledger ledger;
        Disk       disk;
        ledger.WrotePassage("Likeness_Lifecast_1", { 1, 1 });
        disk.Put("Likeness_Lifecast_1", { 1, 1 });
        static_cast<void>(ledger.PlanClose(disk.Stat()));
        Check(ledger.Size() == 1, "still one entry after planning");
        ledger.Clear();
        Check(ledger.PlanClose(disk.Stat()).empty(), "nothing planned after Clear");
    }

    void TestOverwriteConfirm()
    {
        std::cout << "Save as asks only when the name exists and the player has not confirmed\n";
        Check(!PL::NeedsOverwriteConfirm(false, false), "new name: written");
        Check(PL::NeedsOverwriteConfirm(true, false), "existing name, no confirm: ask");
        Check(!PL::NeedsOverwriteConfirm(true, true), "existing name, confirmed: written");
        Check(!PL::NeedsOverwriteConfirm(false, true), "new name, confirm flag: written");
    }

    // ------------------------------------------------- D135: free names

    std::string Ring(std::uint32_t a_n) { return std::string(PL::kRingPrefix) + std::to_string(a_n); }

    void TestCandidateOrder()
    {
        std::cout << "candidate names: the id's slot first, round the ring, then 17..99\n";
        const auto r3 = PL::RingCandidates(3);
        Check(r3.size() == PL::kLastNumber, "ring list holds 99 names");
        Check(r3.front() == Ring(3), "id 3 starts at slot 3");
        Check(r3[13] == Ring(16) && r3[14] == Ring(1) && r3[15] == Ring(2), "round the ring: 16, 1, 2");
        Check(r3[16] == Ring(17) && r3.back() == Ring(99), "then 17 .. 99");
        Check(PL::RingCandidates(17).front() == Ring(1), "id 17 starts at slot 1");
        Check(PL::RingCandidates(16).front() == Ring(16), "id 16 starts at slot 16");
        Check(PL::RingCandidates(0).front() == Ring(1), "id 0 starts at slot 1");
        std::set<std::string> unique(r3.begin(), r3.end());
        Check(unique.size() == r3.size(), "no name twice");
        const auto res = PL::ResolvedCandidates();
        Check(res.size() == PL::kLastNumber, "resolved list holds 99 names");
        Check(res[0] == "Likeness_Resolved" && res[1] == "Likeness_Resolved_2" &&
                  res.back() == "Likeness_Resolved_99",
            "Likeness_Resolved, _2 .. _99");
    }

    void TestAlienInIdSlot()
    {
        std::cout << "a file that is not Likeness's in the id's slot is passed over\n";
        PL::Ledger ledger;
        Disk       disk;
        disk.Put(Ring(3), { 700, 1 });  // the player's, or an older game's
        // Control: the rule before D135 wrote the id's own slot.
        const auto old = PL::RingCandidates(3).front();
        Check(old == Ring(3) && !ledger.IsFree(old, disk.Stat()(old)),
            "control: the old choice is a file that is not ours");
        const auto c = PL::ChooseFree(PL::RingCandidates(3), ledger, disk.Stat());
        Check(c.name && *c.name == Ring(4), "takes slot 4");
        Check(c.skipped == 1, "one name passed over");
    }

    void TestOwnSameStampRewrites()
    {
        std::cout << "our own unchanged file of this session is written again\n";
        PL::Ledger ledger;
        Disk       disk;
        ledger.WrotePassage(Ring(3), { 900, 10 });
        disk.Put(Ring(3), { 900, 10 });
        const auto c = PL::ChooseFree(PL::RingCandidates(3), ledger, disk.Stat());
        Check(c.name && *c.name == Ring(3) && c.skipped == 0, "slot 3 again");
    }

    void TestOwnChangedStampSkips()
    {
        std::cout << "our file changed since we wrote it is passed over\n";
        PL::Ledger ledger;
        Disk       disk;
        ledger.WrotePassage(Ring(3), { 900, 10 });
        disk.Put(Ring(3), { 900, 11 });
        const auto c = PL::ChooseFree(PL::RingCandidates(3), ledger, disk.Stat());
        Check(c.name && *c.name == Ring(4), "takes slot 4");
    }

    void TestSaveAsOverLedgerName()
    {
        std::cout << "the player's Save as over a name from the ledger is passed over\n";
        PL::Ledger ledger;
        Disk       disk;
        ledger.WrotePassage("Likeness_Resolved", { 800, 1 });
        ledger.WrotePlayer("Likeness_Resolved");
        disk.Put("Likeness_Resolved", { 800, 1 });  // same stamp even
        const auto c = PL::ChooseFree(PL::ResolvedCandidates(), ledger, disk.Stat());
        Check(c.name && *c.name == "Likeness_Resolved_2", "takes _2");
    }

    void TestLetterCase()
    {
        std::cout << "letter case does not matter\n";
        PL::Ledger ledger;
        Disk       disk;
        disk.Put("likeness_lifecast_1", { 700, 1 });  // someone else's, lower case
        auto c = PL::ChooseFree(PL::RingCandidates(1), ledger, disk.Stat());
        Check(c.name && *c.name == Ring(2), "lower-case file is the same name: passed over");

        ledger.WrotePassage("LIKENESS_LIFECAST_5", { 900, 3 });
        disk.Put(Ring(5), { 900, 3 });
        c = PL::ChooseFree(PL::RingCandidates(5), ledger, disk.Stat());
        Check(c.name && *c.name == Ring(5), "our own in another case: written again");
    }

    void TestRingFull()
    {
        std::cout << "all 16 ring names someone else's: 17\n";
        PL::Ledger ledger;
        Disk       disk;
        for (std::uint32_t n = 1; n <= PL::kRingSize; ++n) {
            disk.Put(Ring(n), { 700, n });
        }
        const auto c = PL::ChooseFree(PL::RingCandidates(9), ledger, disk.Stat());
        Check(c.name && *c.name == Ring(17), "takes 17");
        Check(c.skipped == 16, "16 passed over");
    }

    void TestAllTaken()
    {
        std::cout << "all 99 names someone else's: nothing chosen\n";
        PL::Ledger ledger;
        Disk       disk;
        for (std::uint32_t n = 1; n <= PL::kLastNumber; ++n) {
            disk.Put(Ring(n), { 700, n });
        }
        const auto c = PL::ChooseFree(PL::RingCandidates(1), ledger, disk.Stat());
        Check(!c.name, "no name");
        Check(c.skipped == 99, "99 passed over");
    }

    void TestId17Wraps()
    {
        std::cout << "id 17 with no foreign file goes back to slot 1\n";
        PL::Ledger ledger;
        Disk       disk;
        const auto c = PL::ChooseFree(PL::RingCandidates(17), ledger, disk.Stat());
        Check(c.name && *c.name == Ring(1) && c.skipped == 0, "slot 1");
    }

    void TestResolvedAlien()
    {
        std::cout << "Likeness_Resolved someone else's: _2\n";
        PL::Ledger ledger;
        Disk       disk;
        disk.Put("Likeness_Resolved", { 700, 1 });
        const auto c = PL::ChooseFree(PL::ResolvedCandidates(), ledger, disk.Stat());
        Check(c.name && *c.name == "Likeness_Resolved_2", "takes _2");
    }

    void TestKeptIsAlienAfterClear()
    {
        std::cout << "after the menu closes, a file we kept is someone else's\n";
        PL::Ledger ledger;
        Disk       disk;
        ledger.WrotePassage(Ring(2), { 900, 1 });
        disk.Put(Ring(2), { 900, 1 });
        Check(ledger.IsFree(Ring(2), disk.Stat()(Ring(2))), "free while in the ledger");
        ledger.Clear();
        Check(!ledger.IsFree(Ring(2), disk.Stat()(Ring(2))), "not free after Clear");
    }

    // ------------------------------------------ end to end on real files

    std::string ReadAll(const std::filesystem::path& a_path)
    {
        std::ifstream      in(a_path, std::ios::binary);
        std::ostringstream text;
        text << in.rdbuf();
        return text.str();
    }

    void WriteAll(const std::filesystem::path& a_path, const std::string& a_text,
        std::ios::openmode a_mode = std::ios::trunc)
    {
        std::ofstream out(a_path, std::ios::binary | a_mode);
        out << a_text;
    }

    // What the Applier does for a passage write, on a real folder: choose,
    // write, record the stamp the disk gives back.
    std::optional<std::string> PassageWrite(const std::filesystem::path& a_dir, PL::Ledger& a_ledger,
        const std::vector<std::string>& a_candidates, const std::string& a_text)
    {
        const auto c = PL::ChooseFree(a_candidates, a_ledger, Likeness::Core::PresetFiles::StatIn(a_dir));
        if (!c.name) {
            return std::nullopt;
        }
        const auto path = Likeness::Core::PresetFiles::PathIn(a_dir, *c.name);
        WriteAll(path, a_text);
        a_ledger.WrotePassage(*c.name, Likeness::Core::PresetFiles::Stat(path).stamp);
        return c.name;
    }

    void TestEndToEndRealFiles()
    {
        std::cout << "end to end on real files in a temporary folder\n";
        namespace fs = std::filesystem;
        const auto dir = fs::temp_directory_path() /
                         ("likeness_k10s_" + std::to_string(std::chrono::steady_clock::now()
                                                                 .time_since_epoch()
                                                                 .count()));
        std::error_code ec;
        fs::create_directories(dir, ec);
        Check(!ec, "temporary folder created");

        // Seeded before the menu session: the player's presets on our names.
        const std::string alienRing     = "player preset in slot 1";
        const std::string alienResolved = "player preset named Likeness_Resolved";
        WriteAll(dir / "Likeness_Lifecast_1.jslot", alienRing);
        WriteAll(dir / "likeness_resolved.jslot", alienResolved);

        PL::Ledger ledger;
        const auto a = PassageWrite(dir, ledger, PL::RingCandidates(1), "ours a");
        Check(a && *a == Ring(2), "API id 1 writes slot 2");
        const auto r = PassageWrite(dir, ledger, PL::ResolvedCandidates(), "ours r");
        Check(r && *r == "Likeness_Resolved_2", "Generate writes Likeness_Resolved_2");
        const auto b = PassageWrite(dir, ledger, PL::RingCandidates(2), "ours b, longer");
        Check(b && *b == Ring(2), "API id 2 writes its own unchanged slot 2 again");
        Check(ReadAll(dir / (Ring(2) + ".jslot")) == "ours b, longer", "slot 2 holds the newer write");

        // The player saves over slot 2 from RaceMenu: it is theirs now.
        WriteAll(dir / (Ring(2) + ".jslot"), " and the player's", std::ios::app);
        const auto c = PassageWrite(dir, ledger, PL::RingCandidates(2), "ours c");
        Check(c && *c == Ring(3), "API id 2 again passes over the changed slot 2: slot 3");

        Check(ReadAll(dir / "Likeness_Lifecast_1.jslot") == alienRing, "slot 1 untouched");
        Check(ReadAll(dir / "likeness_resolved.jslot") == alienResolved, "Likeness_Resolved untouched");

        const auto steps = ledger.PlanClose(Likeness::Core::PresetFiles::StatIn(dir));
        Check(OutcomeOf(steps, Ring(2)) == PL::Outcome::kKeptChanged, "close: slot 2 kept");
        Check(OutcomeOf(steps, Ring(3)) == PL::Outcome::kDelete, "close: slot 3 deleted");
        Check(OutcomeOf(steps, "Likeness_Resolved_2") == PL::Outcome::kDelete, "close: _2 deleted");
        Check(!Listed(steps, Ring(1)) && !Listed(steps, "Likeness_Resolved"),
            "close: the player's files are not listed");

        fs::remove_all(dir, ec);
    }
}

int main()
{
    TestPassageDeleted();
    TestOnlyWhatWasWritten();
    TestRewriteUpdatesStamp();
    TestChangedKept();
    TestAlreadyGone();
    TestPlayerNeverDeleted();
    TestPlanDoesNotChangeLedger();
    TestOverwriteConfirm();
    TestCandidateOrder();
    TestAlienInIdSlot();
    TestOwnSameStampRewrites();
    TestOwnChangedStampSkips();
    TestSaveAsOverLedgerName();
    TestLetterCase();
    TestRingFull();
    TestAllTaken();
    TestId17Wraps();
    TestResolvedAlien();
    TestKeptIsAlienAfterClear();
    TestEndToEndRealFiles();
    std::cout << (g_failures == 0 ? "ALL PASS" : "FAILURES: " + std::to_string(g_failures)) << "\n";
    return g_failures == 0 ? 0 : 1;
}
