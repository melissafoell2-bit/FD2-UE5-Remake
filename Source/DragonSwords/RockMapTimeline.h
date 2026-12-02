#pragma once
#include "CoreMinimal.h"

struct FDragonRockMoment
{
    int32 Slot=-1,Ordinal=0;
    FIntPoint Tile;
    FVector Position;
    double Hit=0,Number=0,Pan=0;
    bool bMiss=false;
};

// Presentation-only schedule for the original, already committed target list.
// It has no Core or GameState reference and does not filter flying/MISS targets.
struct FDragonRockMapTimeline
{
    int32 SpellId=10;
    double Last=0,Frames=0;
    TArray<FDragonRockMoment> Recipients;
    bool Build(TArray<FDragonRockMoment> Rows,int32 SourceSpell=10);
    const FDragonRockMoment* Find(int32 Slot)const
    {return Recipients.FindByPredicate([&](const auto& R){return R.Slot==Slot;});}
};
