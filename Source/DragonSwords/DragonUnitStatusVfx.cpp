#include "DragonUnitStatusVfx.h"

#include "DragonNiagaraBinding.h"
#include "DragonResidencySubsystem.h"
#include "DragonSurfaceSampling.h"
#include "Animation/AnimSingleNodeInstance.h"
#include "Components/SceneComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Engine/GameInstance.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/World.h"
#include "Materials/MaterialInterface.h"
#include "MaterialShared.h"
#include "NiagaraActor.h"
#include "NiagaraComponent.h"
#include "NiagaraEmitter.h"
#include "NiagaraEmitterHandle.h"
#include "NiagaraRendererProperties.h"
#include "NiagaraSystem.h"
#include "Rendering/SkeletalMeshRenderData.h"
#include "ShaderCompilerCore.h"

namespace
{
const FName ScopeMapParalyze(TEXT("StatusVfx_Map_Paralyze"));
const FName ScopeMapForbid(TEXT("StatusVfx_Map_Forbid"));
const FName ScopeBattleParalyze(TEXT("StatusVfx_Battle_Paralyze"));
const FName ScopeBattleForbid(TEXT("StatusVfx_Battle_Forbid"));

struct FJerkKeyframe
{
    double Frame;
    double Value;
};

double SampleCurveLinear(TConstArrayView<FJerkKeyframe> Keys, double Frame)
{
    if (Keys.IsEmpty()) return 0.0;
    if (Frame <= Keys[0].Frame) return Keys[0].Value;
    for (int32 I = 1; I < Keys.Num(); ++I)
    {
        if (Frame <= Keys[I].Frame)
        {
            const double Span = FMath::Max(1e-6, Keys[I].Frame - Keys[I - 1].Frame);
            return FMath::Lerp(Keys[I - 1].Value, Keys[I].Value, (Frame - Keys[I - 1].Frame) / Span);
        }
    }
    return Keys.Last().Value;
}

bool HasCpuPositionBuffer(const USkeletalMeshComponent* Mesh)
{
    return Mesh && UDragonSurfaceSampling::HasNativeSurfaceSampling(Mesh->GetSkeletalMeshAsset());
}

double ComputeSkeletalWorldSize(const USkeletalMeshComponent* Mesh, double GroundZ)
{
    if (!Mesh) return 0.0;
    FBox Bounds(ForceInit);
    int32 Count = 0;
    for (int32 I = 0; I < Mesh->GetNumBones(); ++I)
    {
        const FVector P = Mesh->GetBoneLocation(Mesh->GetBoneName(I));
        if (!P.ContainsNaN())
        {
            Bounds += P;
            ++Count;
        }
    }
    if (!Count)
    {
        if (const USkeletalMesh* Asset = Mesh->GetSkeletalMeshAsset())
        {
            const FBoxSphereBounds B = Asset->GetBounds();
            const FVector Scale = Mesh->GetComponentScale().GetAbs();
            return FMath::Max(40.0, 2.0 * FMath::Max3(B.BoxExtent.X * Scale.X, B.BoxExtent.Y * Scale.Y, B.BoxExtent.Z * Scale.Z));
        }
        return 40.0;
    }
    const FVector Extent = Bounds.GetSize();
    return FMath::Max(40.0, FMath::Max(Bounds.Max.Z - GroundZ, FMath::Max(Extent.X, Extent.Y)));
}

USkeletalMeshComponent* FindPrimarySkeletalMesh(AActor* Actor)
{
    if (!Actor) return nullptr;
    TInlineComponentArray<USkeletalMeshComponent*> Meshes(Actor);
    for (USkeletalMeshComponent* Comp : Meshes)
    {
        if (Comp && !Comp->LeaderPoseComponent.IsValid() && Comp->GetSkeletalMeshAsset()) return Comp;
    }
    return nullptr;
}

bool IsHeadBoneName(const FString& LowerName)
{
    return LowerName == TEXT("head") ||
        LowerName == TEXT("head_x") ||
        LowerName == TEXT("head.x") ||
        LowerName == TEXT("c_head.x") ||
        LowerName == TEXT("c_head_x") ||
        LowerName == TEXT("bip001 head");
}
} // namespace

FDragonUnitStatusFlags DragonExtractUnitStatus(const TSharedPtr<FJsonObject>& UnitJson)
{
    FDragonUnitStatusFlags Flags;
    if (!UnitJson.IsValid()) return Flags;

    bool bAliveField = true;
    if (UnitJson->TryGetBoolField(TEXT("alive"), bAliveField) && !bAliveField)
    {
        Flags.bAlive = false;
    }
    else
    {
        bool bDeadField = false;
        if (UnitJson->TryGetBoolField(TEXT("dead"), bDeadField) && bDeadField)
        {
            Flags.bAlive = false;
        }
        else
        {
            double Hp = 1.0;
            if (UnitJson->TryGetNumberField(TEXT("hp"), Hp))
            {
                Flags.bAlive = Hp > 0.0;
            }
            else
            {
                Flags.bAlive = bAliveField;
            }
        }
    }

    const TArray<TSharedPtr<FJsonValue>>* StatusArr = nullptr;
    if (UnitJson->TryGetArrayField(TEXT("status"), StatusArr) && StatusArr)
    {
        if (StatusArr->IsValidIndex(3)) Flags.PoisonTurns = FMath::Max(0, int32((*StatusArr)[3]->AsNumber()));
        if (StatusArr->IsValidIndex(4)) Flags.ParalyzeTurns = FMath::Max(0, int32((*StatusArr)[4]->AsNumber()));
        if (StatusArr->IsValidIndex(5)) Flags.ForbidTurns = FMath::Max(0, int32((*StatusArr)[5]->AsNumber()));
    }

    if (Flags.bAlive)
    {
        Flags.bPoisoned = Flags.PoisonTurns > 0;
        Flags.bParalyzed = Flags.ParalyzeTurns > 0;
        Flags.bForbid = Flags.ForbidTurns > 0;
    }
    return Flags;
}

double DragonParalysisArcBucket(double NormalizedRatio)
{
    static constexpr double Buckets[] = {0.5, 0.75, 1.0, 1.5, 2.0, 3.0};
    double Best = Buckets[0];
    for (double Candidate : Buckets)
    {
        if (FMath::Abs(Candidate - NormalizedRatio) < FMath::Abs(Best - NormalizedRatio))
        {
            Best = Candidate;
        }
    }
    return Best;
}

double DragonParalysisArcScale(double UnitSizeCm, bool bMap)
{
    const double ClampedSize = FMath::Max(40.0, UnitSizeCm);
    const double Bucketed = DragonParalysisArcBucket(ClampedSize / 185.0);
    return bMap ? FMath::Max(1.0, Bucketed) : Bucketed;
}

