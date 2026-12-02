#pragma once
#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
#include "AuthoredArrowMotion.h"
#include "DragonActionVfx.generated.h"

class ASkeletalMeshActor;
class UMaterialInstanceDynamic;
class UPrimitiveComponent;
class UPointLightComponent;
class UMaterialInterface;
class UDragonSpellVfx;
class ULightComponentBase;
class UTexture2D;
class UInstancedStaticMeshComponent;

struct FDragonVfxElement
{
    TSharedPtr<FJsonObject> Data;
    TWeakObjectPtr<USceneComponent> Component;
    TWeakObjectPtr<UMaterialInstanceDynamic> Material;
    TArray<TWeakObjectPtr<UMaterialInstanceDynamic>> SlotMaterials;
    bool bHitOnly=false;
    int32 RangeIndex=INDEX_NONE;
    bool bStarted=false,bFinished=false;
    double GroundTimeOffset=0;
    TArray<FTransform> GhostStart,GhostEnd;
    int32 ScreenSpanVertCount=0,ScreenSpanTriSign=0;
};

struct FDragonReleasedMesh
{
    int32 Element=INDEX_NONE,Instance=INDEX_NONE;
    double Born=0;
    FVector Translation=FVector::ZeroVector;
};

// CC-authored visual curves only. There is deliberately no rules/game-instance
// reference, hit callback or damage interface in this component.
UCLASS()
class UDragonActionVfx : public UActorComponent
{
    GENERATED_BODY()
public:
    bool Initialize(const TSharedPtr<FJsonObject>& Definition,ASkeletalMeshActor* Caster,ASkeletalMeshActor* Target,FString& Error);
    bool WarmupReady();
    bool HasRegisteredVolumes()const;
    void SetAnchors(FVector Home,FVector Attack,FVector AttackEnd,FRotator Facing,bool bSourceHit=true,double ForwardScale=1.);
    bool AuthoredArrowContact(double& Seconds,FString& Error)const;
    void Update(const FString& Clip,double ClipSeconds,bool bSourceHit,double PresentationClock=-1.);
    void SetHiddenElements(const TSet<FString>& Labels){HiddenElementLabels=Labels;}
    void Stop();
    void UpdateCameraProjection();
    void AppendFramingPoints(TArray<FVector>& Points)const;
    FRotator Shake()const;
    double CameraBob()const;
    bool CameraBloom(double& Intensity)const;
    TSharedRef<FJsonObject> Diagnostics()const;
    virtual void EndPlay(const EEndPlayReason::Type Reason)override;
private:
    FVector Rebase(FVector Source,double Frame)const;
    FVector RebaseElement(const FDragonVfxElement& Element,FVector Source)const;
    FVector ProjectileCorrection(const FDragonVfxElement& Element)const;
    FVector WindPoint(FVector Source)const;
    FTransform PoseAnchored(const FDragonVfxElement& Element,const FTransform& Source)const;
    TMap<FString,FTransform> SourceBonePoses,LiveBonePoses;
    FTransform UniformSpan(const FDragonVfxElement& Element)const;
    FVector SourceRootAt(double AtFrame)const;
    FVector SourceTargetOffsetAt(double AtFrame)const;
    FVector RuntimeRootAt(double AtFrame)const;
    FVector EffectSpanPoint(FVector Source)const;
    void ConfigureSpatialEffects();
    FVector RebasePath(FVector Source,double AtFrame)const;
    double RetreatAt(double Seconds)const;
    double Control(const FString& Name)const;
    double MoonGroundAt(double AtFrame)const;
    void ApplyControls(UMaterialInstanceDynamic* Material,const TSharedPtr<FJsonObject>& Mapping);
    UMaterialInstanceDynamic* MakeMaterial(const TSharedPtr<FJsonObject>& Data,FString& Error);
    void BuildRibbons();
    void ConfigureAuthoredArrow(FRotator Facing);
    FTransform NockedArrowPose(double Seconds)const;
    FDragonAuthoredArrowMotion ArrowMotion;
    double AttackForwardScale=1.;
    FQuat ArrowFacing=FQuat::Identity;
    FQuat ArrowEffectRotation=FQuat::Identity;
    double ArrowImpactFrameOffset=0;
    FString ArrowTargetAnchor;
    void UpdateReleasedMeshes(const FString& Clip,double Seconds,double PresentationClock);
    TArray<FDragonReleasedMesh> ReleasedMeshes;
    TMap<TWeakObjectPtr<UInstancedStaticMeshComponent>,TArray<int32>> FreeReleasedInstances;
    TMap<FString,FVector> PreviousReleaseBones;
    FString ReleaseClip;
    double ReleaseClock=-1,ReleaseLocal=0,IdleReleaseClock=0;
    int32 ReleasedTotal=0,ReleasedPeak=0;
    void GatherPropTextures();
    bool RefreshPropTextureResidency();
    TSharedPtr<FJsonObject> Data;
    TArray<FDragonVfxElement> Elements;
    TWeakObjectPtr<ASkeletalMeshActor> Caster,Target;
    UPROPERTY() TArray<TObjectPtr<USceneComponent>> Components;
    UPROPERTY() TArray<TObjectPtr<UMaterialInstanceDynamic>> Materials;
    UPROPERTY() TObjectPtr<UMaterialInstanceDynamic> CasterOverlay;
    UPROPERTY() TObjectPtr<UMaterialInstanceDynamic> TargetOverlay;
    UPROPERTY() TArray<TObjectPtr<UMaterialInterface>> BodyOriginals;
    UPROPERTY() TArray<TObjectPtr<UMaterialInstanceDynamic>> BodyMaterials;
    UPROPERTY() TArray<TObjectPtr<UMaterialInterface>> ParticleMaterials;
    UPROPERTY() TArray<TObjectPtr<UTexture2D>> PropTextures;
    TSet<UMaterialInterface*> InspectedPropMaterials;
    TMap<TWeakObjectPtr<UTexture2D>,int32> InitialPropTextureMips;
    UPROPERTY() TObjectPtr<UDragonSpellVfx> VolumeStreaming;
    TSet<UMaterialInterface*> RequestedMaterialShaders;
    TMap<TWeakObjectPtr<ULightComponentBase>,float> EnvironmentLightIntensities;
    int32 PendingMaterialShaders=0,PendingPropTextures=0;
    FVector Home=FVector::ZeroVector,Attack=FVector::ZeroVector,AttackEnd=FVector::ZeroVector;
    FVector TargetHome=FVector::ZeroVector,SpanSource=FVector::ZeroVector,SpanRuntime=FVector::ZeroVector;
    FVector SpanDelta=FVector::ZeroVector,SpanCorrection=FVector::ZeroVector;
    double MoonVelocity=0,MoonGap=0,MoonArrivalError=0;
    double ScreenSpanAnchorError=0;
    int32 ScreenSpanUpdates=0;
    TSet<FString> HiddenElementLabels;
    int32 SkeletalBindings=0,SocketBindings=0;
    FQuat Rotation=FQuat::Identity;
    double Frame=0;
    bool bActive=false,bHit=false,bGeometryHit=true;
    int32 VisibleElements=0;
    FString CurrentClip;
};
