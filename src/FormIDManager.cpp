#include "FormIDManager.h"
#include "Settings.h"

namespace
{
	// Constants for FormID generation and conflict handling
	constexpr std::uint32_t FORMID_MIN = 0x800;        // Standard minimum FormID
	constexpr std::uint32_t ESL_LOW_START = 0x001;     // Lowest usable ESL FormID (Skyrim 1.6.1130+ allows 0x001..0xFFF)
	constexpr std::uint32_t MAX_FORMID_ATTEMPTS = 10;  // Maximum attempts to resolve FormID conflicts

	// ESL (Light Plugin) constants
	constexpr std::uint32_t ESL_FLAG = 0xFE000000;        // FormID flag for ESL plugins
	constexpr std::uint32_t ESL_HIGH_START = 0xFFF;       // Starting FormID for ESL (counts down)
	constexpr std::uint32_t ESL_INDEX_MASK = 0x00FFF000;  // Mask for ESL index (bits 12-23)
	constexpr std::uint32_t ESL_INDEX_SHIFT = 12;         // Bit shift for ESL index

	// ESP/ESM (Full Plugin) constants
	constexpr std::uint32_t ESP_HIGH_START = 0xFFFFFF;    // Starting FormID for ESP/ESM (counts down)
	constexpr std::uint32_t ESP_INDEX_MASK = 0xFF000000;  // Mask for ESP/ESM index (bits 24-31)
	constexpr std::uint32_t ESP_INDEX_SHIFT = 24;         // Bit shift for ESP/ESM index

	// Fixed FNV-1a 64-bit hash used in dedicated Unisexy.esp mode.
	// Unlike std::hash, whose output is implementation-defined and can change across compiler or
	// STL updates, these FormIDs are stored in save games and RaceMenu presets; pinning the hash
	// keeps every assigned FormID identical across builds.
	std::uint64_t StableHash(std::string_view a_text)
	{
		std::uint64_t hash = 0xCBF29CE484222325ULL;
		for (const char c : a_text) {
			hash ^= static_cast<std::uint8_t>(c);
			hash *= 0x100000001B3ULL;
		}
		return hash;
	}

	// Generate a deterministic FormID based on EditorID
	std::uint32_t GenerateBaseFormID(const std::string& editorID, bool isLight, bool a_useStableHash)
	{
		const std::uint64_t hash = a_useStableHash
			? StableHash(editorID)
			: static_cast<std::uint64_t>(std::hash<std::string>{}(editorID));
		const std::uint32_t maxFormID = isLight ? ESL_HIGH_START : ESP_HIGH_START;
		const std::uint32_t range = maxFormID - FORMID_MIN + 1;
		return maxFormID - (static_cast<std::uint32_t>(hash % range));
	}
}

FormIDManager::FormIDManager() = default;

