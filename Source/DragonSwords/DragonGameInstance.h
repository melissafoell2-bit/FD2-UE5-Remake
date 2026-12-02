#pragma once

#include "CoreMinimal.h"
#include "Fd2DosGameInstance.h"
#include "BattleCameraPolicy.h"
#include "AttackVariantPolicy.h"
#include "CastPresentation.h"
#include "DragonDataRegistry.h"
#include "DragonPhaseBannerUi.h"
#include "DragonGameInstance.generated.h"

class UAudioComponent;

// 跨关卡的序章状态：换图后剧本接着跑的步号、黑屏程度、一直在放的音乐（原版换图不停曲）
UCLASS()
class UDragonGameInstance : public UFd2DosGameInstance
{
	GENERATED_BODY()

public:
    virtual void Init() override;
    virtual void OnStart() override;
    virtual void Shutdown() override;
    void TravelToLevel(FName Level,const FString& Options);
    void NotifyRenderReadinessComplete(FName Scope);
    FString BeginCampaign(const FString& Difficulty);
    void FinishOpening();
    void EnterTacticalMap();
    void EnterPlaceWorld();
    TSharedPtr<FJsonObject> PlaceData()const;
    TSharedPtr<FJsonObject> TownLeaderData(int32 Form)const;
    void PlaceWorldReady();
    FString CurrentPlace()const{return CurrentPlaceKey;}
    TSharedPtr<FJsonObject> TacticalMapData(int32 Map)const;
    int32 DesiredTacticalMap(const TSharedPtr<FJsonObject>& State)const;
    TArray<FSoftObjectPath> TacticalFormAssets(int32 Map,int32 Form)const;
    FString SkyKeyAssetPath(const FString& Key)const;
    bool IsTacticalPreparing()const{return PendingTacticalMap>=0;}
    bool IsPendingBattleTravel()const{return PendingBattleChapter>=0;}
    void ApplyAdaptiveStreamingPoolSize();
    void TacticalWorldReady();
    void PreloadChapterBattleAssets();
    void WarmTacticalPortraitsForState(const TSharedPtr<FJsonObject>& State,int32 Map,TArray<FSoftObjectPath>* OutAssets);
    bool ConsumeReturningFromBattle(){const bool b=bReturningFromBattle;bReturningFromBattle=false;return b;}
    int32 GetLoadingOverlayShownCount()const{return LoadingOverlayShownCount;}
    FString LoadCampaign(int32 Slot,bool bFieldPool=false);
    struct FPendingMapCasualty
    {
        int32 Slot=-1;
        int32 Form=0;
        int32 Facing=0;
        int32 Camp=0;
        FIntPoint Cell=FIntPoint(-1,-1);
    };
    const TArray<FPendingMapCasualty>& GetPendingBattleCasualties()const{return PendingBattleCasualties;}
    TArray<FPendingMapCasualty> ConsumePendingBattleCasualties(){TArray<FPendingMapCasualty> Out=MoveTemp(PendingBattleCasualties);PendingBattleCasualties.Reset();return Out;}
    bool ConsumeMapSpellHandledDeath(int32 Slot){return MapSpellHandledDeaths.Remove(Slot)>0;}
    void CancelPreparation();
    UFUNCTION(Exec) void DragonCommand(const FString& Json);
    UFUNCTION(Exec) void DragonSnapshot();
    bool bOpening=false;
    bool bOpeningVisualComplete=false;
    struct FEndingPartyMember
    {
        int32 CharacterId=0;
        int32 Form=0;
        FString Name;
        FString Job;
    };
    TSharedPtr<FJsonObject> SkyKeyData;
    TSharedPtr<FJsonObject> EndingData;
    bool bEndingActive=false;
    bool bTrueEnding=false;
    bool bPendingEndingLoad=false;
    bool bTheEndVisible=false;
    FString EndingStage;
    int32 EndingEpilogueCharacter=-1;
    int32 EndingEpilogueForm=-1;
    FString EndingEpilogueName;
    FString EndingEpilogueJob;
    TArray<FEndingPartyMember> EndingPartySnapshot;
    void BeginEndingSequence(const TSharedPtr<FJsonObject>& State);
    void FinishEndingToTitle();
    TSharedRef<FJsonObject> EndingDiagnostics()const;
    FString FlowError;
    TSharedPtr<FJsonObject> BattleEnvironmentData()const;
    TSharedPtr<FJsonObject> BattleFormData(int32 Form)const;
    TSharedPtr<FJsonObject> GlobalSpellData(int32 Spell)const;
    void BattleWorldReady();
    bool FieldCastWorld()const{return bFieldCastWorld;}
    bool ItemLaserBattleWorld()const{return bItemLaserBattleWorld;}
    int32 CurrentBattleChapterId()const{return CurrentBattleChapter;}
    TSharedPtr<FJsonObject> ActiveItemLaserReceiptData()const{return ActiveItemLaserReceipt;}
    bool NeedsItemLaserBattleFirst(const TSharedPtr<FJsonObject>& Receipt)const;
    TSharedRef<FJsonObject> FramePerfDiagnostics()const;
    FDragonCastPresentation& CastReceipt(){return SpellReceipt;}
    int32 CastPrimarySlot()const{return SpellReceipt.PrimarySlot();}
    FIntPoint CastCenter()const{return SpellCenter;}
    TSharedPtr<FJsonObject> CastCaster()const{return SpellCaster;}
    TSharedPtr<FJsonObject> MapSpellData()const;
    bool MapCastBusy()const{return bMapCastPlaying;}
    bool TurnPoisonBusy()const{return bTurnPoisonPlaying;}
    bool MapEffectsBusy()const{return bMapCastPlaying||bTurnPoisonPlaying||bMapTeleportPlaying;}
    bool TeleportBusy()const{return bMapTeleportPlaying;}
    TSharedPtr<FJsonObject> TeleportData()const;
    const FDragonCastTarget& TeleportRecipient()const{return TeleportTarget;}
    FIntPoint TeleportDestination()const{return TeleportCell;}
    TSharedPtr<FJsonObject> TurnPoisonData()const;
    const TArray<FDragonCastTarget>& TurnPoisonTargets()const{return PoisonTargets;}
    const FDragonCastTarget* HeldMapTarget(int32 Slot)const;
    void FinishTurnPoison();
    void FinishMapCast();
    FDragonBattleCameraPolicy& BattleCamera(){return CameraPolicy;}
    FDragonAttackVariantPolicy& AttackVariants(){return AttackVariantPolicy;}
    FDragonPhaseBannerUi& PhaseBanner(){return PhaseBannerUi;}
    const FDragonPhaseBannerUi& PhaseBanner()const{return PhaseBannerUi;}
    void AdvancePhaseBanner(const TSharedPtr<FJsonObject>& State,float DeltaSeconds,bool bHudAllowed);

protected:
    virtual void OnExternalPresentationCue(FName Cue)override;
    virtual bool WantsExternalPoisonPresentation()const override;
    virtual void OnExternalPoisonReady()override;
    virtual bool WantsExternalItemPresentation()const override;
    virtual bool WantsExternalProgressionPresentation()const override;
    virtual bool CanPresentExternalProgression()const override;
    virtual bool FilterExternalRuleDelta(float& DeltaSeconds) override;

public:
	int32 PendingStep = -1;
	float Fade = 1.f;
	int32 MusicSpan = -2;
	// 录制模式跨关卡接着记：帧号、声音事件（10-30 换图后新导演从 0 记，第二场的帧把第一场覆盖了）
	int32 RecordFrame = 0;
	TArray<FString> SoundLog;

