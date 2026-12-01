#include "FUCK_Register.h"
#include "PresetSync.h"

void OnInit(SKSE::MessagingInterface::Message* a_msg)
{
	switch (a_msg->type) {
	case SKSE::MessagingInterface::kPostPostLoad:
		// RaceMenu registers its interface exchange listener at kPostLoad.
		PresetSync::GetSingleton()->AcquireInterface();
		break;
	case SKSE::MessagingInterface::kDataLoaded:
		if (FUCK::Connect("Unisexy")) {
			FUCK_Register::Install();
		} else {
			logger::info("FUCK API unavailable. Using the default hair conversions.");
			Unisexy::GetSingleton()->DoSexyStuff(false);
		}
		PresetSync::GetSingleton()->Install();
		break;
	case SKSE::MessagingInterface::kPreLoadGame:
		PresetSync::GetSingleton()->OnPreLoadGame();
		break;
	case SKSE::MessagingInterface::kPostLoadGame:
		PresetSync::GetSingleton()->OnGameLoaded();
		break;
	case SKSE::MessagingInterface::kNewGame:
		PresetSync::GetSingleton()->OnNewGame();
		break;
	default:
		break;
	}
}

SKSE_EXPORT constinit auto SKSEPlugin_Version = []() {
	SKSE::PluginVersionData v;
	v.PluginVersion(Version::MAJOR);
	v.PluginName("Unisexy");
	v.AuthorName("Fuzzles");
	v.UsesAddressLibrary();
	v.UsesUpdatedStructs();
	v.CompatibleVersions({ SKSE::RUNTIME_SSE_LATEST });
	return v;
}();

SKSE_PLUGIN_QUERY(const SKSE::QueryInterface* a_skse, SKSE::PluginInfo* a_info)
{
	a_info->infoVersion = SKSE::PluginInfo::kVersion;
	a_info->name        = "Unisexy";
	a_info->version     = Version::MAJOR;

	if (a_skse->IsEditor()) {
		logger::critical("Loaded in editor, marking as incompatible"sv);
		return false;
	}
	return true;
}

void InitializeLog()
{
	auto path = logger::log_directory();
	if (!path) {
		SKSE::stl::report_and_fail("Failed to find standard logging directory"sv);
	}

	*path /= fmt::format(FMT_STRING("{}.log"), Version::PROJECT);
	auto sink = std::make_shared<spdlog::sinks::basic_file_sink_mt>(path->string(), true);

	auto log = std::make_shared<spdlog::logger>("global log"s, std::move(sink));
	log->set_level(spdlog::level::info);
	log->flush_on(spdlog::level::info);

	spdlog::set_default_logger(std::move(log));
	spdlog::set_pattern("[%H:%M:%S] %v"s);

	logger::info(FMT_STRING("{} v{}"), Version::PROJECT, Version::NAME);
}

SKSE_PLUGIN_LOAD(const SKSE::LoadInterface* a_skse)
{
	InitializeLog();

	logger::info("Game version : {}", a_skse->RuntimeVersion().string());

	SKSE::Init(a_skse, false);

	const auto messaging = SKSE::GetMessagingInterface();
	if (!messaging->RegisterListener(OnInit)) {
		return false;
	}

	return true;
}
