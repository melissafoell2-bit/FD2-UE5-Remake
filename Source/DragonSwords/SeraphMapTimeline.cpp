#include "SeraphMapTimeline.h"
#include "CCVisualRandom.h"
#include "DragonSfx.h"

namespace {
constexpr double SeraphTau=6.283185307179586476925286766559;

double SeraphSmoothStep(double X)
{
    const double U=FMath::Clamp(X,0.,1.);
    return U*U*(3.-2.*U);
}

double SeraphLinearSample(double T,std::initializer_list<FVector2D> Keys)
{
    auto A=Keys.begin();
    if(T<=A->X)return A->Y;
    for(auto B=A+1;B!=Keys.end();++A,++B)
        if(T<=B->X)return FMath::Lerp(A->Y,B->Y,(T-A->X)/FMath::Max(1e-6,B->X-A->X));
    return (Keys.end()-1)->Y;
}
}

bool FDragonSeraphMapTimeline::Build(FVector InCenter,TArray<FDragonSeraphMoment> Rows,const TMap<FIntPoint,float>* TileGround,FQuat Basis)
{
    if(Rows.IsEmpty()||Rows.Num()>25||InCenter.ContainsNaN())return false;

    Center=InCenter;
    TSet<int32> Slots;
    TSet<FIntPoint> Tiles;
    for(auto& Row:Rows)
    {
        if(Row.Slot<0||Slots.Contains(Row.Slot)||Tiles.Contains(Row.Tile)||
           FMath::Abs(Row.Tile.X)+FMath::Abs(Row.Tile.Y)>3||
           Row.Position.ContainsNaN()||!FMath::IsFinite(Row.Pan))return false;
        if(Row.bMiss&&Row.bLethal)return false;
        Row.DistCm=FVector::Dist2D(Row.Position,Center);
        Slots.Add(Row.Slot);
        Tiles.Add(Row.Tile);
    }

    // Match ue_gsm2_vfx32.py: ORD = sorted(POS, key=lambda lab: (POS[lab] - CEN).length())
    // Preserve committed receipt order on exact distance ties.
    Rows.StableSort([](const FDragonSeraphMoment& A,const FDragonSeraphMoment& B){
        const int64 DA=FMath::RoundToInt64(A.DistCm*1000.);
        const int64 DB=FMath::RoundToInt64(B.DistCm*1000.);
        return DA<DB;
    });

    for(int32 K=0;K<Rows.Num();++K)Rows[K].Ordinal=K;

    // Two lightning-rod passes over ORD using CC's deterministic visual RNG (seed 32).
    FDragonCCVisualRandom Rng(32);
    Rods.Empty(Rows.Num()*2);
    TsLast=double(Strike0);
    for(int32 Pass=0;Pass<2;++Pass)
    {
        for(int32 K=0;K<Rows.Num();++K)
        {
            const int32 RodIdx=Pass*Rows.Num()+K;
            const double Ang=Rng.Uniform(0.,SeraphTau);
            const int32 Jitter=Rng.RandInt(-1,1);
            const double Ts=double(Strike0+FMath::RoundToInt(RodIdx*StrikeGap)+Jitter);
            FVector G=Rows[K].Position+FVector(38.*FMath::Cos(Ang),38.*FMath::Sin(Ang),2.);
            if(TileGround)
            {
                const FVector Local=Basis.UnrotateVector(G-Center);
                const FIntPoint NearTile(FMath::RoundToInt(Local.X/100.),FMath::RoundToInt(Local.Y/100.));
                if(const float* Z=TileGround->Find(NearTile))G.Z=double(*Z)+2.;
            }
            Rows[K].RodFrames[Pass]=Ts;
            TsLast=FMath::Max(TsLast,Ts);

            FDragonSeraphRod Rod;
            Rod.Index=RodIdx;
            Rod.RecipientOrdinal=K;
            Rod.Slot=Rows[K].Slot;
            Rod.StrikeFrame=Ts;
            Rod.Pan=Rows[K].Pan;
            Rod.GroundPos=G;
            Rods.Add(Rod);
        }
    }

    Erupt=TsLast+double(EruptAfter);
    LethalCount=0;HitCount=0;MissCount=0;LastVanish=0.;
    for(int32 K=0;K<Rows.Num();++K)
    {
        auto& R=Rows[K];
        R.Erupt=Erupt+double(K);
        R.Number=R.Erupt+4.;
        R.Die0=R.Erupt+double(DieAfter+2*K);
        R.Vanish=R.Die0+double(DieDuration);
        if(R.bMiss)++MissCount;
        else ++HitCount;
        if(R.bLethal){++LethalCount;LastVanish=FMath::Max(LastVanish,R.Vanish);}
    }

    if(LethalCount==0)
        LastVanish=Erupt+20.+double(FMath::Max(0,Rows.Num()-1));

    Exit0=LastVanish+double(ExitAfter);
    Exit1=Exit0+18.;
    Frames=FMath::Max(240.,Exit1+14.);
    Recipients=MoveTemp(Rows);
    return true;
}

