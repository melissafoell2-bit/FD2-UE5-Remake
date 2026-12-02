#pragma once
#include "CoreMinimal.h"

// Maps authored movement/contacts/recovery onto original source time. It never
// applies damage, consumes RNG, or adds a source hit for a cosmetic contact.
class FDragonBattleActionClock
{
public:
    bool Build(double SourceDuration,const TArray<double>& SourceMarkers,double Approach,
               double Attack,double Recovery,const TArray<double>& Contacts,FString& Error,
               const TArray<int32>& SourceContactIndices={});
    double SourceAt(double VisualSeconds)const;
    double Duration()const{return VisualDuration;}
    const TArray<FVector2D>& Anchors()const{return Points;}
private:
    TArray<FVector2D> Points;
    double VisualDuration=0;
};
