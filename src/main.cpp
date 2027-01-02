#include "Beta.h"
#include "MainQueue.h"
#include "SafeFrame.h"
#include "HouseSync.h"
#include "ItemSync.h"
#include "WaitSync.h"
#include "KeySync.h"
#include "NameTags.h"
#include "NewsFeed.h"
#include "PapyrusAPI.h"
#include "PartyChest.h"
#include "Net.h"
#include "Notify.h"
#include "QuestSync.h"
#include "Serialization.h"
#include "Settings.h"
#include "State.h"
#include "WorldSync.h"
#include "WordSync.h"

#include <spdlog/sinks/basic_file_sink.h>

namespace TS
{
	void OnFrame()
	{
		static auto lastSettingsCheck = std::chrono::steady_clock::now();
		static auto lastWhoAmI = std::chrono::steady_clock::time_point{};
		const auto  now = std::chrono::steady_clock::now();
		// Pick up changes made in the Esc menu.
		if (now - lastSettingsCheck > std::chrono::seconds(2)) {
			lastSettingsCheck = now;
			if (Settings::Get().ReloadIfChanged()) {
				HouseSync::OnSettingsReloaded();
			}
		}
		// Learn (and keep confirming) our own name as the party sees it.
		if (State::inGame && now - lastWhoAmI > std::chrono::seconds(60)) {
			lastWhoAmI = now;
			Net::DiscoverOwnName();
		}
        Beta::Tick();
        const bool stable = MainQueue::Tick();
        if (stable && Net::IsConnected()) {
            static auto nextSync = std::chrono::steady_clock::time_point{};
            if (now >= nextSync && MainQueue::syncRequested.exchange(false)) {
                nextSync = now + std::chrono::seconds(6);
                SKSE::log::info("[V5.2] requesting/sharing current snapshots on stable frame");
                QuestSync::SendHello(); KeySync::SendHello(); WorldSync::SendHello();
                WordSync::SendHello(); HouseSync::SendHello(); ItemSync::SendHello();
                QuestSync::BroadcastSnapshot(); KeySync::BroadcastSnapshot(); WorldSync::BroadcastSnapshot();
                WordSync::BroadcastSnapshot(); HouseSync::BroadcastSnapshot(); ItemSync::BroadcastSnapshot();
            }
        }
        QuestSync::JournalTick();
        // These frame scans can also read or apply world state.
        if (stable && WorldFrameSafe()) {
            WordSync::Tick();
            HouseSync::Tick();
        }
		WorldSync::Tick();
        ItemSync::Tick();
	}
}

namespace
{
	void SetupLog()
	{
		auto folder = SKSE::log::log_directory();
		if (!folder) {
			return;
		}
		auto path = *folder / "TogetherSync.log";
		auto sink = std::make_shared<spdlog::sinks::basic_file_sink_mt>(path.string(), true);
		auto logger = std::make_shared<spdlog::logger>("TogetherSync", std::move(sink));
		logger->set_level(spdlog::level::info);
		logger->flush_on(spdlog::level::info);
		logger->set_pattern("[%Y-%m-%d %H:%M:%S.%e] [%l] %v");
		spdlog::set_default_logger(std::move(logger));
	}

	void OnGameReady()
	{
		TS::MainQueue::Invalidate();
		TS::Beta::Reset();
		TS::State::inGame = true;
		TS::WorldSync::OnGameReady();
		TS::NewsFeed::OnGameReady();
		TS::WordSync::OnGameReady();
		TS::HouseSync::OnGameReady();
		TS::ItemSync::OnGameReady();
		TS::WaitSync::OnGameReady();
		if (!TS::Net::TryInit()) {
			TS::Notify("TogetherSync: STR Plugin Messaging API not found - sharing is off");
			return;
		}
        // A save-ready message is not proof that the new cell is stable.
        TS::MainQueue::RequestSync();
	}

	void OnSKSEMessage(SKSE::MessagingInterface::Message* a_msg)
	{
		switch (a_msg->type) {
		case SKSE::MessagingInterface::kDataLoaded:
			TS::Settings::Get().Load();
			TS::Net::RegisterChannel("togethersync.me.v1", [](TS::Net::Incoming&&) {});  // see Net::DiscoverOwnName
			TS::QuestSync::Install();
			TS::Beta::Install();
			TS::KeySync::Install();
			TS::WorldSync::Install();
			TS::NewsFeed::Install();
			TS::NameTags::Install();
			TS::PartyChest::Install();
			TS::WordSync::Install();
			TS::HouseSync::Install();
			TS::ItemSync::Install();
			TS::WaitSync::Install();
			// When another player's character appears in our world, send them our progress.
            TS::Net::OnPeerJoined([]() { TS::MainQueue::RequestSync(); });
			TS::Net::TryInit();
			break;
		case SKSE::MessagingInterface::kPreLoadGame:
			TS::State::inGame = false;
            TS::MainQueue::Invalidate();
			TS::Beta::Reset();
			break;
		case SKSE::MessagingInterface::kPostLoadGame:
		case SKSE::MessagingInterface::kNewGame:
			OnGameReady();
			break;
		default:
			break;
		}
	}
}

SKSEPluginLoad(const SKSE::LoadInterface* a_skse)
{
	SetupLog();
	// A little trampoline space for shared waiting's clock hook (WaitSync.cpp).
	SKSE::Init(a_skse, { .trampoline = true, .trampolineSize = 64 });
	SKSE::log::info("TogetherSync {} loading on Skyrim {}", SKSE::PluginDeclaration::GetSingleton()->GetVersion().string("."), a_skse->RuntimeVersion().string("."));

	SKSE::log::info("[V5.2] coop-sync review build; MERGE4; guarded main queue and journal cache");

	TS::Serialization::Register();
	TS::PapyrusAPI::Register();

	if (!SKSE::GetMessagingInterface()->RegisterListener(OnSKSEMessage)) {
		SKSE::log::critical("Could not register SKSE message listener");
		return false;
	}
	return true;
}
