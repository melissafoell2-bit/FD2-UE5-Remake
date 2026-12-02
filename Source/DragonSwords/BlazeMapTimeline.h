#pragma once
#include "CoreMinimal.h"

struct FDragonBlazeMoment
{
    int32 Slot=-1,Ordinal=0;
    FIntPoint Tile=FIntPoint::ZeroValue;
    FVector Position=FVector::ZeroVector;
    double DistM=0,Erupt=0,Number=0,Die0=0,Vanish=0,Pan=0;
    bool bLethal=false;
};

struct FDragonBlazeUnitPose
{
    FVector Offset=FVector::ZeroVector;
    double YawDeltaDeg=0,ScaleMultiplier=1;
    bool bHidden=false;
};

// Presentation-only schedule for Skill 29 (炽炎刀) 13-cell self-centered diamond map cast.
// Consumes committed Fd2Core receipts only; never computes or alters damage, HP, MP, or RNG.
struct FDragonBlazeMapTimeline
{
    static constexpr int32 RangeOn=4;
    static constexpr int32 HeatStart=8;
    static constexpr int32 Plunge=30;
    static constexpr int32 CrackStart=32;
    static constexpr int32 PillarRise=6;
    static constexpr int32 PillarLife=30;
    static constexpr double CrackSpeedMPerFrame=0.11;

    FVector CasterGround=FVector::ZeroVector;
    double FirstErupt=42,LastErupt=42,LastVanish=0,Exit0=96,Exit1=114,Frames=136;
    int32 LethalCount=0;
    TArray<FDragonBlazeMoment> Recipients;

    bool Build(FVector InCasterGround,TArray<FDragonBlazeMoment> Rows);
    const FDragonBlazeMoment* Find(int32 Slot)const
    {return Recipients.FindByPredicate([&](const auto& R){return R.Slot==Slot;});}
    static FDragonBlazeUnitPose EvaluateUnitPose(const FDragonBlazeMoment& Moment,FVector CasterGround,double Frame);
};
