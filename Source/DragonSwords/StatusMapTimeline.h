#pragma once
#include "CoreMinimal.h"
struct FDragonStatusMoment
{
    int32 Slot=-1,Ordinal=0;FIntPoint Tile;FVector Position;
    double Arrival=0,ReleaseBody=0,Pan=0;bool bMiss=false;
};
// Presentation time only; this roster is supplied by immutable source receipts.
struct FDragonStatusMapTimeline
{
    int32 Spell=-1;double Last=0,Frames=0,SourceFrames=0,SourceLast=0;
    TArray<FDragonStatusMoment> Recipients;
    bool Build(int32 InSpell,TArray<FDragonStatusMoment> Rows,FVector Center);
    const FDragonStatusMoment* Find(int32 Slot)const{return Recipients.FindByPredicate([&](const auto& R){return R.Slot==Slot;});}
    double NativeFrame(double Frame)const;
};
