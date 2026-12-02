#pragma once
#include "CoreMinimal.h"

struct FDragonSonicMoment
{
    int32 Slot=-1,Ordinal=0,RayStepIndex=0;
    FIntPoint Tile=FIntPoint::ZeroValue;
    FVector Position=FVector::ZeroVector;
    double DistM=0,Hit=0,Number=0,Die0=0,Vanish=0,Pan=0;
    bool bLethal=false;
};

struct FDragonSonicUnitPose
{
    FVector Offset=FVector::ZeroVector;
    double YawDeltaDeg=0,ScaleMultiplier=1;
    bool bHidden=false;
};

// Presentation-only schedule for Skill 30 (音速刃) 4-tile cardinal penetrating ray map cast.
// Consumes committed Fd2Core receipts only; never computes or alters damage, HP, MP, or RNG.
struct FDragonSonicMapTimeline
{
    static constexpr int32 RangeOn=4;
    static constexpr int32 ChargeStart=8;
    static constexpr int32 ChargePeak=30;
    static constexpr int32 Release=32;
    static constexpr double WaveStartM=0.35;
    static constexpr double WaveSpeedMPerFrame=0.33;
    static constexpr double WaveOutExtraM=0.70;

    FVector CasterGround=FVector::ZeroVector;
    FVector Dir=FVector(1.,0.,0.);
    FVector Side=FVector(0.,1.,0.);
    int32 RayCount=4,LethalCount=0;
    double DEnd=4.5,DOut=5.2,WaveEnd=44.57575757575758,WaveOut=46.6969696969697;
    double FirstHit=37,LastHit=43,LastVanish=0,Exit0=91,Exit1=109,Frames=136;
    TArray<FDragonSonicMoment> Recipients;

    bool Build(FVector InCasterGround,FVector InDir,int32 InRayCount,TArray<FDragonSonicMoment> Rows);
    const FDragonSonicMoment* Find(int32 Slot)const
    {return Recipients.FindByPredicate([&](const auto& R){return R.Slot==Slot;});}
    static double WaveDistAt(double Frame){return WaveStartM+WaveSpeedMPerFrame*(Frame-Release);}
    static FDragonSonicUnitPose EvaluateUnitPose(const FDragonSonicMoment& Moment,FVector Dir,FVector Side,double Frame);
};
