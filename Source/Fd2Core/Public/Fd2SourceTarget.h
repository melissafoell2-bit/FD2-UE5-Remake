#pragma once

#include "Fd2Core.h"

namespace fd2 {
enum class SourcePlayerTargetKind : std::uint8_t { Attack, Spell, Item, Give, TeleportDestination };
struct SourcePlayerTargetRequest {
    SourcePlayerTargetKind kind=SourcePlayerTargetKind::Attack;
    RuntimeSlot actor;
    int sourceIndex=-1; // spell ID or inventory index; unused for attack/give/destination
    Cell origin; // source cursor before entering this selector
    RuntimeSlot target; // ECFE6 transported unit; not the acting caster
};
struct SourceTargetSelection {
    SourcePlayerTargetRequest request;
    int selectorMode=0; // ECFE0..3 camps,4 marked cell,5 no confirmation,6 teleport destination
    int cursorMode=1; // caller writes original1A83; this data API does not write globals
    int range=0,minimum=0,campSelector=0; // original11F60 arguments; range>=16 is a cross
    std::vector<RuntimeSlot> cycleSlots; // actual ECFE byte-list in runtime-slot order
    RuntimeSlot initialFocus; // invalid for empty list or source form121
    bool fixedAffectedTargets=false; // distance0 spell captures targets before ECFE4/5
    std::vector<RuntimeSlot> affectedTargets; // only the fixed distance0 branch
};
} // namespace fd2
