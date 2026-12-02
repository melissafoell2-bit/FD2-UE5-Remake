#pragma once
#include "CoreMinimal.h"
#include "BuffMapTimeline.h"

// Presentation-only schedule for Skill 34 (破坏神 Odin) 25-tile friendly 3-pass buff summon map cast (17 Atk -> 18 Def -> 19 Spd).
// Consumes committed Fd2Core SummonTail receipt_groups only; never computes or alters stats, durations, HP, MP, or RNG.
struct FDragonOdinMapTimeline
{
    static constexpr int32 RangeOn=4;
    static constexpr int32 PadOffBase=41;
    static constexpr double TrimStart=31.0;

    FDragonBuffMapTimeline Passes[3];
    double PassStartLocal[3]={0.,31.,31.};
    double PassEndLocal[3]={180.,192.,150.};
    double PassStartGlobal[3]={0.,180.,341.};
    double PassEndGlobal[3]={180.,341.,460.};
    double TotalFrames=460.;

    bool Build(TArray<FDragonBuffMoment> Pass0Rows,TArray<FDragonBuffMoment> Pass1Rows,TArray<FDragonBuffMoment> Pass2Rows,
        FVector Center,FQuat Basis);
    int32 ResolveActivePass(double GlobalFrame,double& OutLocalRuntimeFrame)const;
    static void ComputePadWindow(int32 ManhattanDist,double& OutOnFrame,double& OutOffFrame);
};
