#include "DragonBattleStageManager.h"

#include "BattleDirector.h"
#include "Camera/PlayerCameraManager.h"
#include "CineCameraActor.h"
#include "Components/AudioComponent.h"
#include "Components/ExponentialHeightFogComponent.h"
#include "Components/LightComponentBase.h"
#include "Components/PostProcessComponent.h"
#include "Components/PrimitiveComponent.h"
#include "Components/ReflectionCaptureComponent.h"
#include "Components/SkyAtmosphereComponent.h"
#include "Components/SkyLightComponent.h"
#include "Components/VolumetricCloudComponent.h"
#include "Dom/JsonObject.h"
#include "Engine/Engine.h"
#include "Engine/Level.h"
#include "Engine/LevelStreamingDynamic.h"
#include "Engine/PostProcessVolume.h"
#include "Engine/World.h"
#include "GameFramework/GameModeBase.h"
#include "GameFramework/GameStateBase.h"
#include "GameFramework/HUD.h"
#include "GameFramework/PhysicsVolume.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/PlayerState.h"
#include "GameFramework/WorldSettings.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformMemory.h"
#include "HAL/PlatformTime.h"
#include "LevelSequenceActor.h"
#include "LevelSequencePlayer.h"
#include "Misc/CommandLine.h"
#include "Misc/PackageName.h"
#include "Misc/Parse.h"
#include "NiagaraComponent.h"
#include "RHI.h"
#include "StoryDirector.h"

namespace
{
static TAutoConsoleVariable<int32> CVarDragonBattlePersistentSublevel(
	TEXT("fd2.Battle.PersistentSublevel"),
	-1,
	TEXT("Batch 205 P2 persistent battle sublevel streaming: -1=auto (>=15 GB effective VRAM), 0=disable (fallback OpenLevel), 1=force enable."),
	ECVF_Default);

bool ShouldSkipActorForStageIsolation(const AActor* Actor)
{
	if (!IsValid(Actor))
	{
		return true;
	}
	if (Actor->IsA<AWorldSettings>()
		|| Actor->IsA<AGameModeBase>()
		|| Actor->IsA<AGameStateBase>()
		|| Actor->IsA<APlayerController>()
		|| Actor->IsA<APlayerCameraManager>()
		|| Actor->IsA<AHUD>()
		|| Actor->IsA<APlayerState>()
		|| Actor->IsA<APhysicsVolume>()
		|| Actor->IsA<AStoryDirector>()
		|| Actor->IsA<ABattleDirector>())
	{
		return true;
	}
	return false;
}
}

void FDragonStageIsolationSnapshot::Reset()
{
	Actors.Reset();
	Primitives.Reset();
	Lights.Reset();
	AtmosphereAndFogs.Reset();
	PostProcessVolumes.Reset();
	PostProcessComponents.Reset();
	Audios.Reset();
	Niagaras.Reset();
	SequenceActors.Reset();
	bCaptured = false;
	bCurrentlyActive = true;
}

