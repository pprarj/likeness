#pragma once

// Pure-logic parser for RaceMenu's extended face slider definition files
// (meshes/actors/character/facegenmorphs/<plugin>/races.ini and the slider
// ini files it points to). These are the sliders whose values a .jslot
// stores under morphs.custom by SLIDER NAME - not the .tri morph names.
//
// The parsing rules MIRROR the skee64 source, read directly from
// expired6978/SKSE64Plugins master (FaceMorphInterface.cpp - LoadMods:517,
// ReadRaces:762, ReadSliders:844; downloaded raw and read line by line on
// 2026-08-10), cross-checked against the real files inside RaceMenu.bsa
// (racemenu.esp/races.ini, racemenu.esp/sliders/human.ini):
//
//   races.ini:    <RaceEditorID> = <ini path>[, <ini path>...]
//                 a ':' prefix on a path means "relative to the
//                 facegenmorphs root", not to the plugin's own folder
//                 (ReadRaces:798-802)
//   sliders ini:  gender starts as Male (gender = 0 default); '[Male...'
//                 and '[Female...' headers switch it, any other [section]
//                 leaves it unchanged (ReadSliders:867-875); lines are
//                 <SliderName> = <CategoryFlag>, <Slider|Preset|HeadPart>,
//                 <data...> and only '#' starts a comment
//
// Only "Slider" type entries are collected: those are the continuous-value
// sliders morphs.custom carries; Preset/HeadPart entries are discrete
// pickers the Likeness resolver never emits.
//
// No engine includes: compiled into the offline test harness as well.

#include <map>
#include <string>
#include <vector>

namespace Likeness::SliderCatalog
{
    // races.ini -> race editorID (ASSUMPTION V023: skee64 resolves the key
    // via GetRaceByName; the real racemenu.esp file uses editorIDs like
    // "NordRace") to the list of slider ini path tokens exactly as written,
    // ':' prefix preserved for the caller to interpret. Comments (#) and
    // blank/malformed lines are skipped.
    [[nodiscard]] std::map<std::string, std::vector<std::string>> ParseRacesIni(
        const std::string& a_text);

    struct SliderSets
    {
        std::vector<std::string> male;
        std::vector<std::string> female;
    };

    // A sliders ini -> "Slider"-type names per gender section. Output
    // vectors are sorted and deduplicated.
    [[nodiscard]] SliderSets ParseSlidersIni(const std::string& a_text);

    // Slider name -> the morph names its line lists after the "Slider" type
    // (e.g. "EFM_Lip_Width = 128, Slider, EFM_Lip_Narrow, EFM_Lip_Wide" ->
    // {EFM_Lip_Narrow, EFM_Lip_Wide}). Same gender rules as ParseSlidersIni.
    // The slider name is not the morph name; the .tri files carry the morphs.
    struct SliderMorphSets
    {
        std::map<std::string, std::vector<std::string>> male;
        std::map<std::string, std::vector<std::string>> female;
    };
    [[nodiscard]] SliderMorphSets ParseSliderMorphs(const std::string& a_text);

    // Merge helper: appends a_from into a_into, keeping it sorted + unique.
    void MergeSliderNames(std::vector<std::string>&       a_into,
                          const std::vector<std::string>& a_from);
}
