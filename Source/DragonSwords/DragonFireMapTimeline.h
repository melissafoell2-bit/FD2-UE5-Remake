#pragma once
#include "CoreMinimal.h"

struct FDragonFireMapMoment
{
    int32 Slot=-1,Ordinal=0;
    FIntPoint Tile;
    FVector Position;
    double Hit=0;
    float Pan=0;
    bool bMiss=false;
};
// GS02's accepted 73+4n choreography consumes the complete immutable roster.
// Center/distance/caster order changes presentation only; no hit is rolled here.
struct FDragonFireMapTimeline
{
    TArray<FDragonFireMapMoment> Recipients;
    bool Build(TArray<FDragonFireMapMoment> Input,FVector Center,FVector Caster);
    const FDragonFireMapMoment* Find(int32 Slot)const;
    static double RecipientFrame(double Frame,double Hit);
    // Exact accepted native Frame channels, used only to admit playback.
    // Sequencer remains the owner of the actual rendered volume frame.
    static double BattleVolumeFrame(bool Breath,double NativeFrame)
    {return FMath::Clamp(NativeFrame-(Breath?166.:143.),0.,Breath?133.:144.);}
    static double MapVolumeFrame(bool Breath,double Frame)
    {return FMath::Clamp(Frame-(Breath?47.:24.),Breath?0.:17.,Breath?132.:144.);}
    static double RecipientVolumeFrame(double Frame,double Hit)
    {return FMath::Lerp(17.,125.,FMath::Clamp((RecipientFrame(Frame,Hit)-76.)/68.,0.,1.));}
    int32 MaximumFrameSpread()const;
    TArray<TArray<FIntPoint>> CloudFrameReservations(int32 WindowFrames)const;
};