FRotator DragonParalysisMicroJerkRotator(double ElapsedSeconds, int32 Slot, bool bMap)
{
    // Authored late-segment micro-jerk curves from accepted SEQ_GS27 / SEQ_GSM2_27
    // (spell-27.json hostile_status.body_curves). Deterministic phase offset per
    // slot prevents synchronized robotic twitching while consuming zero rule RNG.
    static constexpr FJerkKeyframe BattleRotX[] = {
        {98.0, 0.0}, {102.0, 0.0}, {103.0, 0.7336607575416565}, {105.0, 0.0},
        {110.0, 0.0}, {111.0, 0.7638725638389587}, {113.0, 0.0},
        {122.0, 0.0}, {123.0, -0.7671249508857727}, {125.0, 0.0},
        {135.0, 0.0}, {136.0, -0.5671626925468445}, {138.0, 0.0},
        {144.0, 0.0}, {145.0, 0.40484142303466797}, {147.0, 0.0},
        {152.0, 0.0}, {153.0, 0.6449775695800781}, {155.0, 0.0}, {163.0, 0.0}
    };
    static constexpr FJerkKeyframe BattleRotY[] = {
        {98.0, 0.0}, {102.0, 0.0}, {103.0, -0.4401964247226715}, {105.0, 0.0},
        {110.0, 0.0}, {111.0, -0.45832353830337524}, {113.0, 0.0},
        {122.0, 0.0}, {123.0, 0.46027496457099915}, {125.0, 0.0},
        {135.0, 0.0}, {136.0, 0.3402976095676422}, {138.0, 0.0},
        {144.0, 0.0}, {145.0, 0.24290485680103302}, {147.0, 0.0},
        {152.0, 0.0}, {153.0, -0.38698655366897583}, {155.0, 0.0}, {163.0, 0.0}
    };
    static constexpr FJerkKeyframe MapRotX[] = {
        {84.0, 0.0}, {85.0, 0.0},
        {90.0, 0.0}, {91.0, 0.7638725638389587}, {93.0, 0.0},
        {102.0, 0.0}, {103.0, -0.7671249508857727}, {105.0, 0.0},
        {115.0, 0.0}, {116.0, -0.5671626925468445}, {118.0, 0.0},
        {124.0, 0.0}, {125.0, 0.40484142303466797}, {127.0, 0.0},
        {132.0, 0.0}, {133.0, 0.6449775695800781}, {135.0, 0.0},
        {144.0, 0.0}, {145.0, -0.725806713104248}, {147.0, 0.0}, {155.0, 0.0}
    };
    static constexpr FJerkKeyframe MapRotY[] = {
        {84.0, 0.0}, {85.0, 0.0},
        {90.0, 0.0}, {91.0, -0.45832353830337524}, {93.0, 0.0},
        {102.0, 0.0}, {103.0, 0.46027496457099915}, {105.0, 0.0},
        {115.0, 0.0}, {116.0, 0.3402976095676422}, {118.0, 0.0},
        {124.0, 0.0}, {125.0, 0.24290485680103302}, {127.0, 0.0},
        {132.0, 0.0}, {133.0, -0.38698655366897583}, {135.0, 0.0},
        {144.0, 0.0}, {145.0, -0.43548402190208435}, {147.0, 0.0}, {155.0, 0.0}
    };

    const double PhaseFrames = double(FMath::Abs(Slot) % 11) * 6.5;
    const double RawFrames = FMath::Max(0.0, ElapsedSeconds) * 24.0 + PhaseFrames;
    if (bMap)
    {
        const double LoopFrame = 84.0 + FMath::Fmod(RawFrames, 155.0 - 84.0);
        return FRotator(SampleCurveLinear(MapRotY, LoopFrame), 0.0, SampleCurveLinear(MapRotX, LoopFrame));
    }
    const double LoopFrame = 98.0 + FMath::Fmod(RawFrames, 163.0 - 98.0);
    return FRotator(SampleCurveLinear(BattleRotY, LoopFrame), 0.0, SampleCurveLinear(BattleRotX, LoopFrame));
}

bool DragonComputeForbidMetrics(USkeletalMeshComponent* Mesh, bool bMap, FDragonForbidHeadMetrics& OutMetrics)
{
    if (!Mesh || !Mesh->GetSkeletalMeshAsset() || !Mesh->GetOwner()) return false;

    const FVector GroundLocation = Mesh->GetOwner()->GetActorLocation();
    const double GroundZ = GroundLocation.Z;
    FVector Top(0.0, 0.0, -DBL_MAX);
    FVector HeadBonePos = Top;
    FName FoundHeadBone = NAME_None;
    int32 ValidBones = 0;

    for (int32 I = 0; I < Mesh->GetNumBones(); ++I)
    {
        const FName BoneName = Mesh->GetBoneName(I);
        const FVector Pos = Mesh->GetBoneLocation(BoneName);
        if (Pos.ContainsNaN()) continue;
        ++ValidBones;
        if (Pos.Z > Top.Z) Top = Pos;
        if (IsHeadBoneName(BoneName.ToString().ToLower()))
        {
            HeadBonePos = Pos;
            FoundHeadBone = BoneName;
        }
    }
    if (!ValidBones) return false;
    if (FoundHeadBone.IsNone())
    {
        HeadBonePos = Top;
    }

    OutMetrics.HeadBone = FoundHeadBone;
    double Height = FMath::Max(60.0, Top.Z - GroundZ);
    FVector HeadCenter = HeadBonePos;

    if (bMap)
    {
        const FBoxSphereBounds Bounds = Mesh->GetSkeletalMeshAsset()->GetBounds();
        const double MeshTop = Mesh->GetComponentTransform().TransformPosition(
            Bounds.Origin + FVector(0.0, 0.0, Bounds.BoxExtent.Z)).Z;
        const double HeadHeight = FMath::Max(30.0, HeadBonePos.Z - GroundZ);
        OutMetrics.HeadAbove = FMath::Clamp(MeshTop - HeadBonePos.Z, 0.12 * HeadHeight, 0.85 * HeadHeight);
        HeadCenter = HeadBonePos + FVector(0.0, 0.0, 0.5 * OutMetrics.HeadAbove);
        Height = HeadBonePos.Z + OutMetrics.HeadAbove - GroundZ;
        OutMetrics.Height = Height;
        OutMetrics.WrapRadius = FMath::Max(28.0, FMath::Max(0.22 * Height, 0.85 * OutMetrics.HeadAbove));
        OutMetrics.OrbitRadius = 0.92 * OutMetrics.WrapRadius;
    }
    else
    {
        OutMetrics.Height = Height;
        OutMetrics.HeadAbove = 0.08 * Height;
        HeadCenter = HeadBonePos + FVector(0.0, 0.0, OutMetrics.HeadAbove);
        OutMetrics.WrapRadius = FMath::Max(28.0, 0.22 * Height);
        OutMetrics.OrbitRadius = 0.82 * OutMetrics.WrapRadius;
    }

    OutMetrics.HeadOffsetFromActor = HeadCenter - GroundLocation;
    OutMetrics.HeadWrapZOffset = -0.10 * Height;
    OutMetrics.HeadWrapScale = OutMetrics.WrapRadius / 68.0;
    OutMetrics.BattleTrailWidth = float(42.0 * FMath::Max(0.5, Height / 185.0));
    return true;
}

