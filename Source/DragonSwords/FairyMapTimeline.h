#pragma once
#include "CoreMinimal.h"

struct FDragonFairyMoment
{
    int32 Slot=-1,Ordinal=0,ParalysisOrdinal=-1;
    FIntPoint Tile=FIntPoint::ZeroValue;
    FVector Position=FVector::ZeroVector;
    double DistCm=0,WindFrame=79,NumberFrame=82,Pan=0;
    int64 DisplayAmount=0;
    bool bPrePoison=false,bPreParalysis=false,bPreForbid=false;
};

struct FDragonFairyUnitPose
{
    FVector Offset=FVector::ZeroVector;
    FRotator RotDelta=FRotator::ZeroRotator;
    bool bPauseAnim=false;
};

// Presentation-only schedule for Skill 33 (风妖精) 25-tile friendly purification + heal summon map cast.
// Consumes committed Fd2Core SummonTail receipts & pre-cast adverse status snapshot only; never alters HP, MP, status, or RNG.
struct FDragonFairyMapTimeline
{
    static constexpr int32 RangeOn=4;
    static constexpr int32 CastStart=8;
    static constexpr int32 Sky0=20;
    static constexpr int32 Release=22;
    static constexpr int32 FairyIn0=36;
    static constexpr int32 FairyIn1=54;
    static constexpr int32 Wind0=76;
    static constexpr double WindSpeedCmPerFrame=26.0;
    static constexpr int32 FairyOutAfter=18;

    FVector Center=FVector::ZeroVector;
    int32 CuredPoisonCount=0,CuredParalysisCount=0,CuredForbidCount=0;
    double FirstWind=79,LastWind=84,FairyOut0=102,FairyOut1=118,Sky1=128,Frames=172;
    TArray<FDragonFairyMoment> Recipients;

    bool Build(FVector InCenter,TArray<FDragonFairyMoment> Rows);
    const FDragonFairyMoment* Find(int32 Slot)const
    {return Recipients.FindByPredicate([&](const auto& R){return R.Slot==Slot;});}
    FVector EvaluateFairyPosition(double Frame,FVector CamLoc)const;
    static FDragonFairyUnitPose EvaluateUnitPose(const FDragonFairyMoment& Moment,double Frame);
};
