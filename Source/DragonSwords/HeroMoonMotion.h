#pragma once
#include "CoreMinimal.h"

// CC S14 moon: native scale curve and exponential drag. Distances are cm.
struct FDragonMoonMotion
{
    static double Growth(double Seconds,double Lifetime)
    {
        const double Age=FMath::Clamp(Seconds/Lifetime,0.,1.);
        return Age<.204?.623*Age/.204:.623+.377*(Age-.204)/.796;
    }
    static double Integral(double Seconds,double Drag)
    {return (1-FMath::Exp(-Drag*FMath::Max(0.,Seconds)))/Drag;}
    static double Front(double Seconds,double Velocity,double Lifetime,double Drag,double Lead)
    {return Velocity*Integral(Seconds,Drag)+Lead*Growth(Seconds,Lifetime);}
};
