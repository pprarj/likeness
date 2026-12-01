#pragma once

// The character's RaceMenu extended sliders (morphs.custom), read at Generate.
//
// RaceMenu keeps those values where a plugin cannot read them: the SKEE
// interface this plugin links has no FaceMorph part, and the sliders are not
// part of the NPC the engine exposes. What can be done is what RaceMenu does
// for its own preset list: ask it to write the character into a preset file
// (the Papyrus native CharGen.SaveCharacterPreset, global, one Actor and the
// preset name; chargen.psc of the installed RaceMenu), read morphs.custom out
// of that file and delete the file. Core/KeepCurrent::ParseCustomSliders is
// the pure half (text -> sliders); this is the engine half (the call, the
// wait, the file).
//
// The native writes only under SKSE\Plugins\CharGen\Presets, so the temporary
// file is there for the few milliseconds the call takes, under a name no
// player picks (kTempName). It is removed after it is read, before the next
// read, and when a late answer arrives for a read that already timed out.
//
// The call is asynchronous: the Papyrus VM answers on its own thread, after
// its queue, which a heavy script order can keep busy for a long time. The
// read gives up after a timeout; the caller then goes on without the sliders
// (the preset gets only the described ones) and the log says why.

#include "KeepCurrent.h"

#include <functional>

namespace Likeness::Core::ActorSliders
{
    using Done = std::function<void(KeepCurrent::SliderRead)>;

    // Game thread only. a_done is called exactly once, on the game thread:
    // at once when the read cannot even start (no player, no Papyrus VM, the
    // dispatch refused), otherwise after the file was read or the timeout.
    // A read already in flight is joined, not repeated.
    void Read(Done a_done);
}
