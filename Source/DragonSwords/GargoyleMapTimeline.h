#pragma once
#include "CoreMinimal.h"
#include "ForbidMapTimeline.h"

// Presentation-only schedule for Skill 35 (暗邪鬼 Gargoyle) 13-tile enemy 3-pass debuff summon map cast (26 Poison -> 22 Forbid -> 27 Paralysis).
// Consumes committed Fd2Core SummonTail receipt_groups only; never computes or alters statuses, HP, MP, deaths, or RNG.
struct FDragonGargoyleMapTimeline
{
    static constexpr int32 RangeOn=6;
    static constexpr int32 PadOffBase=74;
    static constexpr double TrimPass1=22.0;
    static constexpr double TrimPass2=33.0;

    FDragonForbidMapTimeline Passes[3];
    double PassStartLocal[3]={0.,22.,33.};
    double PassEndLocal[3]={150.,156.,156.};
    double PassStartGlobal[3]={0.,150.,284.};
    double PassEndGlobal[3]={150.,284.,407.};
    double TotalFrames=407.;

    bool Build(TArray<FDragonForbidMoment> Pass0Rows,TArray<FDragonForbidMoment> Pass1Rows,TArray<FDragonForbidMoment> Pass2Rows,
        FVector Center);
    int32 ResolveActivePass(double GlobalFrame,double& OutLocalRuntimeFrame)const;
    static void ComputePadWindow(int32 ManhattanDist,double& OutOnFrame,double& OutOffFrame);
};
