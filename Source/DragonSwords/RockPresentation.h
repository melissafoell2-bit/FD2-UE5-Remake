#pragma once
#include "CoreMinimal.h"
#include "Dom/JsonObject.h"

// Accepted CC24Hz visual trajectories. Ground comes from the current map;
// these helpers have no combat state, recipient selection or RNG access.
namespace DragonRock
{
struct FSample
{
    double Frame=0;
    FVector Position=FVector::ZeroVector,Euler=FVector::ZeroVector,Scale=FVector::OneVector;
};
using FGround=TFunctionRef<double(const FVector&)>;
FTransform Sample(const TArray<FSample>& Keys,double Frame);
TArray<FSample> Rock(const TSharedPtr<FJsonObject>& Seed,FVector Burst,double Hit,int32 End,double Extent,FGround Ground);
TArray<FSample> Float(const TSharedPtr<FJsonObject>& Seed,int32 End,double Extent,FGround Ground);
TArray<FSample> Ember(const TSharedPtr<FJsonObject>& Seed,FVector Burst,double Hit,FVector Camera,FGround Ground);
FVector MissOffset(FIntPoint Tile);
double NumberStagger(FIntPoint Tile);
}
