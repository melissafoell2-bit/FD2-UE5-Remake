#include "FairyMapTimeline.h"
#include "CCVisualRandom.h"
#include "DragonSfx.h"

namespace {
constexpr double FairyTau=6.283185307179586476925286766559;

double FairySmoothStep(double X)
{
    const double U=FMath::Clamp(X,0.,1.);
    return U*U*(3.-2.*U);
}
}

bool FDragonFairyMapTimeline::Build(FVector InCenter,TArray<FDragonFairyMoment> Rows)
{
    if(Rows.IsEmpty()||Rows.Num()>25||InCenter.ContainsNaN())return false;

    Center=InCenter;
    TSet<int32> Slots;
    TSet<FIntPoint> Tiles;
    for(auto& Row:Rows)
    {
        if(Row.Slot<0||Slots.Contains(Row.Slot)||Tiles.Contains(Row.Tile)||
           FMath::Abs(Row.Tile.X)+FMath::Abs(Row.Tile.Y)>3||
           Row.Position.ContainsNaN()||!FMath::IsFinite(Row.Pan)||Row.DisplayAmount<=0)return false;
        Row.DistCm=FVector::Dist2D(Row.Position,Center);
        Slots.Add(Row.Slot);
        Tiles.Add(Row.Tile);
    }

    // Match ue_gsm2_vfx33.py: ORD = sorted(POS, key=lambda lab: (POS[lab] - CEN).length())
    // Preserve committed receipt order on exact distance ties.
    Rows.StableSort([](const FDragonFairyMoment& A,const FDragonFairyMoment& B){
        const int64 DA=FMath::RoundToInt64(A.DistCm*1000.);
        const int64 DB=FMath::RoundToInt64(B.DistCm*1000.);
        return DA<DB;
    });

    CuredPoisonCount=0;CuredParalysisCount=0;CuredForbidCount=0;
    FirstWind=DBL_MAX;LastWind=double(Wind0);
    for(int32 K=0;K<Rows.Num();++K)
    {
        auto& R=Rows[K];
        R.Ordinal=K;
        R.WindFrame=double(Wind0+3+FMath::RoundToInt(R.DistCm/WindSpeedCmPerFrame));
        R.NumberFrame=R.WindFrame+3.;
        FirstWind=FMath::Min(FirstWind,R.WindFrame);
        LastWind=FMath::Max(LastWind,R.WindFrame);
        if(R.bPrePoison)++CuredPoisonCount;
        if(R.bPreParalysis){R.ParalysisOrdinal=CuredParalysisCount;++CuredParalysisCount;}
        else R.ParalysisOrdinal=-1;
        if(R.bPreForbid)++CuredForbidCount;
    }

    FairyOut0=LastWind+double(FairyOutAfter);
    FairyOut1=FairyOut0+16.;
    Sky1=FairyOut1+10.;
    Frames=FMath::Max(172.,Sky1+28.);
    Recipients=MoveTemp(Rows);
    return true;
}

FVector FDragonFairyMapTimeline::EvaluateFairyPosition(double Frame,FVector CamLoc)const
{
    constexpr double Rad=175.;
    constexpr double HoverZ=205.;
    constexpr double Turns=1.6;
    const double GZ=Center.Z;
    const double SkyZ=GZ+260.;
    const double A0=FMath::Atan2(CamLoc.Y-Center.Y,CamLoc.X-Center.X)+PI*.5;

    double A=A0,R=0.,Z=SkyZ;
    if(Frame<double(FairyIn1))
    {
        const double U=FairySmoothStep((Frame-double(FairyIn0))/FMath::Max(1.,double(FairyIn1-FairyIn0)));
        A=A0-1.2*(1.-U);
        R=Rad*U;
        Z=SkyZ+(GZ+HoverZ-SkyZ)*U;
    }
    else if(Frame<FairyOut0)
    {
        const double U=FMath::Clamp((Frame-double(FairyIn1))/FMath::Max(1.,FairyOut0-double(FairyIn1)),0.,1.);
        A=A0+FairyTau*Turns*U;
        R=Rad*(1.+.08*FMath::Sin(2.*FairyTau*U));
        Z=GZ+HoverZ+22.*FMath::Sin(3.*FairyTau*U);
    }
    else
    {
        const double U=FairySmoothStep((Frame-FairyOut0)/FMath::Max(1.,FairyOut1-FairyOut0));
        A=A0+FairyTau*Turns+1.4*U;
        R=Rad*(1.-U);
        Z=GZ+HoverZ+(SkyZ-(GZ+HoverZ))*U;
    }
    return FVector(Center.X+R*FMath::Cos(A),Center.Y+R*FMath::Sin(A),Z);
}

