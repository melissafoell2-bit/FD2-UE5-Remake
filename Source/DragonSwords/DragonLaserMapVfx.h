#pragma once

#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
#include "Engine/Scene.h"
#include "DragonLaserMapVfx.generated.h"

class AStoryDirector;
class AStaticMeshActor;
class APointLight;
class ACineCameraActor;
class ULightComponentBase;
class UPointLightComponent;
class UMaterialInterface;
class UMaterialInstanceDynamic;
class UHeterogeneousVolumeComponent;
class UDragonSpellVfx;
class FJsonObject;

struct FLaserMapTargetSpec
{
	int32 Slot = -1;
	FIntPoint Cell = FIntPoint::ZeroValue;
	bool bMiss = false;
	bool bLethal = false;
	FVector GroundPos = FVector::ZeroVector;
	int32 DistTiles = 1;
	float ImpactTime = 0.78f;
};

/**
 * Tactical-map 3D attack VFX for form=113 Laser Turret (Item 79 / effect_kind=24).
 * Reuses form-113's authored battle-scene materials (M_BFX_Beam2, MI_BFX_BeamCore,
 * M_BFX_Halo, M_BFX_Spiral, MI_BFX_SpiralRev, M_BFX_Charge*, M_BFX_Ring,
 * M_BFX_Flash, M_BFX_Core, MI_BFX_Star_White, MI_Explosion_11 VDB, MI_BFX_Scorch_main,
 * M_BFX_Ember, MI_BFX_Spark_Orange, MI_BFX_Dust_Soft, M_BFX_Chunk, M_BFX_GroundGlow)
 * and follows the map-spell presentation pattern of DragonMapSpellSonic / DragonMapSpellBlaze.
 * Presentation-only: never modifies Fd2Core state, HP, RNG, or turn rules.
 */
UCLASS()
class UDragonLaserMapVfx : public UActorComponent
{
	GENERATED_BODY()

public:
	static constexpr float DefaultChargeEnd = 0.62f;
	static constexpr float DefaultBeamOffStart = 1.58f;
	static constexpr float DefaultBeamOffEnd = 1.80f;
	static constexpr float DefaultTotalDuration = 2.48f;
	static constexpr float DefaultSkipUnlock = 1.25f;

	bool Initialize(
		AStoryDirector* InDirector,
		ACineCameraActor* InCamera,
		int32 InActorSlot,
		FIntPoint InActorCell,
		const FVector& InActorGround,
		float InUnitScale,
		const TArray<FLaserMapTargetSpec>& InTargets,
		const TArray<FVector>& InCorridorTileGrounds);

	void Update(float ElapsedSeconds);
	void Cleanup();

	bool IsInitialized() const { return bInitialized; }
	float GetFireTime() const { return FireTime; }
	float GetFirstImpactTime() const { return FirstImpactTime; }
	float GetLastImpactTime() const { return LastImpactTime; }
	float GetTotalDuration() const { return TotalDuration; }
	float GetTargetImpactTime(int32 TargetSlot) const;
	TSharedRef<FJsonObject> Diagnostics() const;

	virtual void EndPlay(const EEndPlayReason::Type Reason) override;

private:
	struct FSceneLightBackup
	{
		TWeakObjectPtr<ULightComponentBase> Component;
		float OriginalIntensity = 0.f;
		float Weight = 1.f;
	};

	struct FCorridorPad
	{
		TWeakObjectPtr<AStaticMeshActor> Actor;
		FVector Location = FVector::ZeroVector;
		float OnTime = 0.f;
		float OffTime = 0.f;
	};

	struct FChargeStreak
	{
		TWeakObjectPtr<AStaticMeshActor> Actor;
		FVector StartOffset = FVector::ZeroVector;
		float Delay = 0.f;
		float Duration = 0.25f;
		float Width = 0.04f;
		float Length = 0.55f;
	};

	struct FFocusRing
	{
		TWeakObjectPtr<AStaticMeshActor> Actor;
		float Delay = 0.f;
		float BaseForward = 24.f;
		float MaxScale = 0.72f;
	};

	struct FWaveRing
	{
		TWeakObjectPtr<AStaticMeshActor> Actor;
		float PhaseOffset = 0.f;
		float SpeedFraction = 1.f;
		float BaseScale = 0.85f;
	};

