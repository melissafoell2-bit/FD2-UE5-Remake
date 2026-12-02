#include "DragonLaserMapVfx.h"
#include "StoryDirector.h"
#include "DragonResidencySubsystem.h"
#include "DragonSpellVfx.h"
#include "DragonSfx.h"
#include "CCVisualRandom.h"
#include "CineCameraActor.h"
#include "CineCameraComponent.h"
#include "Components/DirectionalLightComponent.h"
#include "Components/HeterogeneousVolumeComponent.h"
#include "Components/LightComponent.h"
#include "Components/PointLightComponent.h"
#include "Components/SkyLightComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Dom/JsonObject.h"
#include "Engine/DirectionalLight.h"
#include "Engine/PointLight.h"
#include "Engine/SkyLight.h"
#include "Engine/StaticMesh.h"
#include "Engine/StaticMeshActor.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/PlayerController.h"
#include "HAL/IConsoleManager.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialInterface.h"

namespace
{
constexpr float LaserTau = 6.283185307179586476925286766559f;

float LaserSmooth(float X)
{
	const float U = FMath::Clamp(X, 0.f, 1.f);
	return U * U * (3.f - 2.f * U);
}

float LaserRamp(float T, float A, float B)
{
	if (B <= A) return T >= B ? 1.f : 0.f;
	return LaserSmooth((T - A) / (B - A));
}

float LaserPulse(float T, float T0, float PeakT, float T1)
{
	if (T <= T0 || T >= T1) return 0.f;
	if (T <= PeakT) return LaserRamp(T, T0, PeakT);
	return 1.f - LaserRamp(T, PeakT, T1);
}

void SetLightIntensitySafe(ULightComponentBase* Comp, float Intensity)
{
	if (auto* DL = Cast<ULightComponent>(Comp)) DL->SetIntensity(Intensity);
	else if (auto* SL = Cast<USkyLightComponent>(Comp)) SL->SetIntensity(Intensity);
}

// Compute a clean vertical-plane rotation whose local +Z faces along Dir (so a flat XY sphere disc stands perpendicular to Dir).
FRotator MakeRingPerpendicularRot(const FVector& Dir)
{
	const FVector ZAxis = Dir.GetSafeNormal();
	FVector XAxis = FVector::CrossProduct(FVector::UpVector, ZAxis).GetSafeNormal();
	if (XAxis.IsNearlyZero()) XAxis = FVector(1.f, 0.f, 0.f);
	return FRotationMatrix::MakeFromZX(ZAxis, XAxis).Rotator();
}
}

UMaterialInstanceDynamic* UDragonLaserMapVfx::LoadAndMakeMID(const TCHAR* AssetPath)
{
	UGameInstance* GI = GetWorld() ? GetWorld()->GetGameInstance() : nullptr;
	UMaterialInterface* Base = DragonResolveOrLoad<UMaterialInterface>(GI, AssetPath);
	if (!Base) return nullptr;
	KeepAssets.AddUnique(Base);
	UMaterialInstanceDynamic* MID = UMaterialInstanceDynamic::Create(Base, this);
	if (MID) KeepAssets.AddUnique(MID);
	return MID;
}

AStaticMeshActor* UDragonLaserMapVfx::SpawnMeshActor(UStaticMesh* Mesh, UMaterialInterface* Mat, int32 SortPriority, float BoundsScale)
{
	if (!GetWorld() || !Mesh || !Mat) return nullptr;
	FActorSpawnParameters SP;
	SP.ObjectFlags |= RF_Transient;
	SP.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
	AStaticMeshActor* A = GetWorld()->SpawnActor<AStaticMeshActor>(FVector(0.f, 0.f, -50000.f), FRotator::ZeroRotator, SP);
	if (!A) return nullptr;
	A->SetActorTickEnabled(false);
	UStaticMeshComponent* C = A->GetStaticMeshComponent();
	C->SetComponentTickEnabled(false);
	C->SetMobility(EComponentMobility::Movable);
	C->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	C->SetStaticMesh(Mesh);
	C->SetMaterial(0, Mat);
	C->SetCastShadow(false);
	C->SetReceivesDecals(false);
	C->bAffectDynamicIndirectLighting = false;
	C->bAffectDistanceFieldLighting = false;
	C->TranslucencySortPriority = SortPriority;
	if (BoundsScale > 1.f) C->SetBoundsScale(BoundsScale);
	C->PrecachePSOs();
	A->SetActorHiddenInGame(true);
	SpawnedActors.Add(A);
	return A;
}

UPointLightComponent* UDragonLaserMapVfx::SpawnPointLight(const FVector& Loc, const FLinearColor& Color, float AttenuationRadius, float SourceRadius)
{
	if (!GetWorld()) return nullptr;
	FActorSpawnParameters SP;
	SP.ObjectFlags |= RF_Transient;
	SP.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
	APointLight* A = GetWorld()->SpawnActor<APointLight>(Loc, FRotator::ZeroRotator, SP);
	if (!A || !A->PointLightComponent) return nullptr;
	A->SetActorTickEnabled(false);
	UPointLightComponent* L = A->PointLightComponent.Get();
	L->SetComponentTickEnabled(false);
	L->SetMobility(EComponentMobility::Movable);
	L->SetIntensityUnits(ELightUnits::Candelas);
	L->SetLightColor(Color);
	L->SetSourceRadius(SourceRadius);
	L->SetAttenuationRadius(AttenuationRadius);
	L->SetCastShadows(false);
	L->SetIntensity(0.f);
	L->SetVisibility(false);
	SpawnedActors.Add(A);
	return L;
}

void UDragonLaserMapVfx::UpdateHeavyVolumeQuality(bool bActive)
{
	int32 W = 0, H = 0;
	if (bActive && GetWorld())
	{
		if (APlayerController* PC = GetWorld()->GetFirstPlayerController())
		{
			PC->GetViewportSize(W, H);
		}
	}
	static IConsoleVariable* Var = IConsoleManager::Get().FindConsoleVariable(TEXT("r.HeterogeneousVolumes.DownsampleFactor"));
	if (!Var) return;
	const bool bHeavy4K = bActive && int64(W) * int64(H) >= int64(3200) * int64(1800);
	if (bHeavy4K && OriginalVolumeDownsample < 0)
	{
		OriginalVolumeDownsample = Var->GetInt();
		Var->Set(4, ECVF_SetByCode);
	}
	else if (!bHeavy4K && OriginalVolumeDownsample >= 0)
	{
		Var->Set(OriginalVolumeDownsample, ECVF_SetByCode);
		OriginalVolumeDownsample = -1;
	}
}

