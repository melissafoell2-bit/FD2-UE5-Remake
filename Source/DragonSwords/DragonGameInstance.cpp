#include "DragonGameInstance.h"
#include "DragonBattleStageManager.h"
#include "TownGameMode.h"
#include "DragonSettings.h"
#include "DragonMusic.h"
#include "DragonSfx.h"
#include "DragonUiResources.h"
#include "Kismet/GameplayStatics.h"
#include "Components/AudioComponent.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "Misc/FileHelper.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformMisc.h"
#include "UnrealClient.h"
#include "DragonResidencySubsystem.h"
#include "DragonRenderReadiness.h"
#include "DragonUnitStatusVfx.h"
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "DragonCanvas.h"
#include "Widgets/SLeafWidget.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"
#include "Widgets/Notifications/SProgressBar.h"
#include "Widgets/Input/SButton.h"
#include "StoryDirector.h"
#include "TitleGameMode.h"
#include "EngineUtils.h"
#include "Serialization/JsonSerializer.h"
#include "Misc/PackageName.h"
#include "Engine/AssetManager.h"
#include "AssetRegistry/IAssetRegistry.h"
#include "BattleDirector.h"
#include "RHI.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformMemory.h"

namespace {
class SDragonLoading : public SLeafWidget
{
public:
    SLATE_BEGIN_ARGS(SDragonLoading){} SLATE_ARGUMENT(UDragonGameInstance*,Game) SLATE_ARGUMENT(FName,Scope) SLATE_ARGUMENT(bool,CanCancel) SLATE_END_ARGS()
    void Construct(const FArguments& A){Game=A._Game;Scope=A._Scope;bCanCancel=A._CanCancel;}
    virtual FVector2D ComputeDesiredSize(float)const override{return {1920,1080};}
    virtual bool SupportsKeyboardFocus()const override{return true;}
    virtual void Tick(const FGeometry& G,double T,float Dt)override
    {SLeafWidget::Tick(G,T,Dt);if(!bFocused){bFocused=true;FSlateApplication::Get().SetKeyboardFocus(SharedThis(this));}}
    virtual FReply OnKeyDown(const FGeometry&,const FKeyEvent& E)override
    {if(bCanCancel&&E.GetKey()==EKeys::Escape)Game->CancelPreparation();return FReply::Handled();}
    virtual int32 OnPaint(const FPaintArgs&,const FGeometry& G,const FSlateRect&,FSlateWindowElementList& Out,int32 L,const FWidgetStyle&,bool)const override
    {
        FDragonCanvas C(G,Out,L,Game->GetSubsystem<UDragonUiResources>());const float X=(C.W-900)*.5f,Y=420;
        C.Rect(0,0,C.W,1080,FLinearColor(0,0,0,.96),0);C.Panel(TEXT("loading_panel"),X,Y);
        C.Text(X+450,Y+36,Game->FlowError.IsEmpty()?TEXT("正在載入……"):Game->FlowError,32,C.RGB(244,248,255),true,false,.5);
        const float P=Game->GetSubsystem<UDragonResidencySubsystem>()->Progress(Scope);
        C.Image(TEXT("settings_bar_empty"),X+273,Y+118);
        Out.PushClip(FSlateClippingZone(C.Geo(X+273,Y+118,354*P,18)));C.Image(TEXT("settings_bar_full"),X+273,Y+118);Out.PopClip();
        if(bCanCancel)C.Text(X+450,Y+180,TEXT("取消 返回標題"),24,C.RGB(150,166,196),false,false,.5);
        return L+10;
    }
    UDragonGameInstance* Game=nullptr;FName Scope;bool bCanCancel=false,bFocused=false;
};
}

void UDragonGameInstance::Init()
{
    GAreScreenMessagesEnabled = false;
    SetExternalPresentation(true);
    SetRulesPaused(true);
    Super::Init();
}
void UDragonGameInstance::ApplyAdaptiveStreamingPoolSize()
{
    if(!GDynamicRHI || IsRunningCommandlet())return;
    FTextureMemoryStats MemStats;
    RHIGetTextureMemoryStats(MemStats);
    const int64 DedicatedMB=MemStats.DedicatedVideoMemory/(1024ll*1024ll);
    const int64 SystemRamMB=static_cast<int64>(FPlatformMemory::GetStats().TotalPhysical)/(1024ll*1024ll);
    // Apple Silicon unified memory caps at 25% of physical RAM; discrete GPUs use dedicated VRAM.
    const int64 EffectiveVramMB=(DedicatedMB>0)?DedicatedMB:(SystemRamMB/4);
    int32 TargetPoolMB=3500;
    if(EffectiveVramMB>=24000)     TargetPoolMB=12000;
    else if(EffectiveVramMB>=15000)TargetPoolMB=7000;
    else if(EffectiveVramMB>=11000)TargetPoolMB=5000;
    if(IConsoleVariable* PoolVar=IConsoleManager::Get().FindConsoleVariable(TEXT("r.Streaming.PoolSize")))
    {
        PoolVar->Set(TargetPoolMB,ECVF_SetByProjectSetting);
        UE_LOG(LogTemp,Display,TEXT("DragonSwords AdaptivePool: DedicatedMB=%lld SystemRamMB=%lld EffectiveVramMB=%lld -> r.Streaming.PoolSize=%d"),
            DedicatedMB,SystemRamMB,EffectiveVramMB,TargetPoolMB);
    }
}
void UDragonGameInstance::OnStart()
{
    Super::OnStart();
    GAreScreenMessagesEnabled = false;
    ApplyAdaptiveStreamingPoolSize();
    FString RegistryText;FFileHelper::LoadFileToString(RegistryText,*(FPaths::ProjectContentDir()/TEXT("Remake/Data/tactical-registry.json")));
    FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(RegistryText),TacticalRegistry);
    FFileHelper::LoadFileToString(RegistryText,*(FPaths::ProjectContentDir()/TEXT("Remake/Data/battle-environments.json")));
    FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(RegistryText),BattleRegistry);
    LazyDataRegistry.Initialize(FPaths::ProjectContentDir()/TEXT("Remake/Data"),FlowError);
    if(FFileHelper::LoadFileToString(RegistryText,*(FPaths::ProjectContentDir()/TEXT("Remake/Data/places.json"))))
        FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(RegistryText),PlacesRegistry);
    if(FFileHelper::LoadFileToString(RegistryText,*(FPaths::ProjectContentDir()/TEXT("Remake/Data/sky-key.json"))))
        FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(RegistryText),SkyKeyData);
    if(FFileHelper::LoadFileToString(RegistryText,*(FPaths::ProjectContentDir()/TEXT("Remake/Data/ending-data.json"))))
        FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(RegistryText),EndingData);
    CameraPolicy.Load(FPaths::ProjectContentDir()/TEXT("Remake/Data"),FlowError);
    int32 CameraSeed=int32(FPlatformTime::Cycles());
    if(FParse::Param(FCommandLine::Get(),TEXT("DragonComponentAudit")))
        FParse::Value(FCommandLine::Get(),TEXT("DragonReviewCameraSeed="),CameraSeed);
    CameraPolicy.SetSeed(CameraSeed);
    AttackVariantPolicy.SetSeed(int32(FPlatformTime::Cycles())^0x4154544B);
    const FString CmdLine = FCommandLine::Get();
    const bool bApplyVideoOnBoot = !FParse::Param(*CmdLine, TEXT("RenderOffscreen")) &&
                                   !CmdLine.Contains(TEXT("DragonSmoke=")) &&
                                   !CmdLine.Contains(TEXT("DragonReview=")) &&
                                   !CmdLine.Contains(TEXT("-ResX="));
    auto* Settings=GetSubsystem<UDragonSettings>();Settings->Apply(Settings->Values,bApplyVideoOnBoot,false);
    FParse::Value(FCommandLine::Get(),TEXT("DragonSmoke="),SmokeDir);
    FParse::Value(FCommandLine::Get(),TEXT("DragonReview="),ReviewDir);
    if(!SmokeDir.IsEmpty())IFileManager::Get().MakeDirectory(*SmokeDir,true);
    FlowHandle=FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateUObject(this,&UDragonGameInstance::FlowTick));
}
void UDragonGameInstance::Shutdown()
{
    FTSTicker::GetCoreTicker().RemoveTicker(FlowHandle);
    CleanupStreamedBattleBeforeTravel();
    HideLoadingOverlay();
    PhaseBannerUi.ReleaseResources();
    Super::Shutdown();
}
void UDragonGameInstance::CleanupStreamedBattleBeforeTravel()
{
    if(UWorld* W=GetWorld(); W && !W->bIsTearingDown)
    {
        TArray<ABattleDirector*> Directors;
        for(TActorIterator<ABattleDirector> It(W);It;++It)Directors.Add(*It);
        for(ABattleDirector* Dir:Directors)if(IsValid(Dir))Dir->Destroy();
    }
    bStreamedBattleActive=false;
    if(auto* StageMgr=GetSubsystem<UDragonBattleStageManager>())
    {
        StageMgr->UnloadBattleSublevel();
    }
}
bool UDragonGameInstance::TryActivateStreamedBattle(const FString& BattleLevelPath)
{
    UWorld* W=GetWorld();
    auto* StageMgr=GetSubsystem<UDragonBattleStageManager>();
    if(!W||!StageMgr||!StageMgr->CanUseStreamedBattle(W,BattleLevelPath))
    {
        return false;
    }
    AStoryDirector* TacticalDirector=nullptr;
    for(TActorIterator<AStoryDirector> It(W);It;++It)
    {
        if(It->bTactical){TacticalDirector=*It;break;}
    }
    if(!TacticalDirector)
    {
        return false;
    }
    if(!StageMgr->ActivateBattleStage(W,BattleLevelPath,TacticalDirector))
    {
        return false;
    }
    PendingBattleChapter=-1;
    bBattleWorld=true;
    bStreamedBattleActive=true;
    HideLoadingOverlay();
    LastBattlePreviewKey.Empty();
    FActorSpawnParameters SpawnParams;
    SpawnParams.SpawnCollisionHandlingOverride=ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
    ABattleDirector* Director=W->SpawnActor<ABattleDirector>(ABattleDirector::StaticClass(),FVector::ZeroVector,FRotator::ZeroRotator,SpawnParams);
    if(!Director)
    {
        bStreamedBattleActive=false;
        bBattleWorld=false;
        StageMgr->DeactivateBattleStageAndRestoreTactical(W,TacticalDirector);
        return false;
    }
    return true;
}
bool UDragonGameInstance::TryReturnFromStreamedBattleToTactical(const TSharedPtr<FJsonObject>& State)
{
    if(!bStreamedBattleActive)return false;
    UWorld* W=GetWorld();
    auto* StageMgr=GetSubsystem<UDragonBattleStageManager>();
    if(!W||!StageMgr||!StageMgr->IsBattleStageActive()||!State)
    {
        return false;
    }
    const int32 Map=DesiredTacticalMap(State);
    const auto Data=TacticalMapData(Map);
    if(!Data)return false;
    const FString DesiredLevel=Data->GetStringField(TEXT("level"));
    const FString CurrentPkg=UWorld::RemovePIEPrefix(W->GetOutermost()->GetName());
    if(CurrentPkg!=DesiredLevel)
    {
        return false;
    }
    AStoryDirector* TacticalDirector=nullptr;
    for(TActorIterator<AStoryDirector> It(W);It;++It)
    {
        if(It->bTactical){TacticalDirector=*It;break;}
    }
    if(!TacticalDirector)return false;

    // 1. Destroy the active ABattleDirector first so EndPlay cleans up combatants,
    //    owned sequence actors, VFX, Battle HUD, and restores authored sublevel camera/cards.
    TArray<ABattleDirector*> Directors;
    for(TActorIterator<ABattleDirector> It(W);It;++It)Directors.Add(*It);
    for(ABattleDirector* Dir:Directors)if(IsValid(Dir))Dir->Destroy();

    bBattleWorld=false;
    bFieldCastWorld=false;
    bItemLaserBattleWorld=false;
    bStreamedBattleActive=false;
    PendingBattleChapter=-1;
    bReturningFromBattle=false;
    HideLoadingOverlay();

    // Keep MapSpell dependencies resident while bMapCastPlaying is active; otherwise release per-battle scope.
    auto* Residency=GetSubsystem<UDragonResidencySubsystem>();
    if(!bMapCastPlaying)
    {
        Residency->Release(TEXT("BattleAssets"));
    }
    Residency->Release(TEXT("BattleWorld"));

    // 2. Mute battle sublevel & restore tactical stage + director + HUD + camera in-place.
    StageMgr->DeactivateBattleStageAndRestoreTactical(W,TacticalDirector);

    const int32 TacticalChapter=Data->GetIntegerField(TEXT("chapter"));
    const bool bTrueEndingMaraField=(Map==30 && State->GetIntegerField(TEXT("outcome"))!=0);
    if(bTrueEndingMaraField)
        GetSubsystem<UDragonMusic>()->Play(TEXT("ending_true"),0.25f);
    else
        GetSubsystem<UDragonMusic>()->Play(FString::Printf(TEXT("ch%02d"),FMath::Clamp(TacticalChapter,1,30)));
    if(Music)Music->FadeOut(.4f,0);

    SetRulesPaused(MapCastBusy()||TurnPoisonBusy());
    return true;
}
void UDragonGameInstance::TravelToLevel(FName Level,const FString& Options)
{
    CleanupStreamedBattleBeforeTravel();
    HideLoadingOverlay();
    PhaseBannerUi.ClearGpuMosaicTarget();
    UGameplayStatics::OpenLevel(this,Level,true,Options);
}
void UDragonGameInstance::NotifyRenderReadinessComplete(FName Scope)
{
    (void)Scope;
}
void UDragonGameInstance::ShowLoadingOverlay(FName Scope,bool bCanCancel)
{
    HideLoadingOverlay();
    bDeferLoadingOverlay=false;
    DeferLoadingScope=NAME_None;
    LoadingOverlay=SNew(SDragonLoading).Game(this).Scope(Scope).CanCancel(bCanCancel);
    if(GEngine && GEngine->GameViewport)
    {
        GEngine->GameViewport->AddViewportWidgetContent(LoadingOverlay.ToSharedRef(),100);
        ++LoadingOverlayShownCount;
    }
}
void UDragonGameInstance::HideLoadingOverlay()
{
    bDeferLoadingOverlay=false;
    DeferLoadingScope=NAME_None;
    if(LoadingOverlay && GEngine && GEngine->GameViewport)
        GEngine->GameViewport->RemoveViewportWidgetContent(LoadingOverlay.ToSharedRef());
    LoadingOverlay.Reset();
}
void UDragonGameInstance::ReleaseAllChapterBattleScopes()
{
    auto* Residency=GetSubsystem<UDragonResidencySubsystem>();
    Residency->Release(TEXT("TacticalWorld"));
    Residency->Release(TEXT("TacticalChapterAssets"));
    Residency->Release(TEXT("ChapterBattleAssets"));
    Residency->Release(TEXT("BattleWarmPreview"));
    Residency->Release(TEXT("BattleWorld"));
    Residency->Release(TEXT("BattleAssets"));
    LastBattlePreviewKey.Empty();
    PreloadedBattleChapter=-1;
}