FVector DragonEvaluateForbidBandPosition(
    const FVector& LiveHeadCenter,
    const FVector& GroundLocation,
    const FVector& CameraLocation,
    const FDragonForbidHeadMetrics& Metrics,
    int32 BandIndex,
    double ElapsedSeconds,
    bool bMap)
{
    const int32 ClampedIndex = FMath::Clamp(BandIndex, 0, 2);
    static constexpr double TiltsDeg[3] = {38.0, -38.0, 6.0};
    const double Tilt = FMath::DegreesToRadians(TiltsDeg[ClampedIndex]);
    const FVector Up = FVector::UpVector;
    FVector DC = (CameraLocation - GroundLocation).GetSafeNormal2D();
    if (DC.IsNearlyZero()) DC = FVector(1.0, 0.0, 0.0);

    const double Omega = 2.0 * PI * 1.4;
    if (bMap)
    {
        // Elevated 30-degree camera-facing winding basis from accepted SEQ_GSM2_22:
        // Band0/Band1 (+38/-38 deg) cross into an X-seal across the Q-chibi face,
        // Band2 (+6 deg) winds horizontally across the eyes at 1.4 turns/sec.
        FVector Right = FVector::CrossProduct(Up, DC).GetSafeNormal();
        if (Right.IsNearlyZero()) Right = FVector(0.0, 1.0, 0.0);
        const FVector E1 = (DC * FMath::Cos(PI / 6.0) + Up * 0.5).GetSafeNormal();
        const FVector Up2 = FVector::CrossProduct(E1, Right).GetSafeNormal();
        const FVector E2 = (Right * FMath::Cos(Tilt) + Up2 * FMath::Sin(Tilt)).GetSafeNormal();
        const double Phase0 = (2.0 * PI * double(ClampedIndex)) / 3.0 + FMath::DegreesToRadians(25.0);
        const double Theta = Phase0 + Omega * ElapsedSeconds;
        return LiveHeadCenter + E1 * (Metrics.OrbitRadius * FMath::Cos(Theta)) + E2 * (Metrics.OrbitRadius * FMath::Sin(Theta));
    }

    const double A0 = FMath::Atan2(DC.Y, DC.X) + PI / 3.0 + (2.0 * PI * double(ClampedIndex)) / 3.0;
    const double AE = A0 + 2.0 * PI * 0.75;
    const FVector E1(FMath::Cos(AE), FMath::Sin(AE), 0.0);
    const FVector Ortho(FMath::Cos(AE + PI * 0.5), FMath::Sin(AE + PI * 0.5), 0.0);
    const FVector E2 = (Ortho * FMath::Cos(Tilt) + Up * FMath::Sin(Tilt)).GetSafeNormal();
    const double Theta = Omega * ElapsedSeconds;
    return LiveHeadCenter + E1 * (Metrics.OrbitRadius * FMath::Cos(Theta)) + E2 * (Metrics.OrbitRadius * FMath::Sin(Theta));
}

UDragonUnitStatusVfxComponent::UDragonUnitStatusVfxComponent()
{
    PrimaryComponentTick.bCanEverTick = false;
}

const TCHAR* UDragonUnitStatusVfxComponent::MapParalyzeArcAssetPath()
{
    return TEXT("/Game/Shared/NiagaraSystem/b81e034cbb70/NS_Lightnings_Skeletal_01_NoLight_U9873.NS_Lightnings_Skeletal_01_NoLight_U9873");
}

const TCHAR* UDragonUnitStatusVfxComponent::BattleParalyzeArcAssetPath()
{
    return TEXT("/Game/Shared/NiagaraSystem/5335b7cafd5a/NS_Lightnings_Skeletal_01_NoLight_U4806.NS_Lightnings_Skeletal_01_NoLight_U4806");
}

const TCHAR* UDragonUnitStatusVfxComponent::MapForbidBandAssetPath()
{
    return TEXT("/Game/Shared/NiagaraSystem/f03521527b47/NS_Trail_Soul_Move_NoLight_Off6717_U1471_NoLight.NS_Trail_Soul_Move_NoLight_Off6717_U1471_NoLight");
}

const TCHAR* UDragonUnitStatusVfxComponent::BattleForbidHeadWrapAssetPath()
{
    return TEXT("/Game/Shared/NiagaraSystem/435f29acc707/NS_Soul_Ring_NoLight_U7686.NS_Soul_Ring_NoLight_U7686");
}

const TCHAR* UDragonUnitStatusVfxComponent::BattleForbidBandAssetPath()
{
    return TEXT("/Game/Shared/NiagaraSystem/dea05167ff99/NS_Trail_Soul_Move_NoLight_Off5433_U2374_NoLight.NS_Trail_Soul_Move_NoLight_Off5433_U2374_NoLight");
}

void UDragonUnitStatusVfxComponent::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
    ClearAll();
    Super::EndPlay(EndPlayReason);
}

void UDragonUnitStatusVfxComponent::UpdateResidencyScopes(
    bool bNeedMapParalyze,
    bool bNeedMapForbid,
    bool bNeedBattleParalyze,
    bool bNeedBattleForbid)
{
    UWorld* World = GetWorld();
    UGameInstance* GI = World ? World->GetGameInstance() : nullptr;
    UDragonResidencySubsystem* Residency = GI ? GI->GetSubsystem<UDragonResidencySubsystem>() : nullptr;
    if (!Residency)
    {
        bMapParalyzeLease = bNeedMapParalyze;
        bMapForbidLease = bNeedMapForbid;
        bBattleParalyzeLease = bNeedBattleParalyze;
        bBattleForbidLease = bNeedBattleForbid;
        return;
    }

    auto SyncScope = [&](bool bNeed, bool& bLeased, FName Scope, const TArray<FSoftObjectPath>& Assets)
    {
        if (bNeed && !bLeased)
        {
            Residency->Request(Scope, Assets, EDragonResidencyTier::Transient);
            bLeased = true;
        }
        else if (!bNeed && bLeased)
        {
            Residency->Release(Scope);
            bLeased = false;
        }
    };

    SyncScope(bNeedMapParalyze, bMapParalyzeLease, ScopeMapParalyze, {FSoftObjectPath(MapParalyzeArcAssetPath())});
    SyncScope(bNeedMapForbid, bMapForbidLease, ScopeMapForbid, {FSoftObjectPath(MapForbidBandAssetPath())});
    SyncScope(bNeedBattleParalyze, bBattleParalyzeLease, ScopeBattleParalyze, {FSoftObjectPath(BattleParalyzeArcAssetPath())});
    SyncScope(bNeedBattleForbid, bBattleForbidLease, ScopeBattleForbid, {
        FSoftObjectPath(BattleForbidHeadWrapAssetPath()),
        FSoftObjectPath(BattleForbidBandAssetPath())
    });
}

void UDragonUnitStatusVfxComponent::RestoreActorTilt(FSlotState& State)
{
    if (State.bOwnsActorTilt)
    {
        if (AActor* UnitActor = State.UnitActor.Get())
        {
            const FRotator CurRot = UnitActor->GetActorRotation();
            const double CleanYaw = (FMath::IsNearlyZero(CurRot.Pitch, 1e-4) && FMath::IsNearlyZero(CurRot.Roll, 1e-4))
                ? CurRot.Yaw
                : State.CleanYaw;
            UnitActor->SetActorRotation(FRotator(0.0, CleanYaw, 0.0));
        }
        State.bOwnsActorTilt = false;
    }
}

void UDragonUnitStatusVfxComponent::DestroyParalyzeActors(FSlotState& State, bool bRestorePause)
{
    for (TWeakObjectPtr<ANiagaraActor>& WeakActor : State.ParalyzeArcActors)
    {
        if (ANiagaraActor* Actor = WeakActor.Get())
        {
            if (UNiagaraComponent* FX = Actor->GetNiagaraComponent())
            {
                FX->DeactivateImmediate();
                FX->SetRenderingEnabled(false);
            }
            Actor->Destroy();
        }
    }
    State.ParalyzeArcActors.Reset();
    State.bParalyzePrewarmed = false;
    State.bParalyzed = false;

    if (bRestorePause)
    {
        RestoreActorTilt(State);
        if (State.bOwnsMeshPause)
        {
            if (USkeletalMeshComponent* Mesh = State.PrimaryMesh.Get())
            {
                Mesh->bPauseAnims = false;
            }
            State.bOwnsMeshPause = false;
        }
    }
}

void UDragonUnitStatusVfxComponent::DestroyForbidActors(FSlotState& State)
{
    if (ANiagaraActor* Wrap = State.ForbidHeadWrapActor.Get())
    {
        if (UNiagaraComponent* FX = Wrap->GetNiagaraComponent())
        {
            FX->DeactivateImmediate();
            FX->SetRenderingEnabled(false);
        }
        Wrap->Destroy();
    }
    State.ForbidHeadWrapActor.Reset();

    for (int32 I = 0; I < 3; ++I)
    {
        if (ANiagaraActor* Band = State.ForbidBandActors[I].Get())
        {
            if (UNiagaraComponent* FX = Band->GetNiagaraComponent())
            {
                FX->DeactivateImmediate();
                FX->SetRenderingEnabled(false);
            }
            Band->Destroy();
        }
        State.ForbidBandActors[I].Reset();
    }
    State.bForbidPrewarmed = false;
    State.bHasLastHeadCenter = false;
    State.bForbid = false;
}

