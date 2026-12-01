#include "PresetSync.h"
#include "PCH.h"
#include "Settings.h"

#include <random>

namespace
{
	std::string MarkerName(const std::string& a_editorID)
	{
		return std::string(PresetSync::MARKER_PREFIX) + a_editorID;
	}

	// Random id stored as a float body-morph value; kept below 2^24 so it round-trips exactly
	float NewEpoch(float a_previous)
	{
		static std::mt19937 rng{ std::random_device{}() };
		std::uniform_int_distribution<std::uint32_t> dist(1, (1u << 24) - 1);
		float epoch;
		do {
			epoch = static_cast<float>(dist(rng));
		} while (epoch == a_previous);
		return epoch;
	}

	bool RaceMatchesList(const RE::TESRace* a_race, const RE::BGSListForm* a_list)
	{
		if (!a_race || !a_list) {
			return true;
		}
		return a_list->HasForm(a_race) ||
		       (a_race->armorParentRace && a_list->HasForm(a_race->armorParentRace)) ||
		       (a_race->morphRace && a_list->HasForm(a_race->morphRace));
	}
}

void PresetSync::RegisterPart(RE::BGSHeadPart* a_part, const std::string& a_editorID)
{
	if (!a_part || a_editorID.empty()) {
		return;
	}
	_byEditorID[a_editorID] = a_part;
	_byForm[a_part] = a_editorID;
}

void PresetSync::AcquireInterface()
{
	if (_bodyMorph) {
		return;
	}

	SKEE::InterfaceExchangeMessage msg;
	const auto messaging = SKSE::GetMessagingInterface();
	if (!messaging || !messaging->Dispatch(SKEE::InterfaceExchangeMessage::kMessage_ExchangeInterface, &msg, sizeof(msg), "skee")) {
		logger::info("PresetSync: RaceMenu (skee) did not answer the interface exchange yet");
		return;
	}
	if (!msg.interfaceMap) {
		logger::warn("PresetSync: RaceMenu answered without an interface map - preset sync disabled");
		return;
	}

	auto* iface = static_cast<SKEE::IBodyMorphInterface*>(msg.interfaceMap->QueryInterface("BodyMorph"));
	if (!iface) {
		logger::warn("PresetSync: RaceMenu has no BodyMorph interface - preset sync disabled");
		return;
	}

	const auto version = iface->GetVersion();
	// HasBodyMorph was introduced in IBodyMorphInterface version 4.
	if (version < SKEE::IBodyMorphInterface::kPluginVersion4) {
		logger::warn("PresetSync: unsupported BodyMorph interface version {} (need >= {}) - preset sync disabled",
			version, static_cast<int>(SKEE::IBodyMorphInterface::kPluginVersion4));
		return;
	}

	_bodyMorph = iface;
	logger::info("PresetSync: acquired RaceMenu BodyMorph interface (version {})", version);
}

void PresetSync::Install()
{
	AcquireInterface();

	if (!_bodyMorph) {
		logger::info("PresetSync: disabled (RaceMenu interface unavailable), RaceMenu presets will not carry Unisexy parts");
		return;
	}

	// Always hook RaceMenu when the interface is available so live toggling in the FLICK settings
	// menu takes effect without restarting the game.
	if (auto* ui = RE::UI::GetSingleton()) {
		ui->AddEventSink<RE::MenuOpenCloseEvent>(this);
		logger::info("PresetSync: listening for {} ({} Unisexy parts registered, currently {})",
			RE::RaceSexMenu::MENU_NAME, _byEditorID.size(), IsEnabled() ? "enabled" : "disabled");
	} else {
		logger::error("PresetSync: UI singleton unavailable, cannot watch RaceMenu");
	}
}

void PresetSync::OnPreLoadGame()
{
	StopPoller();
}

void PresetSync::OnGameLoaded()
{
	StopPoller();
	ResetTracking();
	if (!IsEnabled()) {
		return;
	}
	if (Settings::GetSingleton()->IsRestorePartsOnGameLoad()) {
		// The player's 3D is usually not up yet at kPostLoadGame; poll until it is
		_gameLoadDone = false;
		StartPoller(Mode::kGameLoad, GAME_LOAD_TICKS);
	}
}

void PresetSync::OnNewGame()
{
	StopPoller();
	ResetTracking();
}

void PresetSync::ResetTracking()
{
	_haveLast = false;
	_lastMarkers.clear();
	_lastEpoch = 0.0f;
	_warnedMissing.clear();
}

RE::BSEventNotifyControl PresetSync::ProcessEvent(const RE::MenuOpenCloseEvent* a_event, RE::BSTEventSource<RE::MenuOpenCloseEvent>*)
{
	if (!a_event || a_event->menuName != RE::RaceSexMenu::MENU_NAME) {
		return RE::BSEventNotifyControl::kContinue;
	}

	if (a_event->opening) {
		if (IsEnabled()) {
			_stampOnNextSync = true;
			StartPoller(Mode::kMenu, 0);
		}
	} else {
		StopPoller();
		if (IsEnabled()) {
			// Final reconcile so the co-save matches whatever the player ended up with
			QueueTask(Mode::kMenu);
		}
	}
	return RE::BSEventNotifyControl::kContinue;
}

