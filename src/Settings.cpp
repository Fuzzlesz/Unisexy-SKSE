#include "Settings.h"
#include "RaceFilter.h"
#include "Unisexy.h"

#include <cctype>

namespace
{
	using Type = Settings::HeadPartType;
	using Values = Settings::Values;

	struct PartOptions
	{
		Type type;
		const char* label;
		bool Values::*male;
		bool Values::*female;
		bool Values::*showOnly;
	};

	constexpr PartOptions PARTS[] = {
		{ Type::kHair, "$UNISEXY_Hair", &Values::hairMale, &Values::hairFemale, &Values::showOnlyHair },
		{ Type::kEyes, "$UNISEXY_Eyes", &Values::eyesMale, &Values::eyesFemale, &Values::showOnlyEyes },
		{ Type::kScar, "$UNISEXY_Scars", &Values::scarsMale, &Values::scarsFemale, &Values::showOnlyScars },
		{ Type::kEyebrows, "$UNISEXY_Brows", &Values::browsMale, &Values::browsFemale, &Values::showOnlyBrows },
		{ Type::kFacialHair, "$UNISEXY_FacialHair", &Values::facialHairMale, &Values::facialHairFemale, &Values::showOnlyFacialHair },
	};

	void OptionTooltip(const char* a_text)
	{
		if (FUCK::IsItemHovered(ImGuiHoveredFlags_DelayNormal | ImGuiHoveredFlags_AllowWhenDisabled) && FUCK::BeginTooltip()) {
			FUCK::TextWrapped("%s", a_text);
			FUCK::EndTooltip();
		}
	}

	const FUCK::INI::Fields<Values> CONVERSIONS{ "Conversions", {
		{ "HairForMale", &Values::hairMale },
		{ "HairForFemale", &Values::hairFemale },
		{ "EyesForMale", &Values::eyesMale },
		{ "EyesForFemale", &Values::eyesFemale },
		{ "ScarsForMale", &Values::scarsMale },
		{ "ScarsForFemale", &Values::scarsFemale },
		{ "BrowsForMale", &Values::browsMale },
		{ "BrowsForFemale", &Values::browsFemale },
		{ "FacialHairForMale", &Values::facialHairMale },
		{ "FacialHairForFemale", &Values::facialHairFemale },
	} };

	const FUCK::INI::Fields<Values> VISIBILITY{ "ShowOnlyUnisexy", {
		{ "All", &Values::showOnlyAll },
		{ "Hair", &Values::showOnlyHair },
		{ "Eyes", &Values::showOnlyEyes },
		{ "Scars", &Values::showOnlyScars },
		{ "Brows", &Values::showOnlyBrows },
		{ "FacialHair", &Values::showOnlyFacialHair },
	} };

	const FUCK::INI::Fields<Values> PRESET{ "Preset", {
		{ "SavePartsToRaceMenuPreset", &Values::savePartsToRaceMenuPreset },
		{ "RestorePartsOnGameLoad", &Values::restorePartsOnGameLoad },
	} };

	const FUCK::INI::Fields<Values> RACE_FILTER{ "RaceFilter", {
		{ "Races", &Values::raceFilterRaces },
	} };

	const FUCK::INI::Fields<Values> DEBUG{ "Debug", {
		{ "VerboseLogging", &Values::verboseLogging },
	} };
}

bool Settings::Values::IsEnabled(HeadPartType a_type, bool a_toFemale) const
{
	for (const auto& part : PARTS) {
		if (part.type == a_type) {
			return a_toFemale ? this->*part.female : this->*part.male;
		}
	}
	return false;
}

bool Settings::Values::IsShowOnly(HeadPartType a_type) const
{
	if (showOnlyAll) {
		return true;
	}
	for (const auto& part : PARTS) {
		if (part.type == a_type) {
			return this->*part.showOnly;
		}
	}
	return false;
}

void Settings::Load()
{
	const auto loadFields = [](const CSimpleIniA& a_ini, Values& a_values) {
		const auto defaults = a_values;
		CONVERSIONS.Load(a_ini, a_values, defaults);
		VISIBILITY.Load(a_ini, a_values, defaults);
		PRESET.Load(a_ini, a_values, defaults);
		RACE_FILTER.Load(a_ini, a_values, defaults);
		DEBUG.Load(a_ini, a_values, defaults);
	};

	FUCK::PluginSettings settings;
	_defaults = {};
	settings.LoadDefaults([&](const CSimpleIniA& ini) { loadFields(ini, _defaults); });
	_values = _defaults;
	// Each layer keeps the values loaded from earlier layers for keys it omits.
	settings.Load([&](const CSimpleIniA& ini) { loadFields(ini, _values); });
	SyncAtomics();
}

void Settings::SyncAtomics()
{
	_verboseLogging.store(_values.verboseLogging, std::memory_order_relaxed);
	_savePartsToRaceMenuPreset.store(_values.savePartsToRaceMenuPreset, std::memory_order_relaxed);
	_restorePartsOnGameLoad.store(_values.restorePartsOnGameLoad, std::memory_order_relaxed);
}

