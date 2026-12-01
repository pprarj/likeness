// Catalog.h
// Likeness - Fase 1 (the design spec): catalogo de leitura.
//
// Enumerates, at runtime, every piece of chargen content the player actually
// has installed - head parts, texture sets, color forms, races (with their
// per-sex tint/hair/headpart catalogs) and the morph names known to the
// SKEE BodyMorph interface - and dumps it all to a JSON file next to the
// plugin log, for offline inspection by the author.
//
// This is the read side only. Nothing here writes to any actor or form.

#pragma once

namespace SKEE
{
	class IInterfaceMap;
}

namespace Likeness::Core::Catalog
{
	// Builds the catalog and writes it to
	// Documents/My Games/Skyrim Special Edition/SKSE/Likeness_Catalog.json.
	//
	// a_interfaceMap may be null - the BodyMorph name section is then skipped
	// with a note in the JSON, everything else still dumps.
	//
	// Returns true if the file was written.
	bool Dump(SKEE::IInterfaceMap* a_interfaceMap);
}
