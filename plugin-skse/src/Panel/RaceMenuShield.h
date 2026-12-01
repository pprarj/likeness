// RaceMenuShield.h
// Likeness
//
// Keeps the mouse from the RaceSex Menu while the panel has it (Prisma UI only).
//
// The game hands the mouse to its menus as kScaleformEvent messages, from the
// top of the menu stack down, until one of them says "handled". Prisma's focus
// menu passes them on, so the RaceMenu under the panel still lights up its rows
// and may take the click. Magelight's focus menu handles them, which is why
// nothing like it happens there.
//
// The shield sits in the RaceSex Menu's own ProcessMessage (slot 4 of the live
// menu's virtual table) and answers "handled" for the mouse while it is raised.
// Everything else - keys, user events, show and hide - goes through untouched,
// and so does the mouse once it is lowered.

#pragma once

namespace Likeness::Panel::RaceMenuShield
{
	// The menu is open: hook it (once; later calls find it hooked). False when
	// the menu is not open, so there is nothing under the panel to protect.
	// Game thread.
	bool Install();

	// Any thread, both. Raise does nothing when the menu was never hooked;
	// Lower logs what was kept and does nothing when it was not raised.
	void Raise(const char* a_why);
	void Lower(const char* a_why);

	[[nodiscard]] bool Up();
}
