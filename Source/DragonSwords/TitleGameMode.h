#pragma once

#include "CoreMinimal.h"
#include "GameFramework/GameModeBase.h"
#include "TitleGameMode.generated.h"

class STitleMenu;
class ACameraActor;
class APointLight;
class UMaterialParameterCollection;
class USoundBase;
class UAudioComponent;
class UTexture2D;
class FJsonObject;

// 开始画面：固定机位轻微漂移 + 炭火随呼吸明暗 + 菜单 + 声效 + 录制 / 帧率测试开关
UCLASS()
class ATitleGameMode : public AGameModeBase
{
	GENERATED_BODY()

public:
	ATitleGameMode();
	virtual void StartPlay() override;
	virtual void Tick(float DeltaSeconds) override;
	virtual void EndPlay(const EEndPlayReason::Type Reason) override;

	void PlayCue(const FString& Name);
    void ActivateSelection(int32 Selection);
    void ClosePanel();
    void ApplyAudio();
    TSharedRef<FJsonObject> Diagnostics() const;

private:
	struct FHeatLight { TWeakObjectPtr<APointLight> Light; float Base = 0.f; float Phase = 0.f; };
	UPROPERTY() TObjectPtr<UMaterialParameterCollection> Mpc;
	UPROPERTY() TObjectPtr<UTexture2D> PlatesTex;
	UPROPERTY() TObjectPtr<UAudioComponent> Music;
	UPROPERTY() TMap<FString, TObjectPtr<USoundBase>> Cues;
	TWeakObjectPtr<ACameraActor> Cam;
	FVector CamBase = FVector::ZeroVector;
	TArray<FHeatLight> Heat;
	TSharedPtr<STitleMenu> Menu;
    TSharedPtr<class SWidget> Panel;
    TSharedPtr<class SWidget> WarmupOverlay;
    bool bRenderReady=false;
    int32 SwordFireCardCount = 0;
    int32 DragonFireCardCount = 0;
    int32 PlateActorCount = 0;
    FString ActivePanelMode = TEXT("none");

	bool bRecord = false, bNoMenu = false, bAuto = false;
	float QuitAfter = 0.f, Clock = 0.f;
	int32 RecordFrame = 0, AutoIndex = 0, Warmup = 0;
	FString ShotAt;
	float ShotTime = -1.f;
};