	struct FRayGroundGlow
	{
		TWeakObjectPtr<AStaticMeshActor> Actor;
		FVector Location = FVector::ZeroVector;
		float DistFraction = 0.f;
		float BaseScale = 2.4f;
	};

	struct FEmberParticle
	{
		TWeakObjectPtr<AStaticMeshActor> Actor;
		FVector Origin = FVector::ZeroVector;
		FVector Velocity = FVector::ZeroVector;
		float Gravity = 620.f;
		float GroundZ = 0.f;
		float Delay = 0.f;
		float Life = 0.55f;
		float Scale = 0.16f;
		bool bStreak = true;
	};

	struct FDustPuff
	{
		TWeakObjectPtr<AStaticMeshActor> Actor;
		FVector Origin = FVector::ZeroVector;
		FVector Drift = FVector::ZeroVector;
		float Delay = 0.f;
		float Life = 0.75f;
		float MaxScale = 0.42f;
	};

	struct FDebrisChunk
	{
		TWeakObjectPtr<AStaticMeshActor> Actor;
		FVector Origin = FVector::ZeroVector;
		FVector Velocity = FVector::ZeroVector;
		FRotator Rot0 = FRotator::ZeroRotator;
		FRotator RotRate = FRotator::ZeroRotator;
		float GroundZ = 0.f;
		float Delay = 0.f;
		float Life = 0.80f;
		float BaseScale = 0.07f;
	};

	struct FTargetImpactVisuals
	{
		FLaserMapTargetSpec Spec;
		FVector ImpactPos = FVector::ZeroVector;
		TWeakObjectPtr<AStaticMeshActor> FlashActor;
		TWeakObjectPtr<AStaticMeshActor> CoreActor;
		TArray<TWeakObjectPtr<AStaticMeshActor>> StarActors;
		TArray<FRotator> StarBaseRots;
		TWeakObjectPtr<AStaticMeshActor> ImpactRingHoriz;
		TWeakObjectPtr<AStaticMeshActor> ImpactRingVert;
		TWeakObjectPtr<AStaticMeshActor> ScorchActor;
		TWeakObjectPtr<UHeterogeneousVolumeComponent> ExplosionVolume;
		TWeakObjectPtr<AActor> ExplosionVolumeActor;
		TWeakObjectPtr<UPointLightComponent> ImpactLight;
		TArray<FEmberParticle> Embers;
		TArray<FDustPuff> Dusts;
		TArray<FDebrisChunk> Chunks;
		bool bTriggeredPulse = false;
	};

	UPROPERTY()
	TArray<TObjectPtr<UObject>> KeepAssets;

	UPROPERTY()
	TObjectPtr<UDragonSpellVfx> VolumeStreaming;

	TWeakObjectPtr<AStoryDirector> Director;
	TWeakObjectPtr<ACineCameraActor> Camera;

	bool bInitialized = false;
	bool bCleanedUp = false;
	bool bHasPostBackup = false;
	bool bShakeTriggered = false;
	FPostProcessSettings OriginalPost;

	int32 ActorSlot = -1;
	FIntPoint ActorCell = FIntPoint::ZeroValue;
	FVector ActorGround = FVector::ZeroVector;
	FVector MuzzlePos = FVector::ZeroVector;
	FVector BeamEndPos = FVector::ZeroVector;
	FVector RayDir = FVector(0.f, -1.f, 0.f);
	FVector RaySide = FVector(1.f, 0.f, 0.f);
	FRotator BeamRot = FRotator::ZeroRotator;
	FRotator RingPerpRot = FRotator::ZeroRotator;
	float UnitScale = 1.35f;
	float TotalBeamLenCm = 400.f;
	int32 MaxDistTiles = 1;

	float FireTime = DefaultChargeEnd;
	float SweepDuration = 0.20f;
	float FirstImpactTime = 0.78f;
	float LastImpactTime = 0.82f;
	float BeamOffStart = DefaultBeamOffStart;
	float BeamOffEnd = DefaultBeamOffEnd;
	float TotalDuration = DefaultTotalDuration;
	float LastElapsed = 0.f;
	int32 LastVisibleActors = 0;
	int32 LastActiveLights = 0;
	int32 OriginalVolumeDownsample = -1;
	void UpdateHeavyVolumeQuality(bool bActive);