bool UDragonLaserMapVfx::Initialize(
	AStoryDirector* InDirector,
	ACineCameraActor* InCamera,
	int32 InActorSlot,
	FIntPoint InActorCell,
	const FVector& InActorGround,
	float InUnitScale,
	const TArray<FLaserMapTargetSpec>& InTargets,
	const TArray<FVector>& InCorridorTileGrounds)
{
	Cleanup();
	bCleanedUp = false;

	Director = InDirector;
	Camera = InCamera;
	ActorSlot = InActorSlot;
	ActorCell = InActorCell;
	ActorGround = InActorGround;
	UnitScale = FMath::Max(0.5f, InUnitScale);

	if (!GetWorld() || !InDirector || InTargets.IsEmpty())
	{
		return false;
	}

	UGameInstance* GI = GetWorld()->GetGameInstance();
	UStaticMesh* MeshSphere = DragonResolveOrLoad<UStaticMesh>(GI, TEXT("/Engine/BasicShapes/Sphere.Sphere"));
	UStaticMesh* MeshPlane = DragonResolveOrLoad<UStaticMesh>(GI, TEXT("/Engine/BasicShapes/Plane.Plane"));
	UStaticMesh* MeshCube = DragonResolveOrLoad<UStaticMesh>(GI, TEXT("/Engine/BasicShapes/Cube.Cube"));
	if (!MeshSphere || !MeshPlane)
	{
		return false;
	}
	KeepAssets.AddUnique(MeshSphere);
	KeepAssets.AddUnique(MeshPlane);
	if (MeshCube) KeepAssets.AddUnique(MeshCube);

	// Load form-113 battle-scene authored VFX materials (all shared & pre-existing in /Game/Shared/).
	ChargeMid       = LoadAndMakeMID(TEXT("/Game/Shared/Material/cab88ca0f2fa/M_BFX_Charge.M_BFX_Charge"));
	ChargeCoreMid   = LoadAndMakeMID(TEXT("/Game/Shared/Material/af5cdc4816c0/M_BFX_ChargeCore.M_BFX_ChargeCore"));
	ChargeHaloMid   = LoadAndMakeMID(TEXT("/Game/Shared/Material/666b6a023511/M_BFX_ChargeHalo.M_BFX_ChargeHalo"));
	ChargeStreakMid = LoadAndMakeMID(TEXT("/Game/Shared/Material/ccf9bdd82216/M_BFX_ChargeStreak.M_BFX_ChargeStreak"));
	RingMid         = LoadAndMakeMID(TEXT("/Game/Shared/Material/9fb53967a1bc/M_BFX_Ring.M_BFX_Ring"));
	RingWhiteMid    = LoadAndMakeMID(TEXT("/Game/Shared/MaterialInstanceConstant/876609d9eecb/MI_BFX_Ring_White.MI_BFX_Ring_White"));
	GroundGlowMid   = LoadAndMakeMID(TEXT("/Game/Shared/Material/616fff042324/M_BFX_GroundGlow.M_BFX_GroundGlow"));
	BeamMid         = LoadAndMakeMID(TEXT("/Game/Shared/Material/3a0623f3fae1/M_BFX_Beam2.M_BFX_Beam2"));
	BeamCoreMid     = LoadAndMakeMID(TEXT("/Game/Shared/MaterialInstanceConstant/8b4a39fdd5db/MI_BFX_BeamCore.MI_BFX_BeamCore"));
	BeamHaloMid     = LoadAndMakeMID(TEXT("/Game/Shared/Material/2db07d52f1fa/M_BFX_Halo.M_BFX_Halo"));
	SpiralAMid      = LoadAndMakeMID(TEXT("/Game/Shared/Material/470529d629ba/M_BFX_Spiral.M_BFX_Spiral"));
	SpiralBMid      = LoadAndMakeMID(TEXT("/Game/Shared/MaterialInstanceConstant/9b58da34e616/MI_BFX_SpiralRev.MI_BFX_SpiralRev"));
	MuzzleFlashMid  = LoadAndMakeMID(TEXT("/Game/Shared/MaterialInstanceConstant/a7d4a1337a5d/MI_BFX_MuzzleFlash.MI_BFX_MuzzleFlash"));
	FlashMid        = LoadAndMakeMID(TEXT("/Game/Shared/Material/5c725b934394/M_BFX_Flash.M_BFX_Flash"));
	CoreMid         = LoadAndMakeMID(TEXT("/Game/Shared/Material/93705d8712db/M_BFX_Core.M_BFX_Core"));
	StarMid         = LoadAndMakeMID(TEXT("/Game/Shared/MaterialInstanceConstant/5f935beac0cc/MI_BFX_Star_White.MI_BFX_Star_White"));
	ScorchMid       = LoadAndMakeMID(TEXT("/Game/Shared/MaterialInstanceConstant/1e55a767089f/MI_BFX_Scorch_main.MI_BFX_Scorch_main"));
	DustMid         = LoadAndMakeMID(TEXT("/Game/Shared/MaterialInstanceConstant/e19b786ad0e3/MI_BFX_Dust_Soft.MI_BFX_Dust_Soft"));
	EmberMid        = LoadAndMakeMID(TEXT("/Game/Shared/Material/6fe96e538317/M_BFX_Ember.M_BFX_Ember"));
	SparkOrangeMid  = LoadAndMakeMID(TEXT("/Game/Shared/MaterialInstanceConstant/4813cc7466ea/MI_BFX_Spark_Orange.MI_BFX_Spark_Orange"));
	ChunkMid        = LoadAndMakeMID(TEXT("/Game/Shared/Material/1b7aad37efea/M_BFX_Chunk.M_BFX_Chunk"));

	UMaterialInterface* MatRangePad = DragonResolveOrLoad<UMaterialInterface>(GI, TEXT("/Game/Shared/Material/5ce4bb9c3f67/M_GSM29_RangePad.M_GSM29_RangePad"));
	UMaterialInterface* MatExplosionVdb = DragonResolveOrLoad<UMaterialInterface>(GI, TEXT("/Game/Shared/MaterialInstanceConstant/a033eebdd30c/MI_Explosion_11.MI_Explosion_11"));
	if (MatRangePad) KeepAssets.AddUnique(MatRangePad);
	if (MatExplosionVdb) KeepAssets.AddUnique(MatExplosionVdb);

	if (!BeamMid || !BeamCoreMid)
	{
		UE_LOG(LogTemp, Warning, TEXT("DragonLaserMapVfx: failed to load core form-113 beam materials"));
		return false;
	}

	// Sort targets nearest -> furthest along the ray.
	TArray<FLaserMapTargetSpec> Sorted = InTargets;
	for (FLaserMapTargetSpec& S : Sorted)
	{
		S.DistTiles = FMath::Max(1, FMath::Abs(S.Cell.X - ActorCell.X) + FMath::Abs(S.Cell.Y - ActorCell.Y));
	}
	Sorted.Sort([](const FLaserMapTargetSpec& A, const FLaserMapTargetSpec& B)
	{
		return A.DistTiles != B.DistTiles ? A.DistTiles < B.DistTiles : A.Slot < B.Slot;
	});

	MaxDistTiles = FMath::Max(1, Sorted.Last().DistTiles);
	const FVector FurthestGround = Sorted.Last().GroundPos;

	// Compute horizontal cardinal beam direction and muzzle height calibrated to SK_BeamTurret113_Map_V2B20R02.
	const float ScaleK = UnitScale / 1.35f;
	const float MuzzleHeightCm = 88.f * ScaleK;
	const float MuzzleFwdCm = 42.f * ScaleK;
	const float TargetChestHeightCm = 68.f * ScaleK;

	FVector DeltaXY(FurthestGround.X - ActorGround.X, FurthestGround.Y - ActorGround.Y, 0.f);
	RayDir = DeltaXY.GetSafeNormal();
	if (RayDir.IsNearlyZero()) RayDir = FVector(0.f, -1.f, 0.f);
	RaySide = FVector::CrossProduct(FVector::UpVector, RayDir).GetSafeNormal();

	MuzzlePos = ActorGround + RayDir * MuzzleFwdCm + FVector(0.f, 0.f, MuzzleHeightCm);
	BeamEndPos = FurthestGround + FVector(0.f, 0.f, TargetChestHeightCm);
	const FVector FullBeamVec = BeamEndPos - MuzzlePos;
	TotalBeamLenCm = FMath::Max(80.f, FullBeamVec.Size());
	const FVector BeamAxis = FullBeamVec / TotalBeamLenCm;
	BeamRot = FRotationMatrix::MakeFromX(BeamAxis).Rotator();
	RingPerpRot = MakeRingPerpendicularRot(BeamAxis);

	// Timing calibration: charge (0..0.62s) -> rapid beam sweep (0.14..0.24s) -> sustained burn & explosion -> clean fade.
	FireTime = DefaultChargeEnd;
	SweepDuration = FMath::Clamp(0.11f + 0.014f * float(MaxDistTiles), 0.13f, 0.26f);
	FirstImpactTime = 999.f;
	LastImpactTime = FireTime + SweepDuration;
	for (FLaserMapTargetSpec& S : Sorted)
	{
		const float Frac = FMath::Clamp(float(S.DistTiles) / float(MaxDistTiles), 0.15f, 1.f);
		S.ImpactTime = FireTime + SweepDuration * Frac;
		FirstImpactTime = FMath::Min(FirstImpactTime, S.ImpactTime);
		LastImpactTime = FMath::Max(LastImpactTime, S.ImpactTime);
	}
	if (FirstImpactTime > 900.f) FirstImpactTime = FireTime + SweepDuration;
	BeamOffStart = FMath::Max(1.72f, LastImpactTime + 0.86f);
	BeamOffEnd = BeamOffStart + 0.24f;
	TotalDuration = FMath::Max(2.65f, BeamOffEnd + 0.72f);

	// Backup scene lights for subtle dramatic dimming (narrowed to ADirectionalLight/ASkyLight instead of all world actors).
	SceneLights.Reset();
	for (TActorIterator<ADirectionalLight> It(GetWorld()); It; ++It)
	{
		if (It->GetLevel() != GetWorld()->PersistentLevel) continue;
		if (UDirectionalLightComponent* DL = It->FindComponentByClass<UDirectionalLightComponent>())
		{
			SceneLights.Add({DL, DL->Intensity, 0.90f});
		}
	}
	for (TActorIterator<ASkyLight> It(GetWorld()); It; ++It)
	{
		if (It->GetLevel() != GetWorld()->PersistentLevel) continue;
		if (USkyLightComponent* SL = It->FindComponentByClass<USkyLightComponent>())
		{
			SceneLights.Add({SL, SL->Intensity, 0.75f});
		}
	}

	if (Camera.IsValid() && Camera->GetCineCameraComponent())
	{
		OriginalPost = Camera->GetCineCameraComponent()->PostProcessSettings;
		bHasPostBackup = true;
	}

	FDragonCCVisualRandom Rng(11300 + ActorSlot * 37 + MaxDistTiles * 13);

	// 1. Tactical danger corridor range pads: quick target-lock telegraph during charge-up, fading swiftly after ignition
	// so organic beam glow, VDB explosion, and scorch craters own the impact & aftermath with zero boxy grid clutter!
	if (MatRangePad)
	{
		const int32 PadCount = InCorridorTileGrounds.Num();
		for (int32 I = 0; I < PadCount; ++I)
		{
			FCorridorPad Pad;
			Pad.Actor = SpawnMeshActor(MeshPlane, MatRangePad, 2, 2.f);
			Pad.Location = InCorridorTileGrounds[I] + FVector(0.f, 0.f, 3.5f);
			const float Frac = PadCount > 1 ? float(I) / float(PadCount - 1) : 0.f;
			Pad.OnTime = 0.04f + 0.26f * Frac;
			Pad.OffTime = FireTime + 0.30f + 0.14f * Frac;
			CorridorPads.Add(MoveTemp(Pad));
		}
	}

	// 2. Muzzle charge assembly (3-layer solar plasma sphere + 14 converging streaks + 3 focus rings + ground glow + muzzle light).
	ChargeActor = SpawnMeshActor(MeshSphere, ChargeMid, 5, 4.f);
	ChargeCoreActor = SpawnMeshActor(MeshSphere, ChargeCoreMid, 6, 4.f);
	ChargeHaloActor = SpawnMeshActor(MeshSphere, ChargeHaloMid, 4, 4.f);
	MuzzleGroundGlowActor = SpawnMeshActor(MeshSphere, GroundGlowMid, 1, 6.f);

	for (int32 I = 0; I < 10; ++I)
	{
		FChargeStreak CS;
		CS.Actor = SpawnMeshActor(MeshSphere, ChargeStreakMid, 5, 4.f);
		const float Az = Rng.Uniform(0.f, LaserTau);
		const float El = Rng.Uniform(-0.48f, 0.65f);
		const float Rad = Rng.Uniform(115.f, 190.f) * ScaleK;
		const float CosEl = FMath::Cos(El);
		CS.StartOffset =
			RayDir * (Rad * CosEl * FMath::Cos(Az) * 0.65f + 22.f * ScaleK) +
			RaySide * (Rad * CosEl * FMath::Sin(Az)) +
			FVector(0.f, 0.f, Rad * FMath::Sin(El));
		CS.Delay = Rng.Uniform(0.04f, 0.34f);
		CS.Duration = Rng.Uniform(0.20f, 0.30f);
		CS.Length = Rng.Uniform(0.60f, 0.96f) * ScaleK;
		CS.Width = Rng.Uniform(0.045f, 0.072f) * ScaleK;
		ChargeStreaks.Add(MoveTemp(CS));
	}

	for (int32 I = 0; I < 3; ++I)
	{
		FFocusRing FR;
		FR.Actor = SpawnMeshActor(MeshSphere, RingMid, 5, 4.f);
		FR.Delay = 0.10f + 0.14f * float(I);
		FR.BaseForward = (16.f + 24.f * float(I)) * ScaleK;
		FR.MaxScale = (0.44f + 0.14f * float(I)) * ScaleK;
		FocusRings.Add(MoveTemp(FR));
	}

	MuzzleLight = SpawnPointLight(MuzzlePos + FVector(0.f, 0.f, 20.f), FLinearColor(1.f, 0.80f, 0.36f), 540.f, 22.f);

	// 3. Muzzle ignition flash + 2 white shockwave rings.
	MuzzleFlashActor = SpawnMeshActor(MeshSphere, MuzzleFlashMid, 6, 4.f);
	for (int32 I = 0; I < 2; ++I)
	{
		MuzzleShockRings.Add(SpawnMeshActor(MeshSphere, RingWhiteMid ? RingWhiteMid.Get() : RingMid.Get(), 5, 4.f));
	}

	// 4. 5-layer form-113 solar plasma beam (core + body + outer halo + segmented counter-rotating spirals + sleek wave rings).
	BeamCoreActor = SpawnMeshActor(MeshSphere, BeamCoreMid, 6, 12.f);
	BeamBodyActor = SpawnMeshActor(MeshSphere, BeamMid, 5, 12.f);
	BeamHaloActor = SpawnMeshActor(MeshSphere, BeamHaloMid, 4, 12.f);

	// Segment twin spirals every ~440cm (capped 1..3 for crisp 4K FPS with rich helical detail!).
	const int32 SpiralSegCount = FMath::Clamp(FMath::CeilToInt(TotalBeamLenCm / 440.f), 1, 3);
	for (int32 S = 0; S < SpiralSegCount; ++S)
	{
		if (SpiralAMid) SpiralASegments.Add(SpawnMeshActor(MeshSphere, SpiralAMid, 5, 8.f));
		if (SpiralBMid) SpiralBSegments.Add(SpawnMeshActor(MeshSphere, SpiralBMid, 5, 8.f));
	}

	// Tight plasma wave rings continuously racing down the beam shaft (hugging the beam tightly like form-113 battle VFX).
	const int32 WaveRingCount = FMath::Clamp(4 + MaxDistTiles / 3, 5, 7);
	for (int32 I = 0; I < WaveRingCount; ++I)
	{
		FWaveRing WR;
		WR.Actor = SpawnMeshActor(MeshSphere, (I % 3 == 0 && RingWhiteMid) ? RingWhiteMid.Get() : RingMid.Get(), 5, 4.f);
		WR.PhaseOffset = float(I) / float(WaveRingCount);
		WR.SpeedFraction = 1.75f + 0.18f * float(I % 3);
		WR.BaseScale = (0.48f + 0.14f * float(I % 3)) * ScaleK;
		WaveRings.Add(MoveTemp(WR));
	}

	// Ground glow discs spaced along the ray so the Ch27 floor glows warmly under the beam.
	const int32 RayGlowCount = FMath::Clamp(MaxDistTiles / 3 + 1, 2, 5);
	for (int32 I = 0; I < RayGlowCount; ++I)
	{
		const float Frac = RayGlowCount > 1 ? float(I + 1) / float(RayGlowCount + 1) : 0.5f;
		const int32 CorridorIdx = FMath::Clamp(FMath::RoundToInt(Frac * float(FMath::Max(0, InCorridorTileGrounds.Num() - 1))), 0, FMath::Max(0, InCorridorTileGrounds.Num() - 1));
		FVector GLoc = InCorridorTileGrounds.IsValidIndex(CorridorIdx)
			? InCorridorTileGrounds[CorridorIdx]
			: FMath::Lerp(ActorGround, FurthestGround, Frac);
		GLoc.Z += 3.f;
		FRayGroundGlow RG;
		RG.Actor = SpawnMeshActor(MeshSphere, GroundGlowMid, 1, 6.f);
		RG.Location = GLoc;
		RG.DistFraction = Frac;
		RG.BaseScale = 2.75f * ScaleK;
		RayGroundGlows.Add(MoveTemp(RG));
	}

	BeamTravelLight = SpawnPointLight(MuzzlePos, FLinearColor(1.f, 0.80f, 0.36f), 580.f, 30.f);

	// 5. Setup SVT VolumeStreaming helper once if MI_Explosion_11 is available.
	// Batch 209: Preserve non-blocking 24-frame windowed streaming (with 8 MiB request throttling)
	// so PrepareWholeClipResidency never flips bIssueBlockingRequests=true on un-warmed map frames.
	if (MatExplosionVdb)
	{
		VolumeStreaming = NewObject<UDragonSpellVfx>(GetOwner());
		if (VolumeStreaming)
		{
			GetOwner()->AddInstanceComponent(VolumeStreaming);
			VolumeStreaming->RegisterComponent();
			auto StreamCfg = MakeShared<FJsonObject>();
			StreamCfg->SetBoolField(TEXT("preserve_volume_nonblocking"), true);
			StreamCfg->SetNumberField(TEXT("volume_window_frames"), 24);
			StreamCfg->SetNumberField(TEXT("volume_max_frame_spread"), 8);
			VolumeStreaming->ConfigureVolumeStreaming(StreamCfg);
		}
	}

	// 6. Per-target impact assemblies (flash + core + 4 star spikes + shock rings + capped VDB explosion + scorch + lean embers/sparks/dust/chunks + single morphing impact light).
	for (int32 TIdx = 0; TIdx < Sorted.Num(); ++TIdx)
	{
		const FLaserMapTargetSpec& Spec = Sorted[TIdx];
		FTargetImpactVisuals TV;
		TV.Spec = Spec;
		TV.ImpactPos = Spec.GroundPos + FVector(0.f, 0.f, TargetChestHeightCm) - RayDir * (14.f * ScaleK);

		TV.FlashActor = SpawnMeshActor(MeshSphere, FlashMid, 6, 4.f);
		TV.CoreActor = SpawnMeshActor(MeshSphere, CoreMid, 7, 4.f);

		// 4 bold crossed radial star flare spikes at impact point.
		for (int32 S = 0; S < 4; ++S)
		{
			TV.StarActors.Add(SpawnMeshActor(MeshSphere, StarMid ? StarMid.Get() : CoreMid.Get(), 7, 4.f));
			const float YawDeg = Rng.Uniform(0.f, 360.f);
			const float PitchDeg = Rng.Uniform(-55.f, 55.f);
			TV.StarBaseRots.Add(FRotator(PitchDeg, YawDeg, 0.f));
		}

		TV.ImpactRingHoriz = SpawnMeshActor(MeshSphere, RingMid, 5, 6.f);
		TV.ImpactRingVert = SpawnMeshActor(MeshSphere, RingWhiteMid ? RingWhiteMid.Get() : RingMid.Get(), 5, 6.f);
		TV.ScorchActor = SpawnMeshActor(MeshSphere, ScorchMid, 1, 6.f);

		// Cap simultaneous heavy VDB volumes to at most 2 (nearest & furthest on 3+ target rays) to keep 4K FPS rock-solid!
		const bool bGiveVolume = (TIdx == 0 || TIdx == Sorted.Num() - 1);
		if (MatExplosionVdb && bGiveVolume)
		{
			FActorSpawnParameters VolSP;
			VolSP.ObjectFlags |= RF_Transient;
			VolSP.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
			const FVector VolLoc = Spec.GroundPos + FVector(0.f, 0.f, 68.f * ScaleK);
			AActor* VolActor = GetWorld()->SpawnActor<AActor>(VolLoc, FRotator(0.f, 0.f, 90.f), VolSP);
			if (VolActor)
			{
				VolActor->SetActorTickEnabled(false);
				USceneComponent* Root = NewObject<USceneComponent>(VolActor);
				Root->SetMobility(EComponentMobility::Movable);
				VolActor->SetRootComponent(Root);
				VolActor->AddInstanceComponent(Root);
				Root->RegisterComponent();
				Root->SetWorldLocationAndRotation(VolLoc, FRotator(0.f, 0.f, 90.f));

				UHeterogeneousVolumeComponent* Vol = NewObject<UHeterogeneousVolumeComponent>(VolActor);
				Vol->SetMobility(EComponentMobility::Movable);
				Vol->SetupAttachment(Root);
				Vol->SetMaterial(0, MatExplosionVdb);
				Vol->bPlaying = false;
				Vol->Frame = 0.f;
				Vol->FrameRate = 48.f;
				Vol->StartFrame = 0.f;
				Vol->EndFrame = 80.f;
				Vol->bLooping = false;
				Vol->bPivotAtCentroid = false;
				Vol->bIssueBlockingRequests = false;
				// 4K-tuned raymarch steps: 3x lighting downsample + 1.5x step factor keeps volumetric blast lush at 4K with ~4x lower GPU cost!
				Vol->LightingDownsampleFactor = 3.f;
				Vol->StepFactor = 1.5f;
				Vol->ShadowStepFactor = 3.f;
				Vol->SetCastShadow(false);
				VolActor->AddInstanceComponent(Vol);
				Vol->RegisterComponent();
				Vol->SetRelativeScale3D(FVector(0.80f * ScaleK));
				Vol->SetVisibility(false, true);
				Vol->PrecachePSOs();
				if (VolumeStreaming)
				{
					FString VolErr;
					VolumeStreaming->RegisterVolume(Vol, VolErr, 80, 0);
				}
				VolActor->SetActorHiddenInGame(true);
				SpawnedActors.Add(VolActor);
				TV.ExplosionVolumeActor = VolActor;
				TV.ExplosionVolume = Vol;
			}
		}

		// Single color-morphing dynamic impact light (capped at 2 targets) — replaces dual overlapping HitLight+BoomLight for crisp 4K FPS!
		if (bGiveVolume)
		{
			TV.ImpactLight = SpawnPointLight(TV.ImpactPos + FVector(0.f, 0.f, 20.f), FLinearColor(1.f, 0.92f, 0.78f), 640.f, 34.f);
		}

		// 10 bold ballistic glowing embers + 6 orange spark beads.
		for (int32 E = 0; E < 16; ++E)
		{
			const bool bStreak = (E < 10);
			UMaterialInterface* Mat = bStreak ? static_cast<UMaterialInterface*>(EmberMid.Get()) : static_cast<UMaterialInterface*>(SparkOrangeMid.Get());
			if (!Mat) continue;
			FEmberParticle EP;
			EP.Actor = SpawnMeshActor(MeshSphere, Mat, 6, 4.f);
			EP.Origin = TV.ImpactPos + FVector(Rng.Uniform(-20.f, 20.f), Rng.Uniform(-20.f, 20.f), Rng.Uniform(-14.f, 28.f));
			const float Az = Rng.Uniform(0.f, LaserTau);
			const float SpeedXY = bStreak ? Rng.Uniform(250.f, 560.f) : Rng.Uniform(170.f, 410.f);
			EP.Velocity = FVector(FMath::Cos(Az) * SpeedXY, FMath::Sin(Az) * SpeedXY, Rng.Uniform(210.f, 490.f)) + RayDir * Rng.Uniform(-70.f, 260.f);
			EP.Gravity = bStreak ? 640.f : 780.f;
			EP.GroundZ = Spec.GroundPos.Z + 6.f;
			EP.Delay = Rng.Uniform(0.0f, 0.22f);
			EP.Life = Rng.Uniform(0.52f, 0.94f);
			EP.Scale = (bStreak ? Rng.Uniform(0.36f, 0.56f) : Rng.Uniform(0.10f, 0.16f)) * ScaleK;
			EP.bStreak = bStreak;
			TV.Embers.Add(MoveTemp(EP));
		}

		// 5 expanding dust puffs around the blast base.
		if (DustMid)
		{
			for (int32 D = 0; D < 5; ++D)
			{
				FDustPuff DP;
				DP.Actor = SpawnMeshActor(MeshSphere, DustMid, 2, 4.f);
				const float Ang = (LaserTau * float(D) / 5.f) + Rng.Uniform(-0.25f, 0.25f);
				const FVector RadDir(FMath::Cos(Ang), FMath::Sin(Ang), 0.f);
				DP.Origin = Spec.GroundPos + RadDir * (26.f * ScaleK) + FVector(0.f, 0.f, 14.f * ScaleK);
				DP.Drift = RadDir * (135.f * ScaleK) + FVector(0.f, 0.f, 54.f * ScaleK);
				DP.Delay = Rng.Uniform(0.02f, 0.14f);
				DP.Life = Rng.Uniform(0.65f, 0.92f);
				DP.MaxScale = Rng.Uniform(0.42f, 0.60f) * ScaleK;
				TV.Dusts.Add(MoveTemp(DP));
			}
		}

		// 4 flying charred debris chunks.
		if (MeshCube && ChunkMid)
		{
			for (int32 C = 0; C < 4; ++C)
			{
				FDebrisChunk DC;
				DC.Actor = SpawnMeshActor(MeshCube, ChunkMid, 3, 4.f);
				DC.Origin = TV.ImpactPos + FVector(0.f, 0.f, -15.f);
				const float Ang = Rng.Uniform(0.f, LaserTau);
				const float Spd = Rng.Uniform(140.f, 300.f);
				DC.Velocity = FVector(FMath::Cos(Ang) * Spd, FMath::Sin(Ang) * Spd, Rng.Uniform(220.f, 390.f)) + RayDir * 90.f;
				DC.Rot0 = FRotator(Rng.Uniform(0.f, 360.f), Rng.Uniform(0.f, 360.f), Rng.Uniform(0.f, 360.f));
				DC.RotRate = FRotator(Rng.Uniform(-520.f, 520.f), Rng.Uniform(-520.f, 520.f), Rng.Uniform(-520.f, 520.f));
				DC.GroundZ = Spec.GroundPos.Z + 6.f;
				DC.Delay = Rng.Uniform(0.0f, 0.08f);
				DC.Life = Rng.Uniform(0.60f, 0.88f);
				DC.BaseScale = Rng.Uniform(0.07f, 0.11f) * ScaleK;
				TV.Chunks.Add(MoveTemp(DC));
			}
		}

		TargetImpacts.Add(MoveTemp(TV));
	}

	// Orient turret to aim straight along the cardinal firing ray.
	if (Director.IsValid())
	{
		const FIntPoint DeltaCell = Sorted.Last().Cell - ActorCell;
		int32 RayDirIdx = 0;
		if (FMath::Abs(DeltaCell.X) >= FMath::Abs(DeltaCell.Y))
		{
			RayDirIdx = DeltaCell.X < 0 ? 1 : 3;
		}
		else
		{
			RayDirIdx = DeltaCell.Y < 0 ? 2 : 0;
		}
		Director->SetTacticalUnitLaserAim(ActorSlot, RayDirIdx);
	}

	// Trigger real form-113 laser audio cues via UDragonSfx.
	if (GI)
	{
		if (UDragonSfx* Sfx = GI->GetSubsystem<UDragonSfx>())
		{
			float CasterPan = 0.f, TargetPan = 0.f;
			if (Camera.IsValid())
			{
				const FVector CamRight = Camera->GetActorRightVector().GetSafeNormal2D();
				const FVector Mid = 0.5f * (ActorGround + FurthestGround);
				CasterPan = FMath::Clamp(float(FVector::DotProduct(ActorGround - Mid, CamRight) / 600.0), -0.55f, 0.55f);
				TargetPan = FMath::Clamp(float(FVector::DotProduct(FurthestGround - Mid, CamRight) / 600.0), -0.55f, 0.55f);
			}
			Sfx->BeginMapLaserBeam(FireTime, FirstImpactTime, BeamOffStart, CasterPan, TargetPan);
		}
	}

	// Start SVT residency prefetch during charge-up & engage 4K VDB downsample guard!
	UpdateHeavyVolumeQuality(true);
	if (VolumeStreaming)
	{
		FString SvtErr;
		VolumeStreaming->PrepareWholeClipResidency(SvtErr);
		VolumeStreaming->SetVolumePlaybackEnabled(true);
		VolumeStreaming->UpdateVolumeStreaming(1.0 / 24.0);
	}

	bInitialized = true;
	Update(0.f);
	return true;
}

