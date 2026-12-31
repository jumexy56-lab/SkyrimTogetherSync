#pragma once

namespace TS::JournalRules
{
    // Only the engine's displayed objective state counts as unfinished.
    constexpr bool CanTrack(bool active, bool enabled, bool completed, bool busy,
                            bool sameStage, bool sameInstance, bool sameTargets,
                            unsigned localState)
    {
        return !active && enabled && !completed && !busy && sameStage &&
               sameInstance && sameTargets && localState == 1;
    }

    // Displaying an existing objective is separate from changing quest stages.
    // Never resurrect completed or failed objectives.
    constexpr bool CanDisplay(bool enabled, bool completed, bool busy,
                              bool sameStage, bool sameInstance, bool sameTargets,
                              unsigned localState)
    {
        return enabled && !completed && !busy && sameStage && sameInstance &&
               sameTargets && localState == 0;
    }
}
