#pragma once
#include "CoreMinimal.h"
#include "Subsystems/GameInstanceSubsystem.h"
#include "Styling/SlateBrush.h"
#include "DragonDamageRaster.h"
#include "DragonUiResources.generated.h"

struct FDragonCrispUiMipData
{
    int32 Width=0;
    int32 Height=0;
    int32 LogicalWidth=0;
    int32 LogicalHeight=0;
    EPixelFormat PixelFormat=PF_B8G8R8A8;
    TArray64<uint8> BGRA;
};

bool DragonDecodeCrispUiContainerBytes(TConstArrayView<uint8> Bytes,TArray<FDragonCrispUiMipData>& OutMips,FString& OutError);

UCLASS()
class UDragonUiResources : public UGameInstanceSubsystem
{
    GENERATED_BODY()
public:
    virtual void Initialize(FSubsystemCollectionBase& Collection)override;
    virtual void Deinitialize()override;
    const FSlateBrush* CommandBrush(int32 Id,bool Enabled,bool Selected,int32 Frame)const;
    const FSlateBrush* ThemeBrush(const FString& Name)const;
    const FSlateBrush* DamageNumber(int32 Value,int32 Size,bool Healing=false);
    bool DamageNumbersReady()const{return DamageFaces.Num()==40;}
    void ReleaseDamageNumbers();
    int64 GetDamageTextureCreateCount()const{return DamageTextureCreateCount;}
    void ResetDamageTexturePerfCounter(){DamageTextureCreateCount=0;}
    const FSlateBrush* CommandLabelBrush(int32 Id)const;
    FString CommandLabel(int32 Id)const;
    FString String(int32 Id)const;
    FString ItemName(int32 Id)const;
    FString SpellName(int32 Id)const;
    FString Tokens(const TArray<TSharedPtr<FJsonValue>>& Values)const;
    static FString ReflowDialogue(const FString& Source);
    void PrepareTownResources(const TSharedPtr<FJsonObject>& Town);
    void PrepareItemKindIcons();
    const FSlateBrush* TownBrush(const FString& Name)const;
    void ReleaseTownResources();
    bool PreparePromotionBand();
    bool ValidatePromotionBand(FString& Error)const;
    bool PreparePromotionResources(int32 OldForm,int32 NewForm);
    void UpdatePromotionBand(double Time,double Open);
    const FSlateBrush* PromotionBand()const;
    const TArray<TSharedPtr<FJsonValue>>& PromotionStars()const;
    UTexture2D* SystemPortrait(int32 Frame)const;
    void PrepareInformationPortrait(int32 Form);
    const FSlateBrush* InformationPortrait(bool Closed)const;
    void PrepareDialoguePortrait(int32 Form,bool Top);
    void PrewarmDialoguePortraitsForForms(TConstArrayView<int32> Forms);
    void CollectDialoguePortraitPackagesForForms(TConstArrayView<int32> Forms,TArray<FSoftObjectPath>& OutPackages)const;
    bool WarmCachedPortraitTextures(int32 MaxToCreate=8,bool bWaitAsync=false);
    void EvictCachedPortraits();
    UTexture2D* DialoguePortrait(int32 Frame)const;
    int64 GetSyncPortraitLoadObjectCount()const{return SyncPortraitLoadObjectCount;}
    int64 GetSyncPortraitCmipDecodeCount()const{return SyncPortraitCmipDecodeCount;}
    void ResetPortraitPerfCounters(){SyncPortraitLoadObjectCount=0;SyncPortraitCmipDecodeCount=0;}
private:
    UTexture2D* LoadUiTextureCachedOrPrebaked(const FString& Filename,FIntPoint* OutLogicalSize=nullptr);
    UPROPERTY() TMap<FString,TObjectPtr<class UTexture2D>> CachedPortraitTextures;
    TMap<FString,FIntPoint> CachedLogicalSizes;
    TArray<FString> PendingWarmCmipQueue;
    int64 SyncPortraitLoadObjectCount=0;
    int64 SyncPortraitCmipDecodeCount=0;
    int64 DamageTextureCreateCount=0;
    TArray<uint8> DamageGlyphBank;
    TArray<DragonDamageRaster::Face> DamageFaces;
    TMap<FIntPoint,FSlateBrush> DamageBrushes;
    UPROPERTY() TArray<TObjectPtr<class UTexture2D>> DamageTextures;
    void LoadTownImage(const FString& File);
    UPROPERTY() TObjectPtr<class UMaterialInstanceDynamic> PromotionMaterial;
    FSlateBrush PromotionBandBrush;
    TSharedPtr<FJsonObject> TownManifest;
    TMap<FString,FSlateBrush> TownFiles;
    UPROPERTY() TArray<TObjectPtr<class UTexture2D>> TownTextures;
    TSharedPtr<FJsonObject> Data;
    TSharedPtr<FJsonObject> PortraitManifest;
    TSharedPtr<FJsonObject> DialogueManifest;
    FString DialogueKey;
    UPROPERTY() TArray<TObjectPtr<class UTexture2D>> DialogueTextures;
    int32 InformationForm=-1;
    UPROPERTY() TArray<TObjectPtr<class UTexture2D>> InformationTextures;
    TArray<FSlateBrush> InformationBrushes;
    TMap<FString,FSlateBrush> Brushes;
    UPROPERTY() TArray<TObjectPtr<class UTexture2D>> Textures;
    UPROPERTY() TArray<TObjectPtr<class UTexture2D>> SystemPortraits;
    mutable FCriticalSection PredecodedMutex;
    TMap<FString,TSharedPtr<TArray<FDragonCrispUiMipData>,ESPMode::ThreadSafe>> PredecodedPortraits;
    TSet<FString> PendingPredecodePaths;
    int32 PrewarmGeneration=0;
};
