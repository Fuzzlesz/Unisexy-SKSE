#pragma once

#include "Settings.h"

class Unisexy : public clib_util::singleton::ISingleton<Unisexy>
{
public:
	void DoSexyStuff(bool a_prepareAll);
	void ApplySettings(const Settings::Values& a_values);
	void ApplyPendingSettings();

private:
	struct Variant
	{
		RE::BGSHeadPart* original;
		RE::BGSHeadPart* converted;
		Settings::HeadPartType type;
		bool toFemale;
	};

	std::vector<Variant> _variants;
	std::vector<RE::BGSHeadPart*> _genderlessParts;
	std::optional<Settings::Values> _pendingSettings;
	bool _prepared = false;
};