void UDragonUnitStatusVfxComponent::SuspendTacticalSlots(
    const TSet<int32>& PauseSuspendSlots,
    const TSet<int32>& HideParalyzeSlots,
    const TSet<int32>& HideForbidSlots)
{
    for (int32 Slot : PauseSuspendSlots)
    {
        if (FSlotState* State = Slots.Find(Slot))
        {
            RestoreActorTilt(*State);
            if (State->bOwnsMeshPause)
            {
                if (USkeletalMeshComponent* Mesh = State->PrimaryMesh.Get())
                {
                    Mesh->bPauseAnims = false;
                }
                State->bOwnsMeshPause = false;
            }
        }
    }
    for (int32 Slot : HideParalyzeSlots)
    {
        if (FSlotState* State = Slots.Find(Slot))
        {
            for (TWeakObjectPtr<ANiagaraActor>& WeakArc : State->ParalyzeArcActors)
            {
                if (ANiagaraActor* Arc = WeakArc.Get())
                {
                    Arc->SetActorHiddenInGame(true);
                    if (UNiagaraComponent* FX = Arc->GetNiagaraComponent()) FX->SetRenderingEnabled(false);
                }
            }
        }
    }
    for (int32 Slot : HideForbidSlots)
    {
        if (FSlotState* State = Slots.Find(Slot))
        {
            for (int32 I = 0; I < 3; ++I)
            {
                if (ANiagaraActor* Band = State->ForbidBandActors[I].Get())
                {
                    Band->SetActorHiddenInGame(true);
                    if (UNiagaraComponent* FX = Band->GetNiagaraComponent()) FX->SetRenderingEnabled(false);
                }
            }
        }
    }
}

void UDragonUnitStatusVfxComponent::ClearSlot(int32 Slot)
{
    if (FSlotState* State = Slots.Find(Slot))
    {
        DestroyParalyzeActors(*State, true);
        DestroyForbidActors(*State);
        Slots.Remove(Slot);
    }
    bool bMapP = false, bMapF = false, bBatP = false, bBatF = false;
    for (const auto& Pair : Slots)
    {
        if (Pair.Value.bMapMode)
        {
            bMapP |= Pair.Value.bParalyzed;
            bMapF |= Pair.Value.bForbid;
        }
        else
        {
            bBatP |= Pair.Value.bParalyzed;
            bBatF |= Pair.Value.bForbid;
        }
    }
    UpdateResidencyScopes(bMapP, bMapF, bBatP, bBatF);
}

void UDragonUnitStatusVfxComponent::ClearAll()
{
    for (auto& Pair : Slots)
    {
        DestroyParalyzeActors(Pair.Value, true);
        DestroyForbidActors(Pair.Value);
    }
    Slots.Empty();
    UpdateResidencyScopes(false, false, false, false);
#if WITH_EDITOR
    RequestedShaders.Empty();
#endif
}

bool UDragonUnitStatusVfxComponent::EnsureParalyzeActors(FSlotState& State, bool bMap)
{
    bool bAllAlive = !State.ParalyzeArcActors.IsEmpty();
    for (const TWeakObjectPtr<ANiagaraActor>& WeakArc : State.ParalyzeArcActors)
    {
        if (!WeakArc.IsValid())
        {
            bAllAlive = false;
            break;
        }
    }
    if (bAllAlive) return true;

    DestroyParalyzeActors(State, false);

    UWorld* World = GetWorld();
    AActor* UnitActor = State.UnitActor.Get();
    USkeletalMeshComponent* Primary = State.PrimaryMesh.Get();
    if (!World || !UnitActor || !Primary || !Primary->GetSkeletalMeshAsset()) return false;

    const FString ArcPathStr = bMap ? MapParalyzeArcAssetPath() : BattleParalyzeArcAssetPath();
    UNiagaraSystem* ArcSystem = DragonResolveOrLoad<UNiagaraSystem>(World->GetGameInstance(), ArcPathStr);
    if (!ArcSystem)
    {
        LastError = FString::Printf(TEXT("麻痺常駐電弧資產未載入：%s"), *ArcPathStr);
        return false;
    }

    const double GroundZ = UnitActor->GetActorLocation().Z;
    double TotalUnitSize = ComputeSkeletalWorldSize(Primary, GroundZ);
    TInlineComponentArray<USkeletalMeshComponent*> AllMeshes(UnitActor);
    for (const USkeletalMeshComponent* Comp : AllMeshes)
    {
        if (Comp && Comp != Primary && !Comp->LeaderPoseComponent.IsValid() && Comp->GetSkeletalMeshAsset())
        {
            TotalUnitSize = FMath::Max(TotalUnitSize, ComputeSkeletalWorldSize(Comp, GroundZ));
        }
    }

    TArray<USkeletalMeshComponent*> TargetMeshes;
    TArray<double> TargetSizes;
    double TotalSizeSq = 0.0;
    for (USkeletalMeshComponent* Comp : AllMeshes)
    {
        if (!Comp || Comp->LeaderPoseComponent.IsValid() || !Comp->GetSkeletalMeshAsset() || !HasCpuPositionBuffer(Comp)) continue;
        const double CompSize = ComputeSkeletalWorldSize(Comp, GroundZ);
        if (Comp == Primary || CompSize >= 0.30 * TotalUnitSize)
        {
            TargetMeshes.Add(Comp);
            TargetSizes.Add(CompSize);
            TotalSizeSq += CompSize * CompSize;
        }
    }
    if (TargetMeshes.IsEmpty())
    {
        LastError = FString::Printf(TEXT("麻痺常駐電弧缺少可CPU取樣骨骼：%s"), *GetPathNameSafe(Primary->GetSkeletalMeshAsset()));
        return false;
    }
    if (TotalSizeSq <= 0.0) TotalSizeSq = 1.0;

    auto BucketShare = [](double RawShare) -> float
    {
        static constexpr double Opts[] = {0.25, 0.5, 0.75, 1.0};
        double Best = Opts[0];
        for (double Opt : Opts)
        {
            if (FMath::Abs(Opt - RawShare) < FMath::Abs(Best - RawShare)) Best = Opt;
        }
        return float(Best);
    };

    State.ParalyzeArcScale = DragonParalysisArcScale(TotalUnitSize, bMap);
    const double BaseSpawnRate = 1.4 * FMath::Pow(State.ParalyzeArcScale, 1.5);

    FActorSpawnParameters SpawnParams;
    SpawnParams.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
    SpawnParams.ObjectFlags |= RF_Transient;

    for (int32 MeshIdx = 0; MeshIdx < TargetMeshes.Num(); ++MeshIdx)
    {
        USkeletalMeshComponent* TargetMesh = TargetMeshes[MeshIdx];
        const double CompSize = TargetSizes[MeshIdx];
        const float Share = BucketShare((CompSize * CompSize) / TotalSizeSq);
        const float SpawnRate = float(BaseSpawnRate) * Share;
        ANiagaraActor* ArcActor = World->SpawnActor<ANiagaraActor>(FVector::ZeroVector, FRotator::ZeroRotator, SpawnParams);
        if (!ArcActor) continue;
        ArcActor->SetDestroyOnSystemFinish(false);
        ArcActor->GetRootComponent()->SetMobility(EComponentMobility::Movable);
        ArcActor->AttachToComponent(TargetMesh, FAttachmentTransformRules::KeepRelativeTransform);
        ArcActor->GetRootComponent()->SetRelativeTransform(FTransform::Identity);

        UNiagaraComponent* FX = ArcActor->GetNiagaraComponent();
        FX->SetMobility(EComponentMobility::Movable);
        FX->bAutoActivate = false;
        FX->SetAsset(ArcSystem);

        FString BindError;
        if (!DragonBindSkeletalSurface(FX, TargetMesh, BindError))
        {
            LastError = BindError;
            ArcActor->Destroy();
            DestroyParalyzeActors(State, false);
            return false;
        }

        FX->SetVariableLinearColor(FName(TEXT("User.Color")), FLinearColor(1.0f, 0.78f, 0.2f, 1.0f));
        FX->SetVariableFloat(FName(TEXT("User.Brightness")), 2.5f);
        FX->SetVariableFloat(FName(TEXT("User.Scale")), float(State.ParalyzeArcScale));
        FX->SetVariableFloat(FName(TEXT("User.SpawnRate")), SpawnRate);
        FX->SetForceSolo(true);
        FX->SetAllowScalability(false);
        FX->SetAgeUpdateMode(ENiagaraAgeUpdateMode::TickDeltaTime);
        FX->SetComponentTickEnabled(false);
        FX->DeactivateImmediate();
        FX->SetRenderingEnabled(false);
        FX->PrecachePSOs();
        State.ParalyzeArcActors.Add(ArcActor);
    }

    State.bParalyzed = !State.ParalyzeArcActors.IsEmpty();
    State.bParalyzePrewarmed = false;
    return State.bParalyzed;
}

