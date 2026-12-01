#include "RaceFilter.h"
#include "PCH.h"

void RaceFilter::Init(const Settings& a_settings)
{
	const auto races = a_settings.GetRaceFilterRaces();
	_active = !races.empty();
	_targetRaces.clear();
	_listCache.clear();
	_listsByRaces.clear();

	if (!_active) {
		logger::info("Race filter: off (Unisexy parts apply to every race)");
		return;
	}

	for (const auto& editorID : races) {
		if (auto* race = RE::TESForm::LookupByEditorID<RE::TESRace>(editorID)) {
			if (std::find(_targetRaces.begin(), _targetRaces.end(), race) == _targetRaces.end()) {
				_targetRaces.push_back(race);
			}
		} else {
			logger::warn("Race filter: race '{}' not found", editorID);
		}
	}

	logger::info("Race filter: on, {} of {} listed races found", _targetRaces.size(), races.size());
	if (a_settings.IsVerboseLogging()) {
		for (const auto* race : _targetRaces) {
			logger::info("  Target race: {} [{:08X}]", race->GetFormEditorID(), race->formID);
		}
	}
}

bool RaceFilter::IsEligible(const RE::TESRace* a_race, const RE::BGSListForm* a_sourceList) const
{
	return a_sourceList->HasForm(a_race) ||
	       (a_race->armorParentRace && a_sourceList->HasForm(a_race->armorParentRace)) ||
	       (a_race->morphRace && a_sourceList->HasForm(a_race->morphRace));
}

RE::BGSListForm* RaceFilter::GetFilteredList(const RE::BGSListForm* a_sourceList)
{
	if (const auto it = _listCache.find(a_sourceList); it != _listCache.end()) {
		return it->second;
	}

	// A null validRaces list (no RNAM) means all races are eligible in Skyrim.
	std::vector<RE::TESRace*> races;
	if (!a_sourceList) {
		races = _targetRaces;
	} else {
		for (auto* race : _targetRaces) {
			if (IsEligible(race, a_sourceList)) {
				races.push_back(race);
			}
		}
	}

	RE::BGSListForm* result = nullptr;
	if (!races.empty()) {
		if (const auto it = _listsByRaces.find(races); it != _listsByRaces.end()) {
			result = it->second;
		} else {
			const auto listFactory = RE::IFormFactory::GetConcreteFormFactoryByType<RE::BGSListForm>();
			result = listFactory ? listFactory->Create() : nullptr;
			if (!result) {
				logger::error("Race filter: could not create a race list");
				return nullptr;
			}
			for (auto* race : races) {
				result->forms.push_back(race);
			}
			_listsByRaces.emplace(std::move(races), result);
		}
	}

	_listCache.emplace(a_sourceList, result);
	return result;
}
