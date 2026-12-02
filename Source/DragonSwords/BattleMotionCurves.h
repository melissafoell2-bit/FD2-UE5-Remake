#pragma once
#include "CoreMinimal.h"

struct FDragonBattleMotion
{
    // Preserve the authored clock and lateral motion, fitting only forward
    // travel to the real battle gap. In particular S32's source one-flash ends
    // behind the demo opponent; the game must always retain its side ordering.
    static bool FitForward(TArray<FVector4>& Curve,double Available,double MinimumGap)
    {
        if(Curve.IsEmpty()||!FMath::IsFinite(Available)||MinimumGap<0||Available<MinimumGap)return false;
        double Peak=0;for(const auto& P:Curve)Peak=FMath::Max(Peak,double(P.Z));
        if(Peak<=UE_SMALL_NUMBER)return false;
        const double Scale=FMath::Max(0.,Available-MinimumGap)/Peak;
        for(auto& P:Curve)P.Z*=Scale;
        return true;
    }
    static FVector Sample(const TArray<FVector4>& Curve,double T)
    {
        if(Curve.IsEmpty())return FVector::ZeroVector;
        FVector4 P=Curve[0];
        for(int32 I=1;I<Curve.Num();++I)
        {
            const auto A=Curve[I-1],B=Curve[I];P=FMath::Lerp(A,B,FMath::Clamp((T-A.X)/(B.X-A.X),0.,1.));
            if(T<=B.X)break;
        }
        return {P.Y,P.Z,P.W};
    }
    // Hero's short forward motion is never enlarged. Reserve enough room for
    // the unchanged crescent size and its accepted minimum launch velocity.
    static bool FitForwardWithin(TArray<FVector4>& Curve,double Available,double MinimumGap,
        double LaunchSeconds=-1,double MuzzleOffset=0,double MinimumFlight=0,double* OutScale=nullptr)
    {
        if(Curve.IsEmpty()||!FMath::IsFinite(Available)||Available<MinimumGap)return false;
        double Peak=0;for(const auto& P:Curve)Peak=FMath::Max(Peak,double(P.Z));
        double Scale=Peak>UE_SMALL_NUMBER?FMath::Min(1.,(Available-MinimumGap)/Peak):1.;
        if(LaunchSeconds>=0)
        {
            const double Launch=Sample(Curve,LaunchSeconds).Y;
            const double Space=Available-MuzzleOffset-MinimumFlight;
            if(Space<0||Launch<=UE_SMALL_NUMBER)return false;
            Scale=FMath::Min(Scale,Space/Launch);
        }
        for(auto& P:Curve)P.Z*=Scale;
        if(OutScale)*OutScale=Scale;
        return true;
    }
    // The accepted combo advances together with the target's authored recoil.
    // On a miss, keep that relative spacing by removing only that follow-up
    // displacement. The defender receives no recoil and no rule is evaluated.
    static FVector AttackOffset(const TArray<FVector4>& Attack,const TArray<FVector4>& Target,double T,bool Hit)
    {return Sample(Attack,T)-(Hit?FVector::ZeroVector:Sample(Target,T));}
};