bool UDragonUnitStatusVfxComponent::EnsureForbidActors(FSlotState& State, bool bMap, const FVector& CameraLocation)
{
    bool bValid = true;
    if (!bMap && !State.ForbidHeadWrapActor.IsValid()) bValid = false;
    for (int32 I = 0; I < 3; ++I)
    {
        if (!State.ForbidBandActors[I].IsValid()) bValid = false;
    }
    if (bValid) return true;

    DestroyForbidActors(State);

    UWorld* World = GetWorld();
    AActor* UnitActor = State.UnitActor.Get();
    USkeletalMeshComponent* Primary = State.PrimaryMesh.Get();
    if (!World || !UnitActor || !Primary || !Primary->GetSkeletalMeshAsset()) return false;

    if (!DragonComputeForbidMetrics(Primary, bMap, State.ForbidMetrics))
    {
        LastError = FString::Printf(TEXT("沉默封咒無法計算頭部包圍盒：%s"), *GetPathNameSafe(Primary->GetSkeletalMeshAsset()));
        return false;
    }

    const FString BandPathStr = bMap ? MapForbidBandAssetPath() : BattleForbidBandAssetPath();
    UNiagaraSystem* BandSystem = DragonResolveOrLoad<UNiagaraSystem>(World->GetGameInstance(), BandPathStr);
    if (!BandSystem)
    {
        LastError = FString::Printf(TEXT("沉默封咒靈魂綁帶資產未載入：%s"), *BandPathStr);
        return false;
    }

    UNiagaraSystem* WrapSystem = nullptr;
    if (!bMap)
    {
        const FString WrapPathStr = BattleForbidHeadWrapAssetPath();
        WrapSystem = DragonResolveOrLoad<UNiagaraSystem>(World->GetGameInstance(), WrapPathStr);
        if (!WrapSystem)
        {
            LastError = FString::Printf(TEXT("沉默封咒頭部靈魂球資產未載入：%s"), *WrapPathStr);
            return false;
        }
    }

    FActorSpawnParameters SpawnParams;
    SpawnParams.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
    SpawnParams.ObjectFlags |= RF_Transient;

    const FVector GroundLocation = UnitActor->GetActorLocation();
    const FVector LiveHead = ResolveLiveHeadCenter(State, bMap);

    if (!bMap && WrapSystem)
    {
        const FVector WrapLoc = LiveHead + FVector(0.0, 0.0, State.ForbidMetrics.HeadWrapZOffset);
        ANiagaraActor* WrapActor = World->SpawnActor<ANiagaraActor>(WrapLoc, FRotator::ZeroRotator, SpawnParams);
        if (!WrapActor) return false;
        WrapActor->SetDestroyOnSystemFinish(false);
        WrapActor->GetRootComponent()->SetMobility(EComponentMobility::Movable);
        WrapActor->SetActorScale3D(FVector(State.ForbidMetrics.HeadWrapScale));

        UNiagaraComponent* FX = WrapActor->GetNiagaraComponent();
        FX->SetMobility(EComponentMobility::Movable);
        FX->bAutoActivate = false;
        FX->SetAsset(WrapSystem);
        FX->SetForceSolo(true);
        FX->SetAllowScalability(false);
        FX->SetAgeUpdateMode(ENiagaraAgeUpdateMode::TickDeltaTime);
        FX->SetComponentTickEnabled(false);
        FX->DeactivateImmediate();
        FX->SetRenderingEnabled(false);
        FX->PrecachePSOs();
        State.ForbidHeadWrapActor = WrapActor;
    }

    for (int32 I = 0; I < 3; ++I)
    {
        const FVector BandLoc = DragonEvaluateForbidBandPosition(
            LiveHead, GroundLocation, CameraLocation, State.ForbidMetrics, I, State.ForbidElapsed, bMap);
        ANiagaraActor* BandActor = World->SpawnActor<ANiagaraActor>(BandLoc, FRotator::ZeroRotator, SpawnParams);
        if (!BandActor)
        {
            DestroyForbidActors(State);
            return false;
        }
        BandActor->SetDestroyOnSystemFinish(false);
        BandActor->GetRootComponent()->SetMobility(EComponentMobility::Movable);

        UNiagaraComponent* FX = BandActor->GetNiagaraComponent();
        FX->SetMobility(EComponentMobility::Movable);
        FX->bAutoActivate = false;
        FX->SetAsset(BandSystem);
        if (!bMap)
        {
            FX->SetVariableFloat(FName(TEXT("User.Trail_Width")), State.ForbidMetrics.BattleTrailWidth);
        }
        FX->SetForceSolo(true);
        FX->SetAllowScalability(false);
        FX->SetAgeUpdateMode(ENiagaraAgeUpdateMode::TickDeltaTime);
        FX->SetComponentTickEnabled(false);
        FX->DeactivateImmediate();
        FX->SetRenderingEnabled(false);
        FX->PrecachePSOs();
        State.ForbidBandActors[I] = BandActor;
    }

    State.bForbid = true;
    State.bForbidPrewarmed = false;
    State.bHasLastHeadCenter = false;
    return true;
}

FVector UDragonUnitStatusVfxComponent::ResolveLiveHeadCenter(const FSlotState& State, bool bMap) const
{
    const AActor* UnitActor = State.UnitActor.Get();
    const USkeletalMeshComponent* Mesh = State.PrimaryMesh.Get();
    if (!UnitActor) return FVector::ZeroVector;
    if (!Mesh) return UnitActor->GetActorLocation() + State.ForbidMetrics.HeadOffsetFromActor;

    if (!State.ForbidMetrics.HeadBone.IsNone())
    {
        const FVector BoneWorld = Mesh->GetBoneLocation(State.ForbidMetrics.HeadBone);
        if (!BoneWorld.ContainsNaN())
        {
            const double ZLift = bMap ? 0.5 * State.ForbidMetrics.HeadAbove : State.ForbidMetrics.HeadAbove;
            return BoneWorld + FVector(0.0, 0.0, ZLift);
        }
    }
    return UnitActor->GetActorLocation() + State.ForbidMetrics.HeadOffsetFromActor;
}

