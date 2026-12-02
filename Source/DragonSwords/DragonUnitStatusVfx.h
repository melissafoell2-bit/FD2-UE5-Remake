#pragma once

#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
#include "DragonUnitStatusVfx.generated.h"

class AActor;
class ANiagaraActor;
class USkeletalMeshComponent;
class UMaterialInterface;
class FJsonObject;

struct FDragonUnitStatusFlags
{
    int32 PoisonTurns = 0;
    int32 ParalyzeTurns = 0;
    int32 ForbidTurns = 0;
    bool bAlive = false;
    bool bPoisoned = false;
    bool bParalyzed = false;
    bool bForbid = false;
};

struct FDragonForbidHeadMetrics
{
    FName HeadBone = NAME_None;
    FVector HeadOffsetFromActor = FVector(0.0, 0.0, 120.0);
    double Height = 160.0;
    double HeadAbove = 24.0;
    double WrapRadius = 36.0;
    double OrbitRadius = 33.12;
    double HeadWrapZOffset = -16.0;
    double HeadWrapScale = 0.53;
    float BattleTrailWidth = 42.0f;
};

struct FDragonTacticalStatusInput
{
    int32 Slot = -1;
    int32 Form = -1;
    AActor* UnitActor = nullptr;
    bool bParalyzed = false;
    bool bForbid = false;
    bool bAllowBodyFreezeAndJerk = true;
    bool bHideParalyzeVfx = false;
    bool bHideForbidVfx = false;
};

struct FDragonBattleStatusInput
{
    int32 Slot = -1;
    int32 Side = 0;
    int32 Form = -1;
    AActor* UnitActor = nullptr;
    bool bParalyzed = false;
    bool bForbid = false;
    bool bHideParalyzeVfx = false;
    bool bHideForbidVfx = false;
};

FDragonUnitStatusFlags DragonExtractUnitStatus(const TSharedPtr<FJsonObject>& UnitJson);
double DragonParalysisArcBucket(double NormalizedRatio);
double DragonParalysisArcScale(double UnitSizeCm, bool bMap);
FRotator DragonParalysisMicroJerkRotator(double ElapsedSeconds, int32 Slot, bool bMap);
bool DragonComputeForbidMetrics(USkeletalMeshComponent* Mesh, bool bMap, FDragonForbidHeadMetrics& OutMetrics);
FVector DragonEvaluateForbidBandPosition(
    const FVector& LiveHeadCenter,
    const FVector& GroundLocation,
    const FVector& CameraLocation,
    const FDragonForbidHeadMetrics& Metrics,
    int32 BandIndex,
    double ElapsedSeconds,
    bool bMap);

// Read-only consumer of committed Fd2Core unit status flags for persistent
// Tactical Map and 3D Battle Paralysis (GS27/GS21) and Forbid/Silence (GS22)
// visuals. Owns transient Niagara actors and UDragonResidencySubsystem scopes,
// never mutating gameplay state or consuming rule RNG.
UCLASS()
class UDragonUnitStatusVfxComponent : public UActorComponent
{
    GENERATED_BODY()
public:
    UDragonUnitStatusVfxComponent();

    virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;

    void SuspendTacticalSlots(
        const TSet<int32>& PauseSuspendSlots,
        const TSet<int32>& HideParalyzeSlots,
        const TSet<int32>& HideForbidSlots);

    void UpdateTactical(
        double DeltaSeconds,
        const FVector& CameraLocation,
        const TArray<FDragonTacticalStatusInput>& Inputs);

    void UpdateBattle(
        double DeltaSeconds,
        const FVector& CameraLocation,
        const TArray<FDragonBattleStatusInput>& Inputs);

    bool WarmupReady();
    void ClearSlot(int32 Slot);
    void ClearAll();

    int32 ActiveParalyzeSlotCount() const;
    int32 ActiveForbidSlotCount() const;
    int32 SpawnedEffectActorCount() const;
    TSharedRef<FJsonObject> Diagnostics() const;

    static const TCHAR* MapParalyzeArcAssetPath();
    static const TCHAR* BattleParalyzeArcAssetPath();
    static const TCHAR* MapForbidBandAssetPath();
    static const TCHAR* BattleForbidHeadWrapAssetPath();
    static const TCHAR* BattleForbidBandAssetPath();

private:
    struct FSlotState
    {
        int32 Slot = -1;
        int32 Form = -1;
        bool bMapMode = true;
        TWeakObjectPtr<AActor> UnitActor;
        TWeakObjectPtr<USkeletalMeshComponent> PrimaryMesh;

        bool bParalyzed = false;
        bool bForbid = false;
        bool bOwnsMeshPause = false;
        bool bOwnsActorTilt = false;
        double CleanYaw = 0.0;
        float FrozenAnimPos = 0.0f;
        double ParalyzeElapsed = 0.0;
        double ForbidElapsed = 0.0;
        double ParalyzeArcScale = 1.0;
        bool bParalyzePrewarmed = false;
        bool bForbidPrewarmed = false;

        FDragonForbidHeadMetrics ForbidMetrics;
        FVector LastHeadCenter = FVector::ZeroVector;
        bool bHasLastHeadCenter = false;

        TArray<TWeakObjectPtr<ANiagaraActor>> ParalyzeArcActors;
        TWeakObjectPtr<ANiagaraActor> ForbidHeadWrapActor;
        TWeakObjectPtr<ANiagaraActor> ForbidBandActors[3];
    };

    void UpdateResidencyScopes(bool bNeedMapParalyze, bool bNeedMapForbid, bool bNeedBattleParalyze, bool bNeedBattleForbid);
    void RestoreActorTilt(FSlotState& State);
    void DestroyParalyzeActors(FSlotState& State, bool bRestorePause);
    void DestroyForbidActors(FSlotState& State);
    bool EnsureParalyzeActors(FSlotState& State, bool bMap);
    bool EnsureForbidActors(FSlotState& State, bool bMap, const FVector& CameraLocation);
    void TickSlotParalyze(
        FSlotState& State,
        double DeltaSeconds,
        bool bMap,
        bool bAllowBodyFreezeAndJerk,
        bool bHideVfx);
    void TickSlotForbid(
        FSlotState& State,
        double DeltaSeconds,
        bool bMap,
        const FVector& CameraLocation,
        bool bHideVfx);
    FVector ResolveLiveHeadCenter(const FSlotState& State, bool bMap) const;

    TMap<int32, FSlotState> Slots;
    bool bMapParalyzeLease = false;
    bool bMapForbidLease = false;
    bool bBattleParalyzeLease = false;
    bool bBattleForbidLease = false;
    FString LastError;
#if WITH_EDITOR
    TSet<TObjectPtr<UMaterialInterface>> RequestedShaders;
#endif
};
