#pragma once

// Runtime bridge: builds the resolver's pure CatalogModel::Catalog directly
// from the live TESDataHandler, mirroring the enumeration the Fase 1 dump
// (Core/Catalog.cpp) already proved against the real modlist. Unlike the
// dump loader, this builder also carries each head part's RNAM valid-races
// list (D009.6) for the applier's race-validity warning pass.

#include "CatalogModel.h"
#include "SliderCatalog.h"

#include <map>

namespace Likeness::Core::LiveCatalog
{
    // "Plugin.esm|XXXXXX" - the same formatting the skee64 source uses in
    // GetFormIdentifier and the writer emits (defining file + formID masked
    // 0xFFFFFF, %06X). Returns empty for file-less (dynamic) forms.
    [[nodiscard]] std::string FormIdentifierOf(const RE::TESForm* a_form);

    // Enumerates head parts, color forms and playable races from the live
    // TESDataHandler into the resolver's catalog model.
    [[nodiscard]] Likeness::CatalogModel::Catalog Build();

    // RaceMenu extended face slider names per race editorID, discovered the
    // way the skee64 source does it (FaceMorphInterface::LoadMods/ReadRaces,
    // read from expired6978/SKSE64Plugins master, D022): for every loaded
    // plugin, meshes/actors/character/facegenmorphs/<plugin>/races.ini is
    // opened through BSResourceNiBinaryStream (sees loose files AND BSAs)
    // and the slider inis it references are parsed by Core/SliderCatalog.
    // Returns only "Slider"-type names (the morphs.custom carriers).
    // When a_tri is given it also receives what the .tri filter needs: the
    // "extension = " lines of every plugin's morphs.ini, and per race the
    // morph names each slider lists.
    struct TriSources
    {
        std::vector<Likeness::MorphTargets::ExtensionLine> lines;
        std::map<std::string, Likeness::SliderCatalog::SliderMorphSets> sliderMorphs;
    };
    [[nodiscard]] std::map<std::string, Likeness::SliderCatalog::SliderSets>
        EnumerateExtendedSliders(TriSources* a_tri = nullptr);
}