FString UDragonGameInstance::BeginCampaign(const FString& Difficulty)
{
    if(!PreparingDifficulty.IsEmpty())return {};
    if(Difficulty!=TEXT("normal") && Difficulty!=TEXT("beginner") && Difficulty!=TEXT("easy"))return TEXT("未知难度");
    FlowError.Empty();PreparingDifficulty=Difficulty;
    auto* Residency=GetSubsystem<UDragonResidencySubsystem>();
    Residency->RequestManifest(TEXT("Opening"),TEXT("opening-preload.json"),EDragonResidencyTier::Chapter);
    TArray<FSoftObjectPath> BootStoryAssets={
        FSoftObjectPath(TEXT("/Game/Prologue/Audio/S_Entry95.S_Entry95")),
        FSoftObjectPath(TEXT("/Game/Prologue/UI/T_PanelL.T_PanelL")),
        FSoftObjectPath(TEXT("/Game/Prologue/UI/T_PanelR.T_PanelR")),
        FSoftObjectPath(TEXT("/Game/Prologue/UI/T_Arrow.T_Arrow")),
        FSoftObjectPath(TEXT("/Game/Prologue/UI/T_TitleBand.T_TitleBand")),
        FSoftObjectPath(TEXT("/Engine/BasicShapes/Sphere.Sphere")),
        FSoftObjectPath(TEXT("/Engine/BasicShapes/Cylinder.Cylinder")),
        FSoftObjectPath(TEXT("/Engine/BasicShapes/Plane.Plane"))
    };
    Residency->Request(TEXT("StoryCommonUI"),BootStoryAssets,EDragonResidencyTier::Global,40);
    ShowLoadingOverlay(TEXT("Opening"),true);
    return {};
}
void UDragonGameInstance::CancelPreparation()
{
    PreparingDifficulty.Empty();
    GetSubsystem<UDragonResidencySubsystem>()->Release(TEXT("Opening"));
    HideLoadingOverlay();
    if(GetWorld())if(auto* Title=GetWorld()->GetAuthGameMode<ATitleGameMode>())Title->ClosePanel();
}
void UDragonGameInstance::StartPreparedCampaign()
{
    const FString Difficulty=PreparingDifficulty;PreparingDifficulty.Empty();
    ReleaseAllChapterBattleScopes();
    bReturningFromBattle=false;
    FlowError=StartCampaign(Difficulty);
    if(!FlowError.IsEmpty()){HideLoadingOverlay();return;}
    SpellReceipt.Reset();SpellCaster.Reset();bMapCastPlaying=false;bTurnPoisonPlaying=false;PoisonTargets.Reset();bMapTeleportPlaying=false;TeleportTarget={};
    bItemLaserBattleWorld=false;ItemLaserBattleShownSerial=0;ActiveItemLaserReceipt.Reset();
    PhaseBannerUi.Reset();
    PreBattleLiveUnits.Reset();PendingBattleCasualties.Reset();MapSpellHandledDeaths.Reset();
    bEndingActive=false;bTrueEnding=false;bPendingEndingLoad=false;bTheEndVisible=false;EndingStage.Empty();EndingPartySnapshot.Reset();
    bOpening=true; bOpeningVisualComplete=false; PendingStep=-1; Fade=1; MusicSpan=-2;
    GetSubsystem<UDragonMusic>()->Play(TEXT("prologue"));
    TravelToLevel(TEXT("/Game/Prologue/Maps/L_P32"),TEXT("game=/Script/DragonSwords.PrologueGameMode"));
}
void UDragonGameInstance::FinishOpening()
{
    bOpeningVisualComplete=true;
    if(CampaignReady()) EnterTacticalMap();
}
bool UDragonGameInstance::FlowTick(float Dt)
{
    {
        const double NowWall=FPlatformTime::Seconds();
        if(LastPerfWallSeconds>0.0)
        {
            const double FrameMs=(NowWall-LastPerfWallSeconds)*1000.0;
            if(FrameMs>=0.2 && FrameMs<=1000.0)
            {
                constexpr int32 WindowSize=60;
                if(RecentFrameMs.Num()<WindowSize)RecentFrameMs.Add(FrameMs);
                else RecentFrameMs[RecentFrameWriteIdx]=FrameMs;
                RecentFrameWriteIdx=(RecentFrameWriteIdx+1)%WindowSize;
            }
        }
        LastPerfWallSeconds=NowWall;
    }
    ReviewTick(Dt);
    if(Music)Music->SetVolumeMultiplier(GetSubsystem<UDragonSettings>()->MusicGain());
    if(!PreparingDifficulty.IsEmpty())
    {
        auto* Residency=GetSubsystem<UDragonResidencySubsystem>();
        FlowError=Residency->Error(TEXT("Opening"));
        if(Residency->IsReady(TEXT("Opening")))StartPreparedCampaign();
    }
    if(bPendingEndingLoad)
    {
        auto* Residency=GetSubsystem<UDragonResidencySubsystem>();
        FlowError=Residency->Error(TEXT("Ending"));
        if(Residency->IsReady(TEXT("Ending")))
        {
            bPendingEndingLoad=false;
            PendingTacticalMap=-1;PendingBattleChapter=-1;PendingPlaceKey.Empty();CurrentPlaceKey.Empty();
            bPlaceWorld=false;bBattleWorld=false;bFieldCastWorld=false;bItemLaserBattleWorld=false;ActiveItemLaserReceipt.Reset();bReturningFromBattle=false;
            ReleaseAllChapterBattleScopes();
            Residency->Release(TEXT("Place"));
            Residency->ReleaseTier(EDragonResidencyTier::Transient);
            EndingStage=TEXT("golden_castle");PendingStep=0;Fade=1.f;
            GetSubsystem<UDragonMusic>()->Play(bTrueEnding?TEXT("ending_true"):TEXT("ending_normal"));
            const FString EndingLevel=EndingData?EndingData->GetStringField(TEXT("ending_level")):TEXT("/Game/Story/Maps/L_Ending");
            TravelToLevel(FName(*EndingLevel),TEXT("game=/Script/DragonSwords.PrologueGameMode"));
        }
        return true;
    }
    if(bEndingActive)return true;
    if(!PendingPlaceKey.IsEmpty())
    {
        auto* Residency=GetSubsystem<UDragonResidencySubsystem>();FlowError=Residency->Error(TEXT("Place"));
        if(Residency->IsReady(TEXT("Place")))
        {
            CurrentPlaceKey=PendingPlaceKey;PendingPlaceKey.Empty();bPlaceWorld=true;bReturningFromBattle=false;
            ReleaseAllChapterBattleScopes();
            Residency->ReleaseTier(EDragonResidencyTier::Transient);
            const FString Level=PlaceData()->GetStringField(TEXT("level"));
            TravelToLevel(FName(*Level),TEXT("game=/Script/DragonSwords.TownGameMode"));
        }
    }
    if(OriginalTownVisible())
    {if(PendingPlaceKey.IsEmpty()&&(!bPlaceWorld||CurrentPlaceKey!=DesiredPlaceKey()))EnterPlaceWorld();}
    else if(bPlaceWorld&&PendingPlaceKey.IsEmpty())EnterTacticalMap();
    if(PendingTacticalMap>=0)
    {
        auto* Residency=GetSubsystem<UDragonResidencySubsystem>();
        const FString ErrA=Residency->Error(TEXT("TacticalChapterAssets")),ErrW=Residency->Error(TEXT("TacticalWorld"));
        FlowError=!ErrA.IsEmpty()?ErrA:ErrW;
        if(Residency->IsReady(TEXT("TacticalChapterAssets")) && Residency->IsReady(TEXT("TacticalWorld")))
        {
            const FString Level=TacticalMapData(PendingTacticalMap)->GetStringField(TEXT("level"));
            PendingTacticalMap=-1;
            // Release outgoing BattleWorld / Place / Opening BEFORE OpenLevel to prevent World Memory Leak.
            Residency->Release(TEXT("Opening"));
            Residency->Release(TEXT("Place"));
            Residency->Release(TEXT("BattleWorld"));
            Residency->Release(TEXT("BattleAssets"));
            Residency->ReleaseTier(EDragonResidencyTier::Transient);
            TravelToLevel(FName(*Level),TEXT("game=/Script/DragonSwords.TacticalGameMode"));
        }
        else if(bDeferLoadingOverlay)
        {
            PendingTravelElapsed+=Dt;
            if(!FlowError.IsEmpty() || PendingTravelElapsed>=2.5f)
                ShowLoadingOverlay(DeferLoadingScope.IsNone()?FName(TEXT("TacticalWorld")):DeferLoadingScope,false);
        }
    }
    if(PendingBattleChapter>=0)
    {
        auto* Residency=GetSubsystem<UDragonResidencySubsystem>();
        auto* StageMgr=GetSubsystem<UDragonBattleStageManager>();
        const FString BattleLevel=BattleEnvironmentData()?BattleEnvironmentData()->GetStringField(TEXT("level")):FString();
        const bool bUseStreamed=StageMgr && StageMgr->CanUseStreamedBattle(GetWorld(),BattleLevel);
        const FString ErrA=Residency->Error(TEXT("BattleAssets")),ErrW=bUseStreamed?FString():Residency->Error(TEXT("BattleWorld"));
        FlowError=!ErrA.IsEmpty()?ErrA:ErrW;
        if(bUseStreamed)
        {
            if(Residency->IsReady(TEXT("BattleAssets")))
            {
                if(!TryActivateStreamedBattle(BattleLevel))
                {
                    // Defensive fallback: unload sublevel and fall back to P0 OpenLevel.
                    StageMgr->UnloadBattleSublevel();
                    FString LevelObj=BattleLevel;
                    if(!LevelObj.Contains(TEXT(".")))LevelObj+=TEXT(".")+FPaths::GetBaseFilename(LevelObj);
                    Residency->Request(TEXT("BattleWorld"),{FSoftObjectPath(LevelObj)},EDragonResidencyTier::Combat,80);
                }
            }
            else if(bDeferLoadingOverlay)
            {
                PendingTravelElapsed+=Dt;
                if(!FlowError.IsEmpty() || PendingTravelElapsed>=2.5f)
                    ShowLoadingOverlay(DeferLoadingScope.IsNone()?FName(TEXT("BattleAssets")):DeferLoadingScope,false);
            }
        }
        else if(Residency->IsReady(TEXT("BattleAssets")) && Residency->IsReady(TEXT("BattleWorld")))
        {
            const FString Level=BattleLevel;
            PendingBattleChapter=-1;bBattleWorld=true;
            // Release ONLY TacticalWorld BEFORE OpenLevel (keep TacticalChapterAssets & ChapterBattleAssets resident!).
            Residency->Release(TEXT("TacticalWorld"));
            Residency->ReleaseTier(EDragonResidencyTier::Transient);
            LastBattlePreviewKey.Empty();
            TravelToLevel(FName(*Level),TEXT("game=/Script/DragonSwords.BattleGameMode"));
        }
        else if(bDeferLoadingOverlay)
        {
            PendingTravelElapsed+=Dt;
            if(!FlowError.IsEmpty() || PendingTravelElapsed>=2.5f)
                ShowLoadingOverlay(DeferLoadingScope.IsNone()?FName(TEXT("BattleWorld")):DeferLoadingScope,false);
        }
    }
    SmokeClock+=Dt;SmokeStageClock+=Dt;
    if(!SmokeDir.IsEmpty())
    {
        if(SmokeStage==0 && SmokeStageClock>4)
        {FScreenshotRequest::RequestScreenshot(SmokeDir/TEXT("01-title.png"),true,false);SmokeStage=1;SmokeStageClock=0;}
        else if(SmokeStage==1 && SmokeStageClock>2)
        {const FString Error=BeginCampaign(TEXT("normal"));FFileHelper::SaveStringToFile(Error,*(SmokeDir/TEXT("start-error.txt")));SmokeStage=2;SmokeStageClock=0;}
        else if(SmokeStage==2 && SmokeStageClock>10)
        {FScreenshotRequest::RequestScreenshot(SmokeDir/TEXT("02-opening.png"),true,false);SmokeStage=3;SmokeStageClock=0;}
        else if(SmokeStage==3 && !bOpening && CampaignReady() && SmokeStageClock>5)
        {FScreenshotRequest::RequestScreenshot(SmokeDir/TEXT("03-tactical.png"),true,false);FFileHelper::SaveStringToFile(GetDiagnosticsJson(),*(SmokeDir/TEXT("tactical-state.json")));SmokeStage=4;SmokeStageClock=0;}
        else if(SmokeStage==4 && SmokeStageClock>2)
        {FFileHelper::SaveStringToFile(SubmitCommandJson(TEXT("{\"action\":\"save\",\"slot\":3,\"pool\":\"field\"}")),*(SmokeDir/TEXT("save-result.json")));SmokeStage=5;SmokeStageClock=0;}
        else if(SmokeStage==5 && SmokeStageClock>2)
        {FFileHelper::SaveStringToFile(LoadCampaign(3,true),*(SmokeDir/TEXT("load-result.json")));SmokeStage=6;SmokeStageClock=0;}
        else if(SmokeStage==6 && SmokeStageClock>2)
        {FFileHelper::SaveStringToFile(GetDiagnosticsJson(),*(SmokeDir/TEXT("reload-state.json")));FPlatformMisc::RequestExit(false,TEXT("DragonSmokeDone"));}
        if(SmokeClock>600 || !RuntimeError().IsEmpty() || !FlowError.IsEmpty())
        {FFileHelper::SaveStringToFile(GetDiagnosticsJson(),*(SmokeDir/TEXT("failure-state.json")));FPlatformMisc::RequestExit(false,TEXT("DragonSmokeFailed"));}
    }
    if(bOpening)
    {
        // The visible director supplies the authored 3D opening. Advance the genuine B0 rule VM
        // behind it so party, events, map state and RNG come from the same source program.
        if(!RuntimeError().IsEmpty()) {FlowError=RuntimeError();SetRulesPaused(true);return true;}
        if(!CampaignReady())
        {
            ConfirmClock+=Dt;
            if(ConfirmClock>=.035f) {ConfirmClock=0;ConfirmCampaignDialogue();}
        }
        else if(bOpeningVisualComplete) EnterTacticalMap();
        else SetRulesPaused(true);
    }
    else
    {
        UpdateBattlePreviewWarmup(Dt);
        // Laser turret beam item (Item 79 / effect_kind=24): present the 3D battle scene FIRST
        // (form=113 firing its authored battle laser at the primary struck target), then fast-return
        // to the tactical map to play the full 3D tactical-map laser beam VFX across all targets along the ray.
        // Driven in FlowTick because UFd2DosGameInstance::Tick pauses DOS rules while ExternalItemActive() is true.
        if(PendingTacticalMap<0 && PendingBattleChapter<0 && PendingPlaceKey.IsEmpty() && !bPlaceWorld && !bFieldCastWorld)
        {
            const auto ItemRcpt=OriginalItemReceipt();
            const bool bNeedsLaserBattle=NeedsItemLaserBattleFirst(ItemRcpt);
            if(bNeedsLaserBattle || bItemLaserBattleWorld)
            {
                if(!bBattleWorld)
                {
                    if(bNeedsLaserBattle)
                    {
                        TSharedPtr<FJsonObject> State;
                        FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(GetDiagnosticsJson()),State);
                        if(State)EnterLaserItemBattleWorld(State,ItemRcpt);
                    }
                }
                else if(bItemLaserBattleWorld)
                {
                    TActorIterator<ABattleDirector> It(GetWorld());
                    if(It)
                    {
                        if(It->ItemLaserPlaybackFinished())
                        {
                            if(ActiveItemLaserReceipt)
                            {
                                ItemLaserBattleShownSerial=static_cast<uint64>(ActiveItemLaserReceipt->GetNumberField(TEXT("serial")));
                            }
                            bItemLaserBattleWorld=false;
                            ActiveItemLaserReceipt.Reset();
                            bReturningFromBattle=true;
                            EnterTacticalMap();
                        }
                        else
                        {
                            float StepDt=Dt;
                            It->AdvancePresentation(StepDt,nullptr);
                        }
                    }
                }
            }
        }
    }
    return true;
}
void UDragonGameInstance::DragonCommand(const FString& Json)
{const auto Reply=SubmitCommandJson(Json);UE_LOG(LogTemp,Display,TEXT("DragonCommand: %s"),*Reply);}
void UDragonGameInstance::DragonSnapshot()
{FFileHelper::SaveStringToFile(GetDiagnosticsJson(),*(FPaths::ProjectSavedDir()/TEXT("dragon-state.json")));}
TSharedPtr<FJsonObject> UDragonGameInstance::TacticalMapData(int32 Map)const
{
    const TSharedPtr<FJsonObject>* Data=nullptr;
    return TacticalRegistry&&TacticalRegistry->GetObjectField(TEXT("maps"))->TryGetObjectField(FString::FromInt(Map),Data)?*Data:nullptr;
}
int32 UDragonGameInstance::DesiredTacticalMap(const TSharedPtr<FJsonObject>& State)const
{
    if(!State)return -1;
    const int32 BaseMap=State->GetIntegerField(TEXT("map"));
    const TSharedPtr<FJsonObject>* Story=nullptr;
    if(State->TryGetObjectField(TEXT("story"),Story)&&!(*Story)->GetBoolField(TEXT("ending_raster_active")))
    {
        const bool bStoryActive=(*Story)->GetBoolField(TEXT("active"));
        const bool bPostVictoryHold=!bStoryActive&&(State->GetIntegerField(TEXT("outcome"))!=0||State->GetIntegerField(TEXT("source_boundary_work"))>0);
        const bool bHelper=(*Story)->GetBoolField(TEXT("physical_cleanup_active"))
            ||(*Story)->GetBoolField(TEXT("spell_cleanup_active"))
            ||(*Story)->GetBoolField(TEXT("item_cleanup_active"))
            ||(*Story)->GetBoolField(TEXT("external_source_focus"))
            ||(*Story)->GetBoolField(TEXT("source_movement_active"))
            ||(*Story)->GetBoolField(TEXT("source_end_phase_menu_active"))
            ||(*Story)->GetBoolField(TEXT("source_end_phase_menu_frame_pending"))
            ||(*Story)->GetBoolField(TEXT("source_rest_presentation_active"))
            ||(*Story)->GetBoolField(TEXT("source_phase_presentation_active"))
            ||(*Story)->GetBoolField(TEXT("awaiting_source_battle"));
        int32 BgMap=-1;
        if((bStoryActive||bPostVictoryHold)&&!bHelper&&(*Story)->TryGetNumberField(TEXT("background_resource_map"),BgMap)&&BgMap>=0&&TacticalMapData(BgMap))return BgMap;
    }
    return BaseMap;
}
FString UDragonGameInstance::SkyKeyAssetPath(const FString& Key)const
{
    const TSharedPtr<FJsonObject>* Assets=nullptr;FString Out;
    if(SkyKeyData&&SkyKeyData->TryGetObjectField(TEXT("assets"),Assets)&&(*Assets)->TryGetStringField(Key,Out))
    {
        if(!Out.Contains(TEXT(".")))Out+=TEXT(".")+FPaths::GetBaseFilename(Out);
        return Out;
    }
    return {};
}
TArray<FSoftObjectPath> UDragonGameInstance::TacticalFormAssets(int32 Map,int32 Form)const
{
    TArray<FSoftObjectPath> Paths;auto Data=TacticalMapData(Map);const TSharedPtr<FJsonObject>* F=nullptr;
    if(!Data||!Data->GetObjectField(TEXT("forms"))->TryGetObjectField(FString::FromInt(Form),F))return Paths;
    auto Add=[&](FString P){if(P.IsEmpty())return;if(!P.Contains(TEXT(".")))P+=TEXT(".")+FPaths::GetBaseFilename(P);Paths.AddUnique(FSoftObjectPath(P));};
    for(const TCHAR* Key:{TEXT("sk"),TEXT("idle"),TEXT("walk")})Add((*F)->GetStringField(Key));
    FString CastAnim;if((*F)->TryGetStringField(TEXT("cast"),CastAnim))Add(CastAnim);
    const TSharedPtr<FJsonObject>* FloatProp=nullptr;
    if((*F)->TryGetObjectField(TEXT("float_prop"),FloatProp))
    {
        FString PropMesh,PropMat;
        if((*FloatProp)->TryGetStringField(TEXT("mesh"),PropMesh))Add(PropMesh);
        if((*FloatProp)->TryGetStringField(TEXT("mat"),PropMat))Add(PropMat);
        Add(SkyKeyAssetPath(TEXT("silva_staff_mat")));
    }
    const TArray<TSharedPtr<FJsonValue>>* NativeMaterials=nullptr;
    if((*F)->TryGetArrayField(TEXT("native_materials"),NativeMaterials))
    {for(const auto& Material:*NativeMaterials)Add(Material->AsString());return Paths;}
    const TSharedPtr<FJsonObject>* Lean=nullptr;
    if((*F)->TryGetObjectField(TEXT("lean"),Lean))Add((*Lean)->GetStringField(TEXT("mi")));
    else Add(Data->GetStringField(TEXT("lean_master")));
    return Paths;
}
void UDragonGameInstance::BeginEndingSequence(const TSharedPtr<FJsonObject>& State)
{
    if(bEndingActive||bPendingEndingLoad||!State)return;
    SetRulesPaused(true);FlowError.Empty();
    bEndingActive=true;bPendingEndingLoad=true;bTheEndVisible=false;
    bTrueEnding=State->GetIntegerField(TEXT("chapter"))==30;
    EndingStage=TEXT("loading");
    EndingEpilogueCharacter=-1;EndingEpilogueForm=-1;EndingEpilogueName.Empty();EndingEpilogueJob.Empty();
    EndingPartySnapshot.Reset();
    auto* UI=GetSubsystem<UDragonUiResources>();
    TArray<FEndingPartyMember> RawParty;
    for(const auto& V:State->GetArrayField(TEXT("party")))
    {
        const auto U=V->AsObject();if(!U)continue;
        FEndingPartyMember M;
        M.CharacterId=U->GetIntegerField(TEXT("character_id"));
        M.Form=U->GetIntegerField(TEXT("form"));
        M.Name=UI->String(U->GetIntegerField(TEXT("name_sid")));
        // U.job is 1-based (1=劍士 .. 25=機兵, 28=？？？); match Fd2DosMenus/Fd2DosTown/BattleDirector (150 + job).
        M.Job=UI->String(150+U->GetIntegerField(TEXT("job")));
        RawParty.Add(MoveTemp(M));
    }
    // Original DOS 0x2F578 epilogue iteration order: N-1 down to 2, then 0 (Saul), then 1 (Yuni).
    for(int32 I=RawParty.Num()-1;I>=2;--I)EndingPartySnapshot.Add(RawParty[I]);
    if(RawParty.Num()>=1)EndingPartySnapshot.Add(RawParty[0]);
    if(RawParty.Num()>=2)EndingPartySnapshot.Add(RawParty[1]);
    TArray<FSoftObjectPath> Assets;
    auto Add=[&](FString P){if(P.IsEmpty())return;if(!P.Contains(TEXT(".")))P+=TEXT(".")+FPaths::GetBaseFilename(P);Assets.AddUnique(FSoftObjectPath(P));};
    const FString EndingLevel=EndingData?EndingData->GetStringField(TEXT("ending_level")):TEXT("/Game/Story/Maps/L_Ending");
    Add(EndingLevel);
    Add(SkyKeyAssetPath(TEXT("end_sky_tex")));
    Add(SkyKeyAssetPath(TEXT("end_city_tex")));
    Add(SkyKeyAssetPath(TEXT("the_end_tex")));
    Add(SkyKeyAssetPath(TEXT("story_beam_mat")));
    Add(SkyKeyAssetPath(TEXT("story_glow_mat")));
    Add(SkyKeyAssetPath(TEXT("sfx_entry95")));
    Add(TEXT("/Game/Prologue/Audio/S_Entry95.S_Entry95"));
    Add(TEXT("/Game/Prologue/UI/T_PanelL.T_PanelL"));
    Add(TEXT("/Game/Prologue/UI/T_PanelR.T_PanelR"));
    Add(TEXT("/Game/Prologue/UI/T_Arrow.T_Arrow"));
    Add(TEXT("/Game/Prologue/UI/T_TitleBand.T_TitleBand"));
    Add(TEXT("/Engine/BasicShapes/Sphere.Sphere"));
    Add(TEXT("/Engine/BasicShapes/Cylinder.Cylinder"));
    Add(TEXT("/Engine/BasicShapes/Plane.Plane"));
    if(bTrueEnding)
    {
        const FString Field30Level=EndingData?EndingData->GetStringField(TEXT("field30_level")):TEXT("/Game/Story/Maps/L_Field30");
        Add(Field30Level);
        if(const auto Map30=TacticalMapData(30))
        {
            FString OccMpc;if(Map30->TryGetStringField(TEXT("occ_mpc"),OccMpc))Add(OccMpc);
            const TArray<TSharedPtr<FJsonValue>>* Clocks=nullptr;
            if(Map30->TryGetArrayField(TEXT("time_mpcs"),Clocks))for(const auto& CV:*Clocks)
            {FString Path;if(CV->AsObject()->TryGetStringField(TEXT("path"),Path))Add(Path);}
            const TArray<TSharedPtr<FJsonValue>>* Scalars=nullptr;
            if(Map30->TryGetArrayField(TEXT("mpc_scalars"),Scalars))for(const auto& SV:*Scalars)
                if(SV->AsArray().Num()>0)Add(SV->AsArray()[0]->AsString());
        }
    }
    ShowLoadingOverlay(TEXT("Ending"),false);
    GetSubsystem<UDragonResidencySubsystem>()->Request(TEXT("Ending"),Assets,EDragonResidencyTier::Chapter);
}
void UDragonGameInstance::FinishEndingToTitle()
{
    bEndingActive=false;bTrueEnding=false;bPendingEndingLoad=false;bTheEndVisible=false;
    EndingStage.Empty();EndingEpilogueCharacter=-1;EndingEpilogueForm=-1;EndingEpilogueName.Empty();EndingEpilogueJob.Empty();
    EndingPartySnapshot.Reset();
    PendingStep=-1;Fade=1.f;MusicSpan=-2;
    bOpening=false;bOpeningVisualComplete=false;
    bPlaceWorld=false;bBattleWorld=false;bFieldCastWorld=false;bReturningFromBattle=false;
    PendingTacticalMap=-1;PendingBattleChapter=-1;PendingPlaceKey.Empty();CurrentPlaceKey.Empty();
    SpellReceipt.Reset();SpellCaster.Reset();bMapCastPlaying=false;bTurnPoisonPlaying=false;PoisonTargets.Reset();bMapTeleportPlaying=false;TeleportTarget={};
    bItemLaserBattleWorld=false;ItemLaserBattleShownSerial=0;ActiveItemLaserReceipt.Reset();
    PhaseBannerUi.Reset();
    PreBattleLiveUnits.Reset();PendingBattleCasualties.Reset();MapSpellHandledDeaths.Reset();
    auto* Residency=GetSubsystem<UDragonResidencySubsystem>();
    ReleaseAllChapterBattleScopes();
    Residency->Release(TEXT("Ending"));
    Residency->Release(TEXT("Place"));Residency->Release(TEXT("Opening"));
    Residency->ReleaseTier(EDragonResidencyTier::Transient);
    ReturnToTitle();
    SetRulesPaused(true);
    GetSubsystem<UDragonMusic>()->Play(TEXT("title"));
    TravelToLevel(TEXT("/Game/Title/L_Title"),TEXT("game=/Script/DragonSwords.TitleGameMode"));
}
TSharedRef<FJsonObject> UDragonGameInstance::EndingDiagnostics()const
{
    auto O=MakeShared<FJsonObject>();
    O->SetBoolField(TEXT("active"),bEndingActive);
    O->SetBoolField(TEXT("pending_load"),bPendingEndingLoad);
    O->SetBoolField(TEXT("true_ending"),bTrueEnding);
    O->SetBoolField(TEXT("the_end_visible"),bTheEndVisible);
    O->SetStringField(TEXT("stage"),EndingStage);
    O->SetNumberField(TEXT("party_count"),EndingPartySnapshot.Num());
    O->SetNumberField(TEXT("epilogue_character_id"),EndingEpilogueCharacter);
    O->SetNumberField(TEXT("epilogue_form"),EndingEpilogueForm);
    O->SetStringField(TEXT("epilogue_name"),EndingEpilogueName);
    O->SetStringField(TEXT("epilogue_job"),EndingEpilogueJob);
    return O;
}
void UDragonGameInstance::EnterTacticalMap()
{
    if(bEndingActive||bPendingEndingLoad)return;
    if(OriginalTownVisible()){EnterPlaceWorld();return;}
    TSharedPtr<FJsonObject> State=GetDiagnosticsJsonObject();
    if(!State)return;
    const TSharedPtr<FJsonObject>* StoryObj=nullptr;
    if(State->TryGetObjectField(TEXT("story"),StoryObj)&&(*StoryObj)->GetBoolField(TEXT("ending_raster_active")))
    {BeginEndingSequence(State);return;}
    // Batch 205 P2: instant same-chapter return from persistent battle sublevel without OpenLevel/GC/rebuild.
    if(bStreamedBattleActive)
    {
        if(TryReturnFromStreamedBattleToTactical(State))return;
        // Different tactical map (e.g. chapter transition): cleanly tear down streamed battle before OpenLevel.
        CleanupStreamedBattleBeforeTravel();
    }
    auto* Residency=GetSubsystem<UDragonResidencySubsystem>();
    bPlaceWorld=false;CurrentPlaceKey.Empty();PendingPlaceKey.Empty();
    GetSubsystem<UDragonUiResources>()->ReleaseTownResources();
    bBattleWorld=false;bFieldCastWorld=false;bItemLaserBattleWorld=false;PendingBattleChapter=-1;
    // Note: Do NOT release BattleWorld yet until right before OpenLevel in FlowTick,
    // because GetWorld() may currently BE the BattleWorld!
    const int32 Map=DesiredTacticalMap(State);auto Data=TacticalMapData(Map);
    if(!Data){FlowError=FString::Printf(TEXT("No CC presentation is registered for map %d"),Map);SetRulesPaused(true);return;}
    if(PendingTacticalMap==Map)return;
    const FString Level=Data->GetStringField(TEXT("level"));
    if(!FPackageName::DoesPackageExist(Level)){FlowError=TEXT("Map package is unavailable: ")+Level;SetRulesPaused(true);return;}
    bOpening=false;bOpeningVisualComplete=false;SetRulesPaused(true);FlowError.Empty();
    const int32 TacticalChapter=Data->GetIntegerField(TEXT("chapter"));
    GetSubsystem<UDragonRenderReadiness>()->NotifyChapterChanged(TacticalChapter);
    if(CachedRegistryChapter!=TacticalChapter)
    {
        if(CachedRegistryChapter>=0)
        {
            LazyDataRegistry.EvictCachedShards();
            GetSubsystem<UDragonUiResources>()->EvictCachedPortraits();
            Residency->Release(TEXT("TacticalChapterAssets"));
            Residency->Release(TEXT("TacticalPortraitPackages"));
            Residency->Release(TEXT("ChapterBattleAssets"));
            Residency->Release(TEXT("BattleWarmPreview"));
            LastBattlePreviewKey.Empty();
            PreloadedBattleChapter=-1;
        }
        CachedRegistryChapter=TacticalChapter;
    }
    const bool bTrueEndingMaraField=(Map==30 && State->GetIntegerField(TEXT("outcome"))!=0);
    if(bTrueEndingMaraField)
        GetSubsystem<UDragonMusic>()->Play(TEXT("ending_true"),0.25f);
    else
        GetSubsystem<UDragonMusic>()->Play(FString::Printf(TEXT("ch%02d"),FMath::Clamp(TacticalChapter,1,30)));
    if(Music)Music->FadeOut(.4f,0);
    if(GetWorld()&&GetWorld()->GetOutermost()->GetName()==Level)
    {
        bReturningFromBattle=false;
        Residency->Release(TEXT("Place"));
        Residency->Release(TEXT("BattleWorld"));
        Residency->Release(TEXT("BattleAssets"));
        TActorIterator<AStoryDirector> It(GetWorld());if(It){It->StartTactical();return;}
    }
    TArray<FSoftObjectPath> WorldAssets;
    WorldAssets.Add(FSoftObjectPath(Level+TEXT(".")+FPaths::GetBaseFilename(Level)));
    TArray<FSoftObjectPath> Assets;
    auto AddMapAsset=[&](FString P)
    {
        if(P.IsEmpty())return;
        if(!P.Contains(TEXT(".")))P+=TEXT(".")+FPaths::GetBaseFilename(P);
        Assets.AddUnique(FSoftObjectPath(P));
    };
    for(const TCHAR* ChestOpen:{
        TEXT("/Game/Shared/Chests/SM_Chest_BlueLeather_LP_Open.SM_Chest_BlueLeather_LP_Open"),
        TEXT("/Game/Shared/Chests/SM_Chest_Oak_LP_Open.SM_Chest_Oak_LP_Open"),
        TEXT("/Game/Shared/Chests/SM_Chest_RedLeather_LP_Open.SM_Chest_RedLeather_LP_Open"),
        TEXT("/Game/Shared/StaticMesh/a8e629056a79/SM_SYGemCore.SM_SYGemCore"),
        TEXT("/Game/Shared/MaterialInstanceConstant/415df51623a7/MI_SYStar_yellow.MI_SYStar_yellow"),
        TEXT("/Game/Shared/MaterialInstanceConstant/ef427fa4f311/MI_GSMDeath_Glow_ffbc51.MI_GSMDeath_Glow_ffbc51"),
        TEXT("/Game/Shared/NiagaraSystem/a305fa34830e/NS_Holy_Potion_NoLight_U5222.NS_Holy_Potion_NoLight_U5222"),
        TEXT("/Game/Prologue/Audio/S_Entry95.S_Entry95"),
        TEXT("/Game/Prologue/UI/T_PanelL.T_PanelL"),
        TEXT("/Game/Prologue/UI/T_PanelR.T_PanelR"),
        TEXT("/Game/Prologue/UI/T_Arrow.T_Arrow"),
        TEXT("/Game/Prologue/UI/T_TitleBand.T_TitleBand"),
        TEXT("/Game/Remake/UI/M_PhaseMosaic.M_PhaseMosaic"),
        TEXT("/Engine/BasicShapes/Sphere.Sphere"),
        TEXT("/Engine/BasicShapes/Cylinder.Cylinder"),
        TEXT("/Engine/BasicShapes/Plane.Plane")})
    {
        Assets.AddUnique(FSoftObjectPath(ChestOpen));
    }
    AddMapAsset(UDragonUnitStatusVfxComponent::MapParalyzeArcAssetPath());
    AddMapAsset(UDragonUnitStatusVfxComponent::MapForbidBandAssetPath());
    {
        FString MpcPath;
        if(Data->TryGetStringField(TEXT("occ_mpc"),MpcPath))AddMapAsset(MpcPath);
        if(Data->TryGetStringField(TEXT("time_mpc"),MpcPath))AddMapAsset(MpcPath);
        if(Data->TryGetStringField(TEXT("lean_master"),MpcPath))AddMapAsset(MpcPath);
        const TArray<TSharedPtr<FJsonValue>>* Scalars=nullptr;
        if(Data->TryGetArrayField(TEXT("mpc_scalars"),Scalars))
            for(const auto& SV:*Scalars)if(SV->AsArray().Num()>0)AddMapAsset(SV->AsArray()[0]->AsString());
        const TArray<TSharedPtr<FJsonValue>>* Clocks=nullptr;
        if(Data->TryGetArrayField(TEXT("time_mpcs"),Clocks))
            for(const auto& CV:*Clocks)
            {
                FString CP;
                if(!CV->AsObject()->TryGetStringField(TEXT("path"),CP))CV->AsObject()->TryGetStringField(TEXT("mpc"),CP);
                AddMapAsset(CP);
            }
    }
    if(!GetSubsystem<UDragonSfx>()->AppendMapUnitDeathAssets(Assets,FlowError))return;
    TSet<int32> Forms;
    for(const auto& V:State->GetArrayField(TEXT("units")))Forms.Add(V->AsObject()->GetIntegerField(TEXT("form")));
    for(const auto& C:PendingBattleCasualties)Forms.Add(C.Form);
    if(StoryObj&&(*StoryObj)->GetBoolField(TEXT("active")))
    {
        const TArray<TSharedPtr<FJsonValue>>* Actors=nullptr;
        if((*StoryObj)->TryGetArrayField(TEXT("actors"),Actors))
            for(const auto& AV:*Actors)if(!AV->AsObject()->GetBoolField(TEXT("dead")))Forms.Add(AV->AsObject()->GetIntegerField(TEXT("form")));
    }
    for(const auto& V:Data->GetArrayField(TEXT("preload_forms")))Forms.Add(FCString::Atoi(*V->AsString()));
    {
        // Batch 214: Preload chapter forms & unit-owned spells asynchronously on ThreadPool
        // to eliminate 150-400 ms GameThread JSON parse spikes on first battle / cast.
        TSet<int32> ChapterSpells;
        for(const auto& V:State->GetArrayField(TEXT("units")))
        {
            const auto U=V->AsObject();if(!U)continue;
            const uint64 Mask=static_cast<uint64>(U->GetNumberField(TEXT("spell_mask")));
            for(int32 Bit=0;Bit<48;++Bit)if((Mask&(1ull<<Bit))!=0)ChapterSpells.Add(Bit);
        }
        LazyDataRegistry.PreloadShardsAsync(Forms.Array(),ChapterSpells.Array());
        if(Forms.Contains(113))
        {
            FString IgnoredLaserErr;
            GetSubsystem<UDragonSfx>()->AppendFormAssets(113,Assets,IgnoredLaserErr);
        }
    }
    for(int32 Form:Forms)for(const auto& P:TacticalFormAssets(Map,Form))Assets.AddUnique(P);
    WarmTacticalPortraitsForState(State,Map,&Assets);
    if(SkyKeyData)
    {
        const TSharedPtr<FJsonObject>* SkyAssets=nullptr;
        if(SkyKeyData->TryGetObjectField(TEXT("assets"),SkyAssets))
        {
            if(Map==20)
            {
                for(const auto& KV:(*SkyAssets)->Values)
                {
                    FString P=KV.Value->AsString();
                    if(!P.Contains(TEXT(".")))P+=TEXT(".")+FPaths::GetBaseFilename(P);
                    Assets.AddUnique(FSoftObjectPath(P));
                }
            }
            else if(Map>=20)
            {
                for(const TCHAR* K:{TEXT("story_beam_mat"),TEXT("story_glow_mat"),TEXT("sfx_beam"),TEXT("sfx_teleport"),TEXT("sfx_entry95")})
                {
                    const FString P=SkyKeyAssetPath(K);
                    if(!P.IsEmpty())Assets.AddUnique(FSoftObjectPath(P));
                }
            }
        }
    }
    if(bMapCastPlaying)
    {
        const auto Effect=MapSpellData();if(!Effect){FlowError=TEXT("地圖法術配置遺失");return;}
        for(const auto& V:Effect->GetArrayField(TEXT("dependencies")))Assets.AddUnique(FSoftObjectPath(V->AsString()));
        if(!GetSubsystem<UDragonSfx>()->AppendMapSpellAssets(SpellReceipt.SpellId(),Assets,FlowError))return;
    }
    if(const auto Poison=TurnPoisonData())for(const auto& V:Poison->GetArrayField(TEXT("dependencies")))Assets.AddUnique(FSoftObjectPath(V->AsString()));
    PendingTacticalMap=Map;
    Residency->ReleaseTier(EDragonResidencyTier::Transient);
    Residency->Request(TEXT("TacticalChapterAssets"),Assets,EDragonResidencyTier::Chapter);
    Residency->Request(TEXT("TacticalWorld"),WorldAssets,EDragonResidencyTier::Chapter,80);
    const bool bWarmAssets=Residency->IsReady(TEXT("TacticalChapterAssets")) && FlowError.IsEmpty();
    if(bReturningFromBattle && FlowError.IsEmpty())
    {
        HideLoadingOverlay();
        PendingTravelElapsed=0.f;
        bDeferLoadingOverlay=true;
        DeferLoadingScope=bWarmAssets?FName(TEXT("TacticalWorld")):FName(TEXT("TacticalChapterAssets"));
    }
    else
    {
        ShowLoadingOverlay(TEXT("TacticalChapterAssets"),false);
    }
}
void UDragonGameInstance::WarmTacticalPortraitsForState(const TSharedPtr<FJsonObject>& State,int32 Map,TArray<FSoftObjectPath>* OutAssets)
{
    auto* UiRes=GetSubsystem<UDragonUiResources>();
    if(!UiRes || !State)return;
    TSet<int32> Forms;
    const TArray<TSharedPtr<FJsonValue>>* UnitsArr=nullptr;
    if(State->TryGetArrayField(TEXT("units"),UnitsArr))
        for(const auto& V:*UnitsArr)if(V->AsObject())Forms.Add(V->AsObject()->GetIntegerField(TEXT("form")));
    const TArray<TSharedPtr<FJsonValue>>* PartyArr=nullptr;
    if(State->TryGetArrayField(TEXT("party"),PartyArr))
        for(const auto& V:*PartyArr)if(V->AsObject())Forms.Add(V->AsObject()->GetIntegerField(TEXT("form")));
    for(const auto& C:PendingBattleCasualties)Forms.Add(C.Form);
    const TSharedPtr<FJsonObject>* StoryObj=nullptr;
    if(State->TryGetObjectField(TEXT("story"),StoryObj) && StoryObj && (*StoryObj).IsValid())
    {
        const TArray<TSharedPtr<FJsonValue>>* Actors=nullptr;
        if((*StoryObj)->TryGetArrayField(TEXT("actors"),Actors))
            for(const auto& AV:*Actors)if(AV->AsObject())Forms.Add(AV->AsObject()->GetIntegerField(TEXT("form")));
    }
    if(const auto Data=TacticalMapData(Map))
    {
        const TArray<TSharedPtr<FJsonValue>>* Preload=nullptr;
        if(Data->TryGetArrayField(TEXT("preload_forms"),Preload))
            for(const auto& V:*Preload)Forms.Add(FCString::Atoi(*V->AsString()));
    }
    if(Map==12)Forms.Add(39); // Ch13 Hasmir Village Elder (D_events[8] / FDTXT 13:11)
    Forms.Remove(-1);
    const TArray<int32> FormsArr=Forms.Array();
    if(OutAssets)
    {
        UiRes->CollectDialoguePortraitPackagesForForms(FormsArr,*OutAssets);
    }
    else
    {
        TArray<FSoftObjectPath> PkgAssets;
        UiRes->CollectDialoguePortraitPackagesForForms(FormsArr,PkgAssets);
        if(PkgAssets.Num()>0)
            GetSubsystem<UDragonResidencySubsystem>()->Request(TEXT("TacticalPortraitPackages"),PkgAssets,EDragonResidencyTier::Chapter,40);
    }
    UiRes->PrewarmDialoguePortraitsForForms(FormsArr);
}

