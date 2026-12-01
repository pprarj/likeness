// Offline tests for Panel/FocusWatch.h (does the panel still have the focus) and
// Panel/MouseShield.h (which mouse events the menu under the panel may not see).

#include "Panel/FocusWatch.h"
#include "Panel/MouseShield.h"

#include <iostream>
#include <string>

namespace
{
	using Likeness::Panel::FocusWatch;
	using Likeness::Panel::MouseShield;
	using Event = FocusWatch::Event;
	using Kind = MouseShield::Kind;
	using namespace std::chrono_literals;

	int g_failures = 0;

	void Check(bool a_ok, const std::string& a_label)
	{
		std::cout << (a_ok ? "  PASS  " : "  FAIL  ") << a_label << "\n";
		if (!a_ok) {
			++g_failures;
		}
	}

	const FocusWatch::Clock::time_point kT0{ 1000s };
}

int main()
{
	std::cout << "panel_focus_tests\n[FocusWatch]\n";
	{
		FocusWatch watch;
		Check(!watch.Due(kT0), "never begun: nothing to read");
		Check(watch.OnRead(false, kT0) == Event::kNone, "never begun: a read means nothing");
		watch.Begin(kT0);
		Check(!watch.Due(kT0 + 149ms), "the stale reads right after the command are skipped");
		Check(watch.Due(kT0 + 150ms), "due after them");
		Check(watch.OnRead(true, kT0 + 150ms) == Event::kGained, "first read with the focus: gained");
		Check(watch.Held(), "held");
		Check(!watch.Due(kT0 + 249ms), "not read on every poll");
		Check(watch.OnRead(true, kT0 + 250ms) == Event::kNone, "still there: nothing");
		Check(watch.OnRead(false, kT0 + 350ms) == Event::kNone, "one denial is not a loss");
		Check(watch.OnRead(true, kT0 + 450ms) == Event::kNone, "it came back: no second gain");
		Check(watch.OnRead(false, kT0 + 550ms) == Event::kNone, "the denials start over");
		Check(watch.OnRead(false, kT0 + 650ms) == Event::kLost, "two in a row: lost");
		Check(!watch.Due(kT0 + 10s), "the loss ends the watch");
	}
	{
		// The panel opened, the other plugin took the focus for 1.3 s and let
		// it go: nobody has it. The loss is seen while the other one has it.
		FocusWatch watch;
		watch.Begin(kT0);
		watch.OnRead(true, kT0 + 150ms);
		Event last = Event::kNone;
		int   losses = 0;
		for (auto at = kT0 + 11816ms; at < kT0 + 13097ms; at += 100ms) {
			if (watch.Due(at)) {
				last = watch.OnRead(false, at);
				losses += last == Event::kLost ? 1 : 0;
			}
		}
		Check(losses == 1, "focus taken by another view: one loss");
		watch.Begin(kT0 + 20s);
		Check(watch.Due(kT0 + 20s + 150ms) && !watch.Held(), "the next open starts a fresh watch");
		Check(watch.OnRead(true, kT0 + 20s + 150ms) == Event::kGained, "and gains again");
	}
	{
		FocusWatch watch;
		watch.Begin(kT0);
		int never = 0;
		int other = 0;
		for (auto at = kT0 + 150ms; at < kT0 + 5s; at += 100ms) {
			const auto event = watch.OnRead(false, at);
			never += event == Event::kNever ? 1 : 0;
			other += event == Event::kLost || event == Event::kGained ? 1 : 0;
		}
		Check(never == 1, "a focus that never arrives is said once");
		Check(other == 0, "and is not a loss");
		Check(watch.OnRead(true, kT0 + 6s) == Event::kGained, "a late focus still counts");
		watch.Stop();
		Check(!watch.Held() && !watch.Due(kT0 + 60s), "stopped");
	}

	std::cout << "[MouseShield]\n";
	{
		MouseShield shield;
		Check(!shield.Keep(Kind::kMove, 0) && !shield.Keep(Kind::kDown, 0) &&
				!shield.Keep(Kind::kUp, 0) && !shield.Keep(Kind::kWheel, 0),
			"lowered: the menu sees the whole mouse");
		shield.Raise();
		Check(shield.Keep(Kind::kMove, 0), "raised: no hover");
		Check(shield.Keep(Kind::kDown, 0) && shield.Keep(Kind::kUp, 0), "raised: no click");
		Check(shield.Keep(Kind::kWheel, 0), "raised: no wheel");
		shield.Other();
		Check(shield.Seen().Kept(Kind::kMove) == 1 && shield.Seen().Kept(Kind::kDown) == 1 &&
				shield.Seen().Kept(Kind::kUp) == 1 && shield.Seen().Kept(Kind::kWheel) == 1 &&
				shield.Seen().passedOther == 1,
			"the counts say what was kept and what passed");
		shield.Lower();
		Check(!shield.Keep(Kind::kMove, 0) && !shield.Keep(Kind::kDown, 0) && !shield.Keep(Kind::kUp, 0),
			"lowered again: the menu has the mouse back");
		shield.Raise();
		Check(shield.Seen().Kept(Kind::kMove) == 0, "a new raise counts from zero");
	}
	{
		// Press before the panel, release over it: the menu must get the release.
		MouseShield shield;
		shield.Keep(Kind::kDown, 0);
		shield.Raise();
		Check(!shield.Keep(Kind::kUp, 0), "a release whose press the menu saw reaches it");
		Check(shield.Seen().passedReleases == 1, "and is counted");
	}
	{
		// Press on the panel's Close button, release after it closed.
		MouseShield shield;
		shield.Raise();
		Check(shield.Keep(Kind::kDown, 0), "press on the panel kept");
		shield.Lower();
		Check(shield.Keep(Kind::kUp, 0), "its release is kept too, after the close");
		Check(!shield.Keep(Kind::kUp, 0), "only that one");
		Check(!shield.Keep(Kind::kDown, 0) && !shield.Keep(Kind::kUp, 0), "the next click is RaceMenu's");
	}
	{
		// A release lost on the way must not eat the release of a later click.
		MouseShield shield;
		shield.Raise();
		shield.Keep(Kind::kDown, 1);
		shield.Lower();
		Check(!shield.Keep(Kind::kDown, 1) && !shield.Keep(Kind::kUp, 1),
			"a press the menu sees clears an unreleased one");
		shield.Raise();
		Check(shield.Keep(Kind::kDown, 0) && !shield.Keep(Kind::kUp, 1) && shield.Keep(Kind::kUp, 0),
			"buttons are told apart");
		Check(shield.Keep(Kind::kDown, 40) && !shield.Keep(Kind::kUp, 40),
			"an absurd button index does not break the mask");
	}

	std::cout << (g_failures == 0 ? "ALL PASS\n" : "FAILURES: " + std::to_string(g_failures) + "\n");
	return g_failures == 0 ? 0 : 1;
}
