#pragma once
#include "CoreMinimal.h"

// CC GS04 map m2 / GS05 map m3: both strikes use the one committed receipt. These
// helpers only move presentation proxies; they never apply combat outcomes.
namespace DragonLightningMap
{
inline double Jolt(double Relative)
{
    if(Relative<0||Relative>=6)return 0;
    if(Relative<1)return Relative;
    if(Relative<3)return FMath::Lerp(1.,-.3,(Relative-1)/2.);
    return FMath::Lerp(-.3,0.,(Relative-3)/3.);
}
inline FVector2D Reaction(double Frame,bool bMiss,FVector2D Strikes=FVector2D(28,42))
{
    FVector2D Out(0,0);
    for(const double Hit:{Strikes.X,Strikes.Y})
    {
        const double Relative=Frame-Hit;
        Out.X+=Jolt(Relative)*(bMiss?5.:10.);
        if(Relative>=0&&Relative<1)Out.Y+=Relative*3.;
        else if(Relative>=1&&Relative<3)Out.Y+=(3-Relative)*1.5;
    }
    return Out;
}
inline double StrikeOffset(bool bMiss,double SourceMissOffset,double MissDistance=45.)
{
    // The accepted showcase puts its MISS in one fixed tile. Strip that
    // demonstration-only offset before binding ANY current recipient's MISS.
    return (bMiss?MissDistance:0.)-SourceMissOffset;
}
}
