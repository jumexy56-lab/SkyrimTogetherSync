#include "../src/PartyJournalRules.h"
#include "../src/PartySnapshotRules.h"
#include "../src/MotionRules.h"
#include "../src/QuestInbox.h"
#include <thread>
#include <cassert>
#include <cmath>
#include <iostream>
using namespace TS::PartyJournalRules;
int main() {
    Local l{true,false,false,true,false,true,true,true,10,{10}};
    Peer p{true,false,false,40,{10,20,30,40}};
    assert(Next(l,p).action==Action::conflict);
    for (auto stage: {20u,30u,40u}) {
        auto d=Next(l,p,true);
        assert(d.action==Action::advance && d.stage==stage);
        l.stage=d.stage;l.history.push_back(d.stage);
    }
    assert(Next(l,p,true).action==Action::none);
    l={true,false,false,true,false,true,true,true,25,{10,25}};
    assert(Next(l,p,true).action==Action::conflict);
    l={true,false,false,true,false,true,true,true,30,{10,30}};
    assert(Next(l,p,true).action==Action::conflict);
    l={true,false,false,true,false,true,true,true,10,{10}};
    l.sameAliases=false; assert(Next(l,p,true).action==Action::conflict);
    l.sameAliases=true;l.sameInstance=false; assert(Next(l,p,true).action==Action::conflict);
    l.sameInstance=true;l.terminal=true;assert(Next(l,p,true).action==Action::none);
    l.terminal=false;l.oneShot=false;assert(Next(l,p,true,true).stage==20);
    l.sameAliases=false; assert(Next(l,p,true,true).action==Action::conflict);
    l.sameAliases=true; l.sameInstance=false; assert(Next(l,p,true,true).action==Action::conflict);
    l.sameInstance=true; assert(Next(l,p,false,true).action==Action::conflict);
    assert(Next(l,p,true,false).action==Action::none);
    auto single=p;single.stage=20;single.history={10,20};
    assert(Next(l,single,false,true).stage==20);
    assert(Next(l,single,false,false).action==Action::none);
    // A history with an inserted old branch stage must not replay even
    // when the remote has just one additional stage.
    Local gap{true,false,false,true,false,true,true,true,30,{10,30}};
    Peer different{true,false,false,40,{10,20,30,40}};
    assert(Next(gap,different,true).action==Action::conflict);
    // Verified terminal catch-up is still forward and idempotent.
    Local terminalCatchUp{true,false,false,true,false,true,true,true,40,{10,20,30,40}};
    Peer terminalPeer{false,true,false,200,{10,20,30,40,100,200}};
    assert(Next(terminalCatchUp,terminalPeer,true).stage==100);
    terminalCatchUp.stage=100; terminalCatchUp.history.push_back(100);
    assert(Next(terminalCatchUp,terminalPeer,true).stage==200);
    terminalCatchUp.terminal=true;
    assert(Next(terminalCatchUp,terminalPeer,true).action==Action::none);
    Local fresh{false,false,true,true,true,false,false,true,0,{}};
    assert(Next(fresh,p,true).action==Action::start);
    assert(Next(fresh,p,false).action==Action::conflict);
    assert(Next(fresh,Peer{true,false,false,0,{}},true).action==Action::start);
    auto deterministic=fresh;deterministic.oneShot=false;
    auto first=Peer{true,false,false,10,{10}}; assert(Next(deterministic,first,true).action==Action::start);
    assert(Next(deterministic,p,true).action==Action::conflict);
    deterministic.safeStart=false;
    assert(Next(deterministic,first,true).action==Action::conflict);
    Local seeded{true,false,false,false,false,true,true,true,0,{}};
    assert(CanSeedRunningJournal(seeded,first,true,true,true));
    assert(Next(seeded,first,true,CanSeedRunningJournal(seeded,first,true,true,true)).stage==10);
    assert(!CanSeedRunningJournal(seeded,p,true,true,true));
    assert(!CanSeedRunningJournal(seeded,first,true,false,true));
    assert(!CanSeedRunningJournal(seeded,first,false,true,true));
    seeded.sameInstance=false;assert(!CanSeedRunningJournal(seeded,first,true,true,true));
    seeded.sameInstance=true;seeded.sameAliases=false;assert(!CanSeedRunningJournal(seeded,first,true,true,true));
    seeded.sameAliases=true;seeded.idle=false;assert(!CanSeedRunningJournal(seeded,first,true,true,true));
    seeded.idle=true;seeded.terminal=true;assert(!CanSeedRunningJournal(seeded,first,true,true,true));
    assert(CanCompleteGoal(1,3,true,true));
    assert(!CanCompleteGoal(3,1,true,true));
    assert(!CanCompleteGoal(1,3,false,true));
    assert(!CanCompleteGoal(1,3,true,false));
    TS::QuestInboxRules::Inbox<unsigned> inbox;
    using QClock=TS::QuestInboxRules::Clock;
    const auto now=QClock::now();
    std::thread aThread([&] { for (unsigned i=0;i<500;++i) assert(inbox.Push(i,1,now)); });
    std::thread bThread([&] { for (unsigned i=0;i<500;++i) assert(inbox.Push(i,2,now)); });
    aThread.join(); bThread.join();
    unsigned previous[2]={}, counts[2]={};
    for (const auto& entry:inbox.Take(1000)) {
        auto slot=static_cast<unsigned>(entry.epoch-1);
        assert(entry.value==previous[slot]++);
        ++counts[slot];
    }
    assert(counts[0]==500 && counts[1]==500);
    for (unsigned i=0;i<1024;++i) assert(inbox.Push(i,3,now));
    assert(!inbox.Push(1024,3,now));
    assert(inbox.Take(48).size()==48);
    inbox.Clear(); assert(inbox.Take(48).empty());
    TS::QuestInboxRules::StableCell gate;
    using namespace std::chrono_literals;
    assert(!gate.Ready(true,1,now));
    assert(!gate.Ready(true,1,now+1s));
    assert(gate.Ready(true,1,now+2s));
    assert(!gate.Ready(false,1,now+3s));
    assert(!gate.Ready(true,1,now+4s));
    assert(!gate.Ready(true,2,now+5s));
    assert(gate.Ready(true,2,now+7s));
    auto done=p;done.terminal=true;done.running=false;assert(Next(fresh,done,true).action==Action::conflict);
    TS::PartySnapshotRules::Assembly a;
    assert(!a.Accept(1,1,2,"B"));
    auto complete=a.Accept(1,0,2,"A");assert(complete && (*complete)[0]=="A" && (*complete)[1]=="B");
    assert(!a.Accept(1,0,1,"stale"));
    assert(!a.Accept(2,0,2,"a"));
    assert(!a.Accept(2,0,2,"conflict"));
    assert(!a.Accept(2,1,2,"b"));
    assert(a.Accept(3,0,1,""));
    assert(!a.Accept(4,0,0,"bad"));
    using namespace TS::MotionRules;
    assert(Alpha(-30)==0 && Alpha(45)==0.5f && Alpha(1000)==1);
    assert(Axis(0,100,0.5f)==50 && Axis(3,8,2)==8);
    assert(std::abs(Angle(179*pi/180,-179*pi/180,0.5f)-pi)<0.001f);
    std::cout<<"Journal replay, atomic snapshots and motion rules passed\n";
}