void FDragonStageIsolationSnapshot::CaptureFromLevel(ULevel* Level, const TSet<const AActor*>* ExcludeActors)
{
	Reset();
	if (!Level)
	{
		return;
	}

	Actors.Reserve(Level->Actors.Num());
	for (AActor* Actor : Level->Actors)
	{
		if (ShouldSkipActorForStageIsolation(Actor))
		{
			continue;
		}
		if (ExcludeActors && ExcludeActors->Contains(Actor))
		{
			continue;
		}

		// Preserve CineCameraActor visibility/transform undisturbed; cameras never render geometry
		// and BattleDirector/StoryDirector bind directly to them via SetViewTarget.
		if (!Actor->IsA<ACineCameraActor>())
		{
			FDragonStageActorState ActorState;
			ActorState.Actor = Actor;
			ActorState.bHiddenInGame = Actor->IsHidden();
			ActorState.bCollisionEnabled = Actor->GetActorEnableCollision();
			ActorState.bTickEnabled = Actor->IsActorTickEnabled();
			Actors.Add(ActorState);
		}

		if (APostProcessVolume* Ppv = Cast<APostProcessVolume>(Actor))
		{
			FDragonStagePpvState PpvState;
			PpvState.Volume = Ppv;
			PpvState.bEnabled = Ppv->bEnabled;
			PostProcessVolumes.Add(PpvState);
		}

		if (ALevelSequenceActor* SeqActor = Cast<ALevelSequenceActor>(Actor))
		{
			FDragonStageSequenceActorState SeqState;
			SeqState.Actor = SeqActor;
			SeqState.bAutoPlay = SeqActor->PlaybackSettings.bAutoPlay;
			SequenceActors.Add(SeqState);
		}

		TInlineComponentArray<UActorComponent*> Components(Actor);
		for (UActorComponent* Comp : Components)
		{
			if (!IsValid(Comp))
			{
				continue;
			}
			if (ULightComponentBase* Light = Cast<ULightComponentBase>(Comp))
			{
				FDragonStageLightState LightState;
				LightState.Component = Light;
				LightState.bVisible = Light->IsVisible();
				LightState.bAffectsWorld = Light->bAffectsWorld != 0;
				Lights.Add(LightState);
			}
			else if (Comp->IsA<USkyAtmosphereComponent>()
				|| Comp->IsA<UExponentialHeightFogComponent>()
				|| Comp->IsA<UVolumetricCloudComponent>()
				|| Comp->IsA<UReflectionCaptureComponent>())
			{
				if (USceneComponent* SceneComp = Cast<USceneComponent>(Comp))
				{
					FDragonStageSceneCompState SceneState;
					SceneState.Component = SceneComp;
					SceneState.bVisible = SceneComp->IsVisible();
					AtmosphereAndFogs.Add(SceneState);
				}
			}
			else if (UPostProcessComponent* Ppc = Cast<UPostProcessComponent>(Comp))
			{
				FDragonStagePostProcessCompState PpcState;
				PpcState.Component = Ppc;
				PpcState.bEnabled = Ppc->bEnabled != 0;
				PostProcessComponents.Add(PpcState);
			}
			else if (UAudioComponent* Audio = Cast<UAudioComponent>(Comp))
			{
				FDragonStageAudioState AudioState;
				AudioState.Component = Audio;
				AudioState.bWasPlaying = Audio->IsPlaying();
				AudioState.bAutoActivate = Audio->bAutoActivate;
				Audios.Add(AudioState);
			}
			else if (UNiagaraComponent* Niagara = Cast<UNiagaraComponent>(Comp))
			{
				FDragonStageNiagaraState NiagaraState;
				NiagaraState.Component = Niagara;
				NiagaraState.bVisible = Niagara->IsVisible();
				NiagaraState.bWasActive = Niagara->IsActive();
				NiagaraState.bAutoActivate = Niagara->bAutoActivate;
				Niagaras.Add(NiagaraState);
			}
			else if (UPrimitiveComponent* Prim = Cast<UPrimitiveComponent>(Comp))
			{
				// Skip brush components owned by PostProcessVolumes / Cameras so PPV bounds stay intact.
				if (!Actor->IsA<APostProcessVolume>() && !Actor->IsA<ACineCameraActor>())
				{
					FDragonStagePrimitiveState PrimState;
					PrimState.Component = Prim;
					PrimState.bVisible = Prim->GetVisibleFlag();
					PrimState.bCastHiddenShadow = Prim->bCastHiddenShadow != 0;
					PrimState.bAffectIndirectWhileHidden = Prim->bAffectIndirectLightingWhileHidden != 0;
					Primitives.Add(PrimState);
				}
			}
		}
	}

	bCaptured = true;
	bCurrentlyActive = true;
}

