#pragma once

#include "CoreMinimal.h"
#include "Subsystems/GameInstanceSubsystem.h"
#include "UObject/TopLevelAssetPath.h"
#include "DragonBattleStageManager.generated.h"

class AActor;
class ALevelSequenceActor;
class APostProcessVolume;
class AStoryDirector;
class FJsonObject;
class UAudioComponent;
class ULevel;
class ULevelStreamingDynamic;
class ULightComponentBase;
class UNiagaraComponent;
class UPostProcessComponent;
class UPrimitiveComponent;
class USceneComponent;
class UWorld;

struct FDragonStagePrimitiveState
{
	TWeakObjectPtr<UPrimitiveComponent> Component;
	bool bVisible = true;
	bool bCastHiddenShadow = false;
	bool bAffectIndirectWhileHidden = false;
};

struct FDragonStageActorState
{
	TWeakObjectPtr<AActor> Actor;
	bool bHiddenInGame = false;
	bool bCollisionEnabled = true;
	bool bTickEnabled = true;
};

struct FDragonStageLightState
{
	TWeakObjectPtr<ULightComponentBase> Component;
	bool bVisible = true;
	bool bAffectsWorld = true;
};

struct FDragonStageSceneCompState
{
	TWeakObjectPtr<USceneComponent> Component;
	bool bVisible = true;
};

struct FDragonStagePpvState
{
	TWeakObjectPtr<APostProcessVolume> Volume;
	bool bEnabled = true;
};

struct FDragonStagePostProcessCompState
{
	TWeakObjectPtr<UPostProcessComponent> Component;
	bool bEnabled = true;
};

struct FDragonStageAudioState
{
	TWeakObjectPtr<UAudioComponent> Component;
	bool bWasPlaying = false;
	bool bAutoActivate = false;
};

struct FDragonStageNiagaraState
{
	TWeakObjectPtr<UNiagaraComponent> Component;
	bool bVisible = true;
	bool bWasActive = false;
	bool bAutoActivate = false;
};

struct FDragonStageSequenceActorState
{
	TWeakObjectPtr<ALevelSequenceActor> Actor;
	bool bAutoPlay = false;
};

/**
 * Captures and toggles complete visual, lighting, atmosphere, post-process, collision,
 * audio, VFX, and tick isolation for a single ULevel stage so Tactical (PersistentLevel)
 * and Battle (ULevelStreamingDynamic sublevel) coexist at identity transform (0,0,0)
 * with zero lighting/PPV/fog bleed and zero coordinate drift.
 */
struct FDragonStageIsolationSnapshot
{
	TArray<FDragonStageActorState> Actors;
	TArray<FDragonStagePrimitiveState> Primitives;
	TArray<FDragonStageLightState> Lights;
	TArray<FDragonStageSceneCompState> AtmosphereAndFogs;
	TArray<FDragonStagePpvState> PostProcessVolumes;
	TArray<FDragonStagePostProcessCompState> PostProcessComponents;
	TArray<FDragonStageAudioState> Audios;
	TArray<FDragonStageNiagaraState> Niagaras;
	TArray<FDragonStageSequenceActorState> SequenceActors;
	bool bCaptured = false;
	bool bCurrentlyActive = true;

	void Reset();
	void CaptureFromLevel(ULevel* Level, const TSet<const AActor*>* ExcludeActors = nullptr);
	// Returns true if any activated non-realtime SkyLight requires an initial cubemap capture.
	bool ApplyActive(bool bActive, bool bDeactivateAutoStart = false);
};

/**
 * Manages same-chapter persistent battle sublevel streaming (Batch 205 P2).
 *
 * Mounts the chapter's battle .umap in the background via ULevelStreamingDynamic
 * with LevelTransform = Identity and bInitiallyVisible = false, mutes all actors/lights/PPV
 * in OnLevelLoaded before AddToWorld so zero frames bleed into the tactical map, then
 * switches Tactical <-> Battle in-place without OpenLevel/GC/world rebuild.
 *
 * Automatically falls back to the P0 OpenLevel flow on low-VRAM hardware (< 15 GB effective VRAM)
 * or when a chapter variant map differs from the pre-mounted sublevel.
 */
UCLASS()
class UDragonBattleStageManager : public UGameInstanceSubsystem
{
	GENERATED_BODY()

public:
	virtual void Initialize(FSubsystemCollectionBase& Collection) override;
	virtual void Deinitialize() override;

	static bool EvaluateHardwareEligibility(int64 DedicatedVramMB, int64 SystemRamMB);

	bool IsHardwareEligible() const;
	bool IsFeatureEnabled() const;

	void PreMountBattleSublevel(UWorld* World, const FString& BattleLevelPackage);
	bool CanUseStreamedBattle(UWorld* World, const FString& BattleLevelPackage) const;
	bool IsBattleSublevelMounted(UWorld* World, const FString& BattleLevelPackage) const;
	bool IsBattleSublevelReady(UWorld* World, const FString& BattleLevelPackage) const;

	bool ActivateBattleStage(UWorld* World, const FString& BattleLevelPackage, AStoryDirector* TacticalDirector);
	void DeactivateBattleStageAndRestoreTactical(UWorld* World, AStoryDirector* TacticalDirector);
	void UnloadBattleSublevel();

	bool IsBattleStageActive() const { return bBattleStageActive; }
	ULevel* GetActiveBattleSublevel() const;
	FString GetMountedLevelPackage() const { return MountedLevelPackage; }
	FTopLevelAssetPath GetActiveBattleSourceWorldPath() const;
	TSharedRef<FJsonObject> Diagnostics() const;

private:
	UFUNCTION()
	void HandleBattleLevelLoaded();

	UFUNCTION()
	void HandleBattleLevelShown();

	void RefreshHardwareEligibility() const;
	static FString NormalizePackageName(const FString& LevelPath);

	UPROPERTY(Transient)
	TObjectPtr<ULevelStreamingDynamic> StreamingLevel;

	TWeakObjectPtr<UWorld> MountedWorld;
	FString MountedLevelPackage;
	FDragonStageIsolationSnapshot BattleStageSnapshot;
	FDragonStageIsolationSnapshot TacticalStageSnapshot;

	bool bBattleSublevelLoaded = false;
	bool bBattleSublevelReady = false;
	bool bBattleStageActive = false;

	double MountStartWallSec = 0.0;
	double LastMountMs = 0.0;
	double LastSwitchToBattleMs = 0.0;
	double LastSwitchToTacticalMs = 0.0;
	int32 StreamedBattleCount = 0;

	mutable bool bEligibilityEvaluated = false;
	mutable bool bHardwareEligible = false;
	mutable int64 CachedDedicatedVramMB = 0;
	mutable int64 CachedSystemRamMB = 0;
	mutable int64 CachedEffectiveVramMB = 0;
};