FDragonSeraphUnitPose FDragonSeraphMapTimeline::EvaluateUnitPose(const FDragonSeraphMoment& M,FVector Side,double Frame)
{
    FDragonSeraphUnitPose Pose;
    const FVector UnitSide=FVector(Side.X,Side.Y,0.).GetSafeNormal();

    auto ApplyJolt=[&](double TriggerFrame)
    {
        if(Frame>=TriggerFrame&&Frame<=TriggerFrame+3.)
        {
            const double Amp=SeraphLinearSample(Frame-TriggerFrame,{{0.,3.0},{1.,-2.4},{2.,1.6},{3.,0.}});
            Pose.Offset=UnitSide*Amp;
        }
    };

    ApplyJolt(M.RodFrames[0]);
    ApplyJolt(M.RodFrames[1]);

    if(M.bMiss)
    {
        if(Frame>=M.Erupt&&Frame<=M.Erupt+16.)
        {
            const double Dodge=SeraphLinearSample(Frame-M.Erupt,{{0.,0.},{3.,18.},{9.,18.},{16.,0.}});
            Pose.Offset=UnitSide*Dodge;
        }
        return Pose;
    }

    ApplyJolt(M.Erupt);
    ApplyJolt(M.Erupt+1.);

    if(M.bLethal&&Frame>=M.Die0)
    {
        const double Rel=Frame-M.Die0;
        const double U=FMath::Clamp(Rel/double(DieDuration),0.,1.);
        Pose.Offset=FVector(0.,0.,34.*SeraphSmoothStep(U));
        Pose.YawDeltaDeg=360.*3.7*U*U;
        Pose.ScaleMultiplier=FMath::Max(0.02,1.-SeraphSmoothStep((Rel-11.)/11.));
        Pose.bHidden=Frame>=M.Vanish+1.;
    }
    return Pose;
}

bool DragonSeraphMapCues(const FDragonSeraphMapTimeline& T,const TArray<FDragonSfxCue>& Source,float CasterPan,TArray<FDragonSfxCue>& Out,FString& Error)
{
    struct FRodCueRange{int32 First;int32 Count;double AuthoredFrame;};
    static constexpr FRodCueRange RodTemplates[10]={
        {4,2,79.},{6,1,85.},{7,1,88.},{8,2,91.},{10,1,97.},
        {11,1,99.},{12,2,104.},{14,1,107.},{15,1,111.},{16,2,116.}
    };
    static constexpr double AuthoredDeathFrames[5]={160.,163.,166.,169.,172.};

    if(T.Recipients.IsEmpty()||T.Rods.IsEmpty()||Source.Num()!=26||
       Source[0].Tag!=TEXT("施法/天门")||Source[1].Tag!=TEXT("天堂钟声")||
       Source[18].Tag!=TEXT("圣焰审判")||!Source[21].Tag.EndsWith(TEXT("/退场")))
    {Error=TEXT("熾天使地圖音效銀行不完整");return false;}

    const double EruptShiftSec=(T.Erupt-128.)/24.;

    // Cues 0..3: caster invocation, cathedral bell (cut retimed with Erupt), wing unfurl & sweep.
    for(int32 I=0;I<4;++I)
    {
        auto C=Source[I];
        if(I==0)C.Pan=FMath::Abs(C.Pan)*CasterPan;
        if(I==1&&C.bHasCut)C.Cut=FMath::Max(C.Start+.25,C.Cut+EruptShiftSec);
        Out.Add(C);
    }

    // Cues 4..17: 10 authored feather-rod lightning strike templates retimed to T.Rods.
    for(const auto& Rod:T.Rods)
    {
        const int32 Tpl=Rod.Index%10;
        const auto& Spec=RodTemplates[Tpl];
        for(int32 Sub=0;Sub<Spec.Count;++Sub)
        {
            auto C=Source[Spec.First+Sub];
            if(!C.Tag.StartsWith(TEXT("羽刃")))
            {Error=TEXT("熾天使地圖羽刃音效次序不符");return false;}
            C.Key=52000+Rod.Index*2+Sub;
            C.Tag=Sub?FString::Printf(TEXT("rod%d/圣"),Rod.Index):FString::Printf(TEXT("rod%d/羽刃"),Rod.Index);
            C.MoveAnchor(C.Anchor+(Rod.StrikeFrame-Spec.AuthoredFrame)/24.);
            C.Pan=float(Rod.Pan);
            Out.Add(C);
        }
    }

    // Cues 18..20: central judgment eruption (圣焰审判, 圣焰/火, 圣焰/雷) retimed to T.Erupt.
    for(int32 I=18;I<=20;++I)
    {
        auto C=Source[I];
        C.MoveAnchor(C.Anchor+EruptShiftSec);
        Out.Add(C);
    }

    // Cues 21..25: lethal-only purification vanish chimes (survivors and misses emit zero death cues).
    int32 DeathIdx=0;
    for(const auto& R:T.Recipients)
    {
        if(!R.bLethal)continue;
        const int32 Tpl=DeathIdx%5;
        auto C=Source[21+Tpl];
        if(!C.Tag.EndsWith(TEXT("/退场")))
        {Error=TEXT("熾天使地圖退場音效次序不符");return false;}
        C.Key=52500+R.Slot;
        C.Tag=FString::Printf(TEXT("slot%d/退场"),R.Slot);
        C.MoveAnchor(C.Anchor+((R.Vanish-6.)-AuthoredDeathFrames[Tpl])/24.);
        C.Pan=float(R.Pan);
        Out.Add(C);
        ++DeathIdx;
    }
    return true;
}