bool FDragonStageIsolationSnapshot::ApplyActive(bool bActive, bool bDeactivateAutoStart)
{
	if (!bCaptured)
	{
		return false;
	}
	bool bNeedsSkyCapture = false;

	// 1. Sequence actors: prevent background auto-play while hidden.
	for (const FDragonStageSequenceActorState& S : SequenceActors)
	{
		if (ALevelSequenceActor* SeqActor = S.Actor.Get())
		{
			if (!bActive)
			{
				if (bDeactivateAutoStart)
				{
					SeqActor->PlaybackSettings.bAutoPlay = false;
				}
				if (ULevelSequencePlayer* Player = SeqActor->GetSequencePlayer())
				{
					Player->Stop();
				}
			}
		}
	}

	// 2. Post-process volumes & components: strict mutual exclusion so exposure/color grading never double-applies.
	for (const FDragonStagePpvState& S : PostProcessVolumes)
	{
		if (APostProcessVolume* Ppv = S.Volume.Get())
		{
			Ppv->bEnabled = bActive ? S.bEnabled : false;
		}
	}
	for (const FDragonStagePostProcessCompState& S : PostProcessComponents)
	{
		if (UPostProcessComponent* Ppc = S.Component.Get())
		{
			Ppc->bEnabled = (bActive && S.bEnabled) ? 1 : 0;
		}
	}

	// 3. Atmosphere, fog, volumetric clouds, and reflection captures.
	for (const FDragonStageSceneCompState& S : AtmosphereAndFogs)
	{
		if (USceneComponent* SceneComp = S.Component.Get())
		{
			const bool bShow = bActive && S.bVisible;
			SceneComp->SetVisibility(bShow, false);
			if (SceneComp->IsRegistered())
			{
				SceneComp->MarkRenderStateDirty();
			}
		}
	}

	// 4. Lights (Directional, Sky, Point, Spot, Rect): toggle both bAffectsWorld and Visibility.
	for (const FDragonStageLightState& S : Lights)
	{
		if (ULightComponentBase* Light = S.Component.Get())
		{
			const bool bEnable = bActive && S.bVisible && S.bAffectsWorld;
			Light->bAffectsWorld = bEnable ? 1 : 0;
			Light->SetVisibility(bActive && S.bVisible, false);
			if (Light->IsRegistered())
			{
				Light->MarkRenderStateDirty();
				if (bEnable)
				{
					if (USkyLightComponent* SkyLight = Cast<USkyLightComponent>(Light))
					{
						// Batch 214: Skip redundant 120+ ms 6-face sky cubemap recapture when this
						// same-chapter stage SkyLight already holds a valid ProcessedSkyTexture.
						if (!SkyLight->bRealTimeCapture && SkyLight->GetProcessedSkyTexture() == nullptr)
						{
							SkyLight->SetCaptureIsDirty();
							bNeedsSkyCapture = true;
						}
					}
				}
			}
		}
	}

	// 5. Audio components.
	for (const FDragonStageAudioState& S : Audios)
	{
		if (UAudioComponent* Audio = S.Component.Get())
		{
			if (!bActive)
			{
				if (bDeactivateAutoStart)
				{
					Audio->bAutoActivate = false;
				}
				if (Audio->IsPlaying())
				{
					Audio->SetPaused(true);
				}
			}
			else if (S.bWasPlaying)
			{
				Audio->SetPaused(false);
			}
		}
	}

	// 6. Niagara VFX components.
	for (const FDragonStageNiagaraState& S : Niagaras)
	{
		if (UNiagaraComponent* Niagara = S.Component.Get())
		{
			if (!bActive)
			{
				if (bDeactivateAutoStart)
				{
					Niagara->bAutoActivate = false;
				}
				Niagara->SetPaused(true);
				Niagara->SetVisibility(false, false);
			}
			else
			{
				Niagara->SetVisibility(S.bVisible, false);
				Niagara->SetPaused(false);
				if (S.bAutoActivate && !Niagara->IsActive())
				{
					Niagara->Activate(false);
				}
			}
		}
	}

	// 7. Primitive components: toggle Visibility + bCastHiddenShadow + bAffectIndirectLightingWhileHidden
	//    so inactive stage meshes (including emissive lava rivers!) are completely removed from FScene,
	//    Lumen Surface Cache, Distance Fields, and RayTracing with zero GI bleed; skip unchanged proxies.
	for (const FDragonStagePrimitiveState& S : Primitives)
	{
		if (UPrimitiveComponent* Prim = S.Component.Get())
		{
			const uint32 NewCastHidden = (bActive && S.bCastHiddenShadow) ? 1u : 0u;
			const uint32 NewAffectIndirect = (bActive && S.bAffectIndirectWhileHidden) ? 1u : 0u;
			const bool bNewVisible = bActive && S.bVisible;
			const bool bFlagsChanged = (Prim->bCastHiddenShadow != NewCastHidden)
				|| (Prim->bAffectIndirectLightingWhileHidden != NewAffectIndirect);
			const bool bVisChanged = (Prim->GetVisibleFlag() != bNewVisible);
			if (!bFlagsChanged && !bVisChanged)
			{
				continue;
			}
			Prim->bCastHiddenShadow = NewCastHidden;
			Prim->bAffectIndirectLightingWhileHidden = NewAffectIndirect;
			Prim->SetVisibility(bNewVisible, false);
			if (bFlagsChanged && Prim->IsRegistered())
			{
				Prim->MarkRenderStateDirty();
			}
		}
	}

	// 8. Actor visibility, collision, and tick.
	for (const FDragonStageActorState& S : Actors)
	{
		if (AActor* Actor = S.Actor.Get())
		{
			Actor->SetActorHiddenInGame(bActive ? S.bHiddenInGame : true);
			Actor->SetActorEnableCollision(bActive ? S.bCollisionEnabled : false);
			Actor->SetActorTickEnabled(bActive ? S.bTickEnabled : false);
		}
	}

	bCurrentlyActive = bActive;
	return bNeedsSkyCapture;
}

