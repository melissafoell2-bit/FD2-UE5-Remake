#include "SonicMapTimeline.h"
#include "DragonSfx.h"

namespace {
double SonicSmoothStep(double X)
{
    const double U=FMath::Clamp(X,0.,1.);
    return U*U*(3.-2.*U);
}
double SonicLinearSample(double T,std::initializer_list<FVector2D> Keys)
{
    auto A=Keys.begin();if(T<=A->X)return A->Y;
    for(auto B=A+1;B!=Keys.end();++A,++B)if(T<=B->X)return FMath::Lerp(A->Y,B->Y,(T-A->X)/FMath::Max(1e-6,B->X-A->X));
    return (Keys.end()-1)->Y;
}
}

bool FDragonSonicMapTimeline::Build(FVector InCasterGround,FVector InDir,int32 InRayCount,TArray<FDragonSonicMoment> Rows)
{
    if(Rows.IsEmpty()||Rows.Num()>4||InRayCount<1||InRayCount>4||InCasterGround.ContainsNaN()||InDir.ContainsNaN())return false;
    const FVector NormDir=FVector(InDir.X,InDir.Y,0.).GetSafeNormal();
    if(NormDir.IsNearlyZero())return false;

    CasterGround=InCasterGround;
    Dir=NormDir;
    Side=FVector::CrossProduct(Dir,FVector::UpVector).GetSafeNormal();
    RayCount=InRayCount;
    DEnd=double(RayCount)+0.5;
    DOut=DEnd+WaveOutExtraM;
    WaveEnd=Release+(DEnd-WaveStartM)/WaveSpeedMPerFrame;
    WaveOut=Release+(DOut-WaveStartM)/WaveSpeedMPerFrame;

    TSet<int32> Slots;TSet<int32> Steps;
    for(auto& Row:Rows)
    {
        if(Row.Slot<0||Slots.Contains(Row.Slot)||Row.RayStepIndex<1||Row.RayStepIndex>RayCount||
           Steps.Contains(Row.RayStepIndex)||Row.Position.ContainsNaN()||!FMath::IsFinite(Row.Pan))return false;
        const FVector Delta2D(Row.Position.X-CasterGround.X,Row.Position.Y-CasterGround.Y,0.);
        Row.DistM=FVector::DotProduct(Delta2D,Dir)/100.;
        if(Row.DistM<=0.25||Row.DistM>double(RayCount)+0.75)return false;
        Slots.Add(Row.Slot);Steps.Add(Row.RayStepIndex);
    }

    Rows.StableSort([](const FDragonSonicMoment& A,const FDragonSonicMoment& B){
        return FMath::RoundToInt(A.DistM*100.)<FMath::RoundToInt(B.DistM*100.);
    });

    FirstHit=DBL_MAX;LastHit=0;LastVanish=0;LethalCount=0;
    for(int32 K=0;K<Rows.Num();++K)
    {
        auto& R=Rows[K];R.Ordinal=K;
        R.Hit=double(FMath::RoundToInt(Release+(R.DistM-WaveStartM)/WaveSpeedMPerFrame));
        R.Number=R.Hit+6.;
        R.Die0=R.Number+14.;
        R.Vanish=R.Die0+22.;
        FirstHit=FMath::Min(FirstHit,R.Hit);
        LastHit=FMath::Max(LastHit,R.Hit);
        if(R.bLethal){++LethalCount;LastVanish=FMath::Max(LastVanish,R.Vanish);}
    }

    const double MinNonLethalExit=FMath::Max(LastHit+46.,FMath::CeilToDouble(WaveOut)+12.);
    if(LethalCount>0)
    {
        Exit0=FMath::Max(LastVanish+6.,MinNonLethalExit);
        Exit1=Exit0+18.;
        Frames=FMath::Max(136.,Exit1+14.);
    }
    else
    {
        Exit0=MinNonLethalExit;
        Exit1=Exit0+18.;
        Frames=FMath::Max(124.,Exit1+12.);
    }
    Recipients=MoveTemp(Rows);
    return true;
}

