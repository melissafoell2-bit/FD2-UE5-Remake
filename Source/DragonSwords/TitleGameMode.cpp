#include "TitleGameMode.h"
#include "DragonMusic.h"
#include "STitleMenu.h"
#include "DragonSettings.h"
#include "DragonFrontPanels.h"
#include "DragonGameInstance.h"
#include "DragonRenderReadiness.h"
#include "DragonCanvas.h"
#include "Widgets/SLeafWidget.h"
#include "Camera/CameraActor.h"
#include "Components/AudioComponent.h"
#include "Components/PointLightComponent.h"
#include "Engine/GameViewportClient.h"
#include "Engine/Engine.h"
#include "Engine/PointLight.h"
#include "EngineUtils.h"
#include "Framework/Application/SlateApplication.h"
#include "HAL/PlatformMisc.h"
#include "Kismet/GameplayStatics.h"
#include "Kismet/KismetMaterialLibrary.h"
#include "Materials/MaterialParameterCollection.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "Sound/SoundBase.h"
#include "Sound/SoundWave.h"
#include "UnrealClient.h"
#include "Widgets/SWeakWidget.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SSlider.h"
#include "Misc/ConfigCacheIni.h"
#include "Dom/JsonObject.h"
#include "Serialization/JsonSerializer.h"
#include "GameFramework/GameUserSettings.h"
#include "Engine/StaticMeshActor.h"
#include "Components/StaticMeshComponent.h"
#include "Materials/MaterialInterface.h"
#include "Engine/Texture2D.h"

namespace
{
    class STitleWarmup : public SLeafWidget
    {
    public:
        SLATE_BEGIN_ARGS(STitleWarmup){} SLATE_ARGUMENT(UDragonGameInstance*,Game) SLATE_END_ARGS()
        void Construct(const FArguments& A){Game=A._Game;}
        virtual FVector2D ComputeDesiredSize(float)const override{return {1920,1080};}
        virtual bool SupportsKeyboardFocus()const override{return true;}
        virtual FReply OnKeyDown(const FGeometry&,const FKeyEvent&)override{return FReply::Handled();}
        virtual FReply OnMouseButtonDown(const FGeometry&,const FPointerEvent&)override{return FReply::Handled();}
        virtual int32 OnPaint(const FPaintArgs&,const FGeometry& G,const FSlateRect&,FSlateWindowElementList& Elements,int32 L,const FWidgetStyle&,bool)const override
        {
            if(!Game.IsValid())return L;
            FDragonCanvas C(G,Elements,L,Game->GetSubsystem<UDragonUiResources>());
            C.Rect(0,0,C.W,1080,FLinearColor(0,0,0,.98),0);C.Panel(TEXT("loading_panel"),(C.W-900)*.5f,420);
            C.Text(C.W*.5f,490,Game->GetSubsystem<UDragonRenderReadiness>()->StatusText(TEXT("Title")),32,C.RGB(244,248,255),true,false,.5f);
            return L+10;
        }
        TWeakObjectPtr<UDragonGameInstance> Game;
    };
	// 菜单自动操作（帧率测试、录制用）：和标题片时间表无关，只是让光标动起来
	struct FAuto { float T; int32 Dir; };
	const FAuto GAuto[] = { {3.f, 1}, {6.f, 1}, {9.f, 1}, {12.f, -1}, {15.f, -1}, {18.f, -1} };
	int32 GRecordSkip = 8;          // 录制时开头跳过的帧数（Lumen、TSR 收敛）

	float Breath(float T)
	{
		// 一呼一吸约 5.6 秒，吸气快、呼气慢，幅度再被慢噪声带一点，不像节拍器
		const float S = 0.5f + 0.5f * FMath::Sin(T * 2.f * PI / 5.6f - 1.2f);
		const float Slow = 0.5f + 0.5f * FMath::Sin(T * 0.37f + 1.f) * FMath::Sin(T * 0.23f);
		return FMath::Pow(S, 1.6f) * (0.7f + 0.3f * Slow);
	}
}

ATitleGameMode::ATitleGameMode()
{
	DefaultPawnClass = nullptr;
	PrimaryActorTick.bCanEverTick = true;
	PrimaryActorTick.bStartWithTickEnabled = true;
}