void UDragonBattleStageManager::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);
	bEligibilityEvaluated = false;
}

void UDragonBattleStageManager::Deinitialize()
{
	UnloadBattleSublevel();
	Super::Deinitialize();
}

bool UDragonBattleStageManager::EvaluateHardwareEligibility(int64 DedicatedVramMB, int64 SystemRamMB)
{
	// Match UDragonGameInstance::ApplyAdaptiveStreamingPoolSize():
	// Discrete GPUs use dedicated VRAM; Apple Silicon / UMA systems budget 25% of physical RAM.
	// Require >= 15000 MB effective VRAM (covers 16 GB discrete GPUs reporting ~15.8 GB and >= 64 GB UMA Macs)
	// so 8-12 GB cards keep the P0 OpenLevel single-world memory envelope.
	const int64 EffectiveVramMB = (DedicatedVramMB > 0) ? DedicatedVramMB : (SystemRamMB / 4);
	return EffectiveVramMB >= 15000;
}

void UDragonBattleStageManager::RefreshHardwareEligibility() const
{
	if (bEligibilityEvaluated)
	{
		return;
	}
	bEligibilityEvaluated = true;

	int64 DedicatedMB = 0;
	if (GDynamicRHI && !IsRunningCommandlet())
	{
		FTextureMemoryStats MemStats;
		RHIGetTextureMemoryStats(MemStats);
		DedicatedMB = MemStats.DedicatedVideoMemory / (1024ll * 1024ll);
	}
	const int64 SystemRamMB = static_cast<int64>(FPlatformMemory::GetStats().TotalPhysical) / (1024ll * 1024ll);
	CachedDedicatedVramMB = DedicatedMB;
	CachedSystemRamMB = SystemRamMB;
	CachedEffectiveVramMB = (DedicatedMB > 0) ? DedicatedMB : (SystemRamMB / 4);
	bHardwareEligible = EvaluateHardwareEligibility(DedicatedMB, SystemRamMB);
}

bool UDragonBattleStageManager::IsHardwareEligible() const
{
	RefreshHardwareEligibility();
	return bHardwareEligible;
}

