#pragma once
#include "QuakePresentation.h"

namespace DragonFissure
{
// The accepted tiers use different emergence and sink clocks. Random draws,
// mesh choice and placement belong to the original per-recipient layout.
TArray<DragonRock::FSample> Spike(FVector Position,double Scale,double Lean,
    double Roll,double Yaw,int32 Start,int32 Hit,int32 HoldOffset,int32 SinkOffset,
    int32 End,DragonRock::FGround Ground);
inline TArray<DragonRock::FSample> Body(uint32 Seed,FVector Home,FVector Caster,
    FVector Burst,bool Miss,int32 Hit,int32 End)
{
    return DragonQuake::Body(Seed,Home,Caster,Burst,Miss,Hit,End,120.,45.,60);
}
}