void UDragonGameInstance::TacticalWorldReady()
{
    SetRulesPaused(MapCastBusy()||TurnPoisonBusy());
    PreloadChapterBattleAssets();
}
void UDragonGameInstance::PreloadChapterBattleAssets()
{
    if(!BattleRegistry)return;
    TSharedPtr<FJsonObject> State=GetDiagnosticsJsonObject();
    if(!State)return;
    const int32 Map=State->GetIntegerField(TEXT("map"));
    const auto MapData=TacticalMapData(Map);
    const int32 Chapter=MapData?MapData->GetIntegerField(TEXT("chapter")):0;
    if(Chapter<=0)return;
    const TSharedPtr<FJsonObject>* EnvPtr=nullptr;
    if(!BattleRegistry->GetObjectField(TEXT("chapters"))->TryGetObjectField(FString::FromInt(Chapter),EnvPtr)||!EnvPtr||!*EnvPtr)return;

    TArray<FSoftObjectPath> Assets;
    auto Add=[&](FString Path)
    {
        if(Path.IsEmpty())return;
        if(!Path.Contains(TEXT(".")))Path+=TEXT(".")+FPaths::GetBaseFilename(Path);
        Assets.AddUnique(FSoftObjectPath(Path));
    };
    // NEVER include Environment->GetStringField("level") (.umap UWorld) or enumerate thousands of
    // environment Texture2D/TextureCube dependencies into hard residency handles (which starves the
    // 4 GB texture streaming pool). Keep only lightweight chapter sequences, status VFX, and live
    // unit combat meshes/clips/materials resident; warm heavy spell SVT/Niagara assets on demand
    // during target-selection / move-preview windows via UpdateBattlePreviewWarmup().
    for(const auto& V:(*EnvPtr)->GetArrayField(TEXT("sequences")))Add(V->AsString());
    {
        const TArray<TSharedPtr<FJsonValue>>* ImpactSeqs=nullptr;
        if((*EnvPtr)->TryGetArrayField(TEXT("impact_sequences"),ImpactSeqs)&&ImpactSeqs)
            for(const auto& V:*ImpactSeqs)Add(V->AsString());
    }
    Add(UDragonUnitStatusVfxComponent::BattleParalyzeArcAssetPath());
    Add(UDragonUnitStatusVfxComponent::BattleForbidBandAssetPath());
    Add(UDragonUnitStatusVfxComponent::BattleForbidHeadWrapAssetPath());

    auto* Sfx=GetSubsystem<UDragonSfx>();
    TSet<int32> SeenForms;
    for(const auto& V:State->GetArrayField(TEXT("units")))
    {
        const auto U=V->AsObject();if(!U||!U->GetBoolField(TEXT("alive")))continue;
        const int32 Form=U->GetIntegerField(TEXT("form"));
        if(!SeenForms.Contains(Form))
        {
            SeenForms.Add(Form);
            if(const auto Art=BattleFormData(Form))
            {
                FString IgnoredErr;
                Sfx->AppendFormAssets(Form,Assets,IgnoredErr);
                const TArray<TSharedPtr<FJsonValue>>* Variants=nullptr;
                if(Art->TryGetArrayField(TEXT("attack_variants"),Variants))
                    for(const auto& Variant:*Variants)
                        Sfx->AppendActionAssets(Form,Variant->AsObject()->GetStringField(TEXT("audio_key")),Assets,IgnoredErr);
                FString MeshPath;if(Art->TryGetStringField(TEXT("mesh"),MeshPath))Add(MeshPath);
                const TSharedPtr<FJsonObject>* Materials=nullptr;
                if(Art->TryGetObjectField(TEXT("material_overrides"),Materials))for(const auto& Pair:(*Materials)->Values)Add(Pair.Value->AsString());
                const TSharedPtr<FJsonObject>* Clips=nullptr;
                if(Art->TryGetObjectField(TEXT("clips"),Clips))for(const auto& Clip:(*Clips)->Values)Add(Clip.Value->AsObject()->GetStringField(TEXT("asset")));
                const TArray<TSharedPtr<FJsonValue>>* CompanionParts=nullptr;
                if(Art->TryGetArrayField(TEXT("companion_parts"),CompanionParts))for(const auto& PartVal:*CompanionParts)
                {
                    const auto Part=PartVal->AsObject();if(!Part)continue;
                    Add(Part->GetStringField(TEXT("mesh")));
                    const TSharedPtr<FJsonObject>* PartMaterials=nullptr;
                    if(Part->TryGetObjectField(TEXT("material_overrides"),PartMaterials))for(const auto& Pair:(*PartMaterials)->Values)Add(Pair.Value->AsString());
                    const TSharedPtr<FJsonObject>* PartClips=nullptr;
                    if(Part->TryGetObjectField(TEXT("clips"),PartClips))for(const auto& Clip:(*PartClips)->Values)Add(Clip.Value->AsObject()->GetStringField(TEXT("asset")));
                }
                const TSharedPtr<FJsonObject>* Vfx=nullptr;
                if(Art->TryGetObjectField(TEXT("vfx"),Vfx))for(const auto& Path:(*Vfx)->GetArrayField(TEXT("dependencies")))Add(Path->AsString());
                if(Art->TryGetObjectField(TEXT("body_vfx"),Vfx))for(const auto& Path:(*Vfx)->GetArrayField(TEXT("dependencies")))Add(Path->AsString());
                const TSharedPtr<FJsonObject>* VariantVfx=nullptr;
                if(Art->TryGetObjectField(TEXT("variant_vfx"),VariantVfx))for(const auto& Pair:(*VariantVfx)->Values)
                    for(const auto& Path:Pair.Value->AsObject()->GetArrayField(TEXT("dependencies")))Add(Path->AsString());
            }
        }
    }
    if(Assets.Num()>0)
    {
        PreloadedBattleChapter=Chapter;
        GetSubsystem<UDragonResidencySubsystem>()->Request(TEXT("ChapterBattleAssets"),Assets,EDragonResidencyTier::Chapter,0);
    }
    // Batch 205 P2: background-mount the chapter's battle sublevel via ULevelStreamingDynamic
    // while the tactical map is live so same-chapter Tactical <-> Battle switches avoid OpenLevel.
    if(auto* StageMgr=GetSubsystem<UDragonBattleStageManager>())
    {
        FString DefaultBattleLevel;
        if((*EnvPtr)->TryGetStringField(TEXT("level"),DefaultBattleLevel) && !DefaultBattleLevel.IsEmpty())
        {
            StageMgr->PreMountBattleSublevel(GetWorld(),DefaultBattleLevel);
        }
    }
}

