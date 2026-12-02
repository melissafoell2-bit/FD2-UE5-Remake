#include "HealingMapTimeline.h"
namespace {
double Warp(double F,std::initializer_list<FVector2D> Keys)
{
    auto A=Keys.begin();if(F<=A->X)return A->Y;
    for(auto B=A+1;B!=Keys.end();++A,++B)
        if(F<=B->X)return FMath::Lerp(A->Y,B->Y,(F-A->X)/FMath::Max(.000001,B->X-A->X));
    return (Keys.end()-1)->Y;
}
}
bool FDragonHealingMapTimeline::Build(int32 InSpell,TArray<FDragonHealingMoment> InRecipients,FVector Center,FVector ScreenRight,double NativeLast,double NativeFrames)
{
    if((InSpell!=15&&InSpell!=16)||InRecipients.IsEmpty())return false;
    Spell=InSpell;Recipients=MoveTemp(InRecipients);SourceLast=NativeLast;SourceFrames=NativeFrames;
    First=Spell==15?62:68;
    if(Spell==15)
    {
        Recipients.StableSort([](const auto& A,const auto& B){
            const int32 DA=FMath::Abs(A.Tile.X)+FMath::Abs(A.Tile.Y),DB=FMath::Abs(B.Tile.X)+FMath::Abs(B.Tile.Y);
            // Native film's tile coordinates are original-grid increments,
            // opposite to the map renderer's world-space offsets.
            return DA!=DB?DA<DB:FMath::Atan2(double(-A.Tile.Y),double(-A.Tile.X))<FMath::Atan2(double(-B.Tile.Y),double(-B.Tile.X));
        });
        for(int32 I=0;I<Recipients.Num();++I)
        {
            auto& R=Recipients[I];const double D=FVector::Dist2D(R.Position,Center);
            R.Arrival=36+FMath::RoundToInt(26*FMath::Max(0.,D/270.-.08)/.92);
            R.Heal=FMath::Max(62.+6*I,R.Arrival+12);R.Ordinal=I;
        }
    }
    else
    {
        double Min=DBL_MAX,Max=0;
        for(const auto& R:Recipients){const double D=FVector::Dist2D(R.Position,Center);Min=FMath::Min(Min,D);Max=FMath::Max(Max,D);}
        for(auto& R:Recipients)R.Heal=68+FMath::RoundToInt(24*(FVector::Dist2D(R.Position,Center)-Min)/FMath::Max(1.,Max-Min));
        Recipients.StableSort([&](const auto& A,const auto& B){
            if(A.Heal!=B.Heal)return A.Heal<B.Heal;
            const double XA=FVector::DotProduct(ScreenRight,A.Position-Center),XB=FVector::DotProduct(ScreenRight,B.Position-Center);
            return !FMath::IsNearlyEqual(XA,XB)?XA>XB:A.Slot<B.Slot;
        });
        for(int32 I=0;I<Recipients.Num();++I)Recipients[I].Ordinal=I;
    }
    Last=First;for(const auto& R:Recipients)Last=FMath::Max(Last,R.Heal);
    Pulse1=Last+(Spell==15?14:12);Pulse2=Pulse1+18;Close=Pulse2+(Spell==15?12:14);
    Frames=SourceFrames+Last-SourceLast;
    return Frames>Close+(Spell==15?30:32);
}
double FDragonHealingMapTimeline::NativeFrame(double F)const
{
    // Keep the accepted opening and closing speeds. Only the waiting interval
    // between the first heal and the last recipient changes with the roster.
    return Warp(F,{{0,0},{First,First},{Last+10,SourceLast+10},{Frames,SourceFrames}});
}
double FDragonHealingMapTimeline::RuntimeFrame(double F)const
{return Warp(F,{{0,0},{First,First},{SourceLast+10,Last+10},{SourceFrames,Frames}});}
double FDragonHealingMapTimeline::RecipientFrame(double F,const FDragonHealingMoment& R,double NativeHeal,double NativeArrival)const
{
    const double NativePulse1=SourceLast+(Spell==15?14:12);
    if(Spell==15)return Warp(F,{{0,0},{R.Arrival,NativeArrival},{R.Heal-9,NativeHeal-9},{R.Heal+10,NativeHeal+10},{Pulse1,NativePulse1},{Frames,SourceFrames}});
    return Warp(F,{{0,0},{R.Heal-10,NativeHeal-10},{R.Heal+10,NativeHeal+10},{Pulse1,NativePulse1},{Frames,SourceFrames}});
}
