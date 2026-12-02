#include "BattleActionClock.h"

bool FDragonBattleActionClock::Build(double SourceDuration,const TArray<double>& SourceMarkers,
    double Approach,double Attack,double Recovery,const TArray<double>& Contacts,FString& Error,const TArray<int32>& SourceContactIndices)
{
    Points.Empty();VisualDuration=0;
    auto Fail=[&](const TCHAR* Why){Error=Why;Points.Empty();VisualDuration=0;return false;};
    if(!FMath::IsFinite(SourceDuration)||!FMath::IsFinite(Approach)||!FMath::IsFinite(Attack)||!FMath::IsFinite(Recovery)
       ||SourceDuration<=0||Approach<0||Attack<=0||Recovery<0||SourceMarkers.IsEmpty()||Contacts.IsEmpty()
       ||(SourceContactIndices.IsEmpty()?Contacts.Num()<SourceMarkers.Num():SourceContactIndices.Num()!=SourceMarkers.Num()))
        return Fail(TEXT("Invalid source/authored battle timeline"));
    double Previous=-1;
    for(double Time:SourceMarkers)
    {if(!FMath::IsFinite(Time)||Time<0||Time>=SourceDuration||Time<=Previous)return Fail(TEXT("Invalid original hit-marker order"));Previous=Time;}
    Previous=-1;
    for(double Time:Contacts)
    {if(!FMath::IsFinite(Time)||Time<0||Time>Attack||Time<=Previous)return Fail(TEXT("Invalid CC contact-marker order"));Previous=Time;}
    Points.Add({0,0});
    for(int32 I=0;I<SourceMarkers.Num();++I)
    {
        // A single original hit aligns with the combo's final contact. Several
        // source hits span the authored contacts without creating extra damage.
        const int32 Index=SourceContactIndices.IsEmpty()?((I+1)*Contacts.Num()/SourceMarkers.Num())-1:SourceContactIndices[I];
        if(!Contacts.IsValidIndex(Index))return Fail(TEXT("Original marker references an absent visual contact"));
        const double Visual=Approach+Contacts[Index];
        if(Visual<=0||Visual<Points.Last().X)return Fail(TEXT("Battle contact requires positive ordered visual lead-in"));
        // An explicit binding may group consecutive original hits at one CC
        // contact (S32 A: three early source markers, then the delayed slash).
        // The clock jumps across that source span once; the original caller
        // still owns every marker and the prepared total damage.
        Points.Add({Visual,SourceMarkers[I]});
    }
    VisualDuration=Approach+Attack+Recovery;
    if(VisualDuration<=Points.Last().X)return Fail(TEXT("Battle recovery ends before the last contact"));
    Points.Add({VisualDuration,SourceDuration});Error.Empty();return true;
}
double FDragonBattleActionClock::SourceAt(double Time)const
{
    if(Points.IsEmpty()||Time<=0)return 0;
    for(int32 I=1;I<Points.Num();++I)if(Time<Points[I].X)
    {
        const auto A=Points[I-1],B=Points[I];
        return FMath::Lerp(A.Y,B.Y,(Time-A.X)/(B.X-A.X));
    }
    return Points.Last().Y;
}