bool FormIDManager::AssignFormID(
	RE::TESForm* form,
	const RE::TESFile* targetFile,
	std::uint32_t& outConflictFormID,
	bool a_useStableHash)
{
	// Validate input parameters
	if (!form || !targetFile) {
		logger::error("Invalid form or target file provided for FormID assignment.");
		return false;
	}

	const char* editorID = form->GetFormEditorID();
	if (!editorID || editorID[0] == '\0') {
		logger::error("No EditorID for form in plugin: {}", targetFile->GetFilename());
		return false;
	}

	// Initialize plugin properties and tracking
	const bool isLight = targetFile->IsLight();
	const bool verboseLogging = Settings::GetSingleton()->IsVerboseLogging();
	auto& assignedIDs = assignedFormIDs_[targetFile];

	// Generate initial FormID based on EditorID
	const auto startCounter = GenerateBaseFormID(editorID, isLight, a_useStableHash);
	std::uint32_t counter = startCounter;
	if (verboseLogging) {
		logger::info("Generated FormID counter {:04X} for '{}'", counter, editorID);
	}

	const auto pluginPrefix = isLight
		? ESL_FLAG | (static_cast<std::uint32_t>(targetFile->smallFileCompileIndex) << ESL_INDEX_SHIFT)
		: static_cast<std::uint32_t>(targetFile->compileIndex) << ESP_INDEX_SHIFT;

	std::uint32_t newFormID = 0;
	std::uint32_t attemptCount = 0;
	outConflictFormID = 0;  // Initialize output conflict FormID

	// Attempt to assign a unique FormID
	while (attemptCount < MAX_FORMID_ATTEMPTS && counter >= FORMID_MIN) {
		newFormID = pluginPrefix | counter;

		// Validate constructed FormID
		if (newFormID == 0) {
			logger::error("Generated invalid FormID 0 for plugin: {}", targetFile->GetFilename());
			return false;
		}

		// Check for conflicts within the target plugin
		bool isAvailable = assignedIDs.find(newFormID) == assignedIDs.end();
		if (isAvailable) {
			// The candidate already includes the load-order index. Check that exact ID in the global form table.
			auto* existingForm = RE::TESForm::LookupByID(newFormID);
			if (!existingForm) {
				form->SetFormID(newFormID, false);
				assignedIDs.insert(newFormID);
				if (verboseLogging) {
					logger::info("Assigned FormID {:08X} to '{}' in plugin '{}'",
						newFormID, editorID, targetFile->GetFilename());
					if (outConflictFormID != 0) {
						logger::info("Resolved conflict for FormID {:08X} by assigning {:08X}",
							outConflictFormID, newFormID);
					}
				}
				return true;
			}

			// Log conflict with existing form in target plugin
			outConflictFormID = newFormID;
			if (verboseLogging) {
				const char* conflictEditorID = existingForm->GetFormEditorID() ? existingForm->GetFormEditorID() : "Unknown";
				logger::warn("FormID conflict {:08X} (Attempt {}/{}): Used by form '{}' (Type: {}) in plugin: {}",
					newFormID, attemptCount + 1, MAX_FORMID_ATTEMPTS,
					conflictEditorID, existingForm->GetObjectTypeName(), targetFile->GetFilename());
			}
		} else {
			// Log conflict with previously assigned FormID
			outConflictFormID = newFormID;
			if (verboseLogging) {
				logger::warn("FormID {:08X} already assigned in plugin: {} (Attempt {}/{})",
					newFormID, targetFile->GetFilename(), attemptCount + 1, MAX_FORMID_ATTEMPTS);
			}
		}

		// Fallback: decrement counter for deterministic conflict resolution
		counter--;
		attemptCount++;
	}

	// Hash retries exhausted — continue decrementing from where counter stopped
	// Stays near the hash-derived region rather than jumping to an unrelated address
	if (verboseLogging && counter >= FORMID_MIN) {
		logger::warn("Hash-derived attempts exhausted for '{}', continuing decrement from {:04X}", editorID, counter);
	}
	while (counter >= FORMID_MIN) {
		newFormID = pluginPrefix | counter;

		if (newFormID != 0 && assignedIDs.find(newFormID) == assignedIDs.end()) {
			auto* existingForm = RE::TESForm::LookupByID(newFormID);
			if (!existingForm) {
				form->SetFormID(newFormID, false);
				assignedIDs.insert(newFormID);
				if (verboseLogging) {
					logger::info("Assigned FormID {:08X} to '{}' in plugin '{}' (extended decrement fallback)",
						newFormID, editorID, targetFile->GetFilename());
				}
				return true;
			}
		}

		if (counter == FORMID_MIN)
			break;
		counter--;
	}

	// The downward scan reached the minimum. Try the IDs above the original candidate.
	const auto maxFormID = isLight ? ESL_HIGH_START : ESP_HIGH_START;
	for (auto upCounter = startCounter + 1; upCounter <= maxFormID; ++upCounter) {
		newFormID = pluginPrefix | upCounter;
		if (assignedIDs.contains(newFormID) || RE::TESForm::LookupByID(newFormID)) {
			continue;
		}

		form->SetFormID(newFormID, false);
		assignedIDs.insert(newFormID);
		if (verboseLogging) {
			logger::info("Assigned FormID {:08X} to '{}' in plugin '{}' (upward fallback)",
				newFormID, editorID, targetFile->GetFilename());
		}
		return true;
	}

	// Last-resort ESL fallback: when a large ESL plugin (e.g. KS Hairdo's or CVEO addons)
	// exhausts 0x800..0xFFF while Unisexy.esp is not enabled, dip into the lower 0x001..0x7FF
	// ESL range accepted by Skyrim 1.6.1130+ instead of dropping parts. Existing parts that fit
	// in 0x800..0xFFF keep their exact FormIDs untouched.
	if (isLight) {
		for (std::uint32_t lowCounter = FORMID_MIN - 1; lowCounter >= ESL_LOW_START; --lowCounter) {
			newFormID = pluginPrefix | lowCounter;
			if (assignedIDs.contains(newFormID) || RE::TESForm::LookupByID(newFormID)) {
				if (lowCounter == ESL_LOW_START) {
					break;
				}
				continue;
			}

			form->SetFormID(newFormID, false);
			assignedIDs.insert(newFormID);
			if (verboseLogging) {
				logger::info("Assigned FormID {:08X} to '{}' in plugin '{}' (low-ESL fallback)",
					newFormID, editorID, targetFile->GetFilename());
			}
			return true;
		}
	}

	logger::error("Failed to assign FormID for '{}' in plugin '{}' — no available FormIDs remain in range [{:04X}..{:04X}]",
		editorID, targetFile->GetFilename(), isLight ? ESL_LOW_START : FORMID_MIN, maxFormID);
	return false;
}
