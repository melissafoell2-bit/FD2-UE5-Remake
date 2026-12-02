#pragma once
#include "CoreMinimal.h"

// Translate an accepted map camera in XY only. Perspective frustum planes
// give linear bounds on this translation; no lens/angle/height adjustment.
inline bool DragonFitFixedMap(const TArray<FVector>& Points,FVector& Location,FVector Forward,FVector Right,FVector Up,double TanX,double TanY,double Margin=.9)
{
    const FVector Along=Forward.GetSafeNormal2D();
    const double DepthRate=FVector::DotProduct(Along,Forward),UpRate=FVector::DotProduct(Along,Up);
    if(Points.IsEmpty()||DepthRate<=0||TanX<=0||TanY<=0)return false;
    const double XLimit=TanX*Margin,YLimit=TanY*Margin;
    double MinAlong=-1.e12,MaxAlong=1.e12,MinAcross=-1.e12,MaxAcross=1.e12;
    auto Bound=[&](double Coefficient,double Limit)
    {
        if(FMath::Abs(Coefficient)<1.e-12)return Limit>=0;
        if(Coefficient>0)MaxAlong=FMath::Min(MaxAlong,Limit/Coefficient);
        else MinAlong=FMath::Max(MinAlong,Limit/Coefficient);
        return MinAlong<=MaxAlong;
    };
    for(const FVector& P:Points)
    {
        const FVector D=P-Location;const double Depth=FVector::DotProduct(D,Forward),X=FVector::DotProduct(D,Right),Y=FVector::DotProduct(D,Up);
        if(!Bound(DepthRate,Depth-1.)||!Bound(-UpRate+YLimit*DepthRate,YLimit*Depth-Y)||!Bound(UpRate+YLimit*DepthRate,YLimit*Depth+Y))return false;
        MinAcross=FMath::Max(MinAcross,X-XLimit*Depth);MaxAcross=FMath::Min(MaxAcross,X+XLimit*Depth);
    }
    if(!Bound(2*XLimit*DepthRate,MaxAcross-MinAcross))return false;
    const double AlongDelta=FMath::Clamp(0.,MinAlong,MaxAlong),Slope=XLimit*DepthRate*AlongDelta;
    const double AcrossDelta=FMath::Clamp(0.,MinAcross+Slope,MaxAcross-Slope);
    Location+=Along*AlongDelta+Right*AcrossDelta;return true;
}
