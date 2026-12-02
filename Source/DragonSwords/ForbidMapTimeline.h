#pragma once
#include "CoreMinimal.h"
struct FDragonForbidMoment
{
    int32 Slot=-1,Ordinal=0;FIntPoint Tile;FVector Position;
    double Rise=0,Hit=0,Pan=0;bool bMiss=false;
};
// Immutable recipient order and outcome enter from the source receipt only.
struct FDragonForbidMapTimeline
{
    int32 Spell=22;double Last=0,Frames=0;
    TArray<FDragonForbidMoment> Recipients;
    bool Build(TArray<FDragonForbidMoment> Rows,FVector Center,int32 SpellId=22);
    const FDragonForbidMoment* Find(int32 Slot)const{return Recipients.FindByPredicate([&](const auto& R){return R.Slot==Slot;});}
    double NativeFrame(double Frame)const;
};
