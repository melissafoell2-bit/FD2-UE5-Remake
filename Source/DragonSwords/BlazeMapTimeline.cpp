#include "BlazeMapTimeline.h"
#include "DragonSfx.h"

namespace {
double BlazeSmoothStep(double X)
{
    const double U=FMath::Clamp(X,0.,1.);
    return U*U*(3.-2.*U);
}
double BlazeLinearSample(double T,std::initializer_list<FVector2D> Keys)
{
    auto A=Keys.begin();if(T<=A->X)return A->Y;
    for(auto B=A+1;B!=Keys.end();++A,++B)if(T<=B->X)return FMath::Lerp(A->Y,B->Y,(T-A->X)/FMath::Max(1e-6,B->X-A->X));
    return (Keys.end()-1)->Y;
}
}

bool FDragonBlazeMapTimeline::Build(FVector InCasterGround,TArray<FDragonBlazeMoment> Rows)
{
    if(Rows.IsEmpty()||Rows.Num()>12||InCasterGround.ContainsNaN())return false;
    CasterGround=InCasterGround;
    TSet<int32> Slots;TSet<FIntPoint> Tiles;
    for(auto& Row:Rows)
    {
        if(Row.Slot<0||Slots.Contains(Row.Slot)||Tiles.Contains(Row.Tile)||
           Row.Tile==FIntPoint::ZeroValue||FMath::Abs(Row.Tile.X)+FMath::Abs(Row.Tile.Y)>2||
           Row.Position.ContainsNaN()||!FMath::IsFinite(Row.Pan))return false;
        Slots.Add(Row.Slot);Tiles.Add(Row.Tile);
        Row.DistM=FVector::Dist2D(Row.Position,CasterGround)/100.;
    }
    // Match ue_gsm2_vfx29.py: sort by rounded 2-decimal distance (m), preserving
    // original committed receipt order for ties.
    Rows.StableSort([](const FDragonBlazeMoment& A,const FDragonBlazeMoment& B){
        return FMath::RoundToInt(A.DistM*100.)<FMath::RoundToInt(B.DistM*100.);
    });
    FirstErupt=DBL_MAX;LastErupt=0;LastVanish=0;LethalCount=0;
    for(int32 K=0;K<Rows.Num();++K)
    {
        auto& R=Rows[K];R.Ordinal=K;
        const int32 Travel=FMath::Max(0,FMath::CeilToInt((R.DistM-0.12)/CrackSpeedMPerFrame));
        R.Erupt=CrackStart+Travel+(K%2);
        R.Number=R.Erupt+10.;
        R.Die0=R.Number+14.;
        R.Vanish=R.Die0+22.;
        FirstErupt=FMath::Min(FirstErupt,R.Erupt);
        LastErupt=FMath::Max(LastErupt,R.Erupt);
        if(R.bLethal){++LethalCount;LastVanish=FMath::Max(LastVanish,R.Vanish);}
    }
    if(LethalCount>0)
    {
        Exit0=FMath::Max(LastVanish+6.,LastErupt+PillarLife+6.);
        Exit1=Exit0+18.;
        Frames=FMath::Max(136.,Exit1+14.);
    }
    else
    {
        Exit0=LastErupt+44.;
        Exit1=Exit0+18.;
        Frames=FMath::Max(124.,Exit1+12.);
    }
    Recipients=MoveTemp(Rows);
    return true;
}