	UPROPERTY()
	TObjectPtr<UAudioComponent> Music;
private:
    bool FlowTick(float Dt);
    FTSTicker::FDelegateHandle FlowHandle;
    float ConfirmClock=0.f;
    float SmokeClock=0,SmokeStageClock=0;
    int32 SmokeStage=0;
    FString SmokeDir;
    FString PreparingDifficulty;
    TSharedPtr<FJsonObject> PlacesRegistry;
    FString PendingPlaceKey,CurrentPlaceKey;
    bool bPlaceWorld=false;
    FString DesiredPlaceKey()const;
    TSharedPtr<FJsonObject> TacticalRegistry;
    TSharedPtr<FJsonObject> BattleRegistry;
    FDragonDataRegistry LazyDataRegistry;
    int32 CachedRegistryChapter=-1;
    FDragonBattleCameraPolicy CameraPolicy;
    FDragonAttackVariantPolicy AttackVariantPolicy;
    FDragonPhaseBannerUi PhaseBannerUi;
    FDragonCastPresentation SpellReceipt;
    TSharedPtr<FJsonObject> SpellCaster;
    FIntPoint SpellCenter;
    uint64 CastSerial=0;
    bool bMapCastPlaying=false,bTurnPoisonPlaying=false;
    bool bMapTeleportPlaying=false;
    FDragonCastTarget TeleportTarget;
    FIntPoint TeleportCell;
    bool FilterTeleportDelta(float& DeltaSeconds);
    uint64 PoisonSerial=0;
    TArray<FDragonCastTarget> PoisonTargets;
    bool BeginCastReceipt(const TSharedPtr<FJsonObject>& State);
    int32 PendingBattleChapter=-1,CurrentBattleChapter=-1;
    int32 PreloadedBattleChapter=-1;
    bool bBattleWorld=false;
    bool bStreamedBattleActive=false;
    bool bFieldCastWorld=false;
    bool bItemLaserBattleWorld=false;
    uint64 ItemLaserBattleShownSerial=0;
    TSharedPtr<FJsonObject> ActiveItemLaserReceipt;
    double LastPerfWallSeconds=-1.0;
    TArray<double> RecentFrameMs;
    int32 RecentFrameWriteIdx=0;
    bool bReturningFromBattle=false;
    bool bDeferLoadingOverlay=false;
    FName DeferLoadingScope=NAME_None;
    float PendingTravelElapsed=0.f;
    int32 LoadingOverlayShownCount=0;
    void ShowLoadingOverlay(FName Scope,bool bCanCancel);
    void HideLoadingOverlay();
    void ReleaseAllChapterBattleScopes();
    void CleanupStreamedBattleBeforeTravel();
    bool TryActivateStreamedBattle(const FString& BattleLevelPath);
    bool TryReturnFromStreamedBattleToTactical(const TSharedPtr<FJsonObject>& State);
    void UpdateBattlePreviewWarmup(float Dt);
    float BattlePreviewPollClock=0.f;
    FString LastBattlePreviewKey;
    void EnterBattleWorld(const TSharedPtr<FJsonObject>& State);
    void EnterLaserItemBattleWorld(const TSharedPtr<FJsonObject>& State,const TSharedPtr<FJsonObject>& Receipt);
    void CaptureBattleCasualties();
    TMap<int32,FPendingMapCasualty> PreBattleLiveUnits;
    TArray<FPendingMapCasualty> PendingBattleCasualties;
    TSet<int32> MapSpellHandledDeaths;
    int32 PendingTacticalMap=-1;
    TSharedPtr<class SWidget> LoadingOverlay;
    void StartPreparedCampaign();
    void ReviewTick(float Dt);
    FString ReviewDir;
    float ReviewClock=0;
    int64 ReviewRequestId=-1;
    TArray<TSharedPtr<FJsonValue>> ReviewCapturePlan;
#if !UE_BUILD_SHIPPING
    bool bReviewRecordVideo=false;
    bool bReviewRecordStarted=false;
    bool bReviewRecordSkipPng=false;
    bool bReviewRecordAutoAudio=false;
    FString ReviewRecordPrefix;
    FString ReviewRecordDomain;
    int32 ReviewRecordIndex=0;
    int32 ReviewRecordMaxFrames=300;
    int32 ReviewRecordActingSide=-1;
    uint64 ReviewRecordLastFrame=0;
    double ReviewRecordTargetSerial=-1;
#endif
};