bool UDragonBattleStageManager::IsFeatureEnabled() const
{
	int32 CmdOverride = -1;
	if (FParse::Value(FCommandLine::Get(), TEXT("DragonBattleStreaming="), CmdOverride))
	{
		return CmdOverride > 0;
	}
	const int32 CVarVal = CVarDragonBattlePersistentSublevel.GetValueOnGameThread();
	if (CVarVal >= 0)
	{
		return CVarVal > 0;
	}
	return IsHardwareEligible();
}

FString UDragonBattleStageManager::NormalizePackageName(const FString& LevelPath)
{
	if (LevelPath.IsEmpty())
	{
		return {};
	}
	return FPackageName::ObjectPathToPackageName(LevelPath);
}

void UDragonBattleStageManager::PreMountBattleSublevel(UWorld* World, const FString& BattleLevelPackage)
{
	if (!IsFeatureEnabled() || !World || IsRunningCommandlet())
	{
		return;
	}
	const FString NormalizedPkg = NormalizePackageName(BattleLevelPackage);
	if (NormalizedPkg.IsEmpty() || !FPackageName::DoesPackageExist(NormalizedPkg))
	{
		return;
	}

	if (MountedWorld.Get() == World && MountedLevelPackage == NormalizedPkg && StreamingLevel)
	{
		return;
	}

	UnloadBattleSublevel();

	MountStartWallSec = FPlatformTime::Seconds();
	LastMountMs = 0.0;
	bBattleSublevelLoaded = false;
	bBattleSublevelReady = false;
	bBattleStageActive = false;

	ULevelStreamingDynamic::FLoadLevelInstanceParams Params(World, NormalizedPkg, FTransform::Identity);
	Params.bInitiallyVisible = false;
	Params.bAllowReuseExitingLevelStreaming = false;
	Params.LevelStreamingCreatedCallback = [this](ULevelStreaming* Created)
	{
		if (Created)
		{
			Created->SetShouldBeLoaded(true);
			Created->SetShouldBeVisible(false);
			Created->OnLevelLoaded.AddUniqueDynamic(this, &UDragonBattleStageManager::HandleBattleLevelLoaded);
			Created->OnLevelShown.AddUniqueDynamic(this, &UDragonBattleStageManager::HandleBattleLevelShown);
		}
	};

	bool bSuccess = false;
	ULevelStreamingDynamic* CreatedStreaming = ULevelStreamingDynamic::LoadLevelInstance(Params, bSuccess);
	if (!bSuccess || !CreatedStreaming)
	{
		UE_LOG(LogTemp, Warning, TEXT("DragonBattleStageManager: Failed to start background mount for %s"), *NormalizedPkg);
		return;
	}

	StreamingLevel = CreatedStreaming;
	MountedWorld = World;
	MountedLevelPackage = NormalizedPkg;

	UE_LOG(LogTemp, Display, TEXT("DragonBattleStageManager: Pre-mounting persistent battle sublevel %s in world %s (EffectiveVramMB=%lld)"),
		*NormalizedPkg, *World->GetOutermost()->GetName(), CachedEffectiveVramMB);

	// If already loaded synchronously (e.g. package cached in memory), drive callback immediately.
	if (StreamingLevel->GetLoadedLevel() && !bBattleSublevelLoaded)
	{
		HandleBattleLevelLoaded();
	}
}

void UDragonBattleStageManager::HandleBattleLevelLoaded()
{
	if (!StreamingLevel || bBattleSublevelLoaded)
	{
		return;
	}
	ULevel* LoadedLevel = StreamingLevel->GetLoadedLevel();
	if (!LoadedLevel)
	{
		return;
	}

	bBattleSublevelLoaded = true;
	BattleStageSnapshot.CaptureFromLevel(LoadedLevel);
	// Mute EVERY battle actor, light, sky atmosphere, fog, cloud, PPV, audio, and Niagara BEFORE
	// AddToWorld runs, guaranteeing 0 frames of lighting/exposure/mesh bleed onto the tactical map!
	if (!bBattleStageActive)
	{
		BattleStageSnapshot.ApplyActive(false, /*bDeactivateAutoStart=*/true);
	}

	// Allow UE to incrementally AddToWorld in the background while muted so all proxies stay resident.
	StreamingLevel->SetShouldBeVisible(true);
}