FDragonBlazeUnitPose FDragonBlazeMapTimeline::EvaluateUnitPose(const FDragonBlazeMoment& M,FVector CasterGround,double Frame)
{
    FDragonBlazeUnitPose Pose;
    FVector Dv(M.Position.X-CasterGround.X,M.Position.Y-CasterGround.Y,0.);
    Dv=Dv.GetSafeNormal();
    if(Dv.IsNearlyZero())Dv=FVector(1.,0.,0.);
    const FVector Sv=FVector::CrossProduct(Dv,FVector::UpVector).GetSafeNormal();

    if(Frame>=M.Erupt&&Frame<=M.Erupt+5.)
    {
        const double Dt=Frame-M.Erupt;
        const double Amp=BlazeLinearSample(Dt,{{0,3.2},{1,-2.6},{2,1.6},{3,0.},{5,0.}});
        const double Kb=BlazeLinearSample(Dt,{{0,3.0},{1,5.0},{2,3.0},{3,1.0},{5,0.}});
        const double Hop=BlazeLinearSample(Dt,{{0,0.},{1,4.},{2,0.},{5,0.}});
        Pose.Offset=Sv*Amp+Dv*Kb+FVector(0.,0.,Hop);
    }
    if(M.bLethal&&Frame>=M.Die0)
    {
        const double Rel=Frame-M.Die0;
        const double U=FMath::Clamp(Rel/22.,0.,1.);
        Pose.Offset=FVector(0.,0.,34.*BlazeSmoothStep(U));
        Pose.YawDeltaDeg=360.*3.7*U*U;
        Pose.ScaleMultiplier=FMath::Max(0.02,1.-BlazeSmoothStep((Rel-11.)/11.));
        Pose.bHidden=Frame>=M.Vanish+1.;
    }
    return Pose;
}

bool DragonBlazeMapCues(const FDragonBlazeMapTimeline& T,const TArray<FDragonSfxCue>& Source,float CasterPan,TArray<FDragonSfxCue>& Out,FString& Error)
{
    static constexpr double AuthoredErupt[4]={42.,45.,48.,52.};
    static constexpr double AuthoredDeathAnchor[4]={82.,85.,88.,92.};
    if(T.Recipients.IsEmpty()||Source.Num()!=18||Source[0].Tag!=TEXT("剑上起火")||Source[5].Tag!=TEXT("火柱持续"))
    {Error=TEXT("熾炎刀地圖音效銀行不完整");return false;}
    for(int32 I=0;I<6;++I)
    {
        auto C=Source[I];
        C.Pan=FMath::Abs(C.Pan)*CasterPan;
        if(I==4&&C.bHasCut)C.Cut=FMath::Max(C.Start+.25,C.Cut+(T.LastErupt-52.)/24.);
        if(I==5)
        {
            const double DeltaFirst=(T.FirstErupt-42.)/24.;
            C.MoveAnchor(C.Anchor+DeltaFirst);
            if(C.bHasCut)C.Cut=FMath::Max(C.Start+.30,3.4166666666666665+(T.LastErupt-52.)/24.);
        }
        Out.Add(C);
    }
    for(const auto& R:T.Recipients)
    {
        const int32 Template=R.Ordinal%4;
        for(int32 Part=0;Part<2;++Part)
        {
            auto C=Source[6+2*Template+Part];
            if(!C.Tag.EndsWith(Part?TEXT("/喷"):TEXT("/火柱炸")))
            {Error=TEXT("熾炎刀地圖火柱音效次序不符");return false;}
            C.Key=49000+R.Slot*2+Part;
            C.Tag=Part?FString::Printf(TEXT("slot%d/喷"),R.Slot):FString::Printf(TEXT("slot%d/火柱炸"),R.Slot);
            C.MoveAnchor(C.Anchor+(R.Erupt-AuthoredErupt[Template])/24.);
            C.Pan=R.Pan;
            Out.Add(C);
        }
    }
    int32 DeathIndex=0;
    for(const auto& R:T.Recipients)
    {
        if(!R.bLethal)continue;
        const int32 Template=DeathIndex%4;
        auto C=Source[14+Template];
        if(!C.Tag.EndsWith(TEXT("/退场"))){Error=TEXT("熾炎刀地圖退場音效次序不符");return false;}
        C.Key=49500+R.Slot;
        C.Tag=FString::Printf(TEXT("slot%d/退场"),R.Slot);
        C.MoveAnchor(C.Anchor+((R.Vanish-6.)-AuthoredDeathAnchor[Template])/24.);
        C.Pan=R.Pan;
        Out.Add(C);
        ++DeathIndex;
    }
    return true;
}