void ATitleGameMode::StartPlay()
{
	Super::StartPlay();
    GetGameInstance()->GetSubsystem<UDragonRenderReadiness>()->Begin(TEXT("Title"));
	const TCHAR* Cmd = FCommandLine::Get();
	bRecord = FParse::Param(Cmd, TEXT("TitleRecord"));
	bNoMenu = FParse::Param(Cmd, TEXT("TitleNoMenu"));
	bAuto = FParse::Param(Cmd, TEXT("TitleAuto"));
	FParse::Value(Cmd, TEXT("TitleQuitAfter="), QuitAfter);
	FParse::Value(Cmd, TEXT("TitleRecordSkip="), GRecordSkip);
	FParse::Value(Cmd, TEXT("TitleShot="), ShotAt);
	FParse::Value(Cmd, TEXT("TitleShotTime="), ShotTime);

	Mpc = LoadObject<UMaterialParameterCollection>(nullptr, TEXT("/Game/Title/MPC_Title.MPC_Title"));
	PlatesTex = LoadObject<UTexture2D>(nullptr, TEXT("/Game/Title/Tex/T_DS_Plates_C.T_DS_Plates_C"));
	if (PlatesTex)
	{
		PlatesTex->SetForceMipLevelsToBeResident(3600.f);
	}
	SwordFireCardCount = 0;
	DragonFireCardCount = 0;
	PlateActorCount = 0;
	ActivePanelMode = TEXT("none");
	UWorld* W = GetWorld();
	int32 Index = 0;
	for (TActorIterator<AActor> It(W); It; ++It)
	{
		if (It->ActorHasTag(TEXT("TitleCam")))
		{
			Cam = Cast<ACameraActor>(*It);
			if (Cam.IsValid()) CamBase = Cam->GetActorLocation();
		}
		if (It->ActorHasTag(TEXT("TitleHeat")))
		{
			if (APointLight* L = Cast<APointLight>(*It))
			{
				Heat.Add({ L, L->GetLightComponent()->Intensity, Index++ * 1.7f });
			}
		}
		TInlineComponentArray<UStaticMeshComponent*> MeshComps(*It);
		for (UStaticMeshComponent* SMC : MeshComps)
		{
			if (!SMC) continue;
			if (UMaterialInterface* Mat0 = SMC->GetMaterial(0))
			{
				const FString MatPkg = Mat0->GetOutermost()->GetName();
				if (MatPkg.StartsWith(TEXT("/Game/Title/Mat/MI_DS_SwordFire_"))) ++SwordFireCardCount;
				else if (MatPkg.StartsWith(TEXT("/Game/Title/Mat/MI_DS_DragonFire_"))) ++DragonFireCardCount;
				else if (MatPkg == TEXT("/Game/Title/Mat/M_DS_Plate")) ++PlateActorCount;
			}
		}
	}
	if (APlayerController* PC = W->GetFirstPlayerController())
	{
		if (Cam.IsValid()) PC->SetViewTarget(Cam.Get());
		PC->bShowMouseCursor = true;
	}
	for (const TCHAR* N : { TEXT("title_cursor"), TEXT("title_confirm"), TEXT("title_start") })
	{
		const FString P = FString::Printf(TEXT("/Game/Title/Audio/%s.%s"), N, N);
		if (USoundBase* S = LoadObject<USoundBase>(nullptr, *P)) Cues.Add(N, S);
	}
    GetGameInstance()->GetSubsystem<UDragonMusic>()->Play(TEXT("title"),1.5f);
	if (!bNoMenu && GEngine && GEngine->GameViewport)
	{
		Menu = SNew(STitleMenu).Owner(this);
		GEngine->GameViewport->AddViewportWidgetContent(Menu.ToSharedRef(), 10);
		FSlateApplication::Get().SetKeyboardFocus(TSharedPtr<SWidget>(Menu));
	}
	UE_LOG(LogTemp, Display, TEXT("Title: heat lights %d, cues %d, cam %d, menu %d"), Heat.Num(), Cues.Num(), Cam.IsValid() ? 1 : 0, Menu.IsValid() ? 1 : 0);
    if(GEngine&&GEngine->GameViewport)
    {
        WarmupOverlay=SNew(STitleWarmup).Game(GetGameInstance<UDragonGameInstance>());
        GEngine->GameViewport->AddViewportWidgetContent(WarmupOverlay.ToSharedRef(),100);
        FSlateApplication::Get().SetKeyboardFocus(WarmupOverlay);
    }
    ApplyAudio();
}

