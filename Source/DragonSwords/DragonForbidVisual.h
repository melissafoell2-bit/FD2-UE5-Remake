#pragma once
#include "CoreMinimal.h"
class USkeletalMeshComponent;class USceneComponent;
// CC GS22 geometry on the recipient's own pose; no rule object or RNG.
struct FDragonForbidVisual
{
    TSharedPtr<FJsonObject> Data;
    TWeakObjectPtr<USkeletalMeshComponent> Mesh;
    FTransform Home;
    FVector Head,Feet;double Height=0,Radius=0,CircleRadius=0,HeadAbove=0,Phase=0;
    FString HeadBone;bool bMap=false,bMiss=false,bPauseBefore=false,bRestored=false;
    bool Initialize(const TSharedPtr<FJsonObject>& Definition,USkeletalMeshComponent* Actual,FString& Error);
    void Apply(AActor* Effect,USceneComponent* Anchor,const TSharedPtr<FJsonObject>& Row,double Frame,FVector Center,FVector Camera)const;
    void Body(double Frame,double Hit,FVector Center,FVector Camera);
    void Restore();
    TSharedRef<FJsonObject> Diagnostics()const;
};