bool PresetSync::IsEnabled() const
{
	return _bodyMorph != nullptr && Settings::GetSingleton()->IsPresetSyncEnabled();
}

void PresetSync::QueueTask(Mode a_mode)
{
	// Collapse bursts: one Sync task in flight at a time
	if (_taskPending.exchange(true)) {
		return;
	}
	const auto tasks = SKSE::GetTaskInterface();
	if (!tasks) {
		_taskPending = false;
		return;
	}
	tasks->AddTask([this, a_mode]() {
		_taskPending = false;
		Sync(a_mode);
	});
}

void PresetSync::StartPoller(Mode a_mode, int a_maxTicks)
{
	StopPoller();
	std::scoped_lock lock(_pollerLock);
	_poller = std::jthread([this, a_mode, a_maxTicks](std::stop_token a_stop) {
		int ticks = 0;
		while (!a_stop.stop_requested()) {
			{
				std::unique_lock wake(_pollerWake);
				std::ignore = _pollerCv.wait_for(wake, a_stop, POLL_INTERVAL, [] { return false; });
			}
			if (a_stop.stop_requested()) {
				break;
			}
			if (a_mode == Mode::kGameLoad && _gameLoadDone.load()) {
				break;
			}
			QueueTask(a_mode);
			if (a_maxTicks > 0 && ++ticks >= a_maxTicks) {
				break;
			}
		}
	});
}

void PresetSync::StopPoller()
{
	std::scoped_lock lock(_pollerLock);
	if (_poller.joinable()) {
		_poller.request_stop();  // wakes the condition variable immediately
		_poller.join();
	}
}

void PresetSync::Sync(Mode a_mode)
{
	if (!IsEnabled()) {
		return;
	}

	auto* player = RE::PlayerCharacter::GetSingleton();
	auto* npc = player ? player->GetActorBase() : nullptr;
	if (!player || !npc || !player->Is3DLoaded()) {
		return;  // the poller retries after a game load; in the menu the next tick will
	}
	if (a_mode == Mode::kGameLoad) {
		_gameLoadDone = true;
	}

	const bool verbose = Settings::GetSingleton()->IsVerboseLogging();

	auto        markers = ReadMarkers(player);
	const float epoch = ReadEpoch(player);
	auto        current = ReadCurrent(npc);

	// Storage that differs from our last write was changed by someone else:
	// RaceMenu applying a preset, or the co-save of a freshly loaded game.
	// In Mode::kMenu, if we have no baseline yet (e.g. RestorePartsOnGameLoad was off),
	// adopt the player's current head parts as baseline instead of overwriting them with
	// potentially stale co-save markers.
	const bool external = _haveLast
		? (epoch != _lastEpoch || markers != _lastMarkers)
		: (a_mode == Mode::kGameLoad);

	if (external && markers != current) {
		const bool onlyIfSlotEmpty = (a_mode == Mode::kGameLoad);
		int        restored = 0;
		for (const auto& editorID : markers) {
			if (!current.contains(editorID) && ApplyPart(npc, editorID, onlyIfSlotEmpty)) {
				++restored;
			}
		}
		if (restored > 0) {
			current = ReadCurrent(npc);
			// Same refresh RaceMenu queues after its own preset load
			player->DoReset3D(true);
			logger::info("PresetSync: restored {} Unisexy part(s) from RaceMenu preset data", restored);
		}
	}

	if (markers != current) {
		WriteMarkers(player, markers, current);
		if (verbose) {
			logger::info("PresetSync: mirrored {} Unisexy part(s) into RaceMenu storage", current.size());
		}
	} else if (external || !_haveLast) {
		_lastEpoch = epoch;  // storage already matches the head; adopt its epoch as ours
	}

	const bool hasAnyParts = !current.empty() || !markers.empty();
	_lastMarkers = std::move(current);
	_haveLast = true;

	// After settling, give storage a fresh epoch when a new menu session starts or a game was
	// loaded: a preset saved earlier with the same parts and epoch must still read as external.
	// Skip stamping on kGameLoad when the character uses no Unisexy parts at all so vanilla saves stay clean.
	const bool stampMenu = _stampOnNextSync.exchange(false);
	if (stampMenu || (a_mode == Mode::kGameLoad && hasAnyParts)) {
		_lastEpoch = NewEpoch(_lastEpoch);
		_bodyMorph->SetMorph(player, EPOCH_NAME, MARKER_KEY, _lastEpoch);
	}
}

std::set<std::string> PresetSync::ReadMarkers(RE::Actor* a_actor) const
{
	struct Collector : SKEE::IBodyMorphInterface::MorphVisitor
	{
		std::vector<std::string> names;
		void                     Visit(RE::TESObjectREFR*, const char* a_name) override
		{
			if (a_name) {
				const std::string_view name(a_name);
				if (name.starts_with(PresetSync::MARKER_PREFIX) && name != PresetSync::EPOCH_NAME) {
					names.emplace_back(name);
				}
			}
		}
	};

	std::set<std::string> result;
	if (!_bodyMorph || !a_actor) {
		return result;
	}

	Collector collector;
	_bodyMorph->VisitMorphs(a_actor, collector);

	// A name can outlive its keys in RaceMenu's map, so confirm the key is really present
	for (const auto& name : collector.names) {
		if (_bodyMorph->HasBodyMorph(a_actor, name.c_str(), MARKER_KEY)) {
			result.insert(name.substr(PresetSync::MARKER_PREFIX.size()));
		}
	}
	return result;
}

