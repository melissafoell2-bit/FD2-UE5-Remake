#pragma once
#include "CoreMinimal.h"

struct FDragonWindStageMotion
{
    // Approved chapter sets support their authored camera side. Place the
    // finish 240 cm on the acting camp's side, retaining the 130 cm attack
    // pose and the native body/hover clock. Never expose an unbuilt reverse set.
    static double Forward(double Value,double SourceGap,double ActualGap,double Near,double FinishGap,bool Returning=false)
    {
        const double Ready=SourceGap-Near;
        const double Finish=FMath::Max(0.,ActualGap-FinishGap);
        if(Returning)return Value/(SourceGap+FinishGap)*Finish;
        return Value<=Ready?Value*(ActualGap-Near)/Ready:
            FMath::Lerp(ActualGap-Near,Finish,FMath::Clamp((Value-Ready)/(Near+FinishGap),0.,1.));
    }
    static FVector Offset(FVector Value,FVector SourceForward,double SourceGap,double ActualGap,double Near,double FinishGap,bool Returning=false)
    {
        const double Along=FVector::DotProduct(Value,SourceForward);
        return Value+SourceForward*(Forward(Along,SourceGap,ActualGap,Near,FinishGap,Returning)-Along);
    }
};
