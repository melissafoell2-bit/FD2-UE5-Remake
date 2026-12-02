#pragma once
#include "CoreMinimal.h"

// Durations of the unchanged DOS presentation callers. These are read-only
// predictions for an external renderer, verified against instruction oracles.
namespace Fd2TownSourceClock
{
inline double Bios(double Time,int32 Ticks)
{constexpr double Hz=1193182./65536.;return (FMath::FloorToDouble(Time*Hz+1e-9)+Ticks)/Hz;}
inline double Revival(double Start)
{
    double T=Start;
    for(int32 I=0;I<10;++I)T=Bios(T,2); // initial wait and nine source frames
    T+=32*.004;T=Bios(T,10);T+=32*.004;T=Bios(T,5);
    return T-Start;
}
inline double Promotion(double Start)
{
    double T=Start+64*.002;
    for(int32 I=0;I<17;++I)T=Bios(T,1); // initial wait and sixteen old-form ticks
    T+=20*.01;
    for(int32 I=0;I<24;++I)T=Bios(T,1);
    T+=64*.002+65*.002;
    return T-Start;
}
inline double Cash(const TArray<int32>& Before,const TArray<int32>& After)
{
    int32 Steps=0;for(int32 I=0;I<FMath::Min(Before.Num(),After.Num());++I)Steps=FMath::Max(Steps,(Before[I]-After[I]+10)%10);
    return Steps*9*.01;
}
}
