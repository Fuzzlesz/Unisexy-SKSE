#include "Unisexy.h"
#include "FormIDManager.h"
#include "HeadPartUtils.h"
#include "PCH.h"
#include "Settings.h"

namespace
{
	using HeadPartType = RE::BGSHeadPart::HeadPartType;

	HeadPartType SettingsTypeFor(const RE::BGSHeadPart& a_part)
	{
		const auto type = static_cast<HeadPartType>(a_part.type.get());
		const auto rawType = static_cast<std::uint32_t>(type);
		if (rawType < 171 || rawType > 193) {
			return type;
		}

		const auto* file = a_part.GetFile();
		if (!file) {
			return type;
		}

		std::string name{ file->GetFilename() };
		std::ranges::transform(name, name.begin(), [](unsigned char a_char) {
			return static_cast<char>(std::tolower(a_char));
		});
		if (name.find("completevanillaeyeoverhaul") != std::string::npos ||
		    name.find("cveo") != std::string::npos) {
			// Use eye settings for CVEO sliders while keeping the record's original type.
			return HeadPartType::kEyes;
		}
		return type;
	}
}

void Unisexy::DoSexyStuff()
{
	logger::info("Starting Unisexy head part processing...");
	const auto startTime = std::chrono::high_resolution_clock::now();

	const auto& settings = *Settings::GetSingleton();
	auto& dataHandler = *RE::TESDataHandler::GetSingleton();
	const auto headFactory = RE::IFormFactory::GetConcreteFormFactoryByType<RE::BGSHeadPart>();

	if (!headFactory) {
		logger::error("Could not get BGSHeadPart factory. Aborting process.");
		return;
	}

	// Processing counters
	int createdCount = 0;
	int processedCount = 0;
	int failedNoSourceFile = 0;
	int disabledOriginalCount = 0;
	int formIDConflictCount = 0;
	int otherWarningCount = 0;

	FormIDManager formIDManager;
	std::vector<std::tuple<std::string, std::uint32_t, std::uint32_t>> formIDConflicts;  // Track conflict details (EditorID, Conflicting FormID, Final FormID)

	// Track skipped parts by type and gender for summary reporting
	std::map<RE::BGSHeadPart::HeadPartType, std::pair<int, int>> skippedByType;  // male skips, female skips

	// Only log skips and process extra parts for these major types to avoid spam
	static const std::set<RE::BGSHeadPart::HeadPartType> reportableTypes = {
		RE::BGSHeadPart::HeadPartType::kHair,
		RE::BGSHeadPart::HeadPartType::kFacialHair,
		RE::BGSHeadPart::HeadPartType::kScar,
		RE::BGSHeadPart::HeadPartType::kEyes,
		RE::BGSHeadPart::HeadPartType::kEyebrows,
	};

	// Registering a clone can grow the handler's array. Keep the original order in a separate list
	// so adding parts cannot invalidate the walk or change which clone gets an ID first.
	std::vector<RE::BGSHeadPart*> originalParts;
	const auto& headParts = dataHandler.GetFormArray<RE::BGSHeadPart>();
	originalParts.reserve(headParts.size());
	for (auto* headPart : headParts) {
		originalParts.push_back(headPart);
	}

	// Build set of existing EditorIDs to prevent duplicates
	std::set<std::string> existingEditorIDs;
	std::unordered_map<std::string, RE::BGSHeadPart*> editorIDToForm;
	for (const auto& existingHeadPart : originalParts) {
		if (existingHeadPart && existingHeadPart->GetFormEditorID()) {
			existingEditorIDs.insert(existingHeadPart->GetFormEditorID());
			editorIDToForm[existingHeadPart->GetFormEditorID()] = existingHeadPart;
		}
	}

	// Cache verbose logging setting
	const bool verboseLogging = settings.IsVerboseLogging();

	// Process the original records. New clones are registered as they are made.
	for (const auto& headPart : originalParts) {
		if (!headPart) {
			continue;
		}
		processedCount++;

		const auto headPartType = SettingsTypeFor(*headPart);

		// Skip non-playable head parts
		if (!headPart->flags.all(RE::BGSHeadPart::Flag::kPlayable)) {
			if (verboseLogging && reportableTypes.contains(headPartType)) {
				logger::info("Skipping non-playable head part: {} [{:08X}]",
					headPart->GetFormEditorID(), headPart->formID);
			}
			continue;
		}

		// Skip kMisc head parts as they are not player selectable
		if (headPartType == RE::BGSHeadPart::HeadPartType::kMisc) {
			continue;
		}

		// Analyze gender flags
		using Flag = RE::BGSHeadPart::Flag;
		const bool isMale = headPart->flags.all(Flag::kMale);
		const bool isFemale = headPart->flags.all(Flag::kFemale);
		const bool isGenderless = !isMale && !isFemale;

		// Handle genderless/unisex head parts
		if (isGenderless) {
			if (settings.IsShowOnlyUnisexy()) {
				headPart->flags.reset(Flag::kPlayable);
				disabledOriginalCount++;
				if (verboseLogging) {
					logger::info("Disabled genderless head part: {} [{:08X}] (Type: {})",
						headPart->GetFormEditorID(), headPart->formID,
						Settings::GetHeadPartTypeName(headPartType));
				}
			}
			continue;
		}

		// Determine if this head part should be processed and target gender
		bool shouldProcess = false;
		bool toFemale = false;

		if (isMale && !isFemale && settings.IsFemaleEnabled(headPartType)) {
			// Convert male part to female
			shouldProcess = true;
			toFemale = true;
		} else if (!isMale && isFemale && settings.IsMaleEnabled(headPartType)) {
			// Convert female part to male
			shouldProcess = true;
			toFemale = false;
		} else {
			// Track skipped parts for summary reporting
			if (reportableTypes.contains(headPartType)) {
				if (isMale && !isFemale && !settings.IsFemaleEnabled(headPartType)) {
					skippedByType[headPartType].second++;  // Female conversion disabled
				} else if (!isMale && isFemale && !settings.IsMaleEnabled(headPartType)) {
					skippedByType[headPartType].first++;  // Male conversion disabled
				}
			}
			continue;
		}

		// Generate EditorID for the new head part
		const std::string newEditorID = HeadPartUtils::GenerateUnisexyEditorID(headPart);
		if (newEditorID.empty()) {
			otherWarningCount++;  // Increment for missing EditorID
			continue;
		}

		// Skip if we already created this head part
		if (existingEditorIDs.count(newEditorID) > 0) {
			if (verboseLogging) {
				logger::info("Skipping duplicate head part: {}", newEditorID);
			}
			continue;
		}

		// Create the new gender-flipped head part
		auto* newHeadPart = HeadPartUtils::CreateUnisexyHeadPart(
			headFactory, headPart, newEditorID, toFemale);
		if (!newHeadPart) {
			otherWarningCount++;  // Increment for memory allocation failure
			continue;
		}

		// Get source file for FormID assignment
		const RE::TESFile* targetFile = headPart->GetFile();
		if (!targetFile) {
			failedNoSourceFile++;
			logger::error("No source file found for head part {} [{:08X}]. Skipping.",
				headPart->GetFormEditorID(), headPart->formID);
			delete newHeadPart;
			continue;
		}

		// Assign FormID to the new head part
		std::uint32_t conflictFormID = 0;
		if (!formIDManager.AssignFormID(newHeadPart, targetFile, conflictFormID)) {
			formIDConflictCount++;                                         // Increment for FormID conflict
			formIDConflicts.emplace_back(newEditorID, conflictFormID, 0);  // Store conflict with no final FormID
			logger::error("Failed to assign FormID for {}", newEditorID);
			delete newHeadPart;
			continue;
		}

		// Store conflict details if there was a conflict
		if (conflictFormID != 0) {
			formIDConflicts.emplace_back(newEditorID, conflictFormID, newHeadPart->formID);
			formIDConflictCount++;  // Increment for resolved conflict
		}

		// Set the file for the new head part
		newHeadPart->SetFile(const_cast<RE::TESFile*>(targetFile));

		// Process extra parts
		if (reportableTypes.contains(headPartType)) {
			if (!HeadPartUtils::ProcessExtraParts(
					newHeadPart, headPart, formIDManager, targetFile,
					existingEditorIDs, editorIDToForm, settings, createdCount, formIDConflicts)) {
				logger::error("Failed to process extra parts for {}", newEditorID);
				otherWarningCount++;  // Increment for extra parts processing failure
				delete newHeadPart;
				continue;
			}
		}

		// Register the new head part with the data handler
		dataHandler.AddFormToDataHandler(newHeadPart);
		existingEditorIDs.insert(newEditorID);
		editorIDToForm[newEditorID] = newHeadPart;
		createdCount++;

		if (verboseLogging) {
			logger::info("Created head part: {} [{:08X}] (Type: {}) from source [{:08X}]",
				newEditorID, newHeadPart->formID,
				Settings::GetHeadPartTypeName(headPartType),
				headPart->formID);
		}

		// Hide the original after its replacement has been registered.
		if (settings.IsShowOnlyUnisexy(headPartType)) {
			headPart->flags.reset(Flag::kPlayable);
			disabledOriginalCount++;
			if (verboseLogging) {
				logger::info("Disabled original head part: {} [{:08X}] (Type: {})",
					headPart->GetFormEditorID(), headPart->formID,
					Settings::GetHeadPartTypeName(headPartType));
			}
		}
	}

	// Calculate processing time and log summary
	const auto endTime = std::chrono::high_resolution_clock::now();
	const auto duration = std::chrono::duration<double>(endTime - startTime).count();
	logger::info("Processing completed in {:.2f} seconds. Processed {} head parts, created {} new parts, disabled {} original parts.",
		duration, processedCount, createdCount, disabledOriginalCount);

	if (failedNoSourceFile > 0) {
		logger::info("Failed to process {} head parts due to missing source files.", failedNoSourceFile);
	}

	// Report skipped parts and warnings summary only if verbose logging is enabled
	if (verboseLogging) {
		bool loggedAnySkips = false;
		for (const auto& type : reportableTypes) {
			const auto it = skippedByType.find(type);
			if (it != skippedByType.end() && (it->second.first > 0 || it->second.second > 0)) {
				if (!loggedAnySkips) {
					logger::info("Skipped head parts due to disabled settings:");
					loggedAnySkips = true;
				}
				if (it->second.first > 0) {
					logger::info("  {} (Male conversion): {}", Settings::GetHeadPartTypeName(type), it->second.first);
				}
				if (it->second.second > 0) {
					logger::info("  {} (Female conversion): {}", Settings::GetHeadPartTypeName(type), it->second.second);
				}
			}
		}
		if (!loggedAnySkips) {
			logger::info("No head parts were skipped due to disabled settings.");
		}

		// Log warnings summary
		logger::info("Warning summary:");
		logger::info("  FormID conflicts: {}", formIDConflictCount);
		logger::info("  Other issues (missing EditorIDs, memory allocation failures, extra parts processing failures): {}", otherWarningCount);
		if (formIDConflictCount == 0 && otherWarningCount == 0) {
			logger::info("  No warnings encountered during processing.");
		} else if (formIDConflictCount > 0) {
			logger::info("  FormID conflict details:");
			for (const auto& [editorID, conflictFormID, finalFormID] : formIDConflicts) {
				if (finalFormID != 0) {
					logger::info("    - {} [{:08X}] conflicted with [{:08X}], assigned [{:08X}]",
						editorID, conflictFormID, conflictFormID, finalFormID);
				} else {
					logger::info("    - {} [{:08X}] conflicted with [{:08X}], no FormID assigned",
						editorID, conflictFormID, conflictFormID);
				}
			}
		}
	}
}
