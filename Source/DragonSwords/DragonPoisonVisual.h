#pragma once
#include "CoreMinimal.h"
class USkeletalMeshComponent;
class USceneComponent;
class UNiagaraComponent;
// Read-only recipient geometry. No source game, damage/status setter or RNG.
struct FDragonPoisonVisual
{
    bool Initialize(const TSharedPtr<FJsonObject>& Definition,USkeletalMeshComponent* Actual,FString& Error);
    void BindFX(UNiagaraComponent* FX,const FString& Role)const;
    void Body(double Frame,double HitFrame,FVector Center,FVector Caster);
    void Apply(AActor* Effect,USceneComponent* Anchor,const TSharedPtr<FJsonObject>& Row,double NativeFrame,FVector Launch,FVector Center,FVector Camera)const;
    void Restore();
    TSharedRef<FJsonObject> Diagnostics()const;
    double Height=0,Size=0,GeometryScale=1,NativeHit=0;
private:
    TSharedPtr<FJsonObject> Data;
    TWeakObjectPtr<USkeletalMeshComponent> Mesh;
    FTransform Home;
    FVector BodyPoint;
    bool bMap=false,bMiss=false,bTick=false,bRestored=false;
};
