#pragma once
#include "RockPresentation.h"

// GS11's CC-authored multi-impulse pebble motion. Outcomes and the battle RNG
// are never inputs; the only randomness is the accepted presentation seed.
// GS12 reuses this integrator with clod scale and exact settled-key coalescing.
namespace DragonQuake
{
struct FImpulse
{
    int32 Frame=0;
    double Vertical=0;
    FVector Horizontal=FVector::ZeroVector;
};
TArray<DragonRock::FSample> Pebble(double Diameter,double Extent,FVector Position,
    TArray<FImpulse> Events,uint32 Seed,int32 Start,int32 End,double InitialHeight,
    DragonRock::FGround Ground,double ExplicitScale=0.,bool bCoalesceSettled=false);
TArray<DragonRock::FSample> Spike(FVector Position,double Scale,double Lean,double Roll,
    double Yaw,int32 Index,int32 Hit,int32 End,DragonRock::FGround Ground);
TArray<DragonRock::FSample> Body(uint32 Seed,FVector Home,FVector Caster,FVector Burst,
    bool Miss,int32 Hit,int32 End,double RingStartRadius=0.,double RingSpeed=30.,int32 FirstBeat=56);
}
