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
		bool verboseLogging = false;

		bool IsEnabled(HeadPartType a_type, bool a_toFemale) const;
		bool IsShowOnly(HeadPartType a_type) const;
	};

	const char* Name() const override { return "$UNISEXY_Name"_T; }
	void Draw() override;
	void OnClose() override;

	void Load();
	const Values& GetValues() const { return _values; }
	bool IsVerboseLogging() const { return _values.verboseLogging; }
	static std::string GetHeadPartTypeName(HeadPartType a_type);

private:
	Values _defaults;
	Values _values;
	bool _dirty = false;
};
