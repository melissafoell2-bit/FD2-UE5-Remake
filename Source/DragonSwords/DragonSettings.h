#pragma once
#include "CoreMinimal.h"
#include "Subsystems/GameInstanceSubsystem.h"
#include "Containers/Ticker.h"
#include "DragonSettings.generated.h"

UCLASS()
class UDragonSettings : public UGameInstanceSubsystem
{
    GENERATED_BODY()
public:
    virtual void Initialize(FSubsystemCollectionBase& Collection)override;
    virtual void Deinitialize()override;
    TSharedPtr<class FJsonObject> Schema;
    TMap<FString,int32> Values;
    void Open(TFunction<void()> OnClose={});
    void Close();
    bool IsOpen()const{return Widget.IsValid();}
    bool IsClosing()const{return bClosing;}
    void Apply(const TMap<FString,int32>& NewValues,bool Video=true,bool Persist=true);
    float MusicGain()const;
    float SfxGain()const;
    float TextSpeed()const;
    void PlayCue(const FString& Name,float PreviewGain=-1);
    TSharedRef<class FJsonObject> Diagnostics()const;
private:
    UPROPERTY() TMap<FString,TObjectPtr<class USoundBase>> Cues;
    TSharedPtr<class SWidget> Widget;
    TWeakPtr<class SWidget> PreviousFocus;
    TFunction<void()> Closed;
    bool bPreviouslyPaused=true;
    bool bClosing=false;
    double CloseStarted=0;
    FTSTicker::FDelegateHandle CloseTicker;
    void FinishClose();
};
