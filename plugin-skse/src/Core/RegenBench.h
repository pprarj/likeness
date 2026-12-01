// RegenBench.h
// Likeness - Fase 2 (the design spec): bancada de commit/regen.
//
// Three candidates for the commit/regen gap (V001/V002/V003/V011), one
// hotkey each, all chosen because they need NO new Address Library ID:
//   (a) write only - does the focused RaceMenu already reflect the change?
//   (f) write + SKEE ApplyBodyMorphs/UpdateModelWeight as the commit
//       (surface already proven in-game by T001) - PRIORITY candidate
//   (g) write + TESObjectREFR::Load3D(true) - coarse 3D reload (virtual,
//       vtable call, no ID needed)
//
// Each candidate performs the same probe write first: +0.5 on the vanilla
// facegen morph FaceData::morphs[kJaw_ForwardBack] (c3 surface), capped at
// 1.0, logged before/after. The author observes the face after each hotkey
// and reports; the bench never asserts a visual result (the project rules).

#pragma once

namespace SKEE
{
	class IInterfaceMap;
}

namespace Likeness::Core::RegenBench
{
	// Candidate (a): probe write, no commit call at all.
	void RunWriteOnly();

	// Candidate (f): probe write, then SKEE BodyMorph commit pair.
	void RunSkeeCommit(SKEE::IInterfaceMap* a_interfaceMap);

	// Candidate (g): probe write, then Load3D(true) on the player.
	void RunLoad3D();
}