	// Shared MIDs updated each frame
	UPROPERTY() TObjectPtr<UMaterialInstanceDynamic> ChargeMid;
	UPROPERTY() TObjectPtr<UMaterialInstanceDynamic> ChargeCoreMid;
	UPROPERTY() TObjectPtr<UMaterialInstanceDynamic> ChargeHaloMid;
	UPROPERTY() TObjectPtr<UMaterialInstanceDynamic> ChargeStreakMid;
	UPROPERTY() TObjectPtr<UMaterialInstanceDynamic> RingMid;
	UPROPERTY() TObjectPtr<UMaterialInstanceDynamic> RingWhiteMid;
	UPROPERTY() TObjectPtr<UMaterialInstanceDynamic> GroundGlowMid;
	UPROPERTY() TObjectPtr<UMaterialInstanceDynamic> BeamMid;
	UPROPERTY() TObjectPtr<UMaterialInstanceDynamic> BeamCoreMid;
	UPROPERTY() TObjectPtr<UMaterialInstanceDynamic> BeamHaloMid;
	UPROPERTY() TObjectPtr<UMaterialInstanceDynamic> SpiralAMid;
	UPROPERTY() TObjectPtr<UMaterialInstanceDynamic> SpiralBMid;
	UPROPERTY() TObjectPtr<UMaterialInstanceDynamic> MuzzleFlashMid;
	UPROPERTY() TObjectPtr<UMaterialInstanceDynamic> FlashMid;
	UPROPERTY() TObjectPtr<UMaterialInstanceDynamic> CoreMid;
	UPROPERTY() TObjectPtr<UMaterialInstanceDynamic> StarMid;
	UPROPERTY() TObjectPtr<UMaterialInstanceDynamic> ScorchMid;
	UPROPERTY() TObjectPtr<UMaterialInstanceDynamic> DustMid;
	UPROPERTY() TObjectPtr<UMaterialInstanceDynamic> EmberMid;
	UPROPERTY() TObjectPtr<UMaterialInstanceDynamic> SparkOrangeMid;
	UPROPERTY() TObjectPtr<UMaterialInstanceDynamic> ChunkMid;

	// Spawned actors (all destroyed in Cleanup)
	TArray<TWeakObjectPtr<AActor>> SpawnedActors;
	TArray<FSceneLightBackup> SceneLights;

	// Charge actors
	TArray<FCorridorPad> CorridorPads;
	TWeakObjectPtr<AStaticMeshActor> ChargeActor;
	TWeakObjectPtr<AStaticMeshActor> ChargeCoreActor;
	TWeakObjectPtr<AStaticMeshActor> ChargeHaloActor;
	TWeakObjectPtr<AStaticMeshActor> MuzzleGroundGlowActor;
	TArray<FChargeStreak> ChargeStreaks;
	TArray<FFocusRing> FocusRings;
	TWeakObjectPtr<UPointLightComponent> MuzzleLight;

	// Beam & ignition actors
	TWeakObjectPtr<AStaticMeshActor> MuzzleFlashActor;
	TArray<TWeakObjectPtr<AStaticMeshActor>> MuzzleShockRings;
	TWeakObjectPtr<AStaticMeshActor> BeamCoreActor;
	TWeakObjectPtr<AStaticMeshActor> BeamBodyActor;
	TWeakObjectPtr<AStaticMeshActor> BeamHaloActor;
	TArray<TWeakObjectPtr<AStaticMeshActor>> SpiralASegments;
	TArray<TWeakObjectPtr<AStaticMeshActor>> SpiralBSegments;
	TArray<FWaveRing> WaveRings;
	TArray<FRayGroundGlow> RayGroundGlows;
	TWeakObjectPtr<UPointLightComponent> BeamTravelLight;

	// Per-target impact clusters
	TArray<FTargetImpactVisuals> TargetImpacts;

	AStaticMeshActor* SpawnMeshActor(UStaticMesh* Mesh, UMaterialInterface* Mat, int32 SortPriority, float BoundsScale = 4.f);
	UPointLightComponent* SpawnPointLight(const FVector& Loc, const FLinearColor& Color, float AttenuationRadius, float SourceRadius);
	UMaterialInstanceDynamic* LoadAndMakeMID(const TCHAR* AssetPath);
};
