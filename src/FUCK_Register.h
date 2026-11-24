#pragma once

#include "Settings.h"
#include "Unisexy.h"

namespace FUCK_Register
{
	inline void Install()
	{
		auto* settings = Settings::GetSingleton();
		settings->Load();
		Unisexy::GetSingleton()->DoSexyStuff(true);

		static FUCK::MenuEventListener raceMenuListener([](const char* a_menuName, bool a_opening) {
			if (!a_opening && std::string_view(a_menuName) == RE::RaceSexMenu::MENU_NAME) {
				SKSE::GetTaskInterface()->AddTask([] {
					Unisexy::GetSingleton()->ApplyPendingSettings();
				});
			}
		});

		FUCK::RegisterTool(settings);
	}
}