void UDragonBattleStageManager::HandleBattleLevelShown()
{
	if (!StreamingLevel)
	{
		return;
	}
	ULevel* LoadedLevel = StreamingLevel->GetLoadedLevel();
	if (!LoadedLevel)
	{
		return;
	}
	if (!BattleStageSnapshot.bCaptured)
	{
		BattleStageSnapshot.CaptureFromLevel(LoadedLevel);
	}
	if (!bBattleStageActive)
	{
		// Final sweep after RouteActorInitialize/BeginPlay in case any actor self-activated during AddToWorld.
		BattleStageSnapshot.ApplyActive(false, /*bDeactivateAutoStart=*/true);
	}
	bBattleSublevelReady = true;
	if (MountStartWallSec > 0.0)
	{
		LastMountMs = (FPlatformTime::Seconds() - MountStartWallSec) * 1000.0;
	}
	UE_LOG(LogTemp, Display, TEXT("DragonBattleStageManager: Battle sublevel ready (%s, actors=%d, lights=%d, atmo=%d, ppv=%d, mount_ms=%.1f)"),
		*MountedLevelPackage,
		BattleStageSnapshot.Actors.Num(),
		BattleStageSnapshot.Lights.Num(),
		BattleStageSnapshot.AtmosphereAndFogs.Num(),
		BattleStageSnapshot.PostProcessVolumes.Num(),
		LastMountMs);
}

bool UDragonBattleStageManager::CanUseStreamedBattle(UWorld* World, const FString& BattleLevelPackage) const
{
	if (!IsFeatureEnabled() || !World)
	{
		return false;
	}
	const FString NormalizedPkg = NormalizePackageName(BattleLevelPackage);
	return !NormalizedPkg.IsEmpty()
		&& MountedWorld.Get() == World
		&& MountedLevelPackage == NormalizedPkg
		&& StreamingLevel != nullptr;
}

bool UDragonBattleStageManager::IsBattleSublevelMounted(UWorld* World, const FString& BattleLevelPackage) const
{
	return CanUseStreamedBattle(World, BattleLevelPackage);
}

bool UDragonBattleStageManager::IsBattleSublevelReady(UWorld* World, const FString& BattleLevelPackage) const
{
	return CanUseStreamedBattle(World, BattleLevelPackage)
		&& bBattleSublevelReady
		&& StreamingLevel->IsLevelVisible()
		&& StreamingLevel->GetLoadedLevel() != nullptr;
}

