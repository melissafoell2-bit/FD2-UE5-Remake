#pragma once
#include "CoreMinimal.h"
#include "TeleportNativeCurve.h"

class UMaterialInstanceDynamic;
struct FDragonNativeSpellMaterial
{
    TWeakObjectPtr<UMaterialInstanceDynamic> Material;
    TSharedPtr<FJsonObject> Controls;
};
// Native tick-resolution channels, evaluated per effect instance. No MPC is
// changed: battle, map and simultaneous recipients cannot share a clock.
struct FDragonNativeSpellClock
{
    TMap<FString,FDragonTeleportNativeCurve> Curves;
    bool Read(const TSharedPtr<FJsonObject>& Definition,FString& Error);
    bool Bind(AActor* Actor,const TSharedPtr<FJsonObject>& Definition,TArray<FDragonNativeSpellMaterial>& Output,FString& Error)const;
    bool BindMaterial(UMaterialInstanceDynamic* Material,const TSharedPtr<FJsonObject>& Controls,FDragonNativeSpellMaterial& Output,FString& Error)const;
    void Apply(const FDragonNativeSpellMaterial& Binding,double NativeFrame)const;
    TSharedRef<FJsonObject> Inspect(const TArray<FDragonNativeSpellMaterial>& Bindings,double NativeFrame)const;
};
