#pragma once
#include "QuestInbox.h"

namespace TS::MainQueueRules
{
    using Clock = QuestInboxRules::Clock;
    enum class Kind { durable, news };
    enum class Action { apply, discard, requestSnapshot };

    // Never replay work across a load or a changed local server connection.
    // Durable state is recoverable from a current snapshot; old news is not.
    inline Action Decide(std::uint64_t receivedEpoch, std::uint64_t epoch,
                         std::uint64_t receivedConnection, std::uint64_t connection,
                         Clock::time_point received, Clock::time_point now, Kind kind)
    {
        if (!connection || receivedEpoch != epoch || receivedConnection != connection)
            return Action::discard;
        const auto ttl = kind == Kind::durable ? std::chrono::minutes(10) : std::chrono::minutes(1);
        if (now < received || now - received >= ttl)
            return kind == Kind::durable ? Action::requestSnapshot : Action::discard;
        return Action::apply;
    }
}
