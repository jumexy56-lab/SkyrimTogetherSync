#pragma once
#include <algorithm>
#include <cstdint>
#include <vector>

namespace TS::PartyJournalRules
{
    using Stages = std::vector<std::uint16_t>;
    enum class Action { none, start, advance, conflict };
    struct Decision { Action action{Action::none}; std::uint16_t stage{}; unsigned pending{}; };

    inline bool Extends(const Stages& local, const Stages& peer)
    {
        return std::includes(peer.begin(), peer.end(), local.begin(), local.end());
    }
    inline bool StrictHistory(const Stages& s, std::uint16_t stage)
    {
        return (s.empty() ? stage==0 : s.back()==stage) &&
            (s.empty() || s.front()!=0) &&
            std::adjacent_find(s.begin(),s.end(),[](auto a,auto b){return a>=b;})==s.end();
    }
    struct Local {
        bool running{}, terminal{}, fresh{}, oneShot{}, safeStart{}, sameInstance{}, sameAliases{}, idle{};
        std::uint16_t stage{};
        Stages history;
    };
    struct Peer {
        bool running{}, terminal{}, failed{};
        std::uint16_t stage{};
        Stages history;
    };
    // A non-RunOnce quest may replay only when both running instances have
    // the same complete portable alias fingerprint and explicit replay is on.
    // A fresh deterministic initial start is distinct from restarting a quest.
    // Experimental multi-stage catch-up uses the observed set of reached stages
    // as a strictly forward prefix. Sorted history is NOT proof of chronology;
    // enable replay only for test saves, or explicitly reviewed quests.
    inline Decision Next(const Local& local, const Peer& peer, bool replay=false, bool singleRepeatable=false)
    {
        if (local.terminal || !local.idle || peer.failed ||
            (!peer.running && !peer.terminal)) return {};
        if (!local.running) {
            if (!local.oneShot && !replay) return {};
            if (!local.fresh || !local.safeStart || !peer.running || peer.terminal ||
                local.stage || !local.history.empty()) return {Action::conflict};
            if (!StrictHistory(peer.history,peer.stage)) return {Action::conflict};
            if (peer.history.size()<=1 || (replay && local.oneShot && peer.history.size()<=12))
                return {Action::start};
            return {Action::conflict};
        }
        if (!local.oneShot && !singleRepeatable) return {};
        if (!local.sameInstance || !local.sameAliases) return {Action::conflict};
        if (local.history==peer.history) return {};
        if (!Extends(local.history,peer.history))
            return Extends(peer.history,local.history) ? Decision{} : Decision{Action::conflict};
        Stages missing;
        for (auto n:peer.history)
            if (!std::binary_search(local.history.begin(),local.history.end(),n)) missing.push_back(n);
        if (missing.size()==1 && missing.front()==peer.stage && missing.front()>local.stage &&
            StrictHistory(local.history,local.stage) && StrictHistory(peer.history,peer.stage) &&
            std::equal(local.history.begin(),local.history.end(),peer.history.begin()))
            return {Action::advance,missing.front(),1};
        if (!replay || (!local.oneShot && !singleRepeatable) || missing.empty() || missing.size()>12 ||
            !StrictHistory(local.history,local.stage) || !StrictHistory(peer.history,peer.stage) ||
            local.history.size()>peer.history.size() ||
            !std::equal(local.history.begin(),local.history.end(),peer.history.begin()) ||
            missing.front()<=local.stage)
            return {Action::conflict};
        return {Action::advance,missing.front(),static_cast<unsigned>(missing.size())};
    }
    // A running quest without a journal row is not a new quest: it can
    // receive its confirmed first stage when both instances and all aliases
    // are already equal. Never start, reset or force an alias in this path.
    inline bool CanSeedRunningJournal(const Local& local, const Peer& peer,
        bool eligible, bool peerDisplayed, bool replay)
    {
        return replay && eligible && peerDisplayed && local.running && local.idle &&
            !local.terminal && local.sameInstance && local.sameAliases &&
            local.stage==0 && local.history.empty() && peer.running &&
            !peer.terminal && !peer.failed && peer.stage!=0 &&
            peer.history.size()==1 && peer.history.front()==peer.stage;
    }

    // A completed objective cannot be reopened by a stale peer. Completing
    // presentation, unlike advancing a stage, never executes stage fragments.
    inline bool CanCompleteGoal(unsigned here, unsigned peer, bool identityKnown, bool present)
    {
        return here==1 && peer==3 && identityKnown && present;
    }

    inline Action Plan(const Local& local,const Peer& peer)
    {
        // Original non-experimental API and its tests.
        if (peer.history.empty()) return Action::none;
        return Next(local,peer).action;
    }
}