bool UDragonBattleStageManager::ActivateBattleStage(UWorld* World, const FString& BattleLevelPackage, AStoryDirector* TacticalDirector)
{
	const FString NormalizedPkg = NormalizePackageName(BattleLevelPackage);
	if (!CanUseStreamedBattle(World, NormalizedPkg))
	{
		return false;
	}

	const double StartSec = FPlatformTime::Seconds();

	// If the player triggered combat before background streaming finished, flush cleanly now.
	if (!bBattleSublevelLoaded || !StreamingLevel->GetLoadedLevel())
	{
		World->FlushLevelStreaming(EFlushLevelStreamingType::Full);
		if (StreamingLevel && StreamingLevel->GetLoadedLevel() && !bBattleSublevelLoaded)
		{
			HandleBattleLevelLoaded();
		}
	}
	if (!bBattleSublevelReady || !StreamingLevel->IsLevelVisible())
	{
		if (StreamingLevel)
		{
			StreamingLevel->SetShouldBeVisible(true);
		}
		World->FlushLevelStreaming(EFlushLevelStreamingType::Visibility);
		if (StreamingLevel && StreamingLevel->GetLoadedLevel() && !bBattleSublevelReady)
		{
			HandleBattleLevelShown();
		}
	}

	ULevel* BattleLevel = StreamingLevel ? StreamingLevel->GetLoadedLevel() : nullptr;
	if (!BattleLevel || !StreamingLevel->IsLevelVisible())
	{
		UE_LOG(LogTemp, Warning, TEXT("DragonBattleStageManager: Battle sublevel %s failed to become visible; falling back to OpenLevel."), *NormalizedPkg);
		return false;
	}

	// 1. Suspend tactical director & HUD before hiding tactical world actors.
	if (TacticalDirector)
	{
		TacticalDirector->SuspendForStreamedBattle();
	}

	// 2. Dynamically snapshot and mute the current PersistentLevel (captures any newly spawned units/chests/FX).
	TacticalStageSnapshot.CaptureFromLevel(World->PersistentLevel);
	TacticalStageSnapshot.ApplyActive(false, /*bDeactivateAutoStart=*/false);

	// 3. Flush old stage render state teardown BEFORE activating Battle stage so singleton scene
	//    proxies (SkyAtmosphere, VolumetricCloud, Fog, AtmosphereSunLight) never overlap in FScene.
	World->SendAllEndOfFrameUpdates();

	// 4. Activate battle sublevel stage (lights, atmosphere, fog, PPV, geometry, Niagara).
	const bool bBattleNeedsSkyCapture = BattleStageSnapshot.ApplyActive(true, /*bDeactivateAutoStart=*/false);
	World->SendAllEndOfFrameUpdates();
	if (bBattleNeedsSkyCapture)
	{
		USkyLightComponent::UpdateSkyCaptureContents(World);
	}

	bBattleStageActive = true;
	++StreamedBattleCount;
	LastSwitchToBattleMs = (FPlatformTime::Seconds() - StartSec) * 1000.0;

	UE_LOG(LogTemp, Display, TEXT("DragonBattleStageManager: Activated battle sublevel %s in %.2f ms (battle #%d, muted %d tactical actors / %d lights)"),
		*MountedLevelPackage, LastSwitchToBattleMs, StreamedBattleCount,
		TacticalStageSnapshot.Actors.Num(), TacticalStageSnapshot.Lights.Num());
	return true;
}

void UDragonBattleStageManager::DeactivateBattleStageAndRestoreTactical(UWorld* World, AStoryDirector* TacticalDirector)
{
	if (!bBattleStageActive)
	{
		return;
	}
	const double StartSec = FPlatformTime::Seconds();

	// 1. Mute battle sublevel stage (keeps all static meshes, materials, and proxies resident for next battle).
	BattleStageSnapshot.ApplyActive(false, /*bDeactivateAutoStart=*/false);
	if (World)
	{
		World->SendAllEndOfFrameUpdates();
	}

	// 2. Restore tactical stage snapshot completely.
	const bool bTacticalNeedsSkyCapture = TacticalStageSnapshot.ApplyActive(true, /*bDeactivateAutoStart=*/false);
	TacticalStageSnapshot.Reset();
	if (World)
	{
		World->SendAllEndOfFrameUpdates();
		if (bTacticalNeedsSkyCapture)
		{
			USkyLightComponent::UpdateSkyCaptureContents(World);
		}
	}

	bBattleStageActive = false;

	// 3. Resume tactical director, HUD, focus, and camera cut reset.
	if (TacticalDirector)
	{
		TacticalDirector->ResumeFromStreamedBattle();
	}
	if (World)
	{
		if (APlayerController* PC = World->GetFirstPlayerController())
		{
			if (PC->PlayerCameraManager)
			{
				PC->PlayerCameraManager->SetGameCameraCutThisFrame();
			}
		}
	}

	LastSwitchToTacticalMs = (FPlatformTime::Seconds() - StartSec) * 1000.0;
	UE_LOG(LogTemp, Display, TEXT("DragonBattleStageManager: Restored tactical stage in %.2f ms (battle sublevel %s remains warm)"),
		LastSwitchToTacticalMs, *MountedLevelPackage);
}