void UDragonGameInstance::UpdateBattlePreviewWarmup(float Dt)
{
    if(bOpening || bEndingActive || bPendingEndingLoad || bPlaceWorld || bBattleWorld || bFieldCastWorld || bItemLaserBattleWorld ||
       PendingTacticalMap>=0 || PendingBattleChapter>=0 || !PendingPlaceKey.IsEmpty() || !CampaignReady())
        return;

    BattlePreviewPollClock+=Dt;
    if(BattlePreviewPollClock<0.12f)return;
    BattlePreviewPollClock=0.f;

    TSharedPtr<FJsonObject> State;
    if(UWorld* W=GetWorld())
    {
        for(TActorIterator<AStoryDirector> It(W);It;++It)
            if(It->bTactical && It->TacticalState.IsValid()){State=It->TacticalState;break;}
    }
    if(!State)State=GetDiagnosticsJsonObject();
    if(!State)return;

    const TSharedPtr<FJsonObject>* TargetSelPtr=nullptr;
    const bool bTargetSel=State->TryGetObjectField(TEXT("player_target_selection"),TargetSelPtr) &&
                          TargetSelPtr && (*TargetSelPtr)->GetBoolField(TEXT("active"));
    bool bMovePreview=false;
    State->TryGetBoolField(TEXT("move_preview_active"),bMovePreview);
    int32 MenuMode=0;
    State->TryGetNumberField(TEXT("menu"),MenuMode);

    if(!bTargetSel && !bMovePreview && MenuMode==0)return;

    TSet<int32> CandidateSlots;
    int32 SelectedSlot=-1;
    if(State->TryGetNumberField(TEXT("selected"),SelectedSlot) && SelectedSlot>=0)
        CandidateSlots.Add(SelectedSlot);

    int32 ActorSlot=SelectedSlot;
    if(bTargetSel)
    {
        (*TargetSelPtr)->TryGetNumberField(TEXT("actor"),ActorSlot);
        if(ActorSlot>=0)CandidateSlots.Add(ActorSlot);
        const TArray<TSharedPtr<FJsonValue>>* CycleSlots=nullptr;
        if((*TargetSelPtr)->TryGetArrayField(TEXT("cycle_slots"),CycleSlots))
            for(const auto& SV:*CycleSlots)CandidateSlots.Add(int32(SV->AsNumber()));
        const TArray<TSharedPtr<FJsonValue>>* AffectedSlots=nullptr;
        if((*TargetSelPtr)->TryGetArrayField(TEXT("affected_targets"),AffectedSlots))
            for(const auto& SV:*AffectedSlots)CandidateSlots.Add(int32(SV->AsNumber()));
    }

    if(CandidateSlots.IsEmpty())return;

    TArray<int32> SortedSlots=CandidateSlots.Array();
    SortedSlots.Sort();
    FString Key=FString::Printf(TEXT("actor=%d|menu=%d|slots="),ActorSlot,MenuMode);
    for(int32 S:SortedSlots)Key+=FString::Printf(TEXT("%d,"),S);
    if(Key==LastBattlePreviewKey)return;
    LastBattlePreviewKey=Key;

    TArray<FSoftObjectPath> PreviewAssets;
    auto Add=[&](FString Path)
    {
        if(Path.IsEmpty())return;
        if(!Path.Contains(TEXT(".")))Path+=TEXT(".")+FPaths::GetBaseFilename(Path);
        PreviewAssets.AddUnique(FSoftObjectPath(Path));
    };

    auto* Sfx=GetSubsystem<UDragonSfx>();
    TSet<int32> SeenForms,SeenSpells;
    for(const auto& V:State->GetArrayField(TEXT("units")))
    {
        const auto U=V->AsObject();
        if(!U || !U->GetBoolField(TEXT("alive")))continue;
        const int32 Slot=U->GetIntegerField(TEXT("slot"));
        if(!CandidateSlots.Contains(Slot))continue;

        const int32 Form=U->GetIntegerField(TEXT("form"));
        if(!SeenForms.Contains(Form))
        {
            SeenForms.Add(Form);
            if(const auto Art=BattleFormData(Form))
            {
                FString IgnoredErr;
                Sfx->AppendFormAssets(Form,PreviewAssets,IgnoredErr);
                const TArray<TSharedPtr<FJsonValue>>* Variants=nullptr;
                if(Art->TryGetArrayField(TEXT("attack_variants"),Variants))
                    for(const auto& Variant:*Variants)
                        Sfx->AppendActionAssets(Form,Variant->AsObject()->GetStringField(TEXT("audio_key")),PreviewAssets,IgnoredErr);
                FString MeshPath;if(Art->TryGetStringField(TEXT("mesh"),MeshPath))Add(MeshPath);
                const TSharedPtr<FJsonObject>* Materials=nullptr;
                if(Art->TryGetObjectField(TEXT("material_overrides"),Materials))
                    for(const auto& Pair:(*Materials)->Values)Add(Pair.Value->AsString());
                const TSharedPtr<FJsonObject>* Clips=nullptr;
                if(Art->TryGetObjectField(TEXT("clips"),Clips))
                    for(const auto& Clip:(*Clips)->Values)Add(Clip.Value->AsObject()->GetStringField(TEXT("asset")));
                const TSharedPtr<FJsonObject>* Vfx=nullptr;
                if(Art->TryGetObjectField(TEXT("vfx"),Vfx))
                    for(const auto& Path:(*Vfx)->GetArrayField(TEXT("dependencies")))Add(Path->AsString());
                if(Art->TryGetObjectField(TEXT("body_vfx"),Vfx))
                    for(const auto& Path:(*Vfx)->GetArrayField(TEXT("dependencies")))Add(Path->AsString());
            }
        }

        // Warm the acting unit's known spells while aiming or opening the spell menu
        if(Slot==ActorSlot)
        {
            double SpellMaskNum=0;
            if(U->TryGetNumberField(TEXT("spell_mask"),SpellMaskNum))
            {
                const uint64 Mask=static_cast<uint64>(SpellMaskNum);
                for(int32 Sid=0;Sid<36;++Sid)
                {
                    if(((Mask&(1ULL<<Sid))!=0) && !SeenSpells.Contains(Sid))
                    {
                        SeenSpells.Add(Sid);
                        if(const auto Spell=GlobalSpellData(Sid))
                        {
                            const TArray<TSharedPtr<FJsonValue>>* Deps=nullptr;
                            if(Spell->TryGetArrayField(TEXT("dependencies"),Deps))
                                for(const auto& Dep:*Deps)Add(Dep->AsString());
                            FString IgnoredErr;
                            Sfx->AppendSpellAssets(Sid,PreviewAssets,IgnoredErr);
                            const TSharedPtr<FJsonObject>* MapSpell=nullptr;
                            if(Spell->TryGetObjectField(TEXT("map"),MapSpell) && MapSpell && (*MapSpell).IsValid())
                            {
                                const TArray<TSharedPtr<FJsonValue>>* MapDeps=nullptr;
                                if((*MapSpell)->TryGetArrayField(TEXT("dependencies"),MapDeps))
                                    for(const auto& Dep:*MapDeps)Add(Dep->AsString());
                                Sfx->AppendMapSpellAssets(Sid,PreviewAssets,IgnoredErr);
                            }
                        }
                    }
                }
            }
        }
    }

    PreviewAssets.RemoveAll([](const FSoftObjectPath& P){return P.ResolveObject()!=nullptr;});
    if(!PreviewAssets.IsEmpty())
    {
        const int32 WarmPriority=bTargetSel?50:0;
        GetSubsystem<UDragonResidencySubsystem>()->Request(TEXT("BattleWarmPreview"),PreviewAssets,EDragonResidencyTier::Transient,WarmPriority);
    }
}
FString UDragonGameInstance::LoadCampaign(int32 Slot,bool bFieldPool)
{
    const FString Cmd=bFieldPool
        ?FString::Printf(TEXT("{\"action\":\"load\",\"slot\":%d,\"pool\":\"field\"}"),Slot)
        :FString::Printf(TEXT("{\"action\":\"load\",\"slot\":%d}"),Slot);
    const FString Result=SubmitCommandJson(Cmd);
    TSharedPtr<FJsonObject> Reply;FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Result),Reply);
    if(Reply&&Reply->GetBoolField(TEXT("ok")))
    {
        if(bStreamedBattleActive)
        {
            CleanupStreamedBattleBeforeTravel();
            bBattleWorld=false;bFieldCastWorld=false;
        }
        SpellReceipt.Reset();SpellCaster.Reset();bMapCastPlaying=false;bTurnPoisonPlaying=false;PoisonTargets.Reset();bMapTeleportPlaying=false;TeleportTarget={};
    bItemLaserBattleWorld=false;ItemLaserBattleShownSerial=0;ActiveItemLaserReceipt.Reset();
        PhaseBannerUi.Reset();
        PreBattleLiveUnits.Reset();PendingBattleCasualties.Reset();MapSpellHandledDeaths.Reset();
        OnExternalPresentationCue(TEXT("load_done"));
    }
    return Result;
}
void UDragonGameInstance::AdvancePhaseBanner(const TSharedPtr<FJsonObject>& State,float DeltaSeconds,bool bHudAllowed)
{
    TArray<FName> Cues;
    PhaseBannerUi.ObserveState(State,DeltaSeconds,Cues,bHudAllowed);
    if(auto* Settings=GetSubsystem<UDragonSettings>())
    {
        for(const FName Cue:Cues)Settings->PlayCue(Cue.ToString());
    }
}
void UDragonGameInstance::OnExternalPresentationCue(FName Cue)
{GetSubsystem<UDragonSfx>()->PlayUI(Cue.ToString());}

