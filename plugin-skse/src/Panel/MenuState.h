// MenuState.h
// Likeness
//
// One log line with what decides who gets the cursor and the input: the game's
// cursor, the menu stack and the control map. Reads only.

#pragma once

namespace Likeness::Panel
{
	// Now. Game thread.
	void LogMenuState(const char* a_moment);

	// After the task queue turned over, so after an asynchronous focus command
	// settled (Panel/SettledRead.h). Any thread; a_moment is a literal.
	void LogMenuStateSettled(const char* a_moment);
}
