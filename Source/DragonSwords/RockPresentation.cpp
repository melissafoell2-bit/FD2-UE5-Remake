#include "RockPresentation.h"
#include "StormSpellGeometry.h"

namespace DragonRock
{
namespace {
FVector FloatKeys(FVector V){return FVector(float(V.X),float(V.Y),float(V.Z));}
FSample Key(double F,FVector P,FVector R,FVector S){return {F,P,FloatKeys(R),FloatKeys(S)};}
double Smooth(double X){X=FMath::Clamp(X,0.,1.);return X*X*(3-2*X);}
}
FTransform Sample(const TArray<FSample>& Keys,double Frame)
{
    check(!Keys.IsEmpty());const FSample* A=&Keys[0];const FSample* B=A;double T=0;
    if(Frame>=Keys.Last().Frame)A=B=&Keys.Last();
    else if(Frame>A->Frame)for(int32 I=1;I<Keys.Num();++I)
    {B=&Keys[I];if(Frame<=B->Frame){T=(Frame-A->Frame)/(B->Frame-A->Frame);break;}A=B;}
    const FVector R=FMath::Lerp(A->Euler,B->Euler,T);
    return FTransform(FRotator(R.Y,R.Z,R.X),FMath::Lerp(A->Position,B->Position,T),FMath::Lerp(A->Scale,B->Scale,T));
}
TArray<FSample> Rock(const TSharedPtr<FJsonObject>& S,FVector Burst,double Hit,int32 End,double Extent,FGround Ground)
{
    const double D=S->GetNumberField(TEXT("diameter")),Scale=D/(2*Extent),Sink=End+S->GetNumberField(TEXT("sink_offset"));
    FVector P=Burst+DragonStorm::V(S,TEXT("position")),V=DragonStorm::V(S,TEXT("velocity")),R=DragonStorm::V(S,TEXT("rotation")),Spin=DragonStorm::V(S,TEXT("spin"));
    TArray<FSample> Keys;Keys.Add(Key(Hit-1,P-FVector(0,0,100),R,FVector(.001)));bool Bounced=false;
    for(int32 F=Hit;F<=End;++F)
    {
        const double K=F<Sink?1.:FMath::Max(.001,1.-(F-Sink)/10.);
        const double Floor=Ground(P)+D*.32-(1-K)*D*.6;
        FVector Shown=P;Shown.Z=FMath::Max(P.Z,Floor);Keys.Add(Key(F,Shown,R,FVector(Scale*K)));
        V.Z-=980./24.;P+=V/24.;
        if(P.Z<=Floor&&V.Z<0)
        {
            P.Z=Floor;
            if(!Bounced&&FMath::Abs(V.Z)>120){V=FVector(V.X*.45,V.Y*.45,-V.Z*.32);Spin*=.5;Bounced=true;}
            else{V=FVector::ZeroVector;Spin=FVector::ZeroVector;}
        }
        R+=Spin/24.;
    }
    return Keys;
}
TArray<FSample> Float(const TSharedPtr<FJsonObject>& S,int32 End,double Extent,FGround Ground)
{
    const auto& XY=S->GetArrayField(TEXT("offset"));const FVector P(XY[0]->AsNumber(),XY[1]->AsNumber(),0);
    const double Z=Ground(P),D=S->GetNumberField(TEXT("diameter")),Scale=D/(2*Extent),H=S->GetNumberField(TEXT("height"));
    const int32 Up=S->GetIntegerField(TEXT("up")),Down=S->GetIntegerField(TEXT("down")),Index=S->GetIntegerField(TEXT("index"));
    const FVector R=DragonStorm::V(S,TEXT("rotation"));TArray<FSample> Keys;
    auto Add=[&](int32 F,double Height,double Sc){Keys.Add(Key(F,FVector(P.X,P.Y,Height),R+FVector(F*1.5,0,F*2.),FVector(Sc)));};
    Add(Up-1,Z-D,.001);
    for(int32 F=Up;F<=Down;++F)Add(F,Z+D*.3+H*Smooth((F-Up)/10.)+2*FMath::Sin(F*.6+Index),Scale);
    const double Top=Keys.Last().Position.Z;
    for(int32 K=1;K<=5;++K)Add(Down+K,FMath::Max(Z+D*.3,Top-980*.5*FMath::Square(K/24.)*6),Scale);
    Add(End-12,Z+D*.3,Scale);Add(End-2,Z-D,.001);return Keys;
}
TArray<FSample> Ember(const TSharedPtr<FJsonObject>& S,FVector Burst,double Hit,FVector Camera,FGround Ground)
{
    const FVector D=DragonStorm::V(S,TEXT("direction")),P0=Burst+FVector(0,0,40);
    const double Speed=S->GetNumberField(TEXT("velocity")),Drag=S->GetNumberField(TEXT("drag")),Width=S->GetNumberField(TEXT("width"));
    const int32 Start=Hit+S->GetIntegerField(TEXT("start_offset")),Life=S->GetIntegerField(TEXT("life"));TArray<FSample> Keys;
    auto Position=[&](double T){FVector P=P0+D*(Speed*(1-FMath::Exp(-Drag*T))/Drag)+FVector(0,0,-980*.5*T*T*.7);P.Z=FMath::Max(P.Z,Ground(P)+2);return P;};
    for(int32 Age=0;Age<=Life;++Age)
    {
        const double T=Age/24.;const FVector A=Position(FMath::Max(0.,T-.04));FVector B=Position(T);
        if(FVector::Distance(A,B)<3)B=A+D*4;
        const double W=Age<Life?Width*FMath::Pow(1.-double(Age)/Life,.8):0.;
        FTransform Tr=DragonStorm::Line(A,B,Camera,FMath::Max(W,.001)/100.);
        if(W<=0)Tr.SetScale3D(FVector(.001,1,.001));
        const auto R=Tr.Rotator();const auto K=Key(Start+Age,A,FVector(R.Roll,R.Pitch,R.Yaw),Tr.GetScale3D());
        if(Age==0){auto Hidden=K;Hidden.Frame=Start-1;Hidden.Scale=FVector(.001,1,.001);Keys.Add(Hidden);}
        Keys.Add(K);
    }
    return Keys;
}
FVector MissOffset(FIntPoint Tile){return FVector(Tile.X>=0?55.:-55.,0,0);}
double NumberStagger(FIntPoint T)
{
    if(T==FIntPoint(0,1))return 70;
    if(T==FIntPoint(1,1)||T==FIntPoint(-1,1))return 62;
    if(T==FIntPoint(0,0))return 38;
    if(T==FIntPoint(-1,0)||T==FIntPoint(1,0))return 8;
    if(T==FIntPoint(0,-1))return -16;
    if(T==FIntPoint(-1,-1)||T==FIntPoint(1,-1))return -24;
    return 0;
}
}
