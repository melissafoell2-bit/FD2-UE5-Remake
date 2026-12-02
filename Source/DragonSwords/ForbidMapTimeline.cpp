#include "ForbidMapTimeline.h"
bool FDragonForbidMapTimeline::Build(TArray<FDragonForbidMoment> Rows,FVector Center,int32 SpellId)
{
    if(Rows.IsEmpty()||(SpellId!=22&&SpellId!=27&&SpellId!=26))return false;Spell=SpellId;
    TSet<int32> Slots;TSet<FIntPoint> Tiles;
    for(const auto& R:Rows)
    {if(R.Slot<0||Slots.Contains(R.Slot)||Tiles.Contains(R.Tile)||R.Position.ContainsNaN())return false;Slots.Add(R.Slot);Tiles.Add(R.Tile);}
    Recipients=MoveTemp(Rows);
    Recipients.StableSort([&](const auto& A,const auto& B){return FVector::DistSquared(A.Position,Center)<FVector::DistSquared(B.Position,Center);});
    for(int32 I=0;I<Recipients.Num();++I){auto& R=Recipients[I];R.Ordinal=I;R.Rise=(Spell==26?42:Spell==27?44:32)+3*I;R.Hit=(Spell==26?52:Spell==27?60:62)+3*I;}
    Last=Recipients.Last().Hit;Frames=(Spell==26?150:156)+Last-(Spell==26?61:Spell==27?69:71);return true;
}
double FDragonForbidMapTimeline::NativeFrame(double F)const
{
    if(Spell==26)
    {
        if(F<=42)return F;
        if(F<=Last)return 42+(F-42)*19/(Last-42);
        return FMath::Min(149.99,F+61-Last);
    }
    if(Spell==27)
    {
        // Preserve the complete launch/hub timing, then stretch only the
        // common range-pad/bloom tail for the original recipient count.
        if(F<=43)return F;
        if(F<=Last)return 43+(F-43)*26/(Last-43);
        return FMath::Min(154.99,F+69-Last);
    }
    if(F<=31)return F;
    if(F<=Last+30)return 31+(F-31)*70/(Last+30-31);
    return FMath::Min(154.999999,F+71-Last);
}
