#pragma once

#include "PCH.h"

class Settings :
	public FUCK::ITool,
	public clib_util::singleton::ISingleton<Settings>
{
public:
	using HeadPartType = RE::BGSHeadPart::HeadPartType;

	struct Values
	{
		bool hairMale = true;
		bool hairFemale = true;
		bool eyesMale = false;
		bool eyesFemale = false;
		bool scarsMale = false;
		bool scarsFemale = false;
		bool browsMale = false;
		bool browsFemale = false;
		bool facialHairMale = false;
		bool facialHairFemale = false;

		bool showOnlyAll = false;
		bool showOnlyHair = false;
		bool showOnlyEyes = false;
		bool showOnlyScars = false;
		bool showOnlyBrows = false;
		bool showOnlyFacialHair = false;
		bool savePartsToRaceMenuPreset = true;
		bool restorePartsOnGameLoad = true;
		std::string raceFilterRaces;
		bool verboseLogging = false;

		bool IsEnabled(HeadPartType a_type, bool a_toFemale) const;
		bool IsShowOnly(HeadPartType a_type) const;
	};

	const char* Name() const override { return "$UNISEXY_Name"_T; }
	void Draw() override;
	void OnClose() override;

	void Load();
	const Values& GetValues() const { return _values; }
	bool IsVerboseLogging() const { return _verboseLogging.load(std::memory_order_relaxed); }
	bool IsPresetSyncEnabled() const { return _savePartsToRaceMenuPreset.load(std::memory_order_relaxed); }
	bool IsRestorePartsOnGameLoad() const { return _restorePartsOnGameLoad.load(std::memory_order_relaxed); }
	std::vector<std::string> GetRaceFilterRaces() const;
	static std::string GetHeadPartTypeName(HeadPartType a_type);

private:
	void SyncAtomics();

	Values _defaults;
	Values _values;
	std::atomic<bool> _verboseLogging{ false };
	std::atomic<bool> _savePartsToRaceMenuPreset{ true };
	std::atomic<bool> _restorePartsOnGameLoad{ true };
	bool _dirty = false;
};