float UDragonLaserMapVfx::GetTargetImpactTime(int32 TargetSlot) const
{
	for (const FTargetImpactVisuals& TV : TargetImpacts)
	{
		if (TV.Spec.Slot == TargetSlot) return TV.Spec.ImpactTime;
	}
	return FirstImpactTime;
}

void UDragonLaserMapVfx::Update(float Elapsed)
{
	if (!bInitialized || bCleanedUp) return;
	const float Dt = FMath::Clamp(Elapsed - LastElapsed, 0.001f, 0.1f);
	LastElapsed = Elapsed;
	int32 VisibleCount = 0;
	int32 ActiveLightCount = 0;
	auto SetLightChecked = [&](const TWeakObjectPtr<UPointLightComponent>& Light, float Intensity, const FLinearColor* OptionalColor = nullptr)
	{
		if (!Light.IsValid()) return;
		const bool bOn = (Intensity > 0.05f);
		if (bOn)
		{
			++ActiveLightCount;
			if (OptionalColor) Light->SetLightColor(*OptionalColor);
			Light->SetIntensity(Intensity);
			if (!Light->IsVisible()) Light->SetVisibility(true);
		}
		else
		{
			if (Light->IsVisible()) Light->SetVisibility(false);
			Light->SetIntensity(0.f);
		}
	};

	const float ScaleK = UnitScale / 1.35f;
	const float FxT = 60.f + Elapsed * 24.f;
	const float FxFrame = FxT + 1.f;

	// Global material envelopes matching form-113.json controls.
	const float ChargeEnv = (Elapsed < FireTime + 0.14f)
		? LaserRamp(Elapsed, 0.02f, 0.14f) * (1.f - LaserRamp(Elapsed, FireTime + 0.02f, FireTime + 0.14f))
		: 0.f;
	const float BeamEnv = LaserRamp(Elapsed, FireTime - 0.02f, FireTime + 0.04f) * (1.f - LaserRamp(Elapsed, BeamOffStart, BeamOffEnd));
	const float RingEnv = LaserRamp(Elapsed, 0.04f, 0.12f) * (1.f - LaserRamp(Elapsed, BeamOffEnd, BeamOffEnd + 0.25f));
	const float MuzzleFlashEnv = LaserPulse(Elapsed, FireTime - 0.02f, FireTime + 0.03f, FireTime + 0.28f) * 1.36f;
	const float GlobalFlashEnv = LaserPulse(Elapsed, FirstImpactTime - 0.02f, FirstImpactTime + 0.06f, LastImpactTime + 0.54f) * 1.36f;
	const float GlobalCoreEnv = LaserPulse(Elapsed, FirstImpactTime - 0.02f, FirstImpactTime + 0.07f, LastImpactTime + 0.52f);
	const float GlobalStarEnv = LaserPulse(Elapsed, FirstImpactTime - 0.02f, FirstImpactTime + 0.06f, LastImpactTime + 0.48f);
	const float GlobalScorchEnv = LaserRamp(Elapsed, FirstImpactTime, FirstImpactTime + 0.08f) * (1.f - LaserRamp(Elapsed, TotalDuration - 0.42f, TotalDuration));
	const float GlobalSparksEnv = LaserRamp(Elapsed, 0.04f, 0.12f) * (1.f - LaserRamp(Elapsed, TotalDuration - 0.28f, TotalDuration));
	const float GlobalDustEnv = LaserRamp(Elapsed, FirstImpactTime, FirstImpactTime + 0.08f) * (1.f - LaserRamp(Elapsed, TotalDuration - 0.36f, TotalDuration));
	const float GlobalBoomEnv = LaserRamp(Elapsed, FirstImpactTime, FirstImpactTime + 0.06f) * (1.f - LaserRamp(Elapsed, TotalDuration - 0.32f, TotalDuration));

	auto SetScalar = [](UMaterialInstanceDynamic* M, const TCHAR* P, float V)
	{
		if (M) M->SetScalarParameterValue(P, V);
	};

	SetScalar(ChargeMid, TEXT("CC_Charge"), ChargeEnv);
	SetScalar(ChargeCoreMid, TEXT("CC_Charge"), ChargeEnv);
	SetScalar(ChargeHaloMid, TEXT("CC_FxT"), FxT);
	SetScalar(ChargeHaloMid, TEXT("CC_Charge"), ChargeEnv);
	SetScalar(ChargeStreakMid, TEXT("CC_Charge"), ChargeEnv);
	SetScalar(ChargeStreakMid, TEXT("CC_Frame"), FxFrame);
	SetScalar(RingMid, TEXT("CC_Ring"), RingEnv);
	SetScalar(RingMid, TEXT("CC_Frame"), FxFrame);
	SetScalar(RingWhiteMid, TEXT("CC_Ring"), RingEnv);
	SetScalar(RingWhiteMid, TEXT("CC_Frame"), FxFrame);
	SetScalar(GroundGlowMid, TEXT("CC_FxT"), FxT);
	SetScalar(GroundGlowMid, TEXT("CC_Ring"), RingEnv);

	for (UMaterialInstanceDynamic* BM : {BeamMid.Get(), BeamCoreMid.Get(), BeamHaloMid.Get(), SpiralAMid.Get(), SpiralBMid.Get()})
	{
		SetScalar(BM, TEXT("CC_FxT"), FxT);
		SetScalar(BM, TEXT("CC_Beam"), BeamEnv);
	}

	SetScalar(MuzzleFlashMid, TEXT("CC_Flash"), MuzzleFlashEnv);
	SetScalar(FlashMid, TEXT("CC_Flash"), GlobalFlashEnv);
	SetScalar(CoreMid, TEXT("CC_Core"), GlobalCoreEnv);
	SetScalar(StarMid, TEXT("CC_Star"), GlobalStarEnv);
	SetScalar(StarMid, TEXT("CC_Frame"), FxFrame);
	SetScalar(ScorchMid, TEXT("CC_FxT"), FxT);
	SetScalar(ScorchMid, TEXT("CC_Scorch"), GlobalScorchEnv);
	SetScalar(DustMid, TEXT("CC_Dust"), GlobalDustEnv);
	SetScalar(DustMid, TEXT("CC_Frame"), FxFrame);
	SetScalar(EmberMid, TEXT("CC_Sparks"), GlobalSparksEnv);
	SetScalar(EmberMid, TEXT("CC_Frame"), FxFrame);
	SetScalar(SparkOrangeMid, TEXT("CC_Sparks"), GlobalSparksEnv);
	SetScalar(ChunkMid, TEXT("CC_FxT"), FxT);
	SetScalar(ChunkMid, TEXT("CC_Boom"), GlobalBoomEnv);

	// Advance real form-113 laser SFX timeline.
	if (GetWorld() && GetWorld()->GetGameInstance())
	{
		if (UDragonSfx* Sfx = GetWorld()->GetGameInstance()->GetSubsystem<UDragonSfx>())
		{
			Sfx->Update(TEXT("map/item_laser"), double(Elapsed), true);
		}
	}

	// 1. Turret chassis anticipation & firing recoil offset (cleanly applied via StoryDirector TransientFxOffset).
	if (Director.IsValid())
	{
		float TurretBackCm = 0.f;
		if (Elapsed < FireTime)
		{
			// Subtle coiled tension during charge peak + high-frequency charge hum vibration.
			const float ChargeU = LaserRamp(Elapsed, 0.15f, FireTime);
			TurretBackCm = 8.f * ChargeU + 1.8f * ChargeU * FMath::Sin(Elapsed * 55.f);
		}
		else if (Elapsed < BeamOffEnd)
		{
			// Sharp recoil kick at ignition, settling into sustained fire pushback.
			const float Kick = LaserPulse(Elapsed, FireTime, FireTime + 0.05f, FireTime + 0.28f);
			const float Sustain = BeamEnv;
			TurretBackCm = 20.f * Kick + 9.f * Sustain + 1.4f * Sustain * FMath::Sin(Elapsed * 48.f);
		}
		Director->SetTacticalUnitTransientOffset(ActorSlot, -RayDir * (TurretBackCm * ScaleK));
	}

	// 2. Tactical danger corridor range pads along ray tiles.
	for (const FCorridorPad& Pad : CorridorPads)
	{
		if (!Pad.Actor.IsValid()) continue;
		const bool bVis = (Elapsed >= Pad.OnTime && Elapsed <= Pad.OffTime);
		Pad.Actor->SetActorHiddenInGame(!bVis);
		if (bVis)
		{
			++VisibleCount;
			const float InA = LaserRamp(Elapsed, Pad.OnTime, Pad.OnTime + 0.10f);
			const float OutA = 1.f - LaserRamp(Elapsed, Pad.OffTime - 0.14f, Pad.OffTime);
			const float Pulse = 0.92f + 0.06f * FMath::Sin(Elapsed * 14.f);
			const float S = FMath::Lerp(0.18f, 0.94f * Pulse, InA * OutA);
			Pad.Actor->SetActorLocation(Pad.Location);
			Pad.Actor->SetActorScale3D(FVector(S, S, 1.f));
		}
	}

	// 3. Muzzle charge spheres, converging streaks, focus rings, muzzle ground glow, and muzzle light.
	const float ChargeGrow = LaserRamp(Elapsed, 0.02f, FireTime - 0.04f);
	const float ChargeThrob = 1.f + 0.12f * FMath::Sin(Elapsed * 38.f);
	const float ChargeCollapse = 1.f - LaserRamp(Elapsed, FireTime, FireTime + 0.12f);
	const float ChargeRad = ChargeGrow * ChargeCollapse * ChargeThrob;

	auto UpdateSphereAt = [&](const TWeakObjectPtr<AStaticMeshActor>& Act, const FVector& Loc, const FRotator& Rot, const FVector& Sc, bool bShow)
	{
		if (!Act.IsValid()) return;
		const bool bActuallyVisible = bShow && !Sc.IsNearlyZero(0.002f);
		Act->SetActorHiddenInGame(!bActuallyVisible);
		if (bActuallyVisible)
		{
			++VisibleCount;
			Act->SetActorLocationAndRotation(Loc, Rot);
			Act->SetActorScale3D(Sc);
		}
	};

	const bool bShowCharge = (ChargeEnv > 0.005f && ChargeRad > 0.01f);
	UpdateSphereAt(ChargeActor, MuzzlePos, FRotator::ZeroRotator, FVector(0.54f * ChargeRad * ScaleK), bShowCharge);
	UpdateSphereAt(ChargeCoreActor, MuzzlePos, FRotator::ZeroRotator, FVector(0.28f * ChargeRad * ScaleK), bShowCharge);
	UpdateSphereAt(ChargeHaloActor, MuzzlePos, FRotator::ZeroRotator, FVector(1.55f * ChargeRad * ScaleK), bShowCharge);

	// Converging energy streaks rushing inward to the muzzle during charge-up.
	for (const FChargeStreak& CS : ChargeStreaks)
	{
		const float LocalT = Elapsed - CS.Delay;
		const bool bVis = (ChargeEnv > 0.01f && LocalT >= 0.f && LocalT <= CS.Duration && Elapsed <= FireTime + 0.02f);
		if (!CS.Actor.IsValid()) continue;
		CS.Actor->SetActorHiddenInGame(!bVis);
		if (bVis)
		{
			++VisibleCount;
			const float U = FMath::Clamp(LocalT / FMath::Max(0.01f, CS.Duration), 0.f, 1.f);
			const float EaseIn = U * U;
			const FVector Pos = MuzzlePos + CS.StartOffset * (1.f - EaseIn);
			const FVector ToMuzzle = (MuzzlePos - Pos).GetSafeNormal();
			const float Env = FMath::Sin(PI * U);
			CS.Actor->SetActorLocationAndRotation(Pos, FRotationMatrix::MakeFromX(ToMuzzle.IsNearlyZero() ? RayDir : ToMuzzle).Rotator());
			CS.Actor->SetActorScale3D(FVector(CS.Length * (0.4f + 0.8f * Env), CS.Width * Env, CS.Width * Env));
		}
	}

	// Concentric golden focusing rings pulsing in front of the muzzle during charge & ignition.
	for (const FFocusRing& FR : FocusRings)
	{
		const float LocalT = Elapsed - FR.Delay;
		const bool bVis = (RingEnv > 0.01f && LocalT >= 0.f && Elapsed <= FireTime + 0.24f);
		if (!FR.Actor.IsValid()) continue;
		FR.Actor->SetActorHiddenInGame(!bVis);
		if (bVis)
		{
			++VisibleCount;
			const float U = FMath::Clamp(LocalT / FMath::Max(0.08f, FireTime - FR.Delay), 0.f, 1.f);
			const float Snap = Elapsed > FireTime ? (1.f + 0.65f * LaserRamp(Elapsed, FireTime, FireTime + 0.16f)) : FMath::Lerp(1.35f, 0.65f, LaserSmooth(U));
			const float Fade = 1.f - LaserRamp(Elapsed, FireTime + 0.08f, FireTime + 0.24f);
			const float Fwd = FR.BaseForward + (Elapsed > FireTime ? 95.f * LaserRamp(Elapsed, FireTime, FireTime + 0.22f) : -10.f * U);
			const float S = FR.MaxScale * Snap * Fade;
			FR.Actor->SetActorLocationAndRotation(MuzzlePos + RayDir * Fwd, RingPerpRot);
			FR.Actor->SetActorScale3D(FVector(S, S, 0.035f * ScaleK));
		}
	}

	// Ground glow underneath the firing turret.
	const float MuzzleGroundS = (LaserRamp(Elapsed, 0.06f, 0.45f) * 3.2f + 1.1f * BeamEnv) * (1.f - LaserRamp(Elapsed, BeamOffStart, BeamOffEnd + 0.15f)) * ScaleK;
	UpdateSphereAt(MuzzleGroundGlowActor, ActorGround + FVector(0.f, 0.f, 4.f), FRotator::ZeroRotator, FVector(MuzzleGroundS, MuzzleGroundS, 0.025f), MuzzleGroundS > 0.05f && RingEnv > 0.01f);

	if (MuzzleLight.IsValid())
	{
		const float ChargeLight = 14.f * ChargeGrow * (1.f - LaserRamp(Elapsed, FireTime + 0.05f, FireTime + 0.20f));
		const float FireLight = 24.f * LaserPulse(Elapsed, FireTime - 0.02f, FireTime + 0.03f, FireTime + 0.28f) + 12.f * BeamEnv;
		SetLightChecked(MuzzleLight, FMath::Max(ChargeLight, FireLight));
	}

	// 4. Muzzle ignition flash & expanding white shock rings.
	const float MuzzleFlashS = 0.72f * LaserPulse(Elapsed, FireTime - 0.02f, FireTime + 0.03f, FireTime + 0.25f) * ScaleK;
	UpdateSphereAt(MuzzleFlashActor, MuzzlePos + RayDir * (14.f * ScaleK), FRotator::ZeroRotator, FVector(MuzzleFlashS), MuzzleFlashS > 0.01f);

	for (int32 I = 0; I < MuzzleShockRings.Num(); ++I)
	{
		const float Delay = 0.05f * float(I);
		const float TLoc = Elapsed - (FireTime + Delay);
		const bool bVis = (TLoc >= 0.f && TLoc <= 0.24f);
		const float U = FMath::Clamp(TLoc / 0.24f, 0.f, 1.f);
		const float S = FMath::Lerp(0.22f, 0.92f + 0.22f * float(I), LaserSmooth(U)) * (1.f - LaserRamp(U, 0.60f, 1.f)) * ScaleK;
		const float Fwd = (18.f + 115.f * U) * ScaleK;
		UpdateSphereAt(MuzzleShockRings[I], MuzzlePos + RayDir * Fwd, RingPerpRot, FVector(S, S, 0.035f * ScaleK), bVis);
	}

	// 5. 5-layer Form-113 Solar Plasma Beam extending rapidly across the tactical corridor!
	const float HeadFrac = Elapsed < FireTime ? 0.f : FMath::Clamp((Elapsed - FireTime) / FMath::Max(0.05f, SweepDuration), 0.f, 1.f);
	const float CurLenCm = TotalBeamLenCm * LaserSmooth(HeadFrac);
	const bool bBeamActive = (BeamEnv > 0.005f && CurLenCm > 12.f);

	// Beam radius envelope: snaps wide on ignition, throbs energetically during sustain, pinches into a hot filament on shutoff!
	const float PinchFactor = (Elapsed > BeamOffStart)
		? FMath::Lerp(1.f, 0.08f, LaserRamp(Elapsed, BeamOffStart, BeamOffEnd))
		: (0.92f + 0.14f * FMath::Sin(Elapsed * 42.f));
	const float WidthK = PinchFactor * ScaleK;
	const FVector BeamAxis = (BeamEndPos - MuzzlePos).GetSafeNormal();
	const FVector BeamMidPoint = MuzzlePos + BeamAxis * (CurLenCm * 0.5f);
	const float LenScaleX = CurLenCm / 100.f;

	// Calibrated widths for top-down 55-deg tactical camera (~1850cm distance): bold, luminous, crisp!
	UpdateSphereAt(BeamCoreActor, BeamMidPoint, BeamRot, FVector(LenScaleX, 0.19f * WidthK, 0.19f * WidthK), bBeamActive);
	UpdateSphereAt(BeamBodyActor, BeamMidPoint, BeamRot, FVector(LenScaleX, 0.52f * WidthK, 0.52f * WidthK), bBeamActive);
	UpdateSphereAt(BeamHaloActor, BeamMidPoint, BeamRot, FVector(LenScaleX * 1.02f, 1.38f * WidthK, 1.38f * WidthK), bBeamActive);

	// Segmented counter-rotating helical spirals along the active portion of the beam.
	const int32 SegCount = SpiralASegments.Num();
	for (int32 S = 0; S < SegCount; ++S)
	{
		const float SegStartFrac = float(S) / float(SegCount);
		const float SegEndFrac = float(S + 1) / float(SegCount);
		const float ClampedEnd = FMath::Min(SegEndFrac, LaserSmooth(HeadFrac));
		const float SegLenCm = TotalBeamLenCm * FMath::Max(0.f, ClampedEnd - SegStartFrac);
		const bool bSegVis = bBeamActive && SegLenCm > 18.f;
		const FVector SegMid = MuzzlePos + BeamAxis * (TotalBeamLenCm * (SegStartFrac + ClampedEnd) * 0.5f);
		const float SegScaleX = (SegLenCm / 100.f) * 1.06f; // slight overlap avoids thin seam pinches
		const FRotator RollA = (BeamRot.Quaternion() * FQuat(FVector::ForwardVector, Elapsed * 9.5f + float(S) * 1.7f)).Rotator();
		const FRotator RollB = (BeamRot.Quaternion() * FQuat(FVector::ForwardVector, -Elapsed * 8.2f - float(S) * 1.3f)).Rotator();

		UpdateSphereAt(SpiralASegments[S], SegMid, RollA, FVector(SegScaleX, 0.78f * WidthK, 0.78f * WidthK), bSegVis);
		if (SpiralBSegments.IsValidIndex(S))
		{
			UpdateSphereAt(SpiralBSegments[S], SegMid, RollB, FVector(SegScaleX, 0.94f * WidthK, 0.94f * WidthK), bSegVis);
		}
	}

	// Traveling golden plasma wave rings shooting continuously down the beam.
	for (const FWaveRing& WR : WaveRings)
	{
		if (!WR.Actor.IsValid()) continue;
		const bool bVis = bBeamActive && Elapsed < BeamOffStart + 0.10f;
		WR.Actor->SetActorHiddenInGame(!bVis);
		if (bVis)
		{
			const float TravelT = (Elapsed - FireTime) * WR.SpeedFraction + WR.PhaseOffset;
			const float LoopFrac = FMath::Frac(TravelT);
			const float DistCm = LoopFrac * TotalBeamLenCm;
			if (DistCm > CurLenCm)
			{
				WR.Actor->SetActorHiddenInGame(true);
				continue;
			}
			++VisibleCount;
			const float EdgeFade = FMath::Sin(PI * FMath::Clamp(LoopFrac, 0.f, 1.f));
			const float S = WR.BaseScale * (0.65f + 0.55f * EdgeFade) * PinchFactor;
			WR.Actor->SetActorLocationAndRotation(MuzzlePos + BeamAxis * DistCm, RingPerpRot);
			WR.Actor->SetActorScale3D(FVector(S, S, 0.04f * ScaleK));
		}
	}

	// Warm golden ground illumination discs beneath the beam corridor.
	for (const FRayGroundGlow& RG : RayGroundGlows)
	{
		const bool bReached = (LaserSmooth(HeadFrac) >= RG.DistFraction);
		const float Fade = bReached ? (BeamEnv * 0.95f) : 0.f;
		const float S = RG.BaseScale * FMath::Sqrt(FMath::Max(0.f, Fade));
		UpdateSphereAt(RG.Actor, RG.Location, FRotator::ZeroRotator, FVector(S, S, 0.025f), Fade > 0.02f);
	}

	// Single warm-gold traveling point light riding along the beam so metallic corridors & stairs reflect the plasma without multi-light overdraw.
	if (BeamTravelLight.IsValid())
	{
		const float DistTravel = CurLenCm * (HeadFrac < 0.99f ? 0.90f : (0.50f + 0.16f * FMath::Sin(Elapsed * 11.f)));
		if (AActor* OwnerL = BeamTravelLight->GetOwner())
			OwnerL->SetActorLocation(MuzzlePos + BeamAxis * DistTravel + FVector(0.f, 0.f, 35.f));
		SetLightChecked(BeamTravelLight, bBeamActive ? 22.f * BeamEnv : 0.f);
	}

	// Trigger tactical camera shake right at first impact!
	if (!bShakeTriggered && Elapsed >= FirstImpactTime)
	{
		bShakeTriggered = true;
		if (Director.IsValid())
		{
			Director->TriggerTacticalShake(0.34f, 9.5f);
		}
	}

	// 6. Per-target impact bursts, volumetric explosions, ground scorch, sparks/embers/dust/chunks, and target recoil!
	for (FTargetImpactVisuals& TV : TargetImpacts)
	{
		const float TSince = Elapsed - TV.Spec.ImpactTime;

		// Physical target knockback recoil & shudder when struck!
		if (Director.IsValid())
		{
			if (TSince >= 0.f && TSince < 0.58f && !TV.Spec.bMiss)
			{
				const float Recoil = LaserPulse(TSince, 0.f, 0.07f, 0.52f);
				const float Shudder = (TSince < 0.24f) ? (3.5f * FMath::Sin(TSince * 95.f) * (1.f - TSince / 0.24f)) : 0.f;
				Director->SetTacticalUnitTransientOffset(TV.Spec.Slot, RayDir * (22.f * Recoil * ScaleK) + RaySide * (Shudder * ScaleK));
			}
			else
			{
				Director->SetTacticalUnitTransientOffset(TV.Spec.Slot, FVector::ZeroVector);
			}
		}

		// Trigger unit flash pulse once right at impact!
		if (!TV.bTriggeredPulse && TSince >= 0.f)
		{
			TV.bTriggeredPulse = true;
			if (Director.IsValid() && !TV.Spec.bMiss)
			{
				Director->PulseTacticalUnit(TV.Spec.Slot, FLinearColor(1.f, 0.78f, 0.36f, 1.f));
			}
		}

		// Impact flash + core + 6 crossed star spikes (extended sustain for dramatic readability from top-down camera).
		const float FlashS = 1.75f * LaserPulse(TSince, -0.01f, 0.06f, 0.48f) * ScaleK;
		const float CoreS = 0.82f * LaserPulse(TSince, -0.01f, 0.07f, 0.46f) * ScaleK;
		UpdateSphereAt(TV.FlashActor, TV.ImpactPos, FRotator::ZeroRotator, FVector(FlashS), FlashS > 0.01f);
		UpdateSphereAt(TV.CoreActor, TV.ImpactPos, FRotator::ZeroRotator, FVector(CoreS), CoreS > 0.01f);

		const float StarPulse = LaserPulse(TSince, -0.01f, 0.06f, 0.44f);
		for (int32 S = 0; S < TV.StarActors.Num(); ++S)
		{
			const float Len = (2.25f + 0.55f * float(S % 2)) * StarPulse * ScaleK;
			const float Thick = 0.14f * StarPulse * ScaleK;
			UpdateSphereAt(TV.StarActors[S], TV.ImpactPos, TV.StarBaseRots[S], FVector(Len, Thick, Thick), StarPulse > 0.02f);
		}

		// Dual expanding shockwave rings (horizontal ground wave + vertical impact ring).
		const bool bShockVis = (TSince >= 0.f && TSince <= 0.46f);
		if (bShockVis)
		{
			const float U = FMath::Clamp(TSince / 0.46f, 0.f, 1.f);
			const float Fade = 1.f - LaserRamp(U, 0.55f, 1.f);
			const float SH = FMath::Lerp(0.32f, 2.05f, LaserSmooth(U)) * Fade * ScaleK;
			const float SV = FMath::Lerp(0.24f, 1.35f, LaserSmooth(U)) * Fade * ScaleK;
			UpdateSphereAt(TV.ImpactRingHoriz, TV.Spec.GroundPos + FVector(0.f, 0.f, 10.f), FRotator::ZeroRotator, FVector(SH, SH, 0.04f * ScaleK), true);
			UpdateSphereAt(TV.ImpactRingVert, TV.ImpactPos, RingPerpRot, FVector(SV, SV, 0.04f * ScaleK), true);
		}
		else
		{
			UpdateSphereAt(TV.ImpactRingHoriz, FVector::ZeroVector, FRotator::ZeroRotator, FVector::ZeroVector, false);
			UpdateSphereAt(TV.ImpactRingVert, FVector::ZeroVector, FRotator::ZeroRotator, FVector::ZeroVector, false);
		}

		// Ground scorch crater beneath the struck target.
		const float ScorchGrow = LaserRamp(TSince, 0.f, 0.14f);
		const float ScorchFade = 1.f - LaserRamp(Elapsed, TotalDuration - 0.40f, TotalDuration);
		const float ScorchS = 3.25f * ScorchGrow * ScorchFade * ScaleK;
		UpdateSphereAt(TV.ScorchActor, TV.Spec.GroundPos + FVector(0.f, 0.f, 3.5f), FRotator::ZeroRotator, FVector(ScorchS, ScorchS, 0.015f), TSince >= 0.f && ScorchS > 0.05f);

		// Fiery Volumetric VDB Explosion (81 frames @ 36fps -> lush orange fireball peak 0..0.45s + billowing smoke 0.45..1.85s).
		if (TV.ExplosionVolume.IsValid())
		{
			UHeterogeneousVolumeComponent* Vol = TV.ExplosionVolume.Get();
			const bool bVolVis = (!TV.Spec.bMiss && TSince >= -0.01f && TSince <= 1.85f);
			Vol->SetVisibility(bVolVis, true);
			if (TV.ExplosionVolumeActor.IsValid()) TV.ExplosionVolumeActor->SetActorHiddenInGame(!bVolVis);
			if (bVolVis)
			{
				++VisibleCount;
				const float VFrame = FMath::Clamp(FMath::Max(0.f, TSince) * 36.f, 0.f, 80.f);
				Vol->SetFrame(VFrame);
			}
		}

		// Single color-morphing impact light (white-gold flash -> fiery orange explosion -> culled off).
		if (TV.ImpactLight.IsValid())
		{
			const float FlashI = 34.f * LaserPulse(TSince, -0.01f, 0.04f, 0.28f);
			const float BoomI = 40.f * LaserPulse(TSince, 0.02f, 0.10f, 0.76f) * (0.85f + 0.15f * FMath::Sin(Elapsed * 29.f));
			const float MorphT = LaserRamp(TSince, 0.04f, 0.22f);
			const FLinearColor MorphedCol = FMath::Lerp(FLinearColor(1.f, 0.96f, 0.90f), FLinearColor(1.f, 0.48f, 0.14f), MorphT);
			SetLightChecked(TV.ImpactLight, FMath::Max(FlashI, BoomI), &MorphedCol);
		}

		// Ballistic hot embers & orange sparks.
		for (const FEmberParticle& EP : TV.Embers)
		{
			if (!EP.Actor.IsValid()) continue;
			const float LocalT = TSince - EP.Delay;
			const bool bVis = (!TV.Spec.bMiss && LocalT >= 0.f && LocalT <= EP.Life);
			EP.Actor->SetActorHiddenInGame(!bVis);
			if (bVis)
			{
				++VisibleCount;
				const float U = LocalT / FMath::Max(0.01f, EP.Life);
				FVector Pos = EP.Origin + EP.Velocity * LocalT + FVector(0.f, 0.f, -0.5f * EP.Gravity * LocalT * LocalT);
				FVector Vel = EP.Velocity + FVector(0.f, 0.f, -EP.Gravity * LocalT);
				if (Pos.Z < EP.GroundZ)
				{
					Pos.Z = EP.GroundZ;
					Vel.Z = FMath::Abs(Vel.Z) * 0.25f;
				}
				const float Fade = 1.f - LaserRamp(U, 0.55f, 1.f);
				if (EP.bStreak)
				{
					const FVector DirV = Vel.GetSafeNormal();
					EP.Actor->SetActorLocationAndRotation(Pos, FRotationMatrix::MakeFromX(DirV.IsNearlyZero() ? FVector::UpVector : DirV).Rotator());
					EP.Actor->SetActorScale3D(FVector(EP.Scale * (0.65f + 0.75f * Fade), 0.068f * Fade * ScaleK, 0.068f * Fade * ScaleK));
				}
				else
				{
					EP.Actor->SetActorLocation(Pos);
					EP.Actor->SetActorScale3D(FVector(EP.Scale * Fade));
				}
			}
		}

		// Expanding impact dust puffs.
		for (const FDustPuff& DP : TV.Dusts)
		{
			if (!DP.Actor.IsValid()) continue;
			const float LocalT = TSince - DP.Delay;
			const bool bVis = (!TV.Spec.bMiss && LocalT >= 0.f && LocalT <= DP.Life);
			DP.Actor->SetActorHiddenInGame(!bVis);
			if (bVis)
			{
				++VisibleCount;
				const float U = LocalT / FMath::Max(0.01f, DP.Life);
				const float Grow = LaserSmooth(FMath::Min(1.f, U * 2.2f));
				const float Fade = 1.f - LaserRamp(U, 0.60f, 1.f);
				const FVector Pos = DP.Origin + DP.Drift * LaserSmooth(U);
				const float S = DP.MaxScale * Grow * Fade;
				DP.Actor->SetActorLocation(Pos);
				DP.Actor->SetActorScale3D(FVector(S, S, S * 0.55f));
			}
		}

		// Tumbling debris chunks.
		for (const FDebrisChunk& DC : TV.Chunks)
		{
			if (!DC.Actor.IsValid()) continue;
			const float LocalT = TSince - DC.Delay;
			const bool bVis = (!TV.Spec.bMiss && LocalT >= 0.f && LocalT <= DC.Life);
			DC.Actor->SetActorHiddenInGame(!bVis);
			if (bVis)
			{
				++VisibleCount;
				const float U = LocalT / FMath::Max(0.01f, DC.Life);
				FVector Pos = DC.Origin + DC.Velocity * LocalT + FVector(0.f, 0.f, -490.f * LocalT * LocalT);
				if (Pos.Z < DC.GroundZ) Pos.Z = DC.GroundZ;
				const FRotator Rot(DC.Rot0.Pitch + DC.RotRate.Pitch * LocalT, DC.Rot0.Yaw + DC.RotRate.Yaw * LocalT, DC.Rot0.Roll + DC.RotRate.Roll * LocalT);
				const float Fade = 1.f - LaserRamp(U, 0.72f, 1.f);
				const float S = DC.BaseScale * Fade;
				DC.Actor->SetActorLocationAndRotation(Pos, Rot);
				DC.Actor->SetActorScale3D(FVector(S, S * 0.8f, S * 0.65f));
			}
		}
	}

	// 7. Subtle tactical atmosphere dimming (0.84x) & gentle bloom lift — 100% restored on Cleanup/EndPlay!
	const float DimFrac = LaserRamp(Elapsed, 0.08f, 0.40f) * (1.f - LaserRamp(Elapsed, BeamOffEnd + 0.10f, TotalDuration - 0.12f));
	const float DimMul = FMath::Lerp(1.f, 0.84f, DimFrac);
	for (const FSceneLightBackup& SL : SceneLights)
	{
		if (SL.Component.IsValid())
		{
			SetLightIntensitySafe(SL.Component.Get(), SL.OriginalIntensity * (1.f - (1.f - DimMul) * SL.Weight));
		}
	}

	if (bHasPostBackup && Camera.IsValid() && Camera->GetCineCameraComponent())
	{
		FPostProcessSettings& Post = Camera->GetCineCameraComponent()->PostProcessSettings;
		Post.bOverride_BloomThreshold = true;
		Post.BloomThreshold = 1.8f;
		Post.bOverride_BloomSizeScale = true;
		Post.BloomSizeScale = 3.2f;
		float BloomBoost = 0.05f * ChargeEnv + 0.14f * BeamEnv + 0.16f * LaserPulse(Elapsed, FirstImpactTime - 0.02f, FirstImpactTime + 0.05f, LastImpactTime + 0.35f);
		Post.bOverride_BloomIntensity = true;
		Post.BloomIntensity = FMath::Max(OriginalPost.BloomIntensity, BloomBoost);
	}

	if (VolumeStreaming)
	{
		VolumeStreaming->WarmupReady();
		VolumeStreaming->UpdateVolumeStreaming(double(Dt));
	}

	LastVisibleActors = VisibleCount;
	LastActiveLights = ActiveLightCount;
}

