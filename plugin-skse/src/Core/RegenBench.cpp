// RegenBench.cpp
// Likeness - Fase 2: bancada de commit/regen. See RegenBench.h.
//
// APIs used here and their confirmation trail (the project rules):
// - TESNPC::faceData->morphs[19]: confirmed by commonlib-scout (Fase 1
//   rounds, TESNPC.h:134-188 in the vendored submodule).
// - Actor::GetActorBase(): Actor.h:547 (same rounds).
// - IBodyMorphInterface::ApplyBodyMorphs/UpdateModelWeight: vendored SKEE
//   header, proven live in-game by T001.
// - TESObjectREFR::Load3D(bool): virtual, TESObjectREFR.h:286, Actor
//   override Actor.h:333 (scout round of the regen-gap research). Its use
//   as a chargen commit is an open question - that is exactly what this
//   candidate tests. Riskier than (a)/(f): reloading the 3D of a live
//   loaded actor is not a documented pattern. Save first.

#include "RegenBench.h"

#include "../../extern/skee-modderresource/IPluginInterface.h"

namespace
{
	// Probe write shared by every candidate: nudge the vanilla jaw morph
	// (c3 surface) so any working commit produces a visible jaw shift.
	// Cycles +0.5 per press, wrapping from 1.0 back to -1.0 so repeated
	// presses keep producing observable deltas. Returns false on failure.
	bool ProbeWriteJaw(const char* a_tag)
	{
		// Menu state first - round 2 of testing could not tie each run to
		// "RaceMenu open/closed" from the log alone (analyzer finding).
		spdlog::info("[{}] RaceSexMenu open = {}",
			a_tag, RE::UI::GetSingleton()->IsMenuOpen(RE::RaceSexMenu::MENU_NAME));

		auto* player = RE::PlayerCharacter::GetSingleton();
		auto* npc = player ? player->GetActorBase() : nullptr;
		if (!npc || !npc->faceData) {
			spdlog::error("[{}] player/actorBase/faceData unavailable", a_tag);
			return false;
		}

		auto& jaw = npc->faceData->morphs[RE::TESNPC::FaceData::Morphs::kJaw_ForwardBack];
		const float before = jaw;
		jaw = (jaw >= 1.0f) ? -1.0f : ((jaw + 0.5f > 1.0f) ? 1.0f : jaw + 0.5f);
		spdlog::info("[{}] FaceData::morphs[kJaw_ForwardBack]: {} -> {}",
			a_tag, before, jaw);
		return true;
	}
}

namespace Likeness::Core::RegenBench
{
	void RunWriteOnly()
	{
		spdlog::info("[bench-a] candidate (a): write only, no commit call");
		if (!ProbeWriteJaw("bench-a")) {
			return;
		}
		spdlog::info(
			"[bench-a] done. If the jaw visibly changed with RaceMenu open and "
			"no commit call, candidate (a) wins.");
	}

	void RunSkeeCommit(SKEE::IInterfaceMap* a_interfaceMap)
	{
		spdlog::info("[bench-f] candidate (f): write + SKEE BodyMorph commit pair");
		if (!a_interfaceMap) {
			spdlog::error("[bench-f] SKEE interface map is null - aborting");
			return;
		}
		auto* bodyMorph = static_cast<SKEE::IBodyMorphInterface*>(
			a_interfaceMap->QueryInterface("BodyMorph"));
		if (!bodyMorph) {
			spdlog::error("[bench-f] QueryInterface(\"BodyMorph\") returned null - aborting");
			return;
		}

		if (!ProbeWriteJaw("bench-f")) {
			return;
		}

		auto* player = RE::PlayerCharacter::GetSingleton();
		spdlog::info("[bench-f] ApplyBodyMorphs(player, false)");
		bodyMorph->ApplyBodyMorphs(player, false);
		spdlog::info("[bench-f] UpdateModelWeight(player, true)");
		bodyMorph->UpdateModelWeight(player, true);
		spdlog::info(
			"[bench-f] done without crash. Jaw visibly changed? Then the SKEE "
			"commit pair also commits NATIVE writes - best possible outcome "
			"(no new address needed).");
	}

	void RunLoad3D()
	{
		spdlog::info(
			"[bench-g] candidate (g): write + Load3D(true) - coarse reload, "
			"riskier than (a)/(f), save first");
		if (!ProbeWriteJaw("bench-g")) {
			return;
		}

		auto* player = RE::PlayerCharacter::GetSingleton();
		spdlog::info("[bench-g] calling player->Load3D(true)");
		auto* result = player->Load3D(true);
		spdlog::info("[bench-g] Load3D returned {} - done without crash. "
			"Jaw visibly changed? Any visual glitch (duplicated body, T-pose, "
			"flicker)?",
			static_cast<const void*>(result));
	}
}