TSharedPtr<FJsonObject> UDragonGameInstance::BattleEnvironmentData()const
{
    const TSharedPtr<FJsonObject>* Data=nullptr;
    return BattleRegistry&&BattleRegistry->GetObjectField(TEXT("chapters"))->TryGetObjectField(FString::FromInt(CurrentBattleChapter),Data)?*Data:nullptr;
}
TSharedPtr<FJsonObject> UDragonGameInstance::BattleFormData(int32 Form)const
{
    return LazyDataRegistry.GetForm(Form);
}
TSharedPtr<FJsonObject> UDragonGameInstance::GlobalSpellData(int32 Spell)const
{
    return LazyDataRegistry.GetSpell(Spell);
}
void UDragonGameInstance::EnterBattleWorld(const TSharedPtr<FJsonObject>& State)
{
    SetRulesPaused(true);FlowError.Empty();
    PreBattleLiveUnits.Reset();PendingBattleCasualties.Reset();
    for(const auto& V:State->GetArrayField(TEXT("units")))
    {
        const auto U=V->AsObject();
        if(!U||!U->GetBoolField(TEXT("alive")))continue;
        const auto C=U->GetObjectField(TEXT("cell"));
        const FIntPoint Cell(C->GetIntegerField(TEXT("x")),C->GetIntegerField(TEXT("y")));
        if(Cell.X<0||Cell.Y<0)continue;
        FPendingMapCasualty Snap;
        Snap.Slot=U->GetIntegerField(TEXT("slot"));
        Snap.Form=U->GetIntegerField(TEXT("form"));
        Snap.Facing=U->GetIntegerField(TEXT("facing"));
        Snap.Camp=U->GetIntegerField(TEXT("camp"));
        Snap.Cell=Cell;
        PreBattleLiveUnits.Add(Snap.Slot,Snap);
    }
    auto Map=TacticalMapData(State->GetIntegerField(TEXT("map")));
    CurrentBattleChapter=Map?Map->GetIntegerField(TEXT("chapter")):0;
    auto Environment=BattleEnvironmentData();
    if(!Environment){FlowError=FString::Printf(TEXT("尚未接入第 %d 章戰鬥場景"),CurrentBattleChapter);return;}
    const auto Battle=State->GetObjectField(TEXT("battle_presentation"));
    const bool IsCast=State->GetObjectField(TEXT("source_action"))->GetBoolField(TEXT("is_cast"));
    if(IsCast&&!BeginCastReceipt(State))return;
    const int32 A=IsCast?State->GetObjectField(TEXT("source_action"))->GetIntegerField(TEXT("actor")):Battle->GetIntegerField(TEXT("actor_slot"));
    int32 B=IsCast?CastPrimarySlot():Battle->GetIntegerField(TEXT("partner_slot"));
    TArray<FSoftObjectPath> WorldAssets,Assets;
    {
        FString LevelPath=Environment->GetStringField(TEXT("level"));
        if(!LevelPath.Contains(TEXT(".")))LevelPath+=TEXT(".")+FPaths::GetBaseFilename(LevelPath);
        WorldAssets.AddUnique(FSoftObjectPath(LevelPath));
    }
    auto Add=[&](FString Path){if(!Path.Contains(TEXT(".")))Path+=TEXT(".")+FPaths::GetBaseFilename(Path);Assets.AddUnique(FSoftObjectPath(Path));};
    for(const auto& V:Environment->GetArrayField(TEXT("sequences")))Add(V->AsString());
    {
        const TArray<TSharedPtr<FJsonValue>>* ImpactSeqs=nullptr;
        if(Environment->TryGetArrayField(TEXT("impact_sequences"),ImpactSeqs)&&ImpactSeqs)
            for(const auto& V:*ImpactSeqs)Add(V->AsString());
    }
    Add(UDragonUnitStatusVfxComponent::BattleParalyzeArcAssetPath());
    Add(UDragonUnitStatusVfxComponent::BattleForbidBandAssetPath());
    Add(UDragonUnitStatusVfxComponent::BattleForbidHeadWrapAssetPath());
    const auto Source=State->GetObjectField(TEXT("source_action"));
    if(Source->GetBoolField(TEXT("is_cast")))
    {
        const auto Spell=GlobalSpellData(Source->GetIntegerField(TEXT("spell")));
        if(!Spell){FlowError=TEXT("此通用法術的已接受特效尚未接入");return;}
        bool CasterOnly=false;Spell->TryGetBoolField(TEXT("caster_only"),CasterOnly);
        if(CasterOnly)B=A; // Recipients need only their actual map representations.
        for(const auto& V:Spell->GetArrayField(TEXT("dependencies")))Add(V->AsString());
        if(SpellReceipt.RequiresMap())
        {
            const auto MapEffect=MapSpellData();
            if(!MapEffect){FlowError=TEXT("群體法術的地圖效果尚未綁定");return;}
            for(const auto& V:MapEffect->GetArrayField(TEXT("dependencies")))Add(V->AsString());
            if(!GetSubsystem<UDragonSfx>()->AppendMapSpellAssets(SpellReceipt.SpellId(),Assets,FlowError))return;
        }
        if(!GetSubsystem<UDragonSfx>()->AppendSpellAssets(Source->GetIntegerField(TEXT("spell")),Assets,FlowError))return;
    }
    int32 Found=0;
    for(const auto& V:State->GetArrayField(TEXT("units")))
    {
        const auto U=V->AsObject();const int32 Slot=U->GetIntegerField(TEXT("slot"));if(Slot!=A&&Slot!=B)continue;
        ++Found;const int32 Form=U->GetIntegerField(TEXT("form"));auto Art=BattleFormData(Form);
        if(!Art){FlowError=FString::Printf(TEXT("尚未接入形態 %d 的 CC 戰鬥動作"),Form);return;}
        if(!FDragonAttackVariantPolicy::Validate(Art,FlowError))return;
        if(!GetSubsystem<UDragonSfx>()->AppendFormAssets(Form,Assets,FlowError))return;
        const TArray<TSharedPtr<FJsonValue>>* Variants=nullptr;
        if(Art->TryGetArrayField(TEXT("attack_variants"),Variants))for(const auto& Variant:*Variants)
            if(!GetSubsystem<UDragonSfx>()->AppendActionAssets(Form,Variant->AsObject()->GetStringField(TEXT("audio_key")),Assets,FlowError))return;
        Add(Art->GetStringField(TEXT("mesh")));
        const TSharedPtr<FJsonObject>* Materials=nullptr;
        if(Art->TryGetObjectField(TEXT("material_overrides"),Materials))for(const auto& Pair:(*Materials)->Values)Add(Pair.Value->AsString());
        for(const auto& Clip:Art->GetObjectField(TEXT("clips"))->Values)Add(Clip.Value->AsObject()->GetStringField(TEXT("asset")));
        const TArray<TSharedPtr<FJsonValue>>* CompanionParts=nullptr;
        if(Art->TryGetArrayField(TEXT("companion_parts"),CompanionParts))for(const auto& PartVal:*CompanionParts)
        {
            const auto Part=PartVal->AsObject();if(!Part)continue;
            Add(Part->GetStringField(TEXT("mesh")));
            const TSharedPtr<FJsonObject>* PartMaterials=nullptr;
            if(Part->TryGetObjectField(TEXT("material_overrides"),PartMaterials))for(const auto& Pair:(*PartMaterials)->Values)Add(Pair.Value->AsString());
            const TSharedPtr<FJsonObject>* PartClips=nullptr;
            if(Part->TryGetObjectField(TEXT("clips"),PartClips))for(const auto& Clip:(*PartClips)->Values)Add(Clip.Value->AsObject()->GetStringField(TEXT("asset")));
        }
        const TSharedPtr<FJsonObject>* Vfx=nullptr;
        if(Art->TryGetObjectField(TEXT("vfx"),Vfx))for(const auto& Path:(*Vfx)->GetArrayField(TEXT("dependencies")))Add(Path->AsString());
        if(Art->TryGetObjectField(TEXT("body_vfx"),Vfx))for(const auto& Path:(*Vfx)->GetArrayField(TEXT("dependencies")))Add(Path->AsString());
        const TSharedPtr<FJsonObject>* VariantVfx=nullptr;
        if(Art->TryGetObjectField(TEXT("variant_vfx"),VariantVfx))for(const auto& Pair:(*VariantVfx)->Values)
            for(const auto& Path:Pair.Value->AsObject()->GetArrayField(TEXT("dependencies")))Add(Path->AsString());
    }
    if(Found!=(A==B?1:2)){FlowError=TEXT("戰鬥參與者資料不完整");return;}
    PendingBattleChapter=CurrentBattleChapter;
    auto* Residency=GetSubsystem<UDragonResidencySubsystem>();
    auto* StageMgr=GetSubsystem<UDragonBattleStageManager>();
    const FString BattleLevelPkg=Environment->GetStringField(TEXT("level"));
    const bool bUseStreamedBattle=StageMgr && StageMgr->CanUseStreamedBattle(GetWorld(),BattleLevelPkg);
    Residency->Request(TEXT("BattleAssets"),Assets,EDragonResidencyTier::Combat);
    if(!bUseStreamedBattle)
    {
        Residency->Request(TEXT("BattleWorld"),WorldAssets,EDragonResidencyTier::Combat,80);
    }
    const bool bBattleAssetsWarm=Residency->IsReady(TEXT("BattleAssets")) && FlowError.IsEmpty();
    if(FlowError.IsEmpty())
    {
        HideLoadingOverlay();
        PendingTravelElapsed=0.f;
        bDeferLoadingOverlay=true;
        DeferLoadingScope=(bUseStreamedBattle||!bBattleAssetsWarm)?FName(TEXT("BattleAssets")):FName(TEXT("BattleWorld"));
    }
    else
    {
        ShowLoadingOverlay(TEXT("BattleAssets"),false);
    }
}