void UDragonBattleStageManager::UnloadBattleSublevel()
{
	if (StreamingLevel)
	{
		StreamingLevel->OnLevelLoaded.RemoveDynamic(this, &UDragonBattleStageManager::HandleBattleLevelLoaded);
		StreamingLevel->OnLevelShown.RemoveDynamic(this, &UDragonBattleStageManager::HandleBattleLevelShown);
		StreamingLevel->SetShouldBeVisible(false);
		StreamingLevel->SetShouldBeLoaded(false);
		StreamingLevel->SetIsRequestingUnloadAndRemoval(true);
		StreamingLevel = nullptr;
	}
	if (bBattleStageActive && TacticalStageSnapshot.bCaptured)
	{
		// Only restore if world is still alive and not tearing down.
		if (UWorld* W = MountedWorld.Get(); W && !W->bIsTearingDown)
		{
			TacticalStageSnapshot.ApplyActive(true, false);
		}
	}
	BattleStageSnapshot.Reset();
	TacticalStageSnapshot.Reset();
	MountedWorld.Reset();
	MountedLevelPackage.Empty();
	bBattleSublevelLoaded = false;
	bBattleSublevelReady = false;
	bBattleStageActive = false;
}

ULevel* UDragonBattleStageManager::GetActiveBattleSublevel() const
{
	if (!bBattleStageActive || !StreamingLevel)
	{
		return nullptr;
	}
	return StreamingLevel->GetLoadedLevel();
}

FTopLevelAssetPath UDragonBattleStageManager::GetActiveBattleSourceWorldPath() const
{
	if (MountedLevelPackage.IsEmpty())
	{
		return FTopLevelAssetPath();
	}
	int32 SlashIdx = INDEX_NONE;
	if (MountedLevelPackage.FindLastChar(TEXT('/'), SlashIdx) && SlashIdx + 1 < MountedLevelPackage.Len())
	{
		return FTopLevelAssetPath(*MountedLevelPackage, *MountedLevelPackage.Mid(SlashIdx + 1));
	}
	return FTopLevelAssetPath();
}

TSharedRef<FJsonObject> UDragonBattleStageManager::Diagnostics() const
{
	RefreshHardwareEligibility();
	auto O = MakeShared<FJsonObject>();
	O->SetBoolField(TEXT("enabled"), IsFeatureEnabled());
	O->SetBoolField(TEXT("hardware_eligible"), bHardwareEligible);
	O->SetNumberField(TEXT("dedicated_vram_mb"), double(CachedDedicatedVramMB));
	O->SetNumberField(TEXT("system_ram_mb"), double(CachedSystemRamMB));
	O->SetNumberField(TEXT("effective_vram_mb"), double(CachedEffectiveVramMB));
	O->SetBoolField(TEXT("mounted"), StreamingLevel != nullptr);
	O->SetBoolField(TEXT("loaded"), bBattleSublevelLoaded);
	O->SetBoolField(TEXT("ready"), bBattleSublevelReady);
	O->SetBoolField(TEXT("active"), bBattleStageActive);
	O->SetStringField(TEXT("level"), MountedLevelPackage);
	O->SetNumberField(TEXT("last_mount_ms"), LastMountMs);
	O->SetNumberField(TEXT("last_switch_to_battle_ms"), LastSwitchToBattleMs);
	O->SetNumberField(TEXT("last_switch_to_tactical_ms"), LastSwitchToTacticalMs);
	O->SetNumberField(TEXT("streamed_battle_count"), double(StreamedBattleCount));
	O->SetNumberField(TEXT("captured_battle_actors"), double(BattleStageSnapshot.Actors.Num()));
	O->SetNumberField(TEXT("captured_battle_lights"), double(BattleStageSnapshot.Lights.Num()));
	O->SetNumberField(TEXT("captured_battle_ppv"), double(BattleStageSnapshot.PostProcessVolumes.Num()));
	return O;
}
