#pragma once
#include "CoreMinimal.h"
class USkeletalMeshComponent;class USceneComponent;class UNiagaraComponent;
// The CC shape is rebased to the live pose. No game instance, rule state or RNG.
struct FDragonStatusVisual
{
    TSharedPtr<FJsonObject> Data;
    TWeakObjectPtr<USkeletalMeshComponent> Mesh;
    FTransform Home;TArray<FVector> Points;TArray<FString> PointNames;
    FVector Orb,SourceOrb,SourceHome;double Top=0,Size=0,ArcScale=1,OriginalPhase=0;
    bool bMap=false,bPauseBefore=false,bRestored=false;
    int32 Spell=0;
    bool Initialize(const TSharedPtr<FJsonObject>& Definition,USkeletalMeshComponent* Actual,FVector Caster,FVector Camera,FString& Error);
    void BindArcs(UNiagaraComponent* FX)const;
    void Apply(AActor* Effect,USceneComponent* Anchor,const TSharedPtr<FJsonObject>& Row,double NativeFrame,FVector Launch,FVector Center,FVector Camera,FQuat Basis)const;
    void Body(double Frame,double Release,bool bHit);
    void Restore();
    TSharedRef<FJsonObject> Diagnostics()const;
};
