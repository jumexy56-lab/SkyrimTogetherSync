#include "../src/MainQueueRules.h"
#include "../src/PartySnapshotRules.h"
#include <cassert>
#include <iostream>

int main() {
    using namespace TS::MainQueueRules;
    using namespace std::chrono_literals;
    const auto now=Clock::now();
    assert(Decide(1,1,7,7,now,now+1s,Kind::durable)==Action::apply);
    assert(Decide(1,2,7,7,now,now+1s,Kind::durable)==Action::discard);
    assert(Decide(1,1,7,8,now,now+1s,Kind::durable)==Action::discard);
    assert(Decide(1,1,7,0,now,now+1s,Kind::durable)==Action::discard);
    assert(Decide(1,1,7,7,now,now+10min,Kind::durable)==Action::requestSnapshot);
    assert(Decide(1,1,7,7,now,now+1min,Kind::news)==Action::discard);
    assert(Decide(1,1,7,7,now,now-1s,Kind::durable)==Action::requestSnapshot);
    using namespace TS::PartySnapshotRules;
    assert(RetainForReport(35s));
    assert(!RetainForReport(10min+1ms));
    assert(!CanApply(35s,35s));
    assert(!CanApply(1s,1s));
    assert(CanApply(2s,2s));
    assert(CanApply(6500ms,1500ms));
    assert(!CanApply(6501ms,1500ms));
    assert(!CanApply(-1ms,2s));
    std::cout << "main queue and snapshot freshness passed\n";
}
