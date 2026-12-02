#pragma once
#include "CoreMinimal.h"
// Presentation consumes the complete committed recipient list. It never rolls
// duration, calculates stats, changes statuses or drops an already-buffed MISS.
struct FDragonBuffMoment
{
    int32 Slot=-1,Ordinal=0;
    FIntPoint Tile;
    FVector Position;
    double Hit=0,Pan=0;
    bool bMiss=false;
};
struct FDragonBuffWeapon
{
    int32 Index=0,Slot=-1;
    double Phase=0,Release=0,Arrival=0;
};
struct FDragonBuffMapTimeline
{
    int32 Spell=0;
    double First=0,Last=0,Swell=0,Off=0,Frames=0,SourceLast=0,SourceFrames=0;
    TArray<FDragonBuffMoment> Recipients;
    TArray<FDragonBuffWeapon> Weapons;
    bool Build(int32 InSpell,TArray<FDragonBuffMoment> InRecipients,FVector Center,FQuat Basis);
    static double OrbitAngle(double Frame);
    double NativeFrame(double Frame)const;
    double RuntimeFrame(double Native)const;
    double RecipientFrame(double Frame,const FDragonBuffMoment& Recipient,double PrototypeHit)const;
    const FDragonBuffMoment* Find(int32 Slot)const{return Recipients.FindByPredicate([&](const auto& R){return R.Slot==Slot;});}
};
