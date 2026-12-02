#pragma once
#include "CoreMinimal.h"

// Half-open intervals assign each authored release to exactly one presentation
// update. Retained particles use the monotonic clock, independent of clip jumps.
struct FDragonAuthoredReleaseClock
{
    static TArray<double> Crossed(double Previous,double Current,double Event,double Period=0.)
    {
        TArray<double> Result;
        if(Current<Previous||!FMath::IsFinite(Current)||!FMath::IsFinite(Event))return Result;
        if(Period<=0.){if(Previous<Event&&Event<=Current)Result.Add(Event);return Result;}
        const int64 First=FMath::Max<int64>(0,FMath::FloorToInt64((Previous-Event)/Period)+1);
        const int64 Last=FMath::FloorToInt64((Current-Event)/Period);
        for(int64 Cycle=First;Cycle<=Last;++Cycle)Result.Add(Event+Cycle*Period);
        return Result;
    }
};