void ATitleGameMode::Tick(float Dt)
{
	Super::Tick(Dt);
    if(!bRenderReady&&GetGameInstance()->GetSubsystem<UDragonRenderReadiness>()->Update(TEXT("Title")))
    {
        bRenderReady=true;
        if(PlatesTex)PlatesTex->SetForceMipLevelsToBeResident(3600.f);
        if(WarmupOverlay&&GEngine&&GEngine->GameViewport)GEngine->GameViewport->RemoveViewportWidgetContent(WarmupOverlay.ToSharedRef());
        WarmupOverlay.Reset();if(Menu)FSlateApplication::Get().SetKeyboardFocus(Menu);
    }
	Clock += Dt;
    ApplyAudio();
	const float T = Clock;
	const float B = Breath(T);
	if (Mpc)
	{
		UKismetMaterialLibrary::SetScalarParameterValue(this, Mpc, TEXT("Heat"), 0.72f + 0.55f * B);
		UKismetMaterialLibrary::SetScalarParameterValue(this, Mpc, TEXT("Clock"), T);
	}
	for (const FHeatLight& H : Heat)
	{
		if (!H.Light.IsValid()) continue;
		const float F = 0.86f + 0.08f * FMath::Sin(T * 3.1f + H.Phase) + 0.06f * FMath::Sin(T * 7.3f + H.Phase * 2.3f);
		H.Light->GetLightComponent()->SetIntensity(H.Base * (0.62f + 0.55f * B) * F);
	}
	if (Cam.IsValid())
	{
		const FVector Off(FMath::Sin(T * 0.21f) * 2.4f, FMath::Sin(T * 0.17f + 1.f) * 3.2f, FMath::Sin(T * 0.13f + 2.f) * 1.6f);
		Cam->SetActorLocation(CamBase + Off);
	}
	if (bAuto && Menu.IsValid() && AutoIndex < (int32)UE_ARRAY_COUNT(GAuto) && T >= GAuto[AutoIndex].T)
	{
		Menu->Move(GAuto[AutoIndex].Dir);
		++AutoIndex;
	}
	if (Menu.IsValid()) Menu->SetClock(T);
	if (bRecord)
	{
		if (++Warmup > GRecordSkip)
		{
			FScreenshotRequest::RequestScreenshot(FPaths::ProjectSavedDir() / TEXT("TitleRecord") / FString::Printf(TEXT("f%05d.png"), RecordFrame++), true, false);
		}
	}
	if (!ShotAt.IsEmpty() && ShotTime >= 0.f && T >= ShotTime)
	{
		FScreenshotRequest::RequestScreenshot(FPaths::ProjectSavedDir() / TEXT("TitleShots") / ShotAt, true, false);
		ShotTime = -1.f;
		QuitAfter = T + 1.5f;
	}
	if (QuitAfter > 0.f && T >= QuitAfter)
	{
		QuitAfter = 0.f;
		UE_LOG(LogTemp, Display, TEXT("Title: quit at %.1f"), T);
		FPlatformMisc::RequestExit(false, TEXT("TitleQuitAfter"));
	}
}

void ATitleGameMode::PlayCue(const FString& Name)
{
    GetGameInstance()->GetSubsystem<UDragonSettings>()->PlayCue(Name);
}

