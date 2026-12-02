#pragma once
#include "CoreMinimal.h"
class USkeletalMeshComponent;class USceneComponent;class UNiagaraComponent;class UAnimSequence;
// Accepted GS27 curves, rebound to the actual recipient. No gameplay or RNG.
struct FDragonParalysisVisual
{
    TSharedPtr<FJsonObject> Data;
    TWeakObjectPtr<USkeletalMeshComponent> Mesh;
    FTransform Home;
    FVector BodyPoint,SourceBody,SourceDirection;
    TArray<FVector> Joints;TArray<FString> JointNames;
    double Size=0,Height=0,GeometryScale=1,ArcScale=1,Phase=0,NativeHit=0;
    bool bMap=false,bMiss=false,bPauseBefore=false,bRestored=false;
    bool Initialize(const TSharedPtr<FJsonObject>& Definition,USkeletalMeshComponent* Actual,
        double HitFrame,UAnimSequence* OwnHurt,FString& Error);
    void BindFX(UNiagaraComponent* FX,const FString& Role)const;
    void Body(double Frame,double HitFrame,FVector Center,FVector Caster);
    void Apply(AActor* Effect,USceneComponent* Anchor,const TSharedPtr<FJsonObject>& Row,
        double NativeFrame,FVector Launch,FVector Center,FVector Camera)const;
    void Restore();
    TSharedRef<FJsonObject> Diagnostics()const;
};
