#pragma once

namespace TS::QuestSync
{
	// Call once after kDataLoaded.
	void Install();
	void Reset();
	void Tick();
	void JournalTick();
	// Read from the HUD/game thread only.
	const std::vector<RE::ObjectRefHandle>& QuestMarkerRefs();

    // Value-only navigation snapshot; no game object pointers survive between menus.
    struct GuidePoint {
        RE::FormID ref{}, world{}, cell{};
        RE::NiPoint3 position{};
        std::string text;
        bool party{}, door{};
    };
    std::shared_ptr<const std::vector<GuidePoint>> GuideSnapshot();

	// Sends every journal quest we have progressed so a newly joined player catches up.
	// Game thread only.
	void BroadcastSnapshot();

	// Asks everyone else to send us their snapshot (after we load a save).
	void SendHello();
}
