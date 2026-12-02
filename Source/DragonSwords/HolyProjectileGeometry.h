#pragma once
#include "CoreMinimal.h"

// Pure presentation geometry. The authored path remains linearly sampled at
// its native keys; only the hand/recipient endpoints and their arc plane move.
// This type has no access to rule state, hit rolls, HP, MP or random streams.
namespace DragonHoly
{
inline double RotationDistanceDegrees(const FQuat& A,const FQuat& B)
{
    // conjugate(B) is proportional to inverse(B). Its scale cancels in
    // atan2, avoiding acos(dot) amplification and approximate reciprocal sqrt.
    const FQuat D=A*FQuat(-B.X,-B.Y,-B.Z,B.W);
    return FMath::RadiansToDegrees(2*FMath::Atan2(FMath::Sqrt(D.X*D.X+D.Y*D.Y+D.Z*D.Z),FMath::Abs(D.W)));
}
struct FArc
{
    double First=0,Last=0,Power=1.25;
    FVector SourceStart=FVector::ZeroVector,SourceControl=FVector::ZeroVector,SourceEnd=FVector::ZeroVector;
    TArray<FVector> NativePoints;

    static bool Plane(const FVector& Start,const FVector& End,FVector& Up,FVector& Side)
    {
        const FVector Direction=(End-Start).GetSafeNormal();
        if(Direction.IsNearlyZero())return false;
        Up=(FVector::UpVector-Direction*Direction.Z).GetSafeNormal();
        if(Up.IsNearlyZero())return false;
        Side=FVector::CrossProduct(Direction,Up).GetSafeNormal();return !Side.IsNearlyZero();
    }
    FVector NativeAt(double Frame)const
    {
        check(NativePoints.Num()>=2&&Last>First);
        const double At=FMath::Clamp(Frame-First,0.,double(NativePoints.Num()-1));
        const int32 A=FMath::FloorToInt(At),B=FMath::Min(A+1,NativePoints.Num()-1);
        return FMath::Lerp(NativePoints[A],NativePoints[B],At-A);
    }
    FVector Weights(double Frame)const
    {
        auto At=[&](double F)
        {
            const double U=FMath::Pow(FMath::Clamp((F-First)/(Last-First),0.,1.),Power);
            return FVector((1-U)*(1-U),2*U*(1-U),U*U);
        };
        // Applying a fresh analytic Bezier at a fractional frame would alter
        // the accepted sequence's interpolation. Interpolate its weights too.
        const double F=FMath::Clamp(Frame,First,Last),A=FMath::FloorToDouble(F);
        return FMath::Lerp(At(A),At(FMath::Min(A+1,Last)),F-A);
    }
    bool Control(const FVector& Start,const FVector& End,FVector& Out)const
    {
        FVector SourceUp,SourceSide,ActualUp,ActualSide;
        if(!Plane(SourceStart,SourceEnd,SourceUp,SourceSide)||!Plane(Start,End,ActualUp,ActualSide))return false;
        // Source and actual endpoints share the same orientation convention.
        // Their different heights change the arc plane, never its authored
        // radius or golden-angle phase. The direction also reverses correctly
        // when the caster stands on the right side of the battle.
        const FVector Offset=SourceControl-(SourceStart+SourceEnd)*.5;
        const double U=FVector::DotProduct(Offset,SourceUp),V=FVector::DotProduct(Offset,SourceSide);
        const FVector SourceDirection=(SourceEnd-SourceStart).GetSafeNormal();
        const double Along=FVector::DotProduct(Offset,SourceDirection);
        Out=(Start+End)*.5+ActualUp*U+ActualSide*V+(End-Start).GetSafeNormal()*Along;
        return !Out.ContainsNaN();
    }
    FVector At(double Frame,const FQuat& Basis,const FVector& Start,const FVector& ControlPoint,const FVector& End)const
    {
        const FVector W=Weights(Frame);
        return Basis.RotateVector(NativeAt(Frame))+
            W.X*(Start-Basis.RotateVector(SourceStart))+
            W.Y*(ControlPoint-Basis.RotateVector(SourceControl))+
            W.Z*(End-Basis.RotateVector(SourceEnd));
    }
    FQuat Rotation(double Frame,const FQuat& Basis,const FQuat& NativeRotation,
        const FVector& Start,const FVector& ControlPoint,const FVector& End)const
    {
        Frame=FMath::Clamp(Frame,First,Last);
        const FVector Old=Basis.RotateVector(NativeAt(Frame+1)-NativeAt(Frame-1)).GetSafeNormal();
        const FVector New=(At(Frame+1,Basis,Start,ControlPoint,End)-At(Frame-1,Basis,Start,ControlPoint,End)).GetSafeNormal();
        return Old.IsNearlyZero()||New.IsNearlyZero()?Basis*NativeRotation:
            FQuat::FindBetweenNormals(Old,New)*Basis*NativeRotation;
    }
};
}
