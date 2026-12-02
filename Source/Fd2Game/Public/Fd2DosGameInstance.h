#pragma once

#include "CoreMinimal.h"
#include "Engine/GameInstance.h"
#include "InputCoreTypes.h"
#include "Containers/Ticker.h"
#include "Templates/PimplPtr.h"
#include "Fd2DosGameInstance.generated.h"

class FJsonObject;
class UTexture2D;
class UFd2DosAudio;
class SFd2DosViewport;
struct FFd2DosRuntime;

UCLASS()
class FD2GAME_API UFd2DosGameInstance : public UGameInstance
{
    GENERATED_BODY()
public:
    UFd2DosGameInstance();
    virtual ~UFd2DosGameInstance() override;
    virtual void Init() override;
    virtual void OnStart() override;
    virtual void Shutdown() override;
    UFUNCTION(BlueprintCallable) FString GetDiagnosticsJson() const;
    // Batch 214: Direct in-memory FJsonObject snapshot for C++ hot paths (avoids per-frame 54 KB JSON serialize+deserialize).
    TSharedPtr<FJsonObject> GetDiagnosticsJsonObject() const;
    FString GetSaveSlotsJson() const;
    uint64 GetSaveSlotsRevision() const;
    UFUNCTION(BlueprintCallable) FString SubmitCommandJson(const FString& Request);
    UFUNCTION(BlueprintCallable) FString RequestCapture(const FString& Path);
    UFUNCTION(BlueprintCallable) FString GetCaptureStateJson(const FString& Path) const;
    bool HandleKey(const FKey& Key,bool Shift=false,bool Ctrl=false,bool Alt=false);
    void HandlePointer(FVector2D LogicalPosition, bool bClick, bool bCancel);
    bool PreserveAspect() const;
    FString RuntimeError() const;
    FString RewardNotice() const;
    FString SaveModeInformation() const;
    bool DifficultySelectionActive() const;
    int32 DifficultySelection() const;
    // A new renderer can consume the original rules without attaching the DOS viewport.
    void SetExternalPresentation(bool Enabled) { bExternalPresentation=Enabled; }
    void SetSavesDirectoryOverride(const FString& InSavesDir);
    void SetRulesPaused(bool Paused) { bRulesPaused=Paused; }
    bool AreRulesPaused() const { return bRulesPaused; }
    bool ReturnToTitle();
    FString StartCampaign(const FString& Difficulty);
    bool CampaignReady() const;
    void ConfirmCampaignDialogue();
    bool HandleGridCell(int32 X,int32 Y,bool Confirm);
    bool HandlePresentationChoice(int32 Index,bool Confirm);
    UTexture2D* CanvasTexture() const { return Texture; }
    bool OriginalBattleVisible() const;
    int32 OriginalFieldCastSpell() const;
    bool OriginalTeleportActive()const;
    TSharedRef<FJsonObject> OriginalTeleportState()const;
    bool EnableTeleportPresentation();
    bool ReleaseTeleportPresentation(bool Departure,bool Arrival,bool Complete);
    TSharedRef<FJsonObject> OriginalPoisonReceipt() const;
    bool AcknowledgePoisonPresentation(uint64 Serial,FString& Error);
    TSharedRef<FJsonObject> OriginalItemReceipt() const;
    bool AcknowledgeItemPresentation(uint64 Serial,FString& Error);
    TSharedRef<FJsonObject> OriginalProgressionReceipt() const;
    bool AcknowledgeProgressionPresentation(uint64 Serial,FString& Error);
    bool OriginalTownVisible() const;
    TSharedPtr<FJsonObject> OriginalTownState() const;
    bool OriginalStoryBackgroundScrollWait(int32& OutMapId, int32& OutScrollSpeed, float& OutFadeToBlack) const;
protected:
    // Optional presentation notification. It observes successful source actions
    // and cannot replace their commits, clocks or random-number draws.
    virtual void OnExternalPresentationCue(FName Cue) {}
    virtual bool WantsExternalPoisonPresentation() const { return false; }
    virtual void OnExternalPoisonReady() {}
    virtual bool WantsExternalItemPresentation() const { return false; }
    virtual bool WantsExternalProgressionPresentation() const { return false; }
    virtual bool CanPresentExternalProgression() const { return true; }
    // The rule runtime remains the sole owner of RNG and hit commits. A 3D
    // presentation can wait for assets and map its clock onto source time.
    virtual bool FilterExternalRuleDelta(float& DeltaSeconds) { return true; }
private:
    bool Tick(float DeltaSeconds);
    void Render();
    void Upload();
    void CompleteCapture();
    void TickSmokeProbe();
    UPROPERTY(Transient) TObjectPtr<UTexture2D> Texture;
    UPROPERTY(Transient) TObjectPtr<UFd2DosAudio> Audio;
    TPimplPtr<FFd2DosRuntime> Runtime;
    TSharedPtr<SFd2DosViewport> View;
    FTSTicker::FDelegateHandle TickHandle;
    bool bExternalPresentation=false;
    bool bRulesPaused=false;
};