TSharedRef<FJsonObject> UDragonGameInstance::FramePerfDiagnostics()const
{
    auto O=MakeShared<FJsonObject>();
    O->SetNumberField(TEXT("sample_count"),RecentFrameMs.Num());
    if(RecentFrameMs.IsEmpty())
    {
        O->SetNumberField(TEXT("instant_fps"),0.0);
        O->SetNumberField(TEXT("avg_fps"),0.0);
        O->SetNumberField(TEXT("min_fps"),0.0);
        O->SetNumberField(TEXT("avg_ms"),0.0);
        O->SetNumberField(TEXT("p95_ms"),0.0);
        O->SetNumberField(TEXT("max_ms"),0.0);
        return O;
    }
    const int32 LastIdx=(RecentFrameWriteIdx+RecentFrameMs.Num()-1)%RecentFrameMs.Num();
    const double LastMs=RecentFrameMs[LastIdx];
    TArray<double> Sorted=RecentFrameMs;
    Sorted.Sort();
    double Sum=0.0;
    for(double V:Sorted)Sum+=V;
    const double AvgMs=Sum/double(Sorted.Num());
    const double P95Ms=Sorted[FMath::Clamp(FMath::FloorToInt(0.95*double(Sorted.Num()-1)),0,Sorted.Num()-1)];
    const double MaxMs=Sorted.Last();
    O->SetNumberField(TEXT("instant_fps"),LastMs>0.01?1000.0/LastMs:0.0);
    O->SetNumberField(TEXT("avg_fps"),AvgMs>0.01?1000.0/AvgMs:0.0);
    O->SetNumberField(TEXT("p95_fps"),P95Ms>0.01?1000.0/P95Ms:0.0);
    O->SetNumberField(TEXT("min_fps"),MaxMs>0.01?1000.0/MaxMs:0.0);
    O->SetNumberField(TEXT("last_ms"),LastMs);
    O->SetNumberField(TEXT("avg_ms"),AvgMs);
    O->SetNumberField(TEXT("p95_ms"),P95Ms);
    O->SetNumberField(TEXT("max_ms"),MaxMs);
    return O;
}