void UDragonLaserMapVfx::Cleanup()
{
	UpdateHeavyVolumeQuality(false);
	if (bCleanedUp && SpawnedActors.IsEmpty() && SceneLights.IsEmpty())
	{
		return;
	}
	bCleanedUp = true;
	bInitialized = false;

	// Restore scene lights.
	for (const FSceneLightBackup& SL : SceneLights)
	{
		if (SL.Component.IsValid())
		{
			SetLightIntensitySafe(SL.Component.Get(), SL.OriginalIntensity);
		}
	}
	SceneLights.Empty();

	// Restore camera post-process settings.
	if (bHasPostBackup && Camera.IsValid() && Camera->GetCineCameraComponent())
	{
		Camera->GetCineCameraComponent()->PostProcessSettings = OriginalPost;
	}
	bHasPostBackup = false;

	// Restore turret facing & clear all transient unit recoil offsets.
	if (Director.IsValid())
	{
		Director->ClearTacticalUnitLaserOverrides();
	}

	// Stop laser audio channel cleanly.
	if (GetWorld() && GetWorld()->GetGameInstance())
	{
		if (UDragonSfx* Sfx = GetWorld()->GetGameInstance()->GetSubsystem<UDragonSfx>())
		{
			Sfx->Stop(TEXT("map/item_laser"));
		}
	}

	// Destroy VolumeStreaming helper cleanly.
	if (VolumeStreaming)
	{
		VolumeStreaming->DestroyComponent();
		VolumeStreaming = nullptr;
	}

	// Destroy every spawned transient VFX actor/light/volume.
	for (const TWeakObjectPtr<AActor>& A : SpawnedActors)
	{
		if (A.IsValid()) A->Destroy();
	}
	SpawnedActors.Empty();
	CorridorPads.Empty();
	ChargeStreaks.Empty();
	FocusRings.Empty();
	MuzzleShockRings.Empty();
	SpiralASegments.Empty();
	SpiralBSegments.Empty();
	WaveRings.Empty();
	RayGroundGlows.Empty();
	TargetImpacts.Empty();
	KeepAssets.Empty();
	LastVisibleActors = 0;
}

