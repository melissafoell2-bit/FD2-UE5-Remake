#pragma once
#include "CoreMinimal.h"

// Immutable receipt inputs only. This clock never writes a unit's acted bit.
struct FDragonRewindMoment
{
    int32 Slot=-1,Ordinal=0,Hoops=0;
    FIntPoint Tile;
    FVector Position;
    bool bMiss=false;
    double Show=0,Hit=0,End=0;
    float Pan=0;
};
struct FDragonRewindMapTimeline
{
    TArray<FDragonRewindMoment> Recipients;
    bool Build(TArray<FDragonRewindMoment> Input,FVector Center);
    const FDragonRewindMoment* Find(int32 Slot)const;
    static double StoneProgress(double Frame,double Hit);
};
