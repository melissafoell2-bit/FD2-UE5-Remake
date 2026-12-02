#pragma once
#include "CoreMinimal.h"

// Visual endpoint adaptation only. No hit callback, damage or rule RNG.
struct FDragonAuthoredProjectileMotion
{
    static FVector Offset(double Frame,double Launch,double Land,const FVector& EndpointShift)
    {
        return EndpointShift*FMath::Clamp((Frame-Launch)/FMath::Max(.000001,Land-Launch),0.,1.);
    }
    static FQuat Reorient(const FQuat& SourceRotation,const FVector& SourceFlight,const FVector& EndpointShift)
    {
        const FVector ActualFlight=SourceFlight+EndpointShift;
        if(SourceFlight.IsNearlyZero()||ActualFlight.IsNearlyZero())return SourceRotation;
        return FQuat::FindBetweenNormals(SourceFlight.GetSafeNormal(),ActualFlight.GetSafeNormal())*SourceRotation;
    }
};
