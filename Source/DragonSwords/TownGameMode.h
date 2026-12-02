#pragma once
#include "CoreMinimal.h"
#include "GameFramework/GameModeBase.h"
#include "TownGameMode.generated.h"

// A view over FFd2DosTown. All input goes back to the original town caller.
UCLASS()
class ATownGameMode : public AGameModeBase
{
    GENERATED_BODY()
public:
    ATownGameMode();
    virtual void StartPlay()override;
    virtual void Tick(float DeltaSeconds)override;
    virtual void EndPlay(const EEndPlayReason::Type Reason)override;
    TSharedRef<FJsonObject> Diagnostics()const;
    bool Input(const FKey& Key,bool Shift=false,bool Ctrl=false,bool Alt=false);
    void Pointer(FVector2D OriginalPosition,bool Click);
    bool AdvancePresentation(float& RuleDelta);
    bool bRevivalPresenting=false;
    double RevivalVisual=0,RevivalSourceId=-1,RevivalReturnAt=-10;
    static constexpr double RevivalDuration=165./39.;
    static constexpr double PromotionNunDuration=112./39.,PromotionDuration=PromotionNunDuration+3.85;
    bool bPromotionPresenting=false,bPromotionBandCue=false;
    double PromotionVisual=0,PromotionSourceId=-1,PromotionReturnAt=-10;
    int32 PromotionOldForm=-1,PromotionNewForm=-1,PromotionOldJob=-1,PromotionNewJob=-1;
    int32 PreparedPromotionOld=-1,PreparedPromotionNew=-1;
    FString PromotionPrompt;
    TSharedPtr<FJsonObject> State,PreviousState,Place;
    FString Error,PlaceKey;
    double Clock=0,PageAt=0,SelectionAt=0,ScrollAt=0,MessageAt=0,GoldAt=-10,RevivalAt=-10,PromotionAt=-10;
    int32 PreviousSelection=0,PreviousFirst=0;
    double DeploymentAt=0;
    TMap<int32,double> DeploymentToggles;
    FString GoldBefore;
    bool bReady=false;
    float Fade=1;
    float BaseFocalLength=0.f,CameraZoom=1.f;
    void ApplyCamera16x9();
private:
    TSharedPtr<class SWidget> Hud;
    TWeakObjectPtr<class ACineCameraActor> Camera;
    TWeakObjectPtr<class ASkeletalMeshActor> Leader;
    UPROPERTY() TArray<TObjectPtr<class ULevelSequencePlayer>> Players;
    int32 CacheOriginal=-1,StableFrames=0,AudioGlyphs=0;
    FString AudioTextKey;
    bool bCacheReset=false;
    void RefreshState();
};
