#pragma once
#include "CoreMinimal.h"
#include "Dom/JsonObject.h"
#include "InputCoreTypes.h"

class AStoryDirector;
struct FDragonCanvas;

// CC item_fx.py + map_numbers.py tactical presentation for non-teleport field consumables.
// Rules/RNG have already committed in Fd2DosFieldEffects; this class owns only the visual hold.
class FDragonItemFxUi
{
public:
    void Tick(AStoryDirector* Owner);
    bool Key(FKey Key);
    bool Pointer(FVector2D ReferencePosition, bool Click, bool Cancel = false);
    bool Modal() const { return bActive; }
    void CollectActiveSlots(TSet<int32>& Out) const
    {
        Out.Reset();
        if (!bActive) return;
        for (const auto& T : Targets) if (T.Slot >= 0) Out.Add(T.Slot);
    }
    void Draw(FDragonCanvas& Canvas) const;
    TSharedRef<FJsonObject> Diagnostics() const;

private:
    struct FTargetFx
    {
        int32 Slot = -1;
        int32 Form = 0;
        FIntPoint Cell = FIntPoint::ZeroValue;
        bool bMiss = false;
        int64 HpBefore = 0, HpAfter = 0, MaxHpBefore = 1, MaxHpAfter = 1;
        int64 MpBefore = 0, MpAfter = 0, MaxMpBefore = 0, MaxMpAfter = 0;
        int64 DisplayAmount = 0;
        float ImpactAt = 0.f;
        FString FloatingText;
        bool bNumberFont = true;
        enum class EBar : uint8 { None, Hp, Mp } Bar = EBar::None;
    };

    AStoryDirector* Director = nullptr;
    bool bActive = false;
    uint64 ActiveSerial = 0;
    uint64 LastCompletedSerial = 0;
    float Now = 0.f;
    float StartAt = -1.f;
    int32 ActorSlot = -1;
    int32 ItemId = -1;
    int32 EffectKind = -1;
    int32 EffectSpell = -1;
    FLinearColor MainColor = FLinearColor::White;
    FLinearColor HaloColor = FLinearColor::White;
    FLinearColor OutlineColor = FLinearColor::Black;
    FString ImpactCue;
    FString NumberCue;
    bool bImpactPlayed = false;
    bool bNumberPlayed = false;
    bool bLaserVfxActive = false;
    float ActiveDuration = 1.65f;
    float ActiveSkipUnlock = 0.85f;
    float NumberCueAt = 0.25f;
    TArray<FTargetFx> Targets;

    static float Ease(float X);
    void Cue(const TCHAR* Name) const;
    void BeginReceipt(const TSharedRef<FJsonObject>& Receipt);
    void FinishReceipt();
    FVector2D TargetHead(const FTargetFx& T) const;
    FVector2D TargetFoot(const FTargetFx& T, float RefW) const;
};
