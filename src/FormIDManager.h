#pragma once

#include "RE/Skyrim.h"

class FormIDManager
{
public:
	FormIDManager();

	// Assign a unique FormID to the given form within the target plugin's namespace.
	// When a_useStableHash is true (dedicated Unisexy.esp mode), a fixed FNV-1a 64-bit hash
	// is used instead of std::hash so assigned FormIDs remain stable across compiler versions.
	// When false (source-plugin fallback), std::hash is preserved for backwards compatibility
	// with existing 2.x/3.0.0 saves and RaceMenu presets.
	// Returns false if assignment fails due to conflicts or invalid inputs.
	// Sets outConflictFormID to the conflicting FormID if a conflict occurs.
	bool AssignFormID(
		RE::TESForm* form,
		const RE::TESFile* targetFile,
		std::uint32_t& outConflictFormID,
		bool a_useStableHash = false);

private:
	// Track assigned FormIDs per plugin to prevent conflicts
	std::map<const RE::TESFile*, std::set<std::uint32_t>> assignedFormIDs_;
};