void UDragonUnitStatusVfxComponent::TickSlotParalyze(
    FSlotState& State,
    double DeltaSeconds,
    bool bMap,
    bool bAllowBodyFreezeAndJerk,
    bool bHideVfx)
{
    if (!EnsureParalyzeActors(State, bMap)) return;

    State.ParalyzeElapsed += FMath::Max(0.0, DeltaSeconds);
    AActor* UnitActor = State.UnitActor.Get();
    USkeletalMeshComponent* Mesh = State.PrimaryMesh.Get();

    if (bMap && Mesh && UnitActor)
    {
        if (bAllowBodyFreezeAndJerk)
        {
            if (!State.bOwnsMeshPause)
            {
                State.FrozenAnimPos = Mesh->GetPosition();
                if (UAnimSingleNodeInstance* Single = Mesh->GetSingleNodeInstance())
                {
                    State.FrozenAnimPos = Single->GetCurrentTime();
                }
                State.bOwnsMeshPause = true;
            }
            Mesh->bPauseAnims = true;
            if (UAnimSingleNodeInstance* Single = Mesh->GetSingleNodeInstance())
            {
                if (UAnimationAsset* Anim = Single->GetCurrentAsset())
                {
                    const double Length = FMath::Max(0.001, double(Anim->GetPlayLength()));
                    Single->SetPlaying(false);
                    Single->SetPosition(float(FMath::Fmod(double(State.FrozenAnimPos), Length)), false);
                    Mesh->TickAnimation(0.0f, false);
                    Mesh->RefreshBoneTransforms();
                }
            }
            const FRotator CurRot = UnitActor->GetActorRotation();
            if (!State.bOwnsActorTilt || (FMath::IsNearlyZero(CurRot.Pitch, 1e-4) && FMath::IsNearlyZero(CurRot.Roll, 1e-4)))
            {
                State.CleanYaw = CurRot.Yaw;
            }
            const FQuat BaseQuat = FRotator(0.0, State.CleanYaw, 0.0).Quaternion();
            const FRotator Jerk = DragonParalysisMicroJerkRotator(State.ParalyzeElapsed, State.Slot, true);
            UnitActor->SetActorRotation(Jerk.Quaternion() * BaseQuat);
            State.bOwnsActorTilt = true;
        }
        else
        {
            RestoreActorTilt(State);
        }
    }

    bool bAllReady = true;
    for (const TWeakObjectPtr<ANiagaraActor>& WeakArc : State.ParalyzeArcActors)
    {
        ANiagaraActor* Arc = WeakArc.Get();
        UNiagaraComponent* FX = Arc ? Arc->GetNiagaraComponent() : nullptr;
        UNiagaraSystem* Sys = FX ? FX->GetAsset() : nullptr;
        if (!Sys || !Sys->IsReadyToRun() || FX->IsPSOPrecaching())
        {
            if (FX) FX->PrecachePSOs();
            bAllReady = false;
        }
    }
    if (!bAllReady) return;

    const float StepDt = FMath::Clamp(float(DeltaSeconds > 0.0 ? DeltaSeconds : (1.0 / 60.0)), 1.0f / 240.0f, 1.0f / 15.0f);
    if (!State.bParalyzePrewarmed)
    {
        for (const TWeakObjectPtr<ANiagaraActor>& WeakArc : State.ParalyzeArcActors)
        {
            if (ANiagaraActor* Arc = WeakArc.Get())
            {
                if (UNiagaraComponent* FX = Arc->GetNiagaraComponent())
                {
                    FX->Activate(true);
                    FX->AdvanceSimulation(24, 1.0f / 24.0f);
                }
            }
        }
        State.bParalyzePrewarmed = true;
    }
    else if (DeltaSeconds > 0.0)
    {
        for (const TWeakObjectPtr<ANiagaraActor>& WeakArc : State.ParalyzeArcActors)
        {
            if (ANiagaraActor* Arc = WeakArc.Get())
            {
                if (UNiagaraComponent* FX = Arc->GetNiagaraComponent())
                {
                    if (!FX->IsActive()) FX->Activate(true);
                    FX->AdvanceSimulation(1, StepDt);
                }
            }
        }
    }

    for (const TWeakObjectPtr<ANiagaraActor>& WeakArc : State.ParalyzeArcActors)
    {
        if (ANiagaraActor* Arc = WeakArc.Get())
        {
            Arc->SetActorHiddenInGame(bHideVfx);
            if (UNiagaraComponent* FX = Arc->GetNiagaraComponent())
            {
                FX->SetRenderingEnabled(!bHideVfx);
            }
        }
    }
}

void UDragonUnitStatusVfxComponent::TickSlotForbid(
    FSlotState& State,
    double DeltaSeconds,
    bool bMap,
    const FVector& CameraLocation,
    bool bHideVfx)
{
    if (!EnsureForbidActors(State, bMap, CameraLocation)) return;

    State.ForbidElapsed += FMath::Max(0.0, DeltaSeconds);
    AActor* UnitActor = State.UnitActor.Get();
    if (!UnitActor) return;

    const FVector GroundLocation = UnitActor->GetActorLocation();
    const FVector LiveHead = ResolveLiveHeadCenter(State, bMap);

    bool bAllReady = true;
    if (!bMap)
    {
        ANiagaraActor* Wrap = State.ForbidHeadWrapActor.Get();
        UNiagaraComponent* WrapFX = Wrap ? Wrap->GetNiagaraComponent() : nullptr;
        UNiagaraSystem* WrapSys = WrapFX ? WrapFX->GetAsset() : nullptr;
        if (!WrapSys || !WrapSys->IsReadyToRun() || WrapFX->IsPSOPrecaching())
        {
            if (WrapFX) WrapFX->PrecachePSOs();
            bAllReady = false;
        }
    }
    for (int32 I = 0; I < 3; ++I)
    {
        ANiagaraActor* Band = State.ForbidBandActors[I].Get();
        UNiagaraComponent* BandFX = Band ? Band->GetNiagaraComponent() : nullptr;
        UNiagaraSystem* BandSys = BandFX ? BandFX->GetAsset() : nullptr;
        if (!BandSys || !BandSys->IsReadyToRun() || BandFX->IsPSOPrecaching())
        {
            if (BandFX) BandFX->PrecachePSOs();
            bAllReady = false;
        }
    }
    if (!bAllReady) return;

    const float StepDt = FMath::Clamp(float(DeltaSeconds > 0.0 ? DeltaSeconds : (1.0 / 60.0)), 1.0f / 240.0f, 1.0f / 15.0f);
    const bool bFastTranslating = State.bHasLastHeadCenter &&
        FVector::Dist(LiveHead, State.LastHeadCenter) > FMath::Max(8.0, 180.0 * double(StepDt));

    if (!bMap)
    {
        if (ANiagaraActor* Wrap = State.ForbidHeadWrapActor.Get())
        {
            Wrap->SetActorLocation(LiveHead + FVector(0.0, 0.0, State.ForbidMetrics.HeadWrapZOffset));
            Wrap->SetActorScale3D(FVector(State.ForbidMetrics.HeadWrapScale));
            if (UNiagaraComponent* WrapFX = Wrap->GetNiagaraComponent())
            {
                if (!State.bForbidPrewarmed)
                {
                    WrapFX->Activate(true);
                    WrapFX->AdvanceSimulation(32, 1.0f / 24.0f);
                }
                else if (DeltaSeconds > 0.0)
                {
                    if (!WrapFX->IsActive()) WrapFX->Activate(true);
                    WrapFX->AdvanceSimulation(1, StepDt);
                }
                Wrap->SetActorHiddenInGame(bHideVfx);
                WrapFX->SetRenderingEnabled(!bHideVfx);
            }
        }
    }

    if (!State.bForbidPrewarmed || bFastTranslating)
    {
        // Pre-populate 14 substeps (0.58s > 0.45s ribbon lifetime) along the
        // steady-state orbit around the current LiveHead so the full ~230 deg
        // X-seal ribbons exist immediately and never stretch behind a dashing unit.
        constexpr int32 PrewarmSteps = 14;
        constexpr double SubDt = 1.0 / 24.0;
        for (int32 I = 0; I < 3; ++I)
        {
            if (ANiagaraActor* Band = State.ForbidBandActors[I].Get())
            {
                if (UNiagaraComponent* BandFX = Band->GetNiagaraComponent())
                {
                    if (!bMap) BandFX->SetVariableFloat(FName(TEXT("User.Trail_Width")), State.ForbidMetrics.BattleTrailWidth);
                    if (State.bForbidPrewarmed) BandFX->ResetSystem();
                    BandFX->Activate(true);
                }
            }
        }
        for (int32 Step = PrewarmSteps; Step >= 0; --Step)
        {
            const double SampleTime = State.ForbidElapsed - double(Step) * SubDt;
            for (int32 I = 0; I < 3; ++I)
            {
                if (ANiagaraActor* Band = State.ForbidBandActors[I].Get())
                {
                    const FVector OrbitPos = DragonEvaluateForbidBandPosition(
                        LiveHead, GroundLocation, CameraLocation, State.ForbidMetrics, I, SampleTime, bMap);
                    Band->SetActorLocation(OrbitPos);
                    if (UNiagaraComponent* BandFX = Band->GetNiagaraComponent())
                    {
                        BandFX->AdvanceSimulation(1, float(SubDt));
                    }
                }
            }
        }
        State.bForbidPrewarmed = true;
    }
    else
    {
        for (int32 I = 0; I < 3; ++I)
        {
            if (ANiagaraActor* Band = State.ForbidBandActors[I].Get())
            {
                const FVector OrbitPos = DragonEvaluateForbidBandPosition(
                    LiveHead, GroundLocation, CameraLocation, State.ForbidMetrics, I, State.ForbidElapsed, bMap);
                Band->SetActorLocation(OrbitPos);
                if (UNiagaraComponent* BandFX = Band->GetNiagaraComponent())
                {
                    if (!bMap) BandFX->SetVariableFloat(FName(TEXT("User.Trail_Width")), State.ForbidMetrics.BattleTrailWidth);
                    if (!BandFX->IsActive()) BandFX->Activate(true);
                    if (DeltaSeconds > 0.0) BandFX->AdvanceSimulation(1, StepDt);
                }
            }
        }
    }

    for (int32 I = 0; I < 3; ++I)
    {
        if (ANiagaraActor* Band = State.ForbidBandActors[I].Get())
        {
            Band->SetActorHiddenInGame(bHideVfx);
            if (UNiagaraComponent* BandFX = Band->GetNiagaraComponent())
            {
                BandFX->SetRenderingEnabled(!bHideVfx);
            }
        }
    }

    State.LastHeadCenter = LiveHead;
    State.bHasLastHeadCenter = true;
}

