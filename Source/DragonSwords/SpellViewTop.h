#pragma once
#include "CoreMinimal.h"

// Intersection of the camera's upper frustum plane and a vertical line through
// an authored landing point. No camera, game state or random source is changed.
inline bool DragonSpellViewTop(const FVector& Camera,const FQuat& Rotation,
    double VerticalFov,const FVector& Point,double MarginCm,double& OutZ)
{
    if(!FMath::IsFinite(VerticalFov)||VerticalFov<=0||VerticalFov>=179)return false;
    const FVector Forward=Rotation.GetAxisX(),Up=Rotation.GetAxisZ();
    const double T=FMath::Tan(FMath::DegreesToRadians(VerticalFov*.5));
    const double Denominator=Up.Z-T*Forward.Z;
    if(FMath::Abs(Denominator)<1.e-8)return false;
    const FVector XY(Point.X-Camera.X,Point.Y-Camera.Y,0);
    OutZ=Camera.Z+(T*FVector::DotProduct(XY,Forward)-FVector::DotProduct(XY,Up))/Denominator-MarginCm;
    return FMath::IsFinite(OutZ)&&FVector::DotProduct(FVector(Point.X,Point.Y,OutZ)-Camera,Forward)>0;
}