void ATitleGameMode::ApplyAudio()
{if(Music)Music->SetVolumeMultiplier(GetGameInstance()->GetSubsystem<UDragonSettings>()->MusicGain());}
void ATitleGameMode::ClosePanel()
{
    if(Panel)GetGameInstance()->GetSubsystem<UDragonSettings>()->PlayCue(TEXT("panel_close"));
    if(Panel && GEngine && GEngine->GameViewport)GEngine->GameViewport->RemoveViewportWidgetContent(Panel.ToSharedRef());
    Panel.Reset();
    ActivePanelMode=TEXT("none");
    if(Menu){Menu->SetVisibility(EVisibility::Visible);FSlateApplication::Get().SetKeyboardFocus(Menu);}
}
void ATitleGameMode::ActivateSelection(int32 Selection)
{
    auto* GI=GetGameInstance<UDragonGameInstance>();if(!GI || !bRenderReady || Panel.IsValid())return;
    auto* Settings=GI->GetSubsystem<UDragonSettings>();if(Settings->IsOpen())return;
    const TWeakObjectPtr<ATitleGameMode> WeakThis(this);
    if(Selection==3)
    {ActivePanelMode=TEXT("settings");Menu->SetVisibility(EVisibility::Hidden);Settings->Open([WeakThis]{if(ATitleGameMode* Self=WeakThis.Get())Self->ClosePanel();});return;}
    const EDragonFrontPanelMode PanelMode=Selection==1?EDragonFrontPanelMode::LoadTavern:Selection==2?EDragonFrontPanelMode::ContinueField:EDragonFrontPanelMode::NewGame;
    ActivePanelMode=Selection==1?TEXT("load"):Selection==2?TEXT("continue"):TEXT("start");
    Menu->SetVisibility(EVisibility::Hidden);
    Panel=DragonFrontPanels::Create(GI,PanelMode,
        [WeakThis]{if(ATitleGameMode* Self=WeakThis.Get())Self->ClosePanel();},
        [WeakThis]{if(ATitleGameMode* Self=WeakThis.Get()){if(Self->Music)Self->Music->Stop();Self->ClosePanel();}});
    GEngine->GameViewport->AddViewportWidgetContent(Panel.ToSharedRef(),20);Settings->PlayCue(TEXT("panel_open"));
}

TSharedRef<FJsonObject> ATitleGameMode::Diagnostics() const
{
    auto Out=MakeShared<FJsonObject>();
    const float B=Breath(Clock);
    const bool bSettingsOpen=GetGameInstance()&&GetGameInstance()->GetSubsystem<UDragonSettings>()->IsOpen();
    const int32 CurPlatesX=PlatesTex?PlatesTex->GetSizeX():0;
    const int32 CurPlatesY=PlatesTex?PlatesTex->GetSizeY():0;
    Out->SetBoolField(TEXT("render_ready"),bRenderReady);
    Out->SetNumberField(TEXT("clock"),double(Clock));
    Out->SetNumberField(TEXT("heat"),double(0.72f+0.55f*B));
    Out->SetBoolField(TEXT("mpc_valid"),Mpc!=nullptr);
    Out->SetBoolField(TEXT("cam_valid"),Cam.IsValid());
    Out->SetNumberField(TEXT("heat_light_count"),double(Heat.Num()));
    Out->SetNumberField(TEXT("sword_fire_cards"),double(SwordFireCardCount));
    Out->SetNumberField(TEXT("dragon_fire_cards"),double(DragonFireCardCount));
    Out->SetNumberField(TEXT("total_pyro_fire_cards"),double(SwordFireCardCount+DragonFireCardCount));
    Out->SetNumberField(TEXT("plate_actors"),double(PlateActorCount));
    Out->SetNumberField(TEXT("plates_size_x"),double(CurPlatesX));
    Out->SetNumberField(TEXT("plates_size_y"),double(CurPlatesY));
    Out->SetBoolField(TEXT("plates_8k_loaded"),CurPlatesX==8192&&CurPlatesY==8192);
    Out->SetBoolField(TEXT("menu_visible"),Menu.IsValid()&&Menu->GetVisibility()==EVisibility::Visible);
    Out->SetBoolField(TEXT("panel_open"),Panel.IsValid()||bSettingsOpen);
    Out->SetStringField(TEXT("panel_mode"),ActivePanelMode);
    return Out;
}

void ATitleGameMode::EndPlay(const EEndPlayReason::Type Reason)
{
    if(UGameInstance* GI=GetGameInstance())
        if(auto* Readiness=GI->GetSubsystem<UDragonRenderReadiness>())Readiness->Release(TEXT("Title"));
    if(GEngine && GEngine->GameViewport)
    {
        if(WarmupOverlay.IsValid())GEngine->GameViewport->RemoveViewportWidgetContent(WarmupOverlay.ToSharedRef());
        if(Panel.IsValid())GEngine->GameViewport->RemoveViewportWidgetContent(Panel.ToSharedRef());
        if(Menu.IsValid())GEngine->GameViewport->RemoveViewportWidgetContent(Menu.ToSharedRef());
    }
    WarmupOverlay.Reset();
    Panel.Reset();
    Menu.Reset();
    Super::EndPlay(Reason);
}