float PresetSync::ReadEpoch(RE::Actor* a_actor) const
{
	if (!_bodyMorph || !a_actor) {
		return 0.0f;
	}
	return _bodyMorph->GetMorph(a_actor, EPOCH_NAME, MARKER_KEY);
}

std::set<std::string> PresetSync::ReadCurrent(RE::TESNPC* a_npc) const
{
	std::set<std::string> result;
	if (!a_npc) {
		return result;
	}
	const auto collect = [&](RE::BGSHeadPart* const* a_parts, std::int32_t a_count) {
		if (!a_parts) {
			return;
		}
		for (std::int32_t i = 0; i < a_count; ++i) {
			const auto* part = a_parts[i];
			if (!part) {
				continue;
			}
			if (const auto it = _byForm.find(part); it != _byForm.end()) {
				result.insert(it->second);
			}
		}
	};

	if (a_npc->HasOverlays()) {
		collect(a_npc->GetBaseOverlays(), static_cast<std::int32_t>(a_npc->GetNumBaseOverlays()));
	} else {
		collect(a_npc->headParts, static_cast<std::int32_t>(a_npc->numHeadParts));
	}
	return result;
}

void PresetSync::WriteMarkers(RE::Actor* a_actor, const std::set<std::string>& a_before, const std::set<std::string>& a_after)
{
	if (!_bodyMorph || !a_actor) {
		return;
	}
	// Remove whole names rather than just the key, otherwise RaceMenu keeps empty entries around
	for (const auto& editorID : a_before) {
		if (!a_after.contains(editorID)) {
			_bodyMorph->ClearBodyMorphNames(a_actor, MarkerName(editorID).c_str());
		}
	}
	for (const auto& editorID : a_after) {
		if (!a_before.contains(editorID)) {
			_bodyMorph->SetMorph(a_actor, MarkerName(editorID).c_str(), MARKER_KEY, 1.0f);
		}
	}
	_lastEpoch = NewEpoch(_lastEpoch);
	_bodyMorph->SetMorph(a_actor, EPOCH_NAME, MARKER_KEY, _lastEpoch);
}

RE::BGSHeadPart* PresetSync::ResolvePart(const std::string& a_editorID)
{
	if (const auto it = _byEditorID.find(a_editorID); it != _byEditorID.end()) {
		return it->second;
	}
	// Not created in this session (different settings, or a mod ships the part itself) - try the global EditorID map
	auto* part = RE::TESForm::LookupByEditorID<RE::BGSHeadPart>(a_editorID);
	if (part) {
		RegisterPart(part, a_editorID);  // so ReadCurrent recognises it from now on
	}
	return part;
}

bool PresetSync::ApplyPart(RE::TESNPC* a_npc, const std::string& a_editorID, bool a_onlyIfSlotEmpty)
{
	auto* part = ResolvePart(a_editorID);
	if (!part) {
		if (_warnedMissing.insert(a_editorID).second) {
			logger::warn("PresetSync: preset references '{}' but no such head part exists here - is the source mod installed and its conversion enabled?", a_editorID);
		}
		return false;
	}

	// Same gate RaceMenu applies to preset parts: sex flag and valid-race list
	// (including armor/morph parent races so custom races inherit eligibility cleanly).
	using Flag = RE::BGSHeadPart::Flag;
	const bool female = a_npc->GetSex() == RE::SEX::kFemale;
	if (!part->flags.all(female ? Flag::kFemale : Flag::kMale)) {
		if (_warnedMissing.insert(a_editorID).second) {
			logger::warn("PresetSync: '{}' is not flagged for the player's sex, skipping", a_editorID);
		}
		return false;
	}
	if (part->validRaces && a_npc->race && !RaceMatchesList(a_npc->race, part->validRaces)) {
		if (_warnedMissing.insert(a_editorID).second) {
			const char* raceID = a_npc->race->GetFormEditorID();
			logger::warn("PresetSync: '{}' is not valid for race {} [{:08X}], skipping", a_editorID, raceID ? raceID : "?", a_npc->race->GetFormID());
		}
		return false;
	}

	auto* existing = a_npc->GetCurrentHeadPartByType(part->type.get());
	if (existing == part) {
		return false;
	}
	if (a_onlyIfSlotEmpty && existing) {
		// Game load: the engine kept a valid part in this slot, so the marker is stale rather than dropped
		return false;
	}

	a_npc->ChangeHeadPart(part);
	logger::info("PresetSync: applied '{}' [{:08X}] (replacing {})",
		a_editorID, part->GetFormID(),
		existing && existing->GetFormEditorID() ? existing->GetFormEditorID() : "nothing");
	return true;
}
