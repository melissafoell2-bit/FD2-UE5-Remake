#include "BuffMapTimeline.h"
namespace {
double Warp(double F,std::initializer_list<FVector2D> Keys)
{
    auto A=Keys.begin();if(F<=A->X)return A->Y;
    for(auto B=A+1;B!=Keys.end();++A,++B)if(F<=B->X)return FMath::Lerp(A->Y,B->Y,(F-A->X)/FMath::Max(.000001,B->X-A->X));
    return (Keys.end()-1)->Y;
}
double Wrap(double A){return FMath::Atan2(FMath::Sin(A),FMath::Cos(A));}
double Positive(double A){return FMath::Fmod(FMath::Fmod(A,2*PI)+2*PI,2*PI);}
}
double FDragonBuffMapTimeline::OrbitAngle(double F)
{
    if(F<=33)return 0;
    const double T=(FMath::Min(F,77.)-33)/24.,D=44./24.;
    return .6*T+2.4*T*T*T/(3*D*D)+(F>77?3*(F-77)/24.:0);
}
bool FDragonBuffMapTimeline::Build(int32 InSpell,TArray<FDragonBuffMoment> Rows,FVector Center,FQuat Basis)
{
    if(InSpell<17||InSpell>19||Rows.IsEmpty())return false;
    TSet<int32> Slots;TSet<FIntPoint> Tiles;
    for(const auto& R:Rows){if(R.Slot<0||Slots.Contains(R.Slot)||Tiles.Contains(R.Tile)||R.Position.ContainsNaN())return false;Slots.Add(R.Slot);Tiles.Add(R.Tile);}
    Spell=InSpell;Recipients=MoveTemp(Rows);Weapons.Reset();
    SourceLast=Spell==17?93:Spell==18?136:62;SourceFrames=Spell==19?150:180;
    if(Spell==17)
    {
        TArray<double> Angles;TArray<int32> Central;TArray<double> Peripheral;
        for(int32 I=0;I<Recipients.Num();++I)
        {
            const FVector D=Basis.UnrotateVector(Recipients[I].Position-Center);
            if(D.Size2D()>40){Angles.Add(FMath::Atan2(D.Y,D.X));Peripheral.Add(Angles.Last());}
            else{Angles.Add(0);Central.Add(I);}
        }
        if(!Central.IsEmpty())
        {
            Peripheral.Sort();double Gap=2*PI,Start=0;
            if(!Peripheral.IsEmpty())
            {
                Gap=-1;
                for(int32 I=0;I<Peripheral.Num();++I)
                {
                    const double G=Positive(Peripheral[(I+1)%Peripheral.Num()]-Peripheral[I]);
                    // Python max((gap,start)) uses the start angle to break ties.
                    if(G>Gap||(G==Gap&&Peripheral[I]>Start)){Gap=G;Start=Peripheral[I];}
                }
            }
            for(int32 I=0;I<Central.Num();++I)Angles[Central[I]]=Peripheral.IsEmpty()?2*PI*I/Central.Num():Start+Gap*(I+1)/(Central.Num()+1);
        }
        // The accepted five-person film has 12 weapon types. Thirteen or more
        // committed recipients need additional instances of those same meshes;
        // creating extra instances avoids silently omitting a valid target.
        const int32 Count=FMath::Max(12,Recipients.Num());TArray<int32> Order,Assigned,Counts;Counts.Init(0,Recipients.Num());Assigned.Init(-1,Count);
        for(int32 I=0;I<Count;++I){FDragonBuffWeapon W;W.Index=I;W.Phase=2*PI*I/Count;Weapons.Add(W);Order.Add(I);}
        Order.StableSort([&](int32 A,int32 B){return Positive(Wrap(Weapons[A].Phase+OrbitAngle(77)))<Positive(Wrap(Weapons[B].Phase+OrbitAngle(77)));});
        for(int32 K=0;K<Count;++K)
        {
            auto& W=Weapons[Order[K]];W.Release=77+K;W.Arrival=W.Release+9;
            double Best=DBL_MAX;int32 Chosen=-1;
            for(int32 I=0;I<Angles.Num();++I){const double D=FMath::Abs(Wrap(W.Phase+OrbitAngle(W.Release)-Angles[I]));if(D<Best){Best=D;Chosen=I;}}
            Assigned[W.Index]=Chosen;++Counts[Chosen];
        }
        for(int32 I=0;I<Recipients.Num();++I)if(Counts[I]==0)
        {
            double Best=DBL_MAX;int32 Chosen=-1;
            for(const auto& W:Weapons)if(Counts[Assigned[W.Index]]>1)
            {const double D=FMath::Abs(Wrap(W.Phase+OrbitAngle(W.Release)-Angles[I]));if(D<Best){Best=D;Chosen=W.Index;}}
            if(Chosen<0)return false;
            --Counts[Assigned[Chosen]];Assigned[Chosen]=I;++Counts[I];
        }
        for(int32 I=0;I<Recipients.Num();++I)
        {
            auto& R=Recipients[I];R.Ordinal=I;R.Hit=DBL_MAX;
            for(auto& W:Weapons)if(Assigned[W.Index]==I){W.Slot=R.Slot;R.Hit=FMath::Min(R.Hit,W.Arrival);}
        }
    }
    else
    {
        Recipients.StableSort([&](const auto& A,const auto& B){return FVector::DistSquared(A.Position,Center)<FVector::DistSquared(B.Position,Center);});
        for(int32 I=0;I<Recipients.Num();++I){Recipients[I].Ordinal=I;Recipients[I].Hit=(Spell==18?132:58)+I;}
    }
    First=DBL_MAX;Last=0;for(const auto& R:Recipients){First=FMath::Min(First,R.Hit);Last=FMath::Max(Last,R.Hit);}
    Swell=Spell==17?Last+26:0;Off=Spell==17?Swell+30:Spell==18?Last+30:Last+44;
    Frames=SourceFrames+Last-SourceLast;
    return FMath::IsFinite(Last)&&Frames>Last+41;
}
double FDragonBuffMapTimeline::NativeFrame(double F)const
{return Warp(F,{{0,0},{First,First},{Last+10,SourceLast+10},{Frames,SourceFrames}});}
double FDragonBuffMapTimeline::RuntimeFrame(double F)const
{return Warp(F,{{0,0},{First,First},{SourceLast+10,Last+10},{SourceFrames,Frames}});}
double FDragonBuffMapTimeline::RecipientFrame(double F,const FDragonBuffMoment& R,double PrototypeHit)const
{
    if(Spell==19)return FMath::Clamp(F-R.Hit+PrototypeHit,0.,SourceFrames-1.000001);
    const double Early=Spell==17?2:11,SourceCommon=Spell==17?SourceLast+26:SourceLast+30,Common=Spell==17?Swell:Off;
    return Warp(F,{{0,0},{R.Hit-Early,PrototypeHit-Early},{R.Hit+10,PrototypeHit+10},{Common,SourceCommon},{Frames,SourceFrames}});
}
