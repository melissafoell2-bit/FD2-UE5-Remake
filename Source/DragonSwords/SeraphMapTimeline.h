#pragma once
#include "CoreMinimal.h"

struct FDragonSeraphRod
{
    int32 Index=0,RecipientOrdinal=0,Slot=-1;
    double StrikeFrame=80,Pan=0;
    FVector GroundPos=FVector::ZeroVector;
};

struct FDragonSeraphMoment
{
    int32 Slot=-1,Ordinal=0;
    FIntPoint Tile=FIntPoint::ZeroValue;
    FVector Position=FVector::ZeroVector;
    double DistCm=0,Erupt=128,Number=132,Die0=144,Vanish=166,Pan=0;
    double RodFrames[2]={80,84};
    bool bMiss=false,bLethal=false;
};

struct FDragonSeraphUnitPose
{
    FVector Offset=FVector::ZeroVector;
    double YawDeltaDeg=0,ScaleMultiplier=1;
    bool bHidden=false;
};

// Presentation-only schedule for Skill 32 (炽天使) 25-tile diamond area summon map cast.
// Consumes committed Fd2Core SummonTail receipts only; never computes or alters damage, HP, MP, or RNG.
struct FDragonSeraphMapTimeline
{
    static constexpr int32 RangeOn=4;
    static constexpr int32 CastStart=8;
    static constexpr int32 CircleOn=20;
    static constexpr int32 Release=22;
    static constexpr int32 Strike0=80;
    static constexpr double StrikeGap=4.0;
    static constexpr int32 EruptAfter=12;
    static constexpr int32 DieAfter=16;
    static constexpr int32 DieDuration=22;
    static constexpr int32 ExitAfter=8;

    FVector Center=FVector::ZeroVector;
    int32 LethalCount=0,HitCount=0,MissCount=0;
    double TsLast=116,Erupt=128,LastVanish=178,Exit0=186,Exit1=204,Frames=240;
    TArray<FDragonSeraphMoment> Recipients;
    TArray<FDragonSeraphRod> Rods;

    bool Build(FVector InCenter,TArray<FDragonSeraphMoment> Rows,const TMap<FIntPoint,float>* TileGround=nullptr,FQuat Basis=FQuat::Identity);
    const FDragonSeraphMoment* Find(int32 Slot)const
    {return Recipients.FindByPredicate([&](const auto& R){return R.Slot==Slot;});}
    static FDragonSeraphUnitPose EvaluateUnitPose(const FDragonSeraphMoment& Moment,FVector Side,double Frame);
};
