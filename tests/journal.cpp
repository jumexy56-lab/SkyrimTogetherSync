#include "../src/JournalRules.h"
#include <cassert>
using namespace TS::JournalRules;
int main()
{
    static_assert(CanTrack(false,true,false,false,true,true,true,1));
    static_assert(!CanTrack(true,true,false,false,true,true,true,1));
    static_assert(!CanTrack(false,false,false,false,true,true,true,1));
    static_assert(!CanTrack(false,true,true,false,true,true,true,1));
    static_assert(!CanTrack(false,true,false,true,true,true,true,1));
    static_assert(!CanTrack(false,true,false,false,false,true,true,1));
    static_assert(!CanTrack(false,true,false,false,true,false,true,1));
    static_assert(!CanTrack(false,true,false,false,true,true,false,1));
    static_assert(!CanTrack(false,true,false,false,true,true,true,0));
    static_assert(CanDisplay(true,false,false,true,true,true,0));
    static_assert(!CanDisplay(false,false,false,true,true,true,0));
    static_assert(!CanDisplay(true,true,false,true,true,true,0));
    static_assert(!CanDisplay(true,false,true,true,true,true,0));
    static_assert(!CanDisplay(true,false,false,false,true,true,0));
    static_assert(!CanDisplay(true,false,false,true,false,true,0));
    static_assert(!CanDisplay(true,false,false,true,true,false,0));
    for(unsigned state=1;state<=5;++state) assert(!CanDisplay(true,false,false,true,true,true,state));
}