bool UDragonGameInstance::NeedsItemLaserBattleFirst(const TSharedPtr<FJsonObject>& Receipt)const
{
    if(!Receipt||!Receipt->GetBoolField(TEXT("active")))return false;
    const int32 EffKind=Receipt->GetIntegerField(TEXT("effect_kind"));
    const int32 ItemId=Receipt->GetIntegerField(TEXT("item_id"));
    if(EffKind!=24 && ItemId!=79)return false;
    const uint64 Serial=static_cast<uint64>(Receipt->GetNumberField(TEXT("serial")));
    if(Serial==0 || Serial==ItemLaserBattleShownSerial)return false;
    if(!WantsExternalItemPresentation())return false;
    const TArray<TSharedPtr<FJsonValue>>* TargetsArr=nullptr;
    if(!Receipt->TryGetArrayField(TEXT("targets"),TargetsArr) || !TargetsArr || TargetsArr->IsEmpty())return false;
    if(!BattleRegistry || CachedRegistryChapter<=0 || !BattleRegistry->GetObjectField(TEXT("chapters"))->HasField(FString::FromInt(CachedRegistryChapter)))
        return false;
    return true;
}

void UDragonGameInstance::EnterLaserItemBattleWorld(const TSharedPtr<FJsonObject>& State,const TSharedPtr<FJsonObject>& Receipt)
{
    SetRulesPaused(true);FlowError.Empty();
    auto Map=TacticalMapData(State->GetIntegerField(TEXT("map")));
    CurrentBattleChapter=Map?Map->GetIntegerField(TEXT("chapter")):CachedRegistryChapter;
    auto Environment=BattleEnvironmentData();
    if(!Environment){FlowError=FString::Printf(TEXT("尚未接入第 %d 章戰鬥場景"),CurrentBattleChapter);return;}

    const int32 ActorSlot=Receipt->GetIntegerField(TEXT("actor"));
    const auto& Targets=Receipt->GetArrayField(TEXT("targets"));
    if(Targets.IsEmpty()){SetRulesPaused(false);return;}

    // Pick nearest struck target along the ray as primary battle scene partner (matching AoE spell staging).
    FIntPoint ActorCell=FIntPoint::ZeroValue;
    int32 ActorForm=-1;
    for(const auto& V:State->GetArrayField(TEXT("units")))
    {
        const auto U=V->AsObject();
        if(U && U->GetIntegerField(TEXT("slot"))==ActorSlot)
        {
            ActorForm=U->GetIntegerField(TEXT("form"));
            const auto C=U->GetObjectField(TEXT("cell"));
            ActorCell=FIntPoint(C->GetIntegerField(TEXT("x")),C->GetIntegerField(TEXT("y")));
            break;
        }
    }
    int32 PrimarySlot=-1;
    int32 PrimaryForm=-1;
    int32 BestDist=INT32_MAX;
    for(const auto& TV:Targets)
    {
        const auto TObj=TV->AsObject();if(!TObj)continue;
        const int32 TSlot=TObj->GetIntegerField(TEXT("target"));
        const auto C=TObj->GetObjectField(TEXT("cell"));
        const int32 Dist=FMath::Abs(C->GetIntegerField(TEXT("x"))-ActorCell.X)+FMath::Abs(C->GetIntegerField(TEXT("y"))-ActorCell.Y);
        if(PrimarySlot<0 || Dist<BestDist)
        {
            BestDist=Dist;
            PrimarySlot=TSlot;
            PrimaryForm=TObj->GetIntegerField(TEXT("form"));
        }
    }

    auto ActorArt=BattleFormData(ActorForm);
    auto TargetArt=BattleFormData(PrimaryForm);
    if(!ActorArt || !TargetArt || !ActorArt->GetObjectField(TEXT("clips"))->HasField(TEXT("attack")))
    {
        // Graceful fallback: if either form has no 3D battle kit, skip directly to tactical map laser VFX.
        ItemLaserBattleShownSerial=static_cast<uint64>(Receipt->GetNumberField(TEXT("serial")));
        bItemLaserBattleWorld=false;
        ActiveItemLaserReceipt.Reset();
        SetRulesPaused(false);
        return;
    }

    TArray<FSoftObjectPath> WorldAssets,Assets;
    {
        FString LevelPath=Environment->GetStringField(TEXT("level"));
        if(!LevelPath.Contains(TEXT(".")))LevelPath+=TEXT(".")+FPaths::GetBaseFilename(LevelPath);
        WorldAssets.AddUnique(FSoftObjectPath(LevelPath));
    }
    auto Add=[&](FString Path){if(!Path.Contains(TEXT(".")))Path+=TEXT(".")+FPaths::GetBaseFilename(Path);Assets.AddUnique(FSoftObjectPath(Path));};
    for(const auto& V:Environment->GetArrayField(TEXT("sequences")))Add(V->AsString());
    {
        const TArray<TSharedPtr<FJsonValue>>* ImpactSeqs=nullptr;
        if(Environment->TryGetArrayField(TEXT("impact_sequences"),ImpactSeqs)&&ImpactSeqs)
            for(const auto& V:*ImpactSeqs)Add(V->AsString());
    }
    Add(UDragonUnitStatusVfxComponent::BattleParalyzeArcAssetPath());
    Add(UDragonUnitStatusVfxComponent::BattleForbidBandAssetPath());
    Add(UDragonUnitStatusVfxComponent::BattleForbidHeadWrapAssetPath());

    for(const TPair<int32,TSharedPtr<FJsonObject>>& Pair:{TPair<int32,TSharedPtr<FJsonObject>>(ActorForm,ActorArt),TPair<int32,TSharedPtr<FJsonObject>>(PrimaryForm,TargetArt)})
    {
        const int32 Form=Pair.Key;
        const auto& Art=Pair.Value;
        FString IgnoredAudioErr;
        GetSubsystem<UDragonSfx>()->AppendFormAssets(Form,Assets,IgnoredAudioErr);
        Add(Art->GetStringField(TEXT("mesh")));
        const TSharedPtr<FJsonObject>* Materials=nullptr;
        if(Art->TryGetObjectField(TEXT("material_overrides"),Materials))for(const auto& MP:(*Materials)->Values)Add(MP.Value->AsString());
        for(const auto& Clip:Art->GetObjectField(TEXT("clips"))->Values)Add(Clip.Value->AsObject()->GetStringField(TEXT("asset")));
        const TArray<TSharedPtr<FJsonValue>>* CompanionParts=nullptr;
        if(Art->TryGetArrayField(TEXT("companion_parts"),CompanionParts))for(const auto& PartVal:*CompanionParts)
        {
            const auto Part=PartVal->AsObject();if(!Part)continue;
            Add(Part->GetStringField(TEXT("mesh")));
            const TSharedPtr<FJsonObject>* PartMaterials=nullptr;
            if(Part->TryGetObjectField(TEXT("material_overrides"),PartMaterials))for(const auto& MP:(*PartMaterials)->Values)Add(MP.Value->AsString());
            const TSharedPtr<FJsonObject>* PartClips=nullptr;
            if(Part->TryGetObjectField(TEXT("clips"),PartClips))for(const auto& Clip:(*PartClips)->Values)Add(Clip.Value->AsObject()->GetStringField(TEXT("asset")));
        }
        const TSharedPtr<FJsonObject>* Vfx=nullptr;
        if(Art->TryGetObjectField(TEXT("vfx"),Vfx))for(const auto& Path:(*Vfx)->GetArrayField(TEXT("dependencies")))Add(Path->AsString());
        if(Art->TryGetObjectField(TEXT("body_vfx"),Vfx))for(const auto& Path:(*Vfx)->GetArrayField(TEXT("dependencies")))Add(Path->AsString());
    }

    bItemLaserBattleWorld=true;
    ActiveItemLaserReceipt=Receipt;
    PendingBattleChapter=CurrentBattleChapter;
    auto* Residency=GetSubsystem<UDragonResidencySubsystem>();
    auto* StageMgr=GetSubsystem<UDragonBattleStageManager>();
    const FString BattleLevelPkg=Environment->GetStringField(TEXT("level"));
    const bool bUseStreamedBattle=StageMgr && StageMgr->CanUseStreamedBattle(GetWorld(),BattleLevelPkg);
    Residency->Request(TEXT("BattleAssets"),Assets,EDragonResidencyTier::Combat);
    if(!bUseStreamedBattle)
    {
        Residency->Request(TEXT("BattleWorld"),WorldAssets,EDragonResidencyTier::Combat,80);
    }
    const bool bBattleAssetsWarm=Residency->IsReady(TEXT("BattleAssets")) && FlowError.IsEmpty();
    if(FlowError.IsEmpty())
    {
        HideLoadingOverlay();
        PendingTravelElapsed=0.f;
        bDeferLoadingOverlay=true;
        DeferLoadingScope=(bUseStreamedBattle||!bBattleAssetsWarm)?FName(TEXT("BattleAssets")):FName(TEXT("BattleWorld"));
    }
    else
    {
        ShowLoadingOverlay(TEXT("BattleAssets"),false);
    }
}
void UDragonGameInstance::BattleWorldReady(){SetRulesPaused(false);}
bool UDragonGameInstance::WantsExternalItemPresentation()const
{
    return !FParse::Param(FCommandLine::Get(),TEXT("DragonComponentAudit")) || FParse::Param(FCommandLine::Get(),TEXT("DragonPlaytestProgression"));
}
bool UDragonGameInstance::WantsExternalProgressionPresentation()const
{
    return !FParse::Param(FCommandLine::Get(),TEXT("DragonComponentAudit")) || FParse::Param(FCommandLine::Get(),TEXT("DragonPlaytestProgression"));
}
void UDragonGameInstance::CaptureBattleCasualties()
{
    PendingBattleCasualties.Reset();
    if(PreBattleLiveUnits.IsEmpty())return;
    TSharedPtr<FJsonObject> PostState=GetDiagnosticsJsonObject();
    if(!PostState)
    {PreBattleLiveUnits.Reset();return;}
    TSet<int32> StillAlive;
    for(const auto& V:PostState->GetArrayField(TEXT("units")))
    {
        const auto U=V->AsObject();
        if(U&&U->GetBoolField(TEXT("alive")))StillAlive.Add(U->GetIntegerField(TEXT("slot")));
    }
    const int32 Sid=SpellReceipt.SpellId();
    const bool bMapSpellOwnsDeath=bMapCastPlaying&&(Sid==24||Sid==29||Sid==30||Sid==32);
    for(const auto& Pair:PreBattleLiveUnits)
    {
        if(StillAlive.Contains(Pair.Key))continue;
        if(bMapSpellOwnsDeath)MapSpellHandledDeaths.Add(Pair.Key);
        else if(!bMapCastPlaying)PendingBattleCasualties.Add(Pair.Value);
    }
    PreBattleLiveUnits.Reset();
}
bool UDragonGameInstance::CanPresentExternalProgression()const
{
    if(bOpening || bEndingActive || bPendingEndingLoad || bBattleWorld || bFieldCastWorld || bItemLaserBattleWorld || PendingBattleChapter>=0 || PendingTacticalMap>=0 || MapEffectsBusy() || !PendingBattleCasualties.IsEmpty())
        return false;
    if(!GetWorld())return false;
    TActorIterator<AStoryDirector> StoryIt(GetWorld());
    return StoryIt && StoryIt->bTactical && StoryIt->IsTacticalReady() && !StoryIt->IsRitualActive() && !StoryIt->HasBlockingUnitDeath();
}
bool UDragonGameInstance::FilterExternalRuleDelta(float& DeltaSeconds)
{
    if(bEndingActive||bPendingEndingLoad)return false;
    if(GetWorld())
    {
        TActorIterator<AStoryDirector> StoryIt(GetWorld());
        if(StoryIt&&StoryIt->bTactical&&StoryIt->IsRitualActive())
        {
            TSharedPtr<FJsonObject> State=GetDiagnosticsJsonObject();
            const TSharedPtr<FJsonObject>* StoryObj=nullptr;
            if(State&&State->TryGetObjectField(TEXT("story"),StoryObj)&&!(*StoryObj)->GetBoolField(TEXT("source_movie_active")))
                return false;
        }
    }
    if(OriginalTownVisible())
    {
        auto* Town=GetWorld()?GetWorld()->GetAuthGameMode<ATownGameMode>():nullptr;
        return Town&&Town->AdvancePresentation(DeltaSeconds);
    }
    if((OriginalTeleportActive()&&TeleportData())||bMapTeleportPlaying)return FilterTeleportDelta(DeltaSeconds);
    // Original field handlers still own healing/status/summon rules. A field
    // handler is not a decision to omit an accepted battle presentation.
    const int32 FieldSpell=OriginalFieldCastSpell();
    const bool HasFieldPresentation=LazyDataRegistry.SpellIsFieldRoute(FieldSpell);
    if(HasFieldPresentation||bFieldCastWorld)
    {
        TSharedPtr<FJsonObject> State=GetDiagnosticsJsonObject();
        if(!State)return false;
        if(!bBattleWorld){bFieldCastWorld=true;EnterBattleWorld(State);return false;}
        TActorIterator<ABattleDirector> It(GetWorld());if(!It)return false;
        if(FieldSpell<0&&It->FieldCastPlaybackFinished())
        {
            bMapCastPlaying=SpellReceipt.NeedsMapPlayback();
            if(!bMapCastPlaying&&SpellReceipt.SourceFinished())SpellReceipt.ConsumeMapResults();
            CaptureBattleCasualties();
            bReturningFromBattle=true;
            EnterTacticalMap();return false;
        }
        return It->AdvancePresentation(DeltaSeconds,State);
    }
    if(!OriginalBattleVisible())
    {
        if(bBattleWorld)
        {
            bMapCastPlaying=SpellReceipt.NeedsMapPlayback();
            if(!bMapCastPlaying&&SpellReceipt.SourceFinished())SpellReceipt.ConsumeMapResults();
            CaptureBattleCasualties();
            bReturningFromBattle=true;
            EnterTacticalMap();return false;
        }
        int32 ScrollMapId = -1;
        int32 ScrollSpeed = 1;
        float ScrollFade = 0.f;
        if (OriginalStoryBackgroundScrollWait(ScrollMapId, ScrollSpeed, ScrollFade) &&
            ScrollMapId == 23 && ScrollSpeed >= 2 && ScrollSpeed <= 9 && ScrollFade <= 0.001f)
        {
            // Batch 167: Ch24 A_outro[23] executes 240 silent BIOS ticks (13.18s) of
            // 0x2246A background-scroll acceleration (speeds 2..9) between dialogues 1 & 2.
            // In 3D presentation, pace this silent acceleration ramp at 4.5x (~2.93s) while
            // walking every single speed stage 2..9 and accelerating the 3D Ch24 cloud sea.
            DeltaSeconds = FMath::Min(DeltaSeconds * 4.5f, 0.25f);
        }
        return true;
    }
    TSharedPtr<FJsonObject> State=GetDiagnosticsJsonObject();
    if(!State)return false;
    if(!bBattleWorld){EnterBattleWorld(State);return false;}
    TActorIterator<ABattleDirector> It(GetWorld());
    return It&&It->AdvancePresentation(DeltaSeconds,State);
}

