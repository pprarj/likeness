// Offline tests for Core/HotkeyGate.h - when a press of the overlay hotkey acts
// (B14 / D104: open on the key up so the game sees the whole press; close on
// the key down; never reopen on the up of the press that closed).

#include "Core/HotkeyGate.h"

#include <iostream>
#include <string>

namespace
{
    using Likeness::Core::HotkeyGate;
    using Action = HotkeyGate::Action;
    using namespace std::chrono_literals;

    int g_failures = 0;

    void Check(bool a_ok, const std::string& a_label)
    {
        std::cout << (a_ok ? "  PASS  " : "  FAIL  ") << a_label << "\n";
        if (!a_ok) {
            ++g_failures;
        }
    }

    const HotkeyGate::Clock::time_point kT0{ 1000s };
}

int main()
{
    std::cout << "hotkey_gate_tests\n";

    {
        HotkeyGate gate;
        Check(gate.OnDown(false, kT0).action == Action::kNone,
            "closed: the key down does not open");
        Check(gate.OnUp(false, kT0 + 90ms).action == Action::kToggle,
            "closed: the key up after it opens");
        Check(gate.OnUp(false, kT0 + 100ms).action == Action::kNone,
            "a second up with no down does nothing");
    }

    {
        // The press that reached the sink while the panel was open: close on
        // the down, and its up must not reopen.
        HotkeyGate gate;
        Check(gate.OnDown(true, kT0).action == Action::kToggle,
            "open: the key down closes");
        Check(gate.OnUp(false, kT0 + 80ms).action == Action::kNone,
            "the up of the press that closed does not reopen (panel now closed)");
        // And the next full press opens normally.
        Check(gate.OnDown(false, kT0 + 2000ms).action == Action::kNone &&
                  gate.OnUp(false, kT0 + 2100ms).action == Action::kToggle,
            "the next press opens again");
    }

    {
        // The page closed the panel on the key down (the sink never saw the
        // down); the up reaches the sink afterwards and must be ignored.
        HotkeyGate gate;
        Check(gate.OnUp(false, kT0).action == Action::kNone,
            "an up with no armed down does nothing (D096: the page closed it)");
    }

    {
        // A key held for a long time: the up is not trusted past kMaxHold.
        HotkeyGate gate;
        gate.OnDown(false, kT0);
        Check(gate.OnUp(false, kT0 + HotkeyGate::kMaxHold + 1ms).action == Action::kNone,
            "an up more than kMaxHold after its down is stale");
        Check(gate.OnUp(false, kT0 + HotkeyGate::kMaxHold + 2ms).action == Action::kNone,
            "a stale down is spent: a later up does not open either");
    }

    {
        // Right at the limit still counts.
        HotkeyGate gate;
        gate.OnDown(false, kT0);
        Check(gate.OnUp(false, kT0 + HotkeyGate::kMaxHold).action == Action::kToggle,
            "an up exactly kMaxHold after its down still opens");
    }

    {
        // Opened by another path between the down and the up.
        HotkeyGate gate;
        gate.OnDown(false, kT0);
        Check(gate.OnUp(true, kT0 + 50ms).action == Action::kNone,
            "armed down, panel opened meanwhile: the up does not toggle it shut");
    }

    {
        // A new down re-arms; an old armed state does not leak.
        HotkeyGate gate;
        gate.OnDown(false, kT0);
        gate.OnDown(false, kT0 + 5000ms);
        Check(gate.OnUp(false, kT0 + 5050ms).action == Action::kToggle,
            "a second down re-arms with its own time");
    }

    {
        // The decision carries a reason for the log.
        HotkeyGate gate;
        const auto armed = gate.OnDown(false, kT0);
        const auto opened = gate.OnUp(false, kT0 + 10ms);
        Check(std::string(armed.why).find("armed") != std::string::npos &&
                  std::string(opened.why).find("opening") != std::string::npos,
            "each decision names its reason");
    }

    std::cout << (g_failures == 0 ? "ALL PASSED\n" : "FAILURES\n");
    return g_failures == 0 ? 0 : 1;
}
