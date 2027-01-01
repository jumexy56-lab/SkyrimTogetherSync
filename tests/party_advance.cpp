#include "../src/PartyJournalRules.h"
#include "../src/PartySnapshotRules.h"
#include "../src/MotionRules.h"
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
    l.terminal=false;l.oneShot=false;assert(Next(l,p,true,true).action==Action::conflict);
    auto single=p;single.stage=20;single.history={10,20};
    assert(Next(l,single,false,true).stage==20);
    assert(Next(l,single,false,false).action==Action::none);
    Local fresh{false,false,true,true,true,false,false,true,0,{}};
    assert(Next(fresh,p,true).action==Action::start);
    assert(Next(fresh,p,false).action==Action::conflict);
    assert(Next(fresh,Peer{true,false,false,0,{}},true).action==Action::start);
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
