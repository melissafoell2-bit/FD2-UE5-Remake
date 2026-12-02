#pragma once
#include "CoreMinimal.h"

// A visual arrow only: its tip travels to a frozen contact at the accepted
// speed. The original battle clock consumes Arrival; this object cannot damage.
struct FDragonAuthoredArrowMotion
{
    FVector Nock=FVector::ZeroVector,Contact=FVector::ZeroVector,Direction=FVector::ForwardVector;
    double Release=0,Arrival=0,Length=0,Speed=0;
    bool bValid=false;
    bool Build(FVector InNock,FVector InContact,double InRelease,double InLength,double InSpeed)
    {
        bValid=false;
        if(InNock.ContainsNaN()||InContact.ContainsNaN()||!FMath::IsFinite(InRelease)||InRelease<0||
           !FMath::IsFinite(InLength)||InLength<=0||!FMath::IsFinite(InSpeed)||InSpeed<=0)return false;
        const FVector Delta=InContact-InNock;const double Distance=Delta.Size();
        if(!FMath::IsFinite(Distance)||Distance<=InLength)return false;
        Nock=InNock;Contact=InContact;Release=InRelease;Length=InLength;Speed=InSpeed;Direction=Delta/Distance;
        Arrival=Release+(Distance-Length)/Speed;bValid=true;return true;
    }
    FVector Tail(double Seconds)const{return Nock+Direction*(FMath::Clamp(Seconds,Release,Arrival)-Release)*Speed;}
    FVector Tip(double Seconds)const{return Tail(Seconds)+Direction*Length;}
    bool Flying(double Seconds)const{return bValid&&Seconds>=Release&&Seconds<Arrival;}
};