void UDragonUnitStatusVfxComponent::UpdateTactical(
    double DeltaSeconds,
    const FVector& CameraLocation,
    const TArray<FDragonTacticalStatusInput>& Inputs)
{
    bool bNeedParalyze = false;
    bool bNeedForbid = false;
    TSet<int32> SeenSlots;

    for (const FDragonTacticalStatusInput& In : Inputs)
    {
        if (In.Slot < 0 || !IsValid(In.UnitActor) || (!In.bParalyzed && !In.bForbid)) continue;
        SeenSlots.Add(In.Slot);
        bNeedParalyze |= In.bParalyzed;
        bNeedForbid |= In.bForbid;
    }

    UpdateResidencyScopes(bNeedParalyze, bNeedForbid, false, false);

    TArray<int32> StaleSlots;
    for (const auto& Pair : Slots)
    {
        if (!SeenSlots.Contains(Pair.Key) || !Pair.Value.bMapMode)
        {
            StaleSlots.Add(Pair.Key);
        }
    }
    for (int32 Slot : StaleSlots)
    {
        if (FSlotState* State = Slots.Find(Slot))
        {
            DestroyParalyzeActors(*State, true);
            DestroyForbidActors(*State);
            Slots.Remove(Slot);
        }
    }

    for (const FDragonTacticalStatusInput& In : Inputs)
    {
        if (!SeenSlots.Contains(In.Slot)) continue;
        USkeletalMeshComponent* PrimaryMesh = FindPrimarySkeletalMesh(In.UnitActor);
        if (!PrimaryMesh) continue;

        FSlotState& State = Slots.FindOrAdd(In.Slot);
        if (State.UnitActor.Get() != In.UnitActor || State.Form != In.Form || !State.bMapMode)
        {
            DestroyParalyzeActors(State, true);
            DestroyForbidActors(State);
            State.Slot = In.Slot;
            State.Form = In.Form;
            State.bMapMode = true;
            State.UnitActor = In.UnitActor;
            State.PrimaryMesh = PrimaryMesh;
            State.ParalyzeElapsed = 0.0;
            State.ForbidElapsed = 0.0;
        }

        if (In.bParalyzed)
        {
            TickSlotParalyze(State, DeltaSeconds, true, In.bAllowBodyFreezeAndJerk, In.bHideParalyzeVfx);
        }
        else if (State.bParalyzed || State.bOwnsMeshPause || !State.ParalyzeArcActors.IsEmpty())
        {
            DestroyParalyzeActors(State, true);
        }

        if (In.bForbid)
        {
            TickSlotForbid(State, DeltaSeconds, true, CameraLocation, In.bHideForbidVfx);
        }
        else if (State.bForbid || State.ForbidBandActors[0].IsValid())
        {
            DestroyForbidActors(State);
        }
    }
}

void UDragonUnitStatusVfxComponent::UpdateBattle(
    double DeltaSeconds,
    const FVector& CameraLocation,
    const TArray<FDragonBattleStatusInput>& Inputs)
{
    bool bNeedParalyze = false;
    bool bNeedForbid = false;
    TSet<int32> SeenKeys;

    for (const FDragonBattleStatusInput& In : Inputs)
    {
        if (In.Slot < 0 || !IsValid(In.UnitActor) || (!In.bParalyzed && !In.bForbid)) continue;
        SeenKeys.Add(In.Slot);
        bNeedParalyze |= In.bParalyzed;
        bNeedForbid |= In.bForbid;
    }

    UpdateResidencyScopes(false, false, bNeedParalyze, bNeedForbid);

    TArray<int32> StaleKeys;
    for (const auto& Pair : Slots)
    {
        if (!SeenKeys.Contains(Pair.Key) || Pair.Value.bMapMode)
        {
            StaleKeys.Add(Pair.Key);
        }
    }
    for (int32 Key : StaleKeys)
    {
        if (FSlotState* State = Slots.Find(Key))
        {
            DestroyParalyzeActors(*State, false);
            DestroyForbidActors(*State);
            Slots.Remove(Key);
        }
    }

    for (const FDragonBattleStatusInput& In : Inputs)
    {
        if (!SeenKeys.Contains(In.Slot)) continue;
        USkeletalMeshComponent* PrimaryMesh = FindPrimarySkeletalMesh(In.UnitActor);
        if (!PrimaryMesh) continue;

        FSlotState& State = Slots.FindOrAdd(In.Slot);
        if (State.UnitActor.Get() != In.UnitActor || State.Form != In.Form || State.bMapMode)
        {
            DestroyParalyzeActors(State, false);
            DestroyForbidActors(State);
            State.Slot = In.Slot;
            State.Form = In.Form;
            State.bMapMode = false;
            State.UnitActor = In.UnitActor;
            State.PrimaryMesh = PrimaryMesh;
            State.ParalyzeElapsed = 0.0;
            State.ForbidElapsed = 0.0;
        }

        if (In.bParalyzed)
        {
            TickSlotParalyze(State, DeltaSeconds, false, false, In.bHideParalyzeVfx);
        }
        else if (State.bParalyzed || !State.ParalyzeArcActors.IsEmpty())
        {
            DestroyParalyzeActors(State, false);
        }

        if (In.bForbid)
        {
            TickSlotForbid(State, DeltaSeconds, false, CameraLocation, In.bHideForbidVfx);
        }
        else if (State.bForbid || State.ForbidHeadWrapActor.IsValid() || State.ForbidBandActors[0].IsValid())
        {
            DestroyForbidActors(State);
        }
    }
}