FDragonFairyUnitPose FDragonFairyMapTimeline::EvaluateUnitPose(const FDragonFairyMoment& M,double Frame)
{
    FDragonFairyUnitPose Pose;
    if(M.bPreParalysis&&Frame>=0.&&Frame<M.WindFrame)
    {
        Pose.bPauseAnim=true;
        FDragonCCVisualRandom Rng(uint32(33+FMath::Max(0,M.ParalysisOrdinal)));
        int32 F=Rng.RandInt(2,6);
        while(double(F)<M.WindFrame-4.)
        {
            const double Amp=Rng.Uniform(.5,1.)*.8;
            const double SX=Rng.Below(2)?1.:-1.;
            const double SY=Rng.Below(2)?1.:-1.;
            if(Frame>=double(F)&&Frame<=double(F+3))
            {
                const double W=(Frame<=double(F+1))?(Frame-double(F)):(double(F+3)-Frame)*.5;
                Pose.RotDelta=FRotator(SY*Amp*.6*W,0.,SX*Amp*W);
                break;
            }
            F+=Rng.RandInt(7,13);
        }
    }
    return Pose;
}

bool DragonFairyMapCues(const FDragonFairyMapTimeline& T,const TArray<FDragonSfxCue>& Source,float CasterPan,TArray<FDragonSfxCue>& Out,FString& Error)
{
    static constexpr double AuthoredUnitWind[4]={83.,83.,84.,84.};

    if(T.Recipients.IsEmpty()||Source.Num()!=13||
       Source[0].Tag!=TEXT("施法")||Source[1].Tag!=TEXT("风声底")||
       Source[7].Tag!=TEXT("治愈")||Source[12].Tag!=TEXT("光翼飞回"))
    {Error=TEXT("風妖精地圖音效銀行不完整");return false;}

    const double SkyEndShiftSec=(T.Sky1-128.)/24.;
    const double FirstWindShiftSec=(T.FirstWind-83.)/24.;
    const double OutShiftSec=(T.FairyOut0-102.)/24.;

    // Cues 0..6: caster invocation, wind bed (cut retimed with Sky1), sky circle, 3 wing flutters, green wind.
    for(int32 I=0;I<=6;++I)
    {
        auto C=Source[I];
        if(I==0)C.Pan=FMath::Abs(C.Pan)*CasterPan;
        if(I==1&&C.bHasCut)C.Cut=FMath::Max(C.Start+.25,C.Cut+SkyEndShiftSec);
        Out.Add(C);
    }

    // Cue 7: shared healing chime retimed to FirstWind.
    {
        auto C=Source[7];
        C.MoveAnchor(C.Anchor+FirstWindShiftSec);
        Out.Add(C);
    }

    // Cues 8..11: 4 authored per-recipient wind-pass templates retimed to T.Recipients.
    for(int32 K=0;K<T.Recipients.Num();++K)
    {
        const auto& R=T.Recipients[K];
        const int32 Tpl=K%4;
        auto C=Source[8+Tpl];
        if(!C.Tag.EndsWith(TEXT("/风过")))
        {Error=TEXT("風妖精地圖風過音效次序不符");return false;}
        C.Key=53000+R.Slot;
        C.Tag=FString::Printf(TEXT("slot%d/风过"),R.Slot);
        C.MoveAnchor(C.Anchor+(R.WindFrame-AuthoredUnitWind[Tpl])/24.);
        C.Pan=float(R.Pan);
        Out.Add(C);
    }

    // Cue 12: fairy wing ascent into sky circle.
    {
        auto C=Source[12];
        C.MoveAnchor(C.Anchor+OutShiftSec);
        Out.Add(C);
    }
    return true;
}
