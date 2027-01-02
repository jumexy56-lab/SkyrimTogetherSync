#pragma once
#include <atomic>
#include <functional>
#include "Beta.h"
#include "MainQueueRules.h"
#include "Net.h"
#include "SafeFrame.h"
#include "State.h"

namespace TS::MainQueue
{
    using namespace MainQueueRules;
    struct Work {
        std::uint64_t connection{};
        Kind kind{Kind::durable};
        std::function<void()> run;
    };
    inline QuestInboxRules::Inbox<Work> inbox;
    inline std::atomic_uint64_t observedConnection{};
    inline std::atomic_bool syncRequested{}, overflowed{};

    inline void RequestSync() { syncRequested = true; }

    // Network callbacks must not touch the game or call the transport again.
    // The local connection is published by the frame owner after Beta::Tick.
    inline void Post(std::function<void()> work, STRPM::ConnectionID sender,
                     std::size_t bytes, Kind kind = Kind::durable)
    {
        if (!State::inGame || !sender || bytes > STRPM::kMaxPayloadBytes) return;
        const auto generation = Beta::epoch.load();
        const auto connection = observedConnection.load();
        if (!connection) {
            if (kind == Kind::durable) RequestSync();
            return;
        }
        if (sender == connection) return;
        if (!inbox.Push({connection, kind, std::move(work)}, generation, Clock::now())) {
            overflowed = true;
            if (kind == Kind::durable) RequestSync();
        }
    }

    inline void Invalidate()
    {
        observedConnection = 0;
        inbox.Clear();
        RequestSync();
    }

    // Call after Beta::Tick so a disconnect/load advances the epoch first.
    // Return true for a stable game frame (also usable by local house/word scans).
    inline bool Tick()
    {
        static QuestInboxRules::StableCell cell;
        static std::uint64_t generation{};
        const auto epoch = Beta::epoch.load();
        const auto id = State::inGame ? Net::Connection() : 0;
        if (observedConnection.exchange(id) != id || generation != epoch) {
            generation = epoch;
            cell = {};
            if (!id) inbox.Clear();
            if (id) RequestSync();
        }
        const bool safe = State::inGame && WorldFrameSafe();
        const auto now = Clock::now();
        auto* p = safe ? RE::PlayerCharacter::GetSingleton() : nullptr;
        auto* parent = p ? p->GetParentCell() : nullptr;
        if (!cell.Ready(safe && parent, parent ? parent->GetFormID() : 0, now)) return false;
        if (!id) return true;
        if (overflowed.exchange(false))
            SKSE::log::warn("[V5.2] frame queue full; recovering durable state from peer snapshots");
        bool expired = false;
        // Don't remove the rest of the batch if a callback opens a menu.
        for (unsigned i = 0; i < 8 && State::inGame && WorldFrameSafe(); ++i) {
            auto batch = inbox.Take(1);
            if (batch.empty()) break;
            auto& e = batch.front();
            const auto action = Decide(e.epoch, Beta::epoch.load(), e.value.connection,
                                       Net::Connection(), e.received, Clock::now(), e.value.kind);
            if (action == Action::apply) e.value.run();
            else if (action == Action::requestSnapshot) expired = true;
        }
        if (expired) {
            SKSE::log::warn("[V5.2] durable frame message expired; requesting current peer snapshots");
            RequestSync();
        }
        return WorldFrameSafe();
    }
}
