#include "RockMapTimeline.h"

namespace {
int32 SourceRound(double Value)
{
    // Python round(x) in the accepted CC script uses ties-to-even. Keep the
    // two native double expressions separate: at N45, number ordinal11 is
    // round((30/44)*11)==7, while eruption round(30*11/44)==8.
    const int32 Lower=FMath::FloorToInt(Value);
    const double Fraction=Value-Lower;
    return Fraction<.5?Lower:Fraction>.5?Lower+1:Lower+(Lower%2);
}
}

bool FDragonRockMapTimeline::Build(TArray<FDragonRockMoment> Rows,int32 SourceSpell)
{
    if(SourceSpell!=10&&SourceSpell!=11&&SourceSpell!=12)return false;
    const int32 Radius=SourceSpell==12?9:SourceSpell==11?7:5;
    const int32 First=SourceSpell==12?126:SourceSpell==11?122:40;
    const int32 Tail=SourceSpell==12?16:SourceSpell==11?14:30;
    if(Rows.IsEmpty()||Rows.Num()>1+2*Radius*(Radius+1))return false;
    TSet<int32> Slots;TSet<FIntPoint> Tiles;
    for(const auto& Row:Rows)
    {
        if(Row.Slot<0||Slots.Contains(Row.Slot)||Tiles.Contains(Row.Tile)||
           FMath::Abs(Row.Tile.X)+FMath::Abs(Row.Tile.Y)>Radius||
           Row.Position.ContainsNaN()||!FMath::IsFinite(Row.Pan))return false;
        Slots.Add(Row.Slot);Tiles.Add(Row.Tile);
    }
    // The source demo breaks distance ties by showcase actor names. Runtime
    // keeps original receipt order, without introducing actor-name or RNG rules.
    Rows.StableSort([](const auto& A,const auto& B){
        return FMath::Abs(A.Tile.X)+FMath::Abs(A.Tile.Y)<FMath::Abs(B.Tile.X)+FMath::Abs(B.Tile.Y);
    });
    const int32 Denominator=FMath::Max(Rows.Num()-1,1);
    const int32 Window=FMath::Min(30,3*(Rows.Num()-1));
    const double NumberGap=FMath::Min(3.,30./Denominator);
    const double NewLast=First+Window;
    for(int32 Index=0;Index<Rows.Num();++Index)
    {
        auto& Row=Rows[Index];Row.Ordinal=Index;
        Row.Hit=First+SourceRound(double(Window*Index)/Denominator);
        Row.Number=NewLast+4+SourceRound(NumberGap*Index);
    }
    Recipients=MoveTemp(Rows);Last=NewLast;SpellId=SourceSpell;
    Frames=FMath::Max(120,First+2*Window+4+40+Tail);
    return true;
}
