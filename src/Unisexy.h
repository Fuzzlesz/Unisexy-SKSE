#pragma once

#include "Settings.h"

class Unisexy : public clib_util::singleton::ISingleton<Unisexy>
{
public:
	// Optional empty regular plugin used as a dedicated FormID namespace when present.
	// Prevents ESL FormID exhaustion on large hair/eye mods without affecting users who omit it.
	static constexpr const char* ID_PLUGIN_NAME = "Unisexy.esp";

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
