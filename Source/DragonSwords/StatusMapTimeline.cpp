#include "StatusMapTimeline.h"
bool FDragonStatusMapTimeline::Build(int32 InSpell,TArray<FDragonStatusMoment> Rows,FVector Center)
{
    if((InSpell!=20&&InSpell!=21)||Rows.IsEmpty())return false;
    TSet<int32> Slots;TSet<FIntPoint> Tiles;
    for(const auto& R:Rows)
    {if(R.Slot<0||Slots.Contains(R.Slot)||Tiles.Contains(R.Tile)||R.Position.ContainsNaN())return false;Slots.Add(R.Slot);Tiles.Add(R.Tile);}
    Spell=InSpell;Recipients=MoveTemp(Rows);
    Recipients.StableSort([&](const auto& A,const auto& B){return FVector::DistSquared(A.Position,Center)<FVector::DistSquared(B.Position,Center);});
    for(int32 I=0;I<Recipients.Num();++I)
    {auto& R=Recipients[I];R.Ordinal=I;R.Arrival=46+(Spell==20?1:2)*I;R.ReleaseBody=R.Arrival+(Spell==20?4:9);}
    Last=Recipients.Last().Arrival;SourceLast=Spell==20?50:54;SourceFrames=Spell==20?144:140;
    Frames=SourceFrames+Last-SourceLast;return true;
}
double FDragonStatusMapTimeline::NativeFrame(double Frame)const
{
    if(Frame<=36)return Frame;
    if(Frame<=Last+30)return 36+(Frame-36)*(SourceLast+30-36)/(Last+30-36);
    return FMath::Min(SourceFrames-1.000001,Frame+SourceLast-Last);
}
