#pragma once
#include "CoreMinimal.h"

// Presentation only: callers pass the already committed, original recipient set.
// No combat rules, random rolls or unit state are consulted or changed here.
struct FDragonHealingMoment
{
    int32 Slot=-1;
    FIntPoint Tile;
    FVector Position;
    double Heal=0,Arrival=0;
    int32 Ordinal=0;
};
struct FDragonHealingMapTimeline
{
    int32 Spell=0;
    double First=0,Last=0,Pulse1=0,Pulse2=0,Close=0,Frames=0;
    double SourceLast=0,SourceFrames=0;
    TArray<FDragonHealingMoment> Recipients;
    bool Build(int32 InSpell,TArray<FDragonHealingMoment> InRecipients,FVector Center,FVector ScreenRight,double NativeLast,double NativeFrames);
    double NativeFrame(double Frame)const;
    double RuntimeFrame(double Native)const;
    double RecipientFrame(double Frame,const FDragonHealingMoment& Recipient,double NativeHeal,double NativeArrival)const;
};