void UDragonLaserMapVfx::EndPlay(const EEndPlayReason::Type Reason)
{
	Cleanup();
	Super::EndPlay(Reason);
}

TSharedRef<FJsonObject> UDragonLaserMapVfx::Diagnostics() const
{
	auto O = MakeShared<FJsonObject>();
	O->SetBoolField(TEXT("initialized"), bInitialized);
	O->SetNumberField(TEXT("actor_slot"), ActorSlot);
	O->SetNumberField(TEXT("max_dist_tiles"), MaxDistTiles);
	O->SetNumberField(TEXT("beam_length_cm"), TotalBeamLenCm);
	O->SetNumberField(TEXT("fire_time"), FireTime);
	O->SetNumberField(TEXT("first_impact_time"), FirstImpactTime);
	O->SetNumberField(TEXT("last_impact_time"), LastImpactTime);
	O->SetNumberField(TEXT("beam_off_start"), BeamOffStart);
	O->SetNumberField(TEXT("total_duration"), TotalDuration);
	O->SetNumberField(TEXT("elapsed"), LastElapsed);
	O->SetNumberField(TEXT("spawned_actors"), SpawnedActors.Num());
	O->SetNumberField(TEXT("visible_actors"), LastVisibleActors);
	O->SetNumberField(TEXT("active_lights"), LastActiveLights);
	O->SetBoolField(TEXT("vdb_downsample_4k"), OriginalVolumeDownsample >= 0);
	O->SetNumberField(TEXT("target_impacts"), TargetImpacts.Num());
	O->SetNumberField(TEXT("spiral_segments"), SpiralASegments.Num());
	O->SetBoolField(TEXT("vdb_enabled"), VolumeStreaming != nullptr);
	bool bAnyBlocking = false;
	for (const FTargetImpactVisuals& TV : TargetImpacts)
	{
		if (TV.ExplosionVolume.IsValid() && TV.ExplosionVolume->bIssueBlockingRequests)
		{
			bAnyBlocking = true;
			break;
		}
	}
	O->SetBoolField(TEXT("vdb_blocking_requests"), bAnyBlocking);
	return O;
}
