#pragma once

#include "SKEE.h"

#include "RE/Skyrim.h"
#include <ClibUtil/singleton.hpp>

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <mutex>
#include <set>
#include <string>
#include <thread>
#include <unordered_map>

// Keeps the player's Unisexy head parts inside RaceMenu's own preset data.
//
// RaceMenu stores head parts in .jslot files by "Plugin.esp|FormID". Unisexy
// parts get a hash-derived FormID at runtime, so that reference only resolves
// on a machine with the same load order, plugin versions and Unisexy settings.
// To make presets portable we mirror the player's current Unisexy parts into
// RaceMenu's body-morph storage as markers keyed by EditorID:
//
//     morph name : "UNSX:<UnisexyEditorID>"   key : "Unisexy"   value : 1.0
//     morph name : "UNSX:$epoch"              key : "Unisexy"   value : random id of the last write
//
// RaceMenu saves body morphs in its co-save and in every .jslot, and clears +
// reloads them when a preset is applied. A morph name no mesh knows about is
// ignored by BodyGen, so the markers are inert. After a preset load we read
// the markers back, resolve each EditorID to the part created on this machine
// and apply it with TESNPC::ChangeHeadPart - the same call RaceMenu uses.
// The epoch value tells a re-applied preset apart from our own last write even
// when both list the same parts.
//
// Player only. Everything that touches game state runs on the main thread via
// the SKSE task interface. A small worker thread only acts as a timer: while
// RaceMenu is open (or while waiting for the player's 3D after a game load) it
// queues one Sync task every POLL_INTERVAL. Tasks never re-queue themselves -
// SKSE drains its task queue in a loop, so a self-queuing task would never let
// the frame finish.
class PresetSync : public clib_util::singleton::ISingleton<PresetSync>,
                   public RE::BSTEventSink<RE::MenuOpenCloseEvent>
{
public:
	static constexpr std::string_view MARKER_PREFIX = "UNSX:";
	static constexpr const char*      EPOCH_NAME = "UNSX:$epoch";
	static constexpr const char*      MARKER_KEY = "Unisexy";

	// Called by Unisexy for every top-level part it creates
	void RegisterPart(RE::BGSHeadPart* a_part, const std::string& a_editorID);

	// kPostPostLoad / kDataLoaded: request the BodyMorph interface from RaceMenu
	void AcquireInterface();

	// kDataLoaded: hook the RaceSex Menu open/close events
	void Install();

	// kPreLoadGame: stop any active poller before switching saves
	void OnPreLoadGame();

	// kPostLoadGame: adopt or repair the loaded character
	void OnGameLoaded();

	// kNewGame: forget the previous character
	void OnNewGame();

	RE::BSEventNotifyControl ProcessEvent(const RE::MenuOpenCloseEvent* a_event, RE::BSTEventSource<RE::MenuOpenCloseEvent>*) override;

private:
	enum class Mode
	{
		kMenu,      // RaceMenu is open: markers win over the head when they changed externally
		kGameLoad,  // save just loaded: only refill slots the engine dropped
	};

	static constexpr auto POLL_INTERVAL = std::chrono::milliseconds(100);
	static constexpr int  GAME_LOAD_TICKS = 100;  // ~10 s to wait for the player's 3D after kPostLoadGame

	bool IsEnabled() const;
	void Sync(Mode a_mode);
	void ResetTracking();

	std::set<std::string> ReadMarkers(RE::Actor* a_actor) const;
	float                 ReadEpoch(RE::Actor* a_actor) const;
	std::set<std::string> ReadCurrent(RE::TESNPC* a_npc) const;
	void                  WriteMarkers(RE::Actor* a_actor, const std::set<std::string>& a_before, const std::set<std::string>& a_after);
	bool                  ApplyPart(RE::TESNPC* a_npc, const std::string& a_editorID, bool a_onlyIfSlotEmpty);
	RE::BGSHeadPart*      ResolvePart(const std::string& a_editorID);

	void QueueTask(Mode a_mode);
	void StartPoller(Mode a_mode, int a_maxTicks);
	void StopPoller();

	SKEE::IBodyMorphInterface* _bodyMorph{ nullptr };

	std::unordered_map<std::string, RE::BGSHeadPart*>       _byEditorID;
	std::unordered_map<const RE::BGSHeadPart*, std::string> _byForm;

	// Last state we wrote or observed, used to tell our own writes from external ones
	std::set<std::string> _lastMarkers;
	float                 _lastEpoch{ 0.0f };
	bool                  _haveLast{ false };
	std::set<std::string> _warnedMissing;

	std::mutex                  _pollerLock;  // guards _poller start/stop
	std::mutex                  _pollerWake;
	std::condition_variable_any _pollerCv;
	std::atomic<bool>           _taskPending{ false };
	std::atomic<bool>           _gameLoadDone{ false };
	std::atomic<bool>           _stampOnNextSync{ false };
	// Declared last on purpose: it is destroyed (joined) first, before anything the thread touches
	std::jthread _poller;
};
