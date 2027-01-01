#include "../src/PartyJournalRules.h"
#include <cassert>
#include <iostream>
using namespace TS::PartyJournalRules;

int main()
{
    Local froki{true,false,false,true,false,true,true,true,50,{10,20,30,40,50}};
    Peer next{true,false,false,60,{10,20,30,40,50,60}};
    assert(Plan(froki,next)==Action::advance);
    auto local=froki; local.sameAliases=false;
    assert(Plan(local,next)==Action::conflict);
    local=froki; local.sameInstance=false; assert(Plan(local,next)==Action::conflict);
    local=froki; local.idle=false; assert(Plan(local,next)==Action::none);
    local=froki; local.terminal=true; assert(Plan(local,next)==Action::none);
    local=froki; local.oneShot=false; assert(Plan(local,next)==Action::none);
    auto peer=next; peer.history={10,20,40,50,60};
    assert(Plan(froki,peer)==Action::conflict);
    peer=next; peer.history={10,20,30,40,50,60,70};peer.stage=70;
    assert(Plan(froki,peer)==Action::conflict);
    peer=next; peer.history={10,20,30,40};peer.stage=40;
    assert(Plan(froki,peer)==Action::none);
    peer=next; peer.history=froki.history;peer.stage=50;
    assert(Plan(froki,peer)==Action::none);
    Local fresh{false,false,true,true,true,false,false,true,0,{}};
    Peer first{true,false,false,10,{10}};
    assert(Plan(fresh,first)==Action::start);
    local=fresh; local.safeStart=false; assert(Plan(local,first)==Action::conflict);
    local=fresh; local.fresh=false; assert(Plan(local,first)==Action::conflict);
    peer=first; peer.history={10,20}; peer.stage=20; assert(Plan(fresh,peer)==Action::conflict);
    peer=first; peer.terminal=true; peer.running=false; assert(Plan(fresh,peer)==Action::conflict);
    peer=next; peer.failed=true; assert(Plan(froki,peer)==Action::none);
    std::cout << "party journal rules passed\n";
}