FString UDragonGameInstance::DesiredPlaceKey()const
{
    const auto T=OriginalTownState();if(!T||!T->GetBoolField(TEXT("active")))return {};
    if(T->GetBoolField(TEXT("skip_town")))return TEXT("skip");
    const FString Shop=T->GetStringField(TEXT("interior"));
    return Shop.IsEmpty()?TEXT("town/")+FString::FromInt(T->GetIntegerField(TEXT("town_type"))):TEXT("shop/")+Shop;
}
TSharedPtr<FJsonObject> UDragonGameInstance::TownLeaderData(int32 Form)const
{
    const TSharedPtr<FJsonObject>* Art=nullptr;
    return PlacesRegistry&&PlacesRegistry->GetObjectField(TEXT("leader_forms"))->TryGetObjectField(FString::FromInt(Form),Art)?*Art:nullptr;
}
TSharedPtr<FJsonObject> UDragonGameInstance::PlaceData()const
{
    const FString Key=PendingPlaceKey.IsEmpty()?CurrentPlaceKey:PendingPlaceKey;
    if(Key==TEXT("skip"))
    {auto D=MakeShared<FJsonObject>();D->SetStringField(TEXT("level"),TEXT("/Engine/Maps/Entry"));D->SetArrayField(TEXT("sequences"),{});return D;}
    const TSharedPtr<FJsonObject>* D=nullptr;
    return PlacesRegistry&&PlacesRegistry->GetObjectField(Key.StartsWith(TEXT("town/"))?TEXT("towns"):TEXT("shops"))->TryGetObjectField(Key.Mid(5),D)?*D:nullptr;
}
void UDragonGameInstance::EnterPlaceWorld()
{
    const FString Desired=DesiredPlaceKey();if(Desired.IsEmpty()||Desired==PendingPlaceKey||(bPlaceWorld&&Desired==CurrentPlaceKey))return;
    if(bStreamedBattleActive)CleanupStreamedBattleBeforeTravel();
    SetRulesPaused(true);bOpening=false;bBattleWorld=false;PendingBattleChapter=PendingTacticalMap=-1;FlowError.Empty();
    PendingPlaceKey=Desired;const auto D=PlaceData();
    if(!D){FlowError=TEXT("尚未接入此城鎮場景：")+Desired;PendingPlaceKey.Empty();return;}
    const auto Town=OriginalTownState();GetSubsystem<UDragonUiResources>()->PrepareTownResources(Town);
    TArray<FSoftObjectPath> Assets;
    auto Add=[&](FString P){if(!P.Contains(TEXT(".")))P+=TEXT(".")+FPaths::GetBaseFilename(P);Assets.AddUnique(FSoftObjectPath(P));};
    Add(D->GetStringField(TEXT("level")));for(const auto& V:D->GetArrayField(TEXT("sequences")))Add(V->AsString());
    FString PromotionMaterial;if(D->TryGetStringField(TEXT("promotion_band_material"),PromotionMaterial))Add(PromotionMaterial);
    if(Desired.StartsWith(TEXT("town/")))
    {
        const auto& Party=Town->GetArrayField(TEXT("party"));
        if(Party.IsEmpty()){FlowError=TEXT("城鎮缺少原版隊長");PendingPlaceKey.Empty();return;}
        const int32 Form=Party[0]->AsObject()->GetIntegerField(TEXT("form"));
        const auto Art=TownLeaderData(Form);
        if(!Art){FlowError=TEXT("城鎮隊長形態未登記");PendingPlaceKey.Empty();return;}
        for(const TCHAR* Key:{TEXT("sk"),TEXT("idle")})Add(Art->GetStringField(Key));
    }
    if(Desired!=TEXT("skip"))GetSubsystem<UDragonMusic>()->Play(FString::Printf(TEXT("town%02d"),Town->GetIntegerField(TEXT("town_type"))+1));
    ShowLoadingOverlay(TEXT("Place"),false);
    GetSubsystem<UDragonResidencySubsystem>()->Request(TEXT("Place"),Assets,EDragonResidencyTier::Chapter);
}
void UDragonGameInstance::PlaceWorldReady(){SetRulesPaused(false);}