FDragonSonicUnitPose FDragonSonicMapTimeline::EvaluateUnitPose(const FDragonSonicMoment& M,FVector Dir,FVector Side,double Frame)
{
    FDragonSonicUnitPose Pose;
    const FVector UnitDir=FVector(Dir.X,Dir.Y,0.).GetSafeNormal();
    const FVector UnitSide=FVector(Side.X,Side.Y,0.).GetSafeNormal();

    if(Frame>=M.Hit&&Frame<=M.Hit+5.)
    {
        const double Dt=Frame-M.Hit;
        const double Amp=SonicLinearSample(Dt,{{0,3.2},{1,-2.6},{2,1.6},{3,0.},{5,0.}});
        const double Kb=SonicLinearSample(Dt,{{0,2.0},{1,4.0},{2,3.0},{3,1.0},{5,0.}});
        Pose.Offset=UnitSide*Amp+UnitDir*Kb;
    }
    if(M.bLethal&&Frame>=M.Die0)
    {
        const double Rel=Frame-M.Die0;
        const double U=FMath::Clamp(Rel/22.,0.,1.);
        Pose.Offset=FVector(0.,0.,34.*SonicSmoothStep(U));
        Pose.YawDeltaDeg=360.*3.7*U*U;
        Pose.ScaleMultiplier=FMath::Max(0.02,1.-SonicSmoothStep((Rel-11.)/11.));
        Pose.bHidden=Frame>=M.Vanish+1.;
    }
    return Pose;
}

bool DragonSonicMapCues(const FDragonSonicMapTimeline& T,const TArray<FDragonSfxCue>& Source,float CasterPan,TArray<FDragonSfxCue>& Out,FString& Error)
{
    static constexpr double AuthoredHit[3]={37.,40.,43.};
    static constexpr double AuthoredDeathAnchor[3]={73.,76.,79.};
    static constexpr double AuthoredWaveEnd4=32.+(4.5-.35)/.33;
    if(T.Recipients.IsEmpty()||Source.Num()!=16||Source[0].Tag!=TEXT("蓄势")||
       Source[11].Tag!=TEXT("碎石落")||Source[15].Tag!=TEXT("收势"))
    {Error=TEXT("音速刃地圖音效銀行不完整");return false;}

    // Cues 0..4: caster windup & crescent release.
    for(int32 I=0;I<5;++I)
    {
        auto C=Source[I];
        C.Pan=FMath::Abs(C.Pan)*CasterPan;
        Out.Add(C);
    }

    // Cues 5..10: 3 authored recipient hit+furrow pairs, retimed to each committed recipient's wave arrival.
    for(const auto& R:T.Recipients)
    {
        const int32 Template=R.Ordinal%3;
        for(int32 Part=0;Part<2;++Part)
        {
            auto C=Source[5+2*Template+Part];
            if(!C.Tag.EndsWith(Part?TEXT("/翻地"):TEXT("/命中")))
            {Error=TEXT("音速刃地圖命中音效次序不符");return false;}
            C.Key=50000+R.Slot*2+Part;
            C.Tag=Part?FString::Printf(TEXT("slot%d/翻地"),R.Slot):FString::Printf(TEXT("slot%d/命中"),R.Slot);
            C.MoveAnchor(C.Anchor+(R.Hit-AuthoredHit[Template])/24.);
            C.Pan=R.Pan;
            Out.Add(C);
        }
    }

    // Cue 11: soil chips settling after wave passes end of ray.
    {
        auto Debris=Source[11];
        Debris.MoveAnchor(Debris.Anchor+(T.WaveEnd-AuthoredWaveEnd4)/24.);
        Out.Add(Debris);
    }

    // Cues 12..14: lethal-only vanish chimes (survivors emit zero death cues).
    int32 DeathIndex=0;
    for(const auto& R:T.Recipients)
    {
        if(!R.bLethal)continue;
        const int32 Template=DeathIndex%3;
        auto C=Source[12+Template];
        if(!C.Tag.EndsWith(TEXT("/退场")))
        {Error=TEXT("音速刃地圖退場音效次序不符");return false;}
        C.Key=50500+R.Slot;
        C.Tag=FString::Printf(TEXT("slot%d/退场"),R.Slot);
        C.MoveAnchor(C.Anchor+((R.Vanish-6.)-AuthoredDeathAnchor[Template])/24.);
        C.Pan=R.Pan;
        Out.Add(C);
        ++DeathIndex;
    }

    // Cue 15: caster sheath/recovery at Exit0.
    {
        auto Finish=Source[15];
        Finish.Pan=FMath::Abs(Finish.Pan)*CasterPan;
        Finish.MoveAnchor(Finish.Anchor+(T.Exit0-91.)/24.);
        Out.Add(Finish);
    }
    return true;
}