bool UDragonUnitStatusVfxComponent::WarmupReady()
{
    bool bReady = true;
    TSet<UNiagaraSystem*> CheckedSystems;
#if WITH_EDITOR
    TArray<UMaterialInterface*> Materials;
#endif

    auto WarmActor = [&](ANiagaraActor* Actor)
    {
        if (!IsValid(Actor)) return;
        TInlineComponentArray<UPrimitiveComponent*> Primitives(Actor);
        for (UPrimitiveComponent* Primitive : Primitives)
        {
            Primitive->PrecachePSOs();
            bReady &= !Primitive->IsPSOPrecaching();
        }
        if (UNiagaraComponent* FX = Actor->GetNiagaraComponent())
        {
            UNiagaraSystem* System = FX->GetAsset();
            if (!System)
            {
                bReady = false;
                return;
            }
            if (!CheckedSystems.Contains(System))
            {
                CheckedSystems.Add(System);
#if WITH_EDITORONLY_DATA
                if (System->NeedsRequestCompile()) System->RequestCompile(false);
                System->PollForCompilationComplete();
                bReady &= !System->HasOutstandingCompilationRequests(true);
#endif
                bReady &= System->IsReadyToRun();
#if WITH_EDITOR
                if (System->IsReadyToRun())
                {
                    for (const FNiagaraEmitterHandle& Handle : System->GetEmitterHandles())
                    {
                        if (const FVersionedNiagaraEmitterData* Emitter = Handle.GetInstance().GetEmitterData())
                        {
                            for (UNiagaraRendererProperties* Renderer : Emitter->GetRenderers())
                            {
                                TArray<UMaterialInterface*> Used;
                                Renderer->GetUsedMaterials(nullptr, Used);
                                for (UMaterialInterface* Mat : Used)
                                {
                                    if (Mat) Materials.AddUnique(Mat);
                                }
                            }
                        }
                    }
                }
#endif
            }
            FX->PrecachePSOs();
            bReady &= !FX->IsPSOPrecaching();
        }
    };

    for (const auto& Pair : Slots)
    {
        for (const TWeakObjectPtr<ANiagaraActor>& WeakArc : Pair.Value.ParalyzeArcActors)
        {
            WarmActor(WeakArc.Get());
        }
        WarmActor(Pair.Value.ForbidHeadWrapActor.Get());
        for (int32 I = 0; I < 3; ++I)
        {
            WarmActor(Pair.Value.ForbidBandActors[I].Get());
        }
    }

#if WITH_EDITOR
    for (UMaterialInterface* Mat : Materials)
    {
        FMaterialResource* Resource = Mat->GetMaterialResource(GMaxRHIShaderPlatform);
        if (!Resource || !Resource->IsGameThreadShaderMapComplete())
        {
            bReady = false;
            if (Resource && !RequestedShaders.Contains(Mat))
            {
                RequestedShaders.Add(Mat);
                Resource->SubmitCompileJobs_GameThread(EShaderCompileJobPriority::High);
            }
        }
    }
#endif

    return bReady;
}

int32 UDragonUnitStatusVfxComponent::ActiveParalyzeSlotCount() const
{
    int32 Count = 0;
    for (const auto& Pair : Slots)
    {
        if (Pair.Value.bParalyzed) ++Count;
    }
    return Count;
}

int32 UDragonUnitStatusVfxComponent::ActiveForbidSlotCount() const
{
    int32 Count = 0;
    for (const auto& Pair : Slots)
    {
        if (Pair.Value.bForbid) ++Count;
    }
    return Count;
}

int32 UDragonUnitStatusVfxComponent::SpawnedEffectActorCount() const
{
    int32 Count = 0;
    for (const auto& Pair : Slots)
    {
        for (const TWeakObjectPtr<ANiagaraActor>& WeakArc : Pair.Value.ParalyzeArcActors)
        {
            if (WeakArc.IsValid()) ++Count;
        }
        if (Pair.Value.ForbidHeadWrapActor.IsValid()) ++Count;
        for (int32 I = 0; I < 3; ++I)
        {
            if (Pair.Value.ForbidBandActors[I].IsValid()) ++Count;
        }
    }
    return Count;
}

TSharedRef<FJsonObject> UDragonUnitStatusVfxComponent::Diagnostics() const
{
    TSharedRef<FJsonObject> Out = MakeShared<FJsonObject>();
    Out->SetNumberField(TEXT("active_slots"), Slots.Num());
    Out->SetNumberField(TEXT("paralyze_slots"), ActiveParalyzeSlotCount());
    Out->SetNumberField(TEXT("forbid_slots"), ActiveForbidSlotCount());
    Out->SetNumberField(TEXT("spawned_niagara_actors"), SpawnedEffectActorCount());
    Out->SetBoolField(TEXT("residency_map_paralyze"), bMapParalyzeLease);
    Out->SetBoolField(TEXT("residency_map_forbid"), bMapForbidLease);
    Out->SetBoolField(TEXT("residency_battle_paralyze"), bBattleParalyzeLease);
    Out->SetBoolField(TEXT("residency_battle_forbid"), bBattleForbidLease);
    Out->SetStringField(TEXT("last_error"), LastError);

    TArray<TSharedPtr<FJsonValue>> Rows;
    for (const auto& Pair : Slots)
    {
        const FSlotState& S = Pair.Value;
        TSharedRef<FJsonObject> Row = MakeShared<FJsonObject>();
        Row->SetNumberField(TEXT("slot"), S.Slot);
        Row->SetNumberField(TEXT("form"), S.Form);
        Row->SetBoolField(TEXT("map"), S.bMapMode);
        Row->SetBoolField(TEXT("paralyzed"), S.bParalyzed);
        Row->SetBoolField(TEXT("forbid"), S.bForbid);
        Row->SetBoolField(TEXT("owns_mesh_pause"), S.bOwnsMeshPause);
        Row->SetBoolField(TEXT("paralyze_prewarmed"), S.bParalyzePrewarmed);
        Row->SetBoolField(TEXT("forbid_prewarmed"), S.bForbidPrewarmed);
        Row->SetNumberField(TEXT("arc_scale"), S.ParalyzeArcScale);
        Row->SetNumberField(TEXT("arc_actors"), S.ParalyzeArcActors.Num());
        Row->SetNumberField(TEXT("forbid_wrap_radius"), S.ForbidMetrics.WrapRadius);
        Row->SetNumberField(TEXT("forbid_orbit_radius"), S.ForbidMetrics.OrbitRadius);
        Row->SetStringField(TEXT("head_bone"), S.ForbidMetrics.HeadBone.ToString());
        int32 LiveBands = 0;
        for (int32 I = 0; I < 3; ++I)
        {
            if (S.ForbidBandActors[I].IsValid()) ++LiveBands;
        }
        Row->SetNumberField(TEXT("forbid_band_actors"), LiveBands);
        Row->SetBoolField(TEXT("forbid_head_wrap_actor"), S.ForbidHeadWrapActor.IsValid());
        Rows.Add(MakeShared<FJsonValueObject>(Row));
    }
    Out->SetArrayField(TEXT("slots"), Rows);
    return Out;
}
