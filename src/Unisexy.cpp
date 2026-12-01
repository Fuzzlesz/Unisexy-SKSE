#include "Unisexy.h"
#include "FormIDManager.h"
#include "HeadPartUtils.h"
#include "PCH.h"
#include "PresetSync.h"
#include "RaceFilter.h"
#include "Settings.h"

namespace
{
	using HeadPartType = RE::BGSHeadPart::HeadPartType;

	bool BoolMember(const RE::GFxValue& a_value, const char* a_name)
	{
		RE::GFxValue result;
		return a_value.GetMember(a_name, &result) && result.IsBool() && result.GetBool();
	}

	bool ClipVisible(const RE::GFxValue& a_panel, const char* a_name)
	{
		RE::GFxValue clip;
		return a_panel.GetMember(a_name, &clip) && clip.IsDisplayObject() && BoolMember(clip, "_visible");
	}

	bool GetLiveRaceMenu(RE::GFxMovieView* a_movie, RE::GFxValue& a_charGen)
	{
		if (!a_movie || !a_movie->GetVariable(&a_charGen, "_global.skse.plugins.CharGen") ||
		    !a_charGen.IsObject() || !a_charGen.HasMember("ReloadSliders")) {
			return false;
		}

		RE::GFxValue panel;
		if (!a_movie->GetVariable(&panel, "_root.RaceSexMenuBaseInstance.RaceSexPanelsInstance") &&
		    !a_movie->GetVariable(&panel, "root1.Menu_mc")) {
			return false;
		}

		RE::GFxValue initialized;
		if (panel.GetMember("bMenuInitialized", &initialized) && initialized.IsBool() && !initialized.GetBool()) {
			return false;
		}

		// Leave a race change, Sculpt or a modal part picker alone until its lists are safe to rebuild.
		return ClipVisible(panel, "racePanel") && !ClipVisible(panel, "loadingIcon") &&
		       !BoolMember(panel, "bRaceChanging") &&
		       !FUCK::IsPluginWindowOpen("FUCK-RACE", "RACE_PartPicker") &&
		       !FUCK::IsPluginWindowOpen("FUCK-RACE", "RACE_Presets");
	}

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

void Unisexy::DoSexyStuff(bool a_prepareAll)
{
	if (_prepared) {
		return;
	}

	logger::info("Starting Unisexy head part processing...");
	const auto startTime = std::chrono::high_resolution_clock::now();

	const auto& settings = *Settings::GetSingleton();
	auto& dataHandler = *RE::TESDataHandler::GetSingleton();
	const auto headFactory = RE::IFormFactory::GetConcreteFormFactoryByType<RE::BGSHeadPart>();

	if (!headFactory) {
		logger::error("Could not get BGSHeadPart factory. Aborting process.");
		return;
	}

	_prepared = true;

	// Optional dedicated empty regular plugin (Unisexy.esp).
	// Why this exists:
	//   1) Borrowing FormIDs from the source plugin exhausts the 12-bit (4,095) ESL range on large
	//      ESL hair/eye mods (e.g. KS Hairdo's), causing hundreds of parts (~940 in testing) to fail
	//      creation. A regular plugin provides ~16.7M FormIDs (0x800..0xFFFFFF).
	//   2) Source plugins can add new records in future updates and collide with borrowed IDs; an
	//      empty dedicated plugin has no source records to collide with.
	//   3) When active, we pair it with a fixed FNV-1a hash (FormIDManager) and deterministic
	//      EditorID-order processing so FormIDs stay stable across compiler updates and load-order
	//      changes.
	// When Unisexy.esp is not installed/enabled, we fall back to the standard 3.0.0 source-plugin
	// behaviour so existing users who run without an .esp keep full save and preset compatibility.
	const RE::TESFile* idPlugin = dataHandler.LookupLoadedModByName(ID_PLUGIN_NAME);
	bool useDedicatedPlugin = false;
	if (idPlugin) {
		if (!idPlugin->IsLight() && idPlugin->GetCompileIndex() < 0xFE) {
			useDedicatedPlugin = true;
			logger::info("Using dedicated plugin {} (index {:02X}) for Unisexy FormIDs.",
				ID_PLUGIN_NAME, idPlugin->GetCompileIndex());
		} else {
			logger::warn("{} is ESL-flagged or invalid (index {:02X}); falling back to source-plugin FormIDs. Keep {} as a regular plugin to use dedicated IDs.",
				ID_PLUGIN_NAME, idPlugin->GetCompileIndex(), ID_PLUGIN_NAME);
		}
	} else if (const auto* lightIdPlugin = dataHandler.LookupLoadedLightModByName(ID_PLUGIN_NAME)) {
		logger::warn("{} is loaded as an ESL (light index {:03X}); falling back to source-plugin FormIDs. Keep {} as a regular (non-ESL) plugin to use dedicated IDs.",
			ID_PLUGIN_NAME, lightIdPlugin->smallFileCompileIndex, ID_PLUGIN_NAME);
	}

	// Resolve the race filter. A filter that matches no race must not fall back to "every race".
	auto& raceFilter = *RaceFilter::GetSingleton();
	raceFilter.Init(settings);
	const bool raceFilterActive = raceFilter.IsActive();
	if (raceFilterActive && !raceFilter.HasTargets()) {
		logger::error("Race filter is set but none of its races were found. No Unisexy parts created - check [RaceFilter] Races in the INI.");
		return;
	}

	// Processing counters
	int skippedByRaceFilter = 0;
	int createdCount = 0;
	int processedCount = 0;
	int failedNoSourceFile = 0;
	int formIDConflictCount = 0;
	int otherWarningCount = 0;

	FormIDManager formIDManager;
	std::vector<std::tuple<std::string, std::uint32_t, std::uint32_t>> formIDConflicts;  // Track conflict details (EditorID, Conflicting FormID, Final FormID)

	// Types that can have a converted version and bound extra parts.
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

	// In dedicated-plugin mode, sort head parts by (EditorID, defining plugin, local FormID)
	// before partitioning so FormID collision resolution is independent of load order.
	if (useDedicatedPlugin) {
		const auto sortKey = [](const RE::BGSHeadPart* a_part) {
			if (!a_part) {
				return std::tuple(std::string_view(), std::string_view(), std::uint32_t{ 0 });
			}
			const char* editorID = a_part->GetFormEditorID();
			const auto* file = a_part->GetFile(0);
			return std::tuple(
				editorID ? std::string_view(editorID) : std::string_view(),
				file ? std::string_view(file->GetFilename()) : std::string_view(),
				file ? a_part->GetLocalFormID() : a_part->formID);
		};
		std::ranges::sort(originalParts, {}, sortKey);
	}

	// Populate the default hair choices first to keep their allocation order from earlier releases.
	// Other variants always follow in load order (or EditorID order in dedicated-plugin mode),
	// regardless of which settings are enabled.
	std::stable_partition(originalParts.begin(), originalParts.end(), [](const auto* a_part) {
		return a_part && static_cast<HeadPartType>(a_part->type.get()) == HeadPartType::kHair;
	});

	// Process the original records. New clones are registered as they are made.
	for (const auto& headPart : originalParts) {
		if (!headPart) {
			continue;
		}
		processedCount++;

		const auto headPartType = a_prepareAll ? SettingsTypeFor(*headPart) :
		                                        static_cast<HeadPartType>(headPart->type.get());
		if (!a_prepareAll && headPartType != HeadPartType::kHair) {
			continue;
		}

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
		if (!isMale && !isFemale) {
			_genderlessParts.push_back(headPart);
			continue;
		}
		if (isMale == isFemale || !reportableTypes.contains(headPartType)) {
			continue;
		}

		const bool toFemale = isMale;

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

		// With the race filter on, the copy is only valid for the target races that could use the original
		RE::BGSListForm* filteredRaces = nullptr;
		if (raceFilterActive) {
			filteredRaces = raceFilter.GetFilteredList(headPart->validRaces);
			if (!filteredRaces) {
				skippedByRaceFilter++;
				continue;
			}
		}

		// Create the new gender-flipped head part
		auto* newHeadPart = HeadPartUtils::CreateUnisexyHeadPart(
			headFactory, headPart, newEditorID, toFemale, filteredRaces);
		if (!newHeadPart) {
			otherWarningCount++;  // Increment for memory allocation failure
			continue;
		}

		// Use the dedicated Unisexy.esp namespace when active; otherwise borrow from the source plugin
		const RE::TESFile* targetFile = useDedicatedPlugin ? idPlugin : headPart->GetFile();
		if (!targetFile) {
			failedNoSourceFile++;
			logger::error("No source file found for head part {} [{:08X}]. Skipping.",
				headPart->GetFormEditorID(), headPart->formID);
			delete newHeadPart;
			continue;
		}

		// Assign FormID to the new head part
		std::uint32_t conflictFormID = 0;
		if (!formIDManager.AssignFormID(newHeadPart, targetFile, conflictFormID, useDedicatedPlugin)) {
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

		// Reuse converted extra parts before registering the primary part.
		if (!HeadPartUtils::ProcessExtraParts(
				newHeadPart, headPart, formIDManager, targetFile,
				existingEditorIDs, editorIDToForm, settings, createdCount, formIDConflicts, useDedicatedPlugin)) {
			logger::error("Failed to process extra parts for {}", newEditorID);
			otherWarningCount++;
			delete newHeadPart;
			continue;
		}

		// Register the new head part with the data handler
		dataHandler.AddFormToDataHandler(newHeadPart);
		existingEditorIDs.insert(newEditorID);
		editorIDToForm[newEditorID] = newHeadPart;
		PresetSync::GetSingleton()->RegisterPart(newHeadPart, newEditorID);
		createdCount++;
		_variants.push_back({ headPart, newHeadPart, headPartType, toFemale });

		if (verboseLogging) {
			logger::info("Created head part: {} [{:08X}] (Type: {}) from source [{:08X}]",
				newEditorID, newHeadPart->formID,
				Settings::GetHeadPartTypeName(headPartType),
				headPart->formID);
		}
	}

	// Calculate processing time and log summary
	const auto endTime = std::chrono::high_resolution_clock::now();
	const auto duration = std::chrono::duration<double>(endTime - startTime).count();
	logger::info("Processing completed in {:.2f} seconds. Processed {} head parts and prepared {} variants and extra parts.",
		duration, processedCount, createdCount);

	if (raceFilterActive) {
		logger::info("Race filter skipped {} head parts that none of the target races can use.", skippedByRaceFilter);
	}

	if (failedNoSourceFile > 0) {
		logger::info("Failed to process {} head parts due to missing source files.", failedNoSourceFile);
	}

	if (verboseLogging) {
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

	ApplySettings(settings.GetValues());
}

void Unisexy::ApplySettings(const Settings::Values& a_values)
{
	_pendingSettings = a_values;
	ApplyPendingSettings();
}

void Unisexy::ApplyPendingSettings()
{
	if (!_pendingSettings) {
		return;
	}

	auto* ui = RE::UI::GetSingleton();
	const bool raceMenuOpen = ui && ui->IsMenuOpen(RE::RaceSexMenu::MENU_NAME);
	RE::GFxValue charGen;
	RE::TESNPC* npc = nullptr;
	RE::PlayerCharacter* player = nullptr;
	if (raceMenuOpen) {
		const auto menu = ui->GetMenu(RE::RaceSexMenu::MENU_NAME);
		player = RE::PlayerCharacter::GetSingleton();
		npc = player ? player->GetActorBase() : nullptr;
		if (!npc || ui->IsMenuOpen(RE::MessageBoxMenu::MENU_NAME) ||
		    !GetLiveRaceMenu(menu ? menu->uiMovie.get() : nullptr, charGen)) {
			return;
		}
	}

	using Flag = RE::BGSHeadPart::Flag;
	const auto values = *_pendingSettings;
	const bool hasOverlays = npc && npc->HasOverlays();
	std::vector<RE::BGSHeadPart*> changedParts;
	bool deferred = false;

	const auto setPlayable = [&](RE::BGSHeadPart* a_part, bool a_playable) {
		if (a_part->flags.all(Flag::kPlayable) == a_playable) {
			return;
		}

		if (!a_playable && npc) {
			// Keep the worn part in RaceMenu's list so rebuilding it can't select a different part.
			for (int i = 0; npc->headParts && i < npc->numHeadParts; ++i) {
				if (npc->headParts[i] == a_part) {
					deferred = true;
					return;
				}
			}
			if (hasOverlays && npc->GetHeadPartOverlayByType(static_cast<HeadPartType>(a_part->type.get())) == a_part) {
				deferred = true;
				return;
			}
		}

		if (raceMenuOpen) {
			changedParts.push_back(a_part);
		}
		if (a_playable) {
			a_part->flags.set(Flag::kPlayable);
		} else {
			a_part->flags.reset(Flag::kPlayable);
		}
	};

	// While RaceFilter is active, never hide original head parts because kPlayable is global
	// and hiding them would strip the originals from every race outside the filter.
	const bool raceFilterActive = RaceFilter::GetSingleton()->IsActive();
	for (const auto& variant : _variants) {
		const bool enabled = values.IsEnabled(variant.type, variant.toFemale);
		setPlayable(variant.converted, enabled);
		setPlayable(variant.original, !(!raceFilterActive && enabled && values.IsShowOnly(variant.type)));
	}
	for (auto* part : _genderlessParts) {
		setPlayable(part, !(!raceFilterActive && values.showOnlyAll));
	}

	auto* hairColour = npc && npc->headRelatedData ? npc->headRelatedData->hairColor : nullptr;
	const auto colour = hairColour ? std::optional{ hairColour->color } : std::nullopt;
	if (!changedParts.empty() && !charGen.Invoke("ReloadSliders", nullptr, nullptr, 0)) {
		// Keep the old flags if the movie couldn't rebuild its lists.
		for (auto i = changedParts.rbegin(); i != changedParts.rend(); ++i) {
			if ((*i)->flags.all(Flag::kPlayable)) {
				(*i)->flags.reset(Flag::kPlayable);
			} else {
				(*i)->flags.set(Flag::kPlayable);
			}
		}
		logger::warn("Couldn't reload RaceMenu sliders. Unisexy changes will be retried when RaceMenu closes.");
		return;
	}

	if (!changedParts.empty() && colour && npc->headRelatedData) {
		// ReloadSliders can restore the race's hair colour. Put the selected colour back before the queued 3D rebuild.
		hairColour->color = *colour;
		npc->headRelatedData->hairColor = hairColour;
		if (auto* model = player->Get3D(false)) {
			constexpr float scale = 2.0f / 255.0f;
			model->UpdateHairColor(RE::NiColor{ colour->red * scale, colour->green * scale, colour->blue * scale });
		}
	}

	if (!deferred) {
		_pendingSettings.reset();
	}
	if (values.verboseLogging) {
		logger::info("Applied Unisexy head-part visibility settings.");
	}
}
