#pragma once

#include "RE/Skyrim.h"
#include "Settings.h"

// Restricts the Unisexy parts to the races named in the [RaceFilter] INI section.
// Originals are never touched; only the race list handed to each Unisexy copy is narrowed.
class RaceFilter : public clib_util::singleton::ISingleton<RaceFilter>
{
public:
	// Resolve the configured race EditorIDs into race forms. Call once, after data is loaded.
	void Init(const Settings& a_settings);

	// True when the INI names at least one race
	bool IsActive() const { return _active; }

	// True when at least one configured race was actually found
	bool HasTargets() const { return !_targetRaces.empty(); }

	// Race list for a Unisexy copy of a part whose own list is a_sourceList:
	// the target races that could already use the source part.
	// Returns nullptr when no target race qualifies (the part should not be copied).
	RE::BGSListForm* GetFilteredList(const RE::BGSListForm* a_sourceList);

private:
	bool IsEligible(const RE::TESRace* a_race, const RE::BGSListForm* a_sourceList) const;

	bool _active = false;
	std::vector<RE::TESRace*> _targetRaces;

	// Source list -> filtered list (nullptr = no target race qualifies)
	std::unordered_map<const RE::BGSListForm*, RE::BGSListForm*> _listCache;
	// Identical race sets share one runtime list
	std::map<std::vector<RE::TESRace*>, RE::BGSListForm*> _listsByRaces;
};
