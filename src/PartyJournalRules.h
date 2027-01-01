#pragma once
#include <algorithm>
#include <cstdint>
#include <vector>

namespace TS::PartyJournalRules
{
    using Stages = std::vector<std::uint16_t>;
    enum class Action { none, start, advance, conflict };

    // Histories contain actual reached stages, sorted and unique. Do not equate
    // a greater stage number with a more advanced or compatible branch.
    inline bool Extends(const Stages& local, const Stages& peer)
    {
        return std::includes(peer.begin(), peer.end(), local.begin(), local.end());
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

    inline Action Plan(const Local& local, const Peer& peer)
    {
        if (local.terminal || !local.idle || !local.oneShot || peer.failed ||
            (!peer.running && !peer.terminal) || peer.history.empty()) return Action::none;
        if (!local.running) {
            // Starting a never-run fixed-reference quest can itself execute a
            // startup stage. Only one initial nonzero reached stage is eligible.
            if (!local.fresh || !local.safeStart || !peer.running || peer.terminal ||
                local.stage || !local.history.empty()) return Action::conflict;
            const auto count = std::count_if(peer.history.begin(),peer.history.end(),[](auto n){return n!=0;});
            return count<=1 && (peer.stage==0 || peer.history.back()==peer.stage)
                ? Action::start : Action::conflict;
        }
        if (!local.sameInstance || !local.sameAliases) return Action::conflict;
        if (local.history==peer.history) return Action::none;
        if (!Extends(local.history,peer.history)) {
            // Local side may simply be ahead; never rewind it.
            return Extends(peer.history,local.history) ? Action::none : Action::conflict;
        }
        // Exactly one new stage, and it is the peer's current forward stage.
        // Replaying unordered history or forcing a different branch is unsafe.
        unsigned missing=0; std::uint16_t next{};
        for (auto n:peer.history) {
            if (!std::binary_search(local.history.begin(),local.history.end(),n)) { ++missing; next=n; }
        }
        if (missing==1 && next==peer.stage && next>local.stage) return Action::advance;
        return Action::conflict;
    }
}