void Settings::OnClose()
{
	if (!_dirty) {
		return;
	}

	FUCK::PluginSettings().Save([this](CSimpleIniA& ini) {
		CONVERSIONS.Save(ini, _values, _defaults);
		VISIBILITY.Save(ini, _values, _defaults);
		PRESET.Save(ini, _values, _defaults);
		RACE_FILTER.Save(ini, _values, _defaults);
		DEBUG.Save(ini, _values, _defaults);
	});
	_dirty = false;

	// Try again after the settings page leaves the screen if RaceMenu was busy.
	SKSE::GetTaskInterface()->AddTask([] {
		Unisexy::GetSingleton()->ApplyPendingSettings();
	});
}

void Settings::Draw()
{
	bool changed = false;
	const bool raceFilterActive = RaceFilter::GetSingleton()->IsActive();

	FUCK::BeginDisabled(raceFilterActive);
	changed |= FUCK::Checkbox("$UNISEXY_ShowOnlyAll"_T, &_values.showOnlyAll);
	OptionTooltip("$UNISEXY_ShowOnlyAllTip"_T);
	FUCK::EndDisabled();

	if (FUCK::BeginTable("##UnisexyParts", 4, FUCK::TableFlags::kSizingStretchProp | FUCK::TableFlags::kRowBg)) {
		FUCK::TableSetupColumn("$UNISEXY_Part"_T);
		FUCK::TableSetupColumn("$UNISEXY_ForMale"_T);
		FUCK::TableSetupColumn("$UNISEXY_ForFemale"_T);
		FUCK::TableSetupColumn("$UNISEXY_ShowOnly"_T);
		FUCK::TableHeadersRow();

		for (const auto& part : PARTS) {
			FUCK::PushID(static_cast<int>(part.type));
			FUCK::TableNextRow();
			FUCK::TableNextColumn();
			FUCK::Text("%s", FUCK::Translate(part.label));
			FUCK::TableNextColumn();
			changed |= FUCK::Checkbox("##Male", &(_values.*part.male), false, false);
			OptionTooltip("$UNISEXY_ForMaleTip"_T);
			FUCK::TableNextColumn();
			changed |= FUCK::Checkbox("##Female", &(_values.*part.female), false, false);
			OptionTooltip("$UNISEXY_ForFemaleTip"_T);
			FUCK::TableNextColumn();
			FUCK::BeginDisabled(raceFilterActive || _values.showOnlyAll);
			bool showOnly = _values.showOnlyAll || _values.*part.showOnly;
			if (FUCK::Checkbox("##ShowOnly", &showOnly, false, false)) {
				_values.*part.showOnly = showOnly;
				changed = true;
			}
			OptionTooltip("$UNISEXY_ShowOnlyTip"_T);
			FUCK::EndDisabled();
			FUCK::PopID();
		}
		FUCK::EndTable();
	}

	FUCK::Spacing();
	changed |= FUCK::Checkbox("$UNISEXY_PresetSync"_T, &_values.savePartsToRaceMenuPreset);
	OptionTooltip("$UNISEXY_PresetSyncTip"_T);
	FUCK::BeginDisabled(!_values.savePartsToRaceMenuPreset);
	changed |= FUCK::Checkbox("$UNISEXY_RestoreOnLoad"_T, &_values.restorePartsOnGameLoad);
	OptionTooltip("$UNISEXY_RestoreOnLoadTip"_T);
	FUCK::EndDisabled();

	if (raceFilterActive) {
		FUCK::Spacing();
		FUCK::TextWrapped("%s", "$UNISEXY_RaceFilterActive"_T);
	}

	FUCK::Spacing();
	changed |= FUCK::Checkbox("$UNISEXY_VerboseLogging"_T, &_values.verboseLogging);
	if (FUCK::Button("$UNISEXY_Reset"_T)) {
		// Preserve INI-only [RaceFilter] Races so resetting UI toggles does not wipe it.
		auto savedRaces = std::move(_values.raceFilterRaces);
		_values = _defaults;
		_values.raceFilterRaces = std::move(savedRaces);
		changed = true;
	}

	if (changed) {
		SyncAtomics();
		_dirty = true;
		SKSE::GetTaskInterface()->AddTask([values = _values] {
			Unisexy::GetSingleton()->ApplySettings(values);
		});
	}
}

std::vector<std::string> Settings::GetRaceFilterRaces() const
{
	std::vector<std::string> result;
	const auto& raw = _values.raceFilterRaces;
	std::size_t start = 0;
	while (start <= raw.size()) {
		const auto comma = raw.find(',', start);
		const auto end = (comma == std::string::npos) ? raw.size() : comma;
		std::size_t first = start;
		while (first < end && std::isspace(static_cast<unsigned char>(raw[first]))) {
			++first;
		}
		std::size_t last = end;
		while (last > first && std::isspace(static_cast<unsigned char>(raw[last - 1]))) {
			--last;
		}
		if (last > first) {
			result.emplace_back(raw.substr(first, last - first));
		}
		if (comma == std::string::npos) {
			break;
		}
		start = comma + 1;
	}
	return result;
}

std::string Settings::GetHeadPartTypeName(HeadPartType a_type)
{
	switch (a_type) {
	case Type::kHair:
		return "Hair";
	case Type::kEyes:
		return "Eyes";
	case Type::kScar:
		return "Scars";
	case Type::kEyebrows:
		return "Brows";
	case Type::kFacialHair:
		return "FacialHair";
	case Type::kMisc:
		return "Misc";
	default:
		return "Unknown";
	}
}
