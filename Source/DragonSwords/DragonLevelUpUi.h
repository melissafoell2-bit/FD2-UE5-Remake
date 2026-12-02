#pragma once
#include "CoreMinimal.h"
#include "Dom/JsonObject.h"
#include "InputCoreTypes.h"
#include "Styling/SlateBrush.h"

class AStoryDirector;
struct FDragonCanvas;

// CC levelup_video.py tactical EXP & Level-Up presentation.
// Observes Fd2Core progression deltas already committed in GameState; owns zero rules/RNG.
class FDragonLevelUpUi
{
public:
    void Tick(AStoryDirector* Owner);
    bool Key(FKey Key);
    bool Pointer(FVector2D ReferencePosition, bool Click, bool Cancel = false);
    bool Modal() const;
    bool DialogueBlurVisible() const;
    void Draw(FDragonCanvas& Canvas) const;
    TSharedRef<FJsonObject> Diagnostics() const;

private:
    struct FStatRow
    {
        FString Label;
        int64 Before = 0;
        int64 After = 0;
    };
    struct FLearnedSpell
    {
        int32 Id = -1;
        int32 MpCost = 0;
    };

    AStoryDirector* Director = nullptr;
    bool bActive = false;
    uint64 ActiveSerial = 0;
    uint64 LastCompletedSerial = 0;
    float Now = 0.f;
    float StartAt = -1.f;
    float SkipAt = -1.f;
    float ClosedAt = -1.f;
    bool bSkipped = false;

    int32 UnitSlot = -1;
    int32 Form = 0;
    FString UnitName;
    FIntPoint Cell = FIntPoint::ZeroValue;
    int64 ExpBefore = 0;
    int64 ExpAfter = 0;
    int64 ExpGain = 0;
    int64 LevelBefore = 1;
    int64 LevelAfter = 1;
    bool bLeveledUp = false;
    FStatRow Stats[5];
    TArray<FLearnedSpell> LearnedSpells;

    FString InitialLine;
    FString LevelUpLine;
    int32 AudioGlyphs = 0;
    int32 LastExpTickBucket = 0;
    bool bLevelUpTriggered = false;
    int32 StatRowsSounded = 0;
    bool bSpellSounded = false;

    mutable FSlateBrush PanelBrush;
    mutable FSlateBrush PortraitBrush;

    static float Ease(float X);
    void Cue(const TCHAR* Name) const;
    void BeginReceipt(const TSharedRef<FJsonObject>& Receipt);
    void RequestClose();
    void CompleteClose();
    bool AnimationFinished() const;
    float FillStartTime() const;
    float Hit100Time() const;
    float PostFillStartTime() const;
    float PostFillEndTime() const;
    float CardOpenTime() const;
    float TotalDoneTime() const;
    int32 CurrentDisplayExp() const;
};
