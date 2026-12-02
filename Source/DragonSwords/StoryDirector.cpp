#include "StoryDirector.h"
#include "DragonMapSpellVfx.h"
#include "DragonLaserMapVfx.h"
#include "DragonRenderReadiness.h"
#include "DragonSettings.h"
#include "DragonMusic.h"
#include "DragonSfx.h"
#include "DragonResidencySubsystem.h"
#include "NiagaraActor.h"
#include "NiagaraComponent.h"
#include "NiagaraSystem.h"
#include "NiagaraEmitter.h"
#include "NiagaraEmitterHandle.h"
#include "NiagaraRendererProperties.h"
#include "NiagaraSystemInstanceController.h"
#include "MaterialShared.h"
#include "ShaderCompilerCore.h"
#include "Camera/PlayerCameraManager.h"
#include "DragonUiResources.h"
#include "Dom/JsonValue.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "SPrologueDialog.h"
#include "DragonGameInstance.h"
#include "Animation/AnimSequence.h"
#include "Animation/SkeletalMeshActor.h"
#include "CineCameraActor.h"
#include "CineCameraComponent.h"
#include "Components/AudioComponent.h"
#include "Components/PointLightComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Components/SceneComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "ContentStreaming.h"
#include "ShaderCompiler.h"
#include "Materials/MaterialInterface.h"
#include "Materials/MaterialInstance.h"
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "Engine/PointLight.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/StaticMesh.h"
#include "Engine/StaticMeshActor.h"
#include "Engine/Texture2D.h"
#include "EngineUtils.h"
#include "GameFramework/PlayerController.h"
#include "Kismet/GameplayStatics.h"
#include "Kismet/KismetMaterialLibrary.h"
#include "Materials/MaterialParameterCollection.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/PackageName.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "ProfilingDebugging/CsvProfiler.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Sound/SoundBase.h"
#include "UnrealClient.h"
#include "Widgets/SWeakWidget.h"

namespace
{
	constexpr float Tick18 = 65536.f / 1193182.f;	// 原版 BIOS tick ≈ 54.9 ms
	constexpr float TileTicks = 6.f;				// 走一格 6 个 tick（UE 版 docs/SOURCE_STORY.md 0x10DB2）

	TSharedPtr<FJsonObject> ReadJson(const FString& Name)
	{
		const FString Path = FPaths::ProjectContentDir() / TEXT("Prologue/Data") / Name;
		FString Text;
		TSharedPtr<FJsonObject> Obj;
		if (!FFileHelper::LoadFileToString(Text, *Path) || !FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text), Obj))
		{
			UE_LOG(LogTemp, Error, TEXT("Prologue: 读不了 %s"), *Path);
			return nullptr;
		}
		return Obj;
	}

	// "/Game/A/B" → "/Game/A/B.B"
	FString ObjPath(const FString& P)
	{
		return P.Contains(TEXT(".")) ? P : P + TEXT(".") + FPaths::GetBaseFilename(P);
	}

	FIntPoint DirStep(int32 Dir)
	{
		switch (Dir & 3)
		{
		case 0: return FIntPoint(0, 1);
		case 1: return FIntPoint(-1, 0);
		case 2: return FIntPoint(0, -1);
		default: return FIntPoint(1, 0);
		}
	}

	FVector2D Vec2(const TSharedPtr<FJsonObject>& O, const TCHAR* Field, FVector2D Default)
	{
		const TArray<TSharedPtr<FJsonValue>>* A;
		return O->TryGetArrayField(Field, A) && A->Num() >= 2 ? FVector2D((*A)[0]->AsNumber(), (*A)[1]->AsNumber()) : Default;
	}
}

AStoryDirector::AStoryDirector()
{
	PrimaryActorTick.bCanEverTick = true;
}

bool AStoryDirector::LoadData()
{
	Script = ReadJson(TEXT("prologue_script.json"));
	Maps = ReadJson(TEXT("maps.json"));
	CastData = ReadJson(TEXT("cast.json"));
	if (!Script || !Maps || !CastData) return false;
	Steps = Script->GetArrayField(TEXT("steps"));
	return true;
}

TSharedPtr<FJsonObject> AStoryDirector::StepObj(int32 Index) const
{
	return Steps.IsValidIndex(Index) ? Steps[Index]->AsObject() : nullptr;
}

void AStoryDirector::CleanupStoryActors()
{
	EndLaserItemFx();
	EndBeam();
	if (KeyGold.IsValid()) KeyGold->Destroy();
	if (KeyBlack.IsValid()) KeyBlack->Destroy();
	if (KeyGlow.IsValid()) KeyGlow->Destroy();
	for (auto& S : KeySmall) if (S.IsValid()) S->Destroy();
	for (auto& G : KeyGems)
	{
		if (G.OnKey.IsValid()) G.OnKey->Destroy();
		if (G.Loose.IsValid()) G.Loose->Destroy();
		if (G.Light.IsValid()) G.Light->Destroy();
	}
	for (auto& L : KeyStudio) if (L.IsValid()) L->Destroy();
	KeyGold.Reset(); KeyBlack.Reset(); KeyGlow.Reset();
	KeySmall.Empty(); KeyGems.Empty(); KeyStudio.Empty(); CircleLamps.Empty();
	CircleMid = nullptr;
	RitualT = KeyFloatT = KeyHideT = -1.f;
	RitualStage = CastCount = 0;
	CastEnd = -1.f;
	bCamOverride = false;
	for (auto& F : Flashes) if (F.Light.IsValid()) F.Light->Destroy();
	Flashes.Empty();
	for (auto& L : PooledEntryLights) if (L.IsValid()) L->Destroy();
	PooledEntryLights.Empty();
	CachedOccValues.Reset();
	CleanupUnitDeaths();
	for (auto& U : Units) if (U.Actor.IsValid()) U.Actor->Destroy();
	Units.Empty();
}

void AStoryDirector::BuildEndingSteps()
{
	UDragonGameInstance* GI = GetGameInstance<UDragonGameInstance>();
	if (!GI || !GI->EndingData || !Maps) return;
	const TSharedPtr<FJsonObject> ED = GI->EndingData;

	auto NumArr = [](double A, double B)
	{
		TArray<TSharedPtr<FJsonValue>> Arr;
		Arr.Add(MakeShared<FJsonValueNumber>(A));
		Arr.Add(MakeShared<FJsonValueNumber>(B));
		return Arr;
	};

	auto Map99 = MakeShared<FJsonObject>();
	Map99->SetStringField(TEXT("level"), ED->GetStringField(TEXT("ending_level")));
	Map99->SetArrayField(TEXT("origin"), NumArr(0.0, 0.0));
	Map99->SetArrayField(TEXT("dx"), NumArr(100.0, 0.0));
	Map99->SetArrayField(TEXT("dy"), NumArr(0.0, 100.0));
	Map99->SetNumberField(TEXT("cam_pitch"), 55.0);
	Map99->SetNumberField(TEXT("cam_hfov"), 42.0);
	Map99->SetNumberField(TEXT("cam_dist"), 1850.0);
	Map99->SetNumberField(TEXT("cam_z"), 20.0);
	Map99->SetNumberField(TEXT("unit_scale"), 1.0);
	Map99->SetArrayField(TEXT("ground_match"), {});
	Maps->SetObjectField(TEXT("99"), Map99);

	if (TSharedPtr<FJsonObject> Map30 = GI->TacticalMapData(30))
	{
		Maps->SetObjectField(TEXT("30"), Map30);
	}

	Steps.Reset();
	auto Push = [this](const TSharedRef<FJsonObject>& Obj)
	{
		Steps.Add(MakeShared<FJsonValueObject>(Obj));
	};
	auto MakeOp = [](const TCHAR* Op)
	{
		auto O = MakeShared<FJsonObject>();
		O->SetStringField(TEXT("op"), Op);
		return O;
	};
	auto PushWait = [&](double Ms)
	{
		auto O = MakeOp(TEXT("wait_ms"));
		O->SetNumberField(TEXT("ms"), Ms);
		Push(O);
	};
	auto PushOvFade = [&](const TCHAR* Layer, double To, double Sec)
	{
		auto O = MakeOp(TEXT("overlay_fade"));
		O->SetStringField(TEXT("layer"), Layer);
		O->SetNumberField(TEXT("to"), To);
		O->SetNumberField(TEXT("sec"), Sec);
		Push(O);
	};
	auto PushWhite = [&](double From, double To, double Sec)
	{
		auto O = MakeOp(TEXT("white"));
		O->SetNumberField(TEXT("from"), From);
		O->SetNumberField(TEXT("to"), To);
		O->SetNumberField(TEXT("sec"), Sec);
		Push(O);
	};

	const bool bTrue = GI->bTrueEnding;
	const TSharedPtr<FJsonObject> Branch = ED->GetObjectField(bTrue ? TEXT("ending30") : TEXT("ending27"));
	const TArray<TSharedPtr<FJsonValue>>& Captions = Branch->GetArrayField(TEXT("captions"));
	auto PushCaptions = [&](int32 GroupIdx)
	{
		if (!Captions.IsValidIndex(GroupIdx)) return;
		for (const TSharedPtr<FJsonValue>& EntryV : Captions[GroupIdx]->AsArray())
		{
			auto O = MakeOp(TEXT("dialogue"));
			O->SetArrayField(TEXT("segments"), EntryV->AsArray());
			Push(O);
		}
	};

	{
		auto O = MakeOp(TEXT("load_map"));
		O->SetNumberField(TEXT("map"), 99);
		O->SetBoolField(TEXT("stay_black"), true);
		O->SetArrayField(TEXT("roster"), {});
		O->SetArrayField(TEXT("party"), {});
		Push(O);
	}
	{
		auto O = MakeOp(TEXT("music"));
		O->SetNumberField(TEXT("span"), bTrue ? 15 : 14);
		Push(O);
	}
	{
		auto O = MakeOp(TEXT("overlay_set"));
		O->SetStringField(TEXT("sky"), TEXT("T_EndSky"));
		O->SetStringField(TEXT("city"), TEXT("T_EndCity"));
		O->SetStringField(TEXT("end"), TEXT("T_TheEnd"));
		Push(O);
	}
	PushOvFade(TEXT("sky"), 1.0, 0.0);
	Push(MakeOp(TEXT("fade_in")));
	PushWait(1000.0);
	PushOvFade(TEXT("city"), 1.0, 0.0);
	PushWhite(1.0, 0.0, 0.256);
	PushWait(2000.0);
	PushCaptions(0);
	PushWait(500.0);
	for (int32 I = 0; I < 3; ++I)
	{
		PushWhite(1.0, 0.0, 0.256);
		PushWait(200.0);
	}
	PushOvFade(TEXT("city"), 0.0, 1.94);
	PushWait(1940.0);
	PushCaptions(1);
	PushWait(2800.0);
	PushCaptions(2);
	PushWait(2700.0);
	{
		auto O = MakeOp(TEXT("fade_out"));
		O->SetNumberField(TEXT("sec"), 1.3);
		Push(O);
	}
	PushOvFade(TEXT("sky"), 0.0, 0.0);

	const TSharedPtr<FJsonObject> CenterObj = ED->GetObjectField(TEXT("center_text"));
	auto PushCenter = [&]()
	{
		auto O = MakeOp(TEXT("center_text"));
		O->SetStringField(TEXT("text"), CenterObj->GetStringField(TEXT("text")));
		O->SetNumberField(TEXT("sec"), CenterObj->GetNumberField(TEXT("sec")));
		O->SetNumberField(TEXT("fade_in"), CenterObj->GetNumberField(TEXT("fade_in")));
		O->SetNumberField(TEXT("fade_out"), CenterObj->GetNumberField(TEXT("fade_out")));
		Push(O);
	};

	if (bTrue)
	{
		{
			auto O = MakeOp(TEXT("load_map"));
			O->SetNumberField(TEXT("map"), 30);
			O->SetBoolField(TEXT("stay_black"), true);
			O->SetArrayField(TEXT("roster"), {});
			O->SetArrayField(TEXT("party"), {});
			Push(O);
		}
		{
			auto O = MakeOp(TEXT("camera"));
			O->SetArrayField(TEXT("cell"), Branch->GetArrayField(TEXT("epilogue_cam_start")));
			Push(O);
		}
		{
			auto O = MakeOp(TEXT("overlay_set"));
			O->SetStringField(TEXT("sky"), TEXT("T_EndSky"));
			O->SetStringField(TEXT("city"), TEXT("T_EndCity"));
			O->SetStringField(TEXT("end"), TEXT("T_TheEnd"));
			Push(O);
		}
		{
			auto O = MakeOp(TEXT("music"));
			O->SetNumberField(TEXT("span"), 15);
			Push(O);
		}
		PushCenter();
		PushOvFade(TEXT("dim"), Branch->GetNumberField(TEXT("epilogue_dim")), 0.0);
		{
			auto O = MakeOp(TEXT("cam_exposure"));
			O->SetNumberField(TEXT("bias"), Branch->GetNumberField(TEXT("epilogue_exposure_bias")));
			Push(O);
		}
		{
			auto O = MakeOp(TEXT("camera"));
			O->SetArrayField(TEXT("cell"), Branch->GetArrayField(TEXT("epilogue_cam_end")));
			O->SetNumberField(TEXT("drift"), Branch->GetNumberField(TEXT("epilogue_drift_cm_per_s")));
			Push(O);
		}
		Push(MakeOp(TEXT("fade_in")));
	}
	else
	{
		PushCenter();
		{
			auto O = MakeOp(TEXT("music"));
			O->SetNumberField(TEXT("span"), 14);
			Push(O);
		}
		PushOvFade(TEXT("sky"), 1.0, 0.0);
		PushOvFade(TEXT("dim"), Branch->GetNumberField(TEXT("epilogue_dim")), 0.0);
		Push(MakeOp(TEXT("fade_in")));
	}

	const TSharedPtr<FJsonObject> Epilogues = ED->GetObjectField(TEXT("epilogues"));
	for (const UDragonGameInstance::FEndingPartyMember& M : GI->EndingPartySnapshot)
	{
		const TSharedPtr<FJsonObject>* Ep = nullptr;
		if (!Epilogues->TryGetObjectField(FString::FromInt(M.CharacterId), Ep)) continue;
		auto O = MakeOp(TEXT("epilogue"));
		O->SetNumberField(TEXT("character_id"), M.CharacterId);
		O->SetNumberField(TEXT("portrait"), M.Form >= 0 ? M.Form : (*Ep)->GetIntegerField(TEXT("default_portrait")));
		O->SetStringField(TEXT("name"), M.Name.IsEmpty() ? (*Ep)->GetStringField(TEXT("default_name")) : M.Name);
		O->SetStringField(TEXT("job"), M.Job.IsEmpty() ? (*Ep)->GetStringField(TEXT("default_job")) : M.Job);
		O->SetArrayField(TEXT("pages"), (*Ep)->GetArrayField(TEXT("pages")));
		O->SetNumberField(TEXT("sec"), (*Ep)->GetNumberField(TEXT("sec_per_page")));
		Push(O);
	}

	{
		auto O = MakeOp(TEXT("fade_out"));
		O->SetNumberField(TEXT("sec"), 0.8);
		Push(O);
	}
	PushOvFade(TEXT("sky"), 0.0, 0.0);
	PushOvFade(TEXT("dim"), 0.0, 0.0);
	{
		auto O = MakeOp(TEXT("music"));
		O->SetNumberField(TEXT("span"), -1);
		Push(O);
	}
	PushWait(2600.0);
	PushOvFade(TEXT("end"), 1.0, 2.0);
	PushWait(2100.0);
	Push(MakeOp(TEXT("story_end")));
}

void AStoryDirector::BeginPlay()
{
	Super::BeginPlay();
	if (!LoadData()) return;

	const TCHAR* Cmd = FCommandLine::Get();
	FParse::Value(Cmd, TEXT("PrologueAuto="), AutoDelay);
	bShots = FParse::Param(Cmd, TEXT("PrologueShots"));
	bQuitAtEnd = FParse::Param(Cmd, TEXT("PrologueQuit"));
	bRecord = FParse::Param(Cmd, TEXT("PrologueRecord"));
	FParse::Value(Cmd, TEXT("PrologueStop="), StopStep);
	// 看图用：-PrologueTour=cx,cy,距离;cx,cy,距离;… 配 -PrologueStop=N：剧情跑到第 N 步停下后镜头逐个机位拍一张（Saved/PrologueShots/tour_<图>_<序号>.png），拍完退出
	{
		FString TourStr;
		if (FParse::Value(Cmd, TEXT("PrologueTour="), TourStr, false)) TourStr.ParseIntoArray(Tour, TEXT(";"));
		FParse::Value(Cmd, TEXT("PrologueTourWait="), TourWait);
		bFast = FParse::Param(Cmd, TEXT("PrologueFast"));
	}
	bPerf = FParse::Param(Cmd, TEXT("ProloguePerf"));		// scripts/perf_prologue.py：CSV 里按步打事件，结束时先停 csvprofile 再退
	// 关卡里两盏平行光会让引擎在屏幕左上角报「Multiple directional lights…」：正式包不显示，这里也关掉屏幕提示
	if (GEngine) GEngine->Exec(GetWorld(), TEXT("DisableAllScreenMessages"));

	UDragonGameInstance* GI = GetGameInstance<UDragonGameInstance>();
	EntrySound = DragonResolveOrLoad<USoundBase>(GI, TEXT("/Game/Prologue/Audio/S_Entry95.S_Entry95"));
	if (!EntrySound && GI)
	{
		const FString EntryPath = GI->SkyKeyAssetPath(TEXT("sfx_entry95"));
		if (!EntryPath.IsEmpty()) EntrySound = DragonResolveOrLoad<USoundBase>(GI, EntryPath);
	}
	for (const TCHAR* P : {TEXT("/Game/Prologue/UI/T_PanelL.T_PanelL"), TEXT("/Game/Prologue/UI/T_PanelR.T_PanelR"), TEXT("/Game/Prologue/UI/T_Arrow.T_Arrow"), TEXT("/Game/Prologue/UI/T_TitleBand.T_TitleBand")})
	{
		UTexture2D* T = DragonResolveOrLoad<UTexture2D>(GI, P);
		if (T) { T->Filter = TF_Trilinear; T->AddressX = TA_Clamp; T->AddressY = TA_Clamp; }
		UiTextures.Add(T);
	}

	if (GI && GI->bEndingActive && !bTactical)
	{
		bEndingMode = true;
		BuildEndingSteps();
	}

	// 换图回来接着跑；第一次进来看命令行 -PrologueStart=N
	int32 Start = 0;
	FParse::Value(Cmd, TEXT("PrologueStart="), Start);
	if (GI && GI->PendingStep >= 0)
	{
		Step = GI->PendingStep;
		View.Fade = GI->Fade;
		GI->PendingStep = -1;
		RecordFrame = GI->RecordFrame;		// 录制：换图后帧号、声音事件接着上一张图
		SoundLog = GI->SoundLog;
	}
	else
	{
		Step = Start;
		View.Fade = 1.f;
	}

	// 战棋地图里摆的演示棋子 / 移动范围格不要
	for (TActorIterator<ASkeletalMeshActor> It(GetWorld()); It; ++It)
	{
		It->SetActorHiddenInGame(true);
	}
	for (TActorIterator<AStaticMeshActor> It(GetWorld()); It; ++It)
	{
		const UStaticMesh* M = It->GetStaticMeshComponent() ? It->GetStaticMeshComponent()->GetStaticMesh() : nullptr;
		if ((M && M->GetName().Contains(TEXT("RangeOverlay"))) || It->GetName().StartsWith(TEXT("M20_Eye_")))
		{
			It->SetActorHiddenInGame(true);
		}
	}

	FActorSpawnParameters P;
	P.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
	Cam = GetWorld()->SpawnActor<ACineCameraActor>(FVector::ZeroVector, FRotator::ZeroRotator, P);
	if (UCineCameraComponent* C = Cam->GetCineCameraComponent())
	{
		C->Filmback.SensorWidth = 36.f;
		C->Filmback.SensorHeight = 20.25f;
		C->FocusSettings.FocusMethod = ECameraFocusMethod::DoNotOverride;
	}
	if (APlayerController* PC = UGameplayStatics::GetPlayerController(this, 0)) PC->SetViewTarget(Cam.Get());

	Dialog = SNew(SPrologueDialog).Director(this);
	if (GEngine && GEngine->GameViewport)
	{
		GEngine->GameViewport->AddViewportWidgetContent(Dialog.ToSharedRef(), 10);
	}
	Phase = EPhase::Run;
    if(bTactical)
    {
        StartTactical();
    }
}

void AStoryDirector::StartTactical()
{
    if(TacticalShadowCacheOriginal>=0 && VsmRebuild>0 && GEngine)
        GEngine->Exec(GetWorld(),*FString::Printf(TEXT("r.Shadow.Virtual.Cache %d"),TacticalShadowCacheOriginal));
    TacticalShadowCacheOriginal=-1;VsmRebuild=0;
    if(MapSpellVfx){MapSpellVfx->DestroyComponent();MapSpellVfx=nullptr;}
    bTactical=true;bEndingMode=false;
    CleanupStoryActors();
    TacticalSlots.Empty();Roster.Empty();
    bLastStoryActive=false;bStoryRitualTriggered=false;bLastStoryBeam=false;bLastStoryShake=false;bLastStoryTeleport=false;
    LastStoryTelOrigin=LastStoryTelDest=FIntPoint(-1,-1);LastStoryTelSlot=-1;
    LastStoryMusicSpan=-999;PrevStoryCamCell=FVector2D(-999.f,-999.f);TacticalWarmFade=1.f;
    bAiCamTracking=false;AiCamTrackedSlot=-1;AiCamTrackedCell=FVector2D::ZeroVector;
    StoryTriggeredEntries.Reset();StoryTriggeredSpins.Reset();
    PreviouslyAliveSlots.Reset();PoisonTriggeredDeaths.Reset();bPoisonPageWaitingDeaths=false;
    ShakeLeft=ShakeAmp=ShakeClock=WhiteFrom=WhiteTo=WhiteT=WhiteDur=BlinkLeft=BlinkClock=0.f;BlinkSlot=-1;
    StoryBackgroundScrollSpeed=1;MapClockSpeedScale=1.f;FlightTurbulenceClock=0.f;FlightTurbulenceAmp=0.f;
    View.bOpen=false;View.TitleAlpha=0;View.Fade=1;View.White=0;View.BeamA=0;
    bTacticalReady=false;bTacticalRosterReady=false;
    TacticalWarmFrames=TacticalStreamingReadyFrames=0;
    GroundFxEvents.Reset();ItemFxActiveSlots.Reset();
    SelectionSec0Key=FSelectionRangeCacheKey{};
    CachedOccValues.Reset();
    BattleOutFade=0.f;
    auto* GI=GetGameInstance<UDragonGameInstance>();
    bFastBattleReturn=GI->ConsumeReturningFromBattle();
    GI->GetSubsystem<UDragonRenderReadiness>()->Begin(TEXT("Tactical"));
    TacticalState=GI->GetDiagnosticsJsonObject();
    const int32 Id=GI->DesiredTacticalMap(TacticalState);TacticalMap=GI->TacticalMapData(Id);
    if(!TacticalMap){TacticalError=TEXT("Missing tactical map data");return;}
    GI->WarmTacticalPortraitsForState(TacticalState,Id,nullptr);
    Maps->SetObjectField(FString::FromInt(Id),TacticalMap);
    CastData=MakeShared<FJsonObject>(*CastData);CastData->SetObjectField(TEXT("forms"),TacticalMap->GetObjectField(TEXT("forms")));
    auto S=MakeShared<FJsonObject>();S->SetNumberField(TEXT("map"),Id);
    S->SetArrayField(TEXT("roster"),{});S->SetArrayField(TEXT("party"),{});
    SetupMap(S);Phase=EPhase::Done;
    if(TacticalState)
    {
        PrewarmGroundGrid(TacticalState->GetIntegerField(TEXT("map_width")),TacticalState->GetIntegerField(TEXT("map_height")));
    }
    BindTacticalChests();
    UpdateTacticalChests();
    if(!TacticalHud)InitTacticalHud();
    TickTactical(0);
}

void AStoryDirector::EndPlay(const EEndPlayReason::Type Reason)
{
    if(GetGameInstance())
        GetGameInstance()->GetSubsystem<UDragonRenderReadiness>()->Release(bTactical?TEXT("Tactical"):(bEndingMode?TEXT("Ending"):TEXT("Opening")));
    if(bTactical && TacticalShadowCacheOriginal>=0 && VsmRebuild>0 && GEngine)
        GEngine->Exec(GetWorld(),*FString::Printf(TEXT("r.Shadow.Virtual.Cache %d"),TacticalShadowCacheOriginal));
	CleanupStoryActors();
	if (UDragonGameInstance* GI = GetGameInstance<UDragonGameInstance>())
	{
		GI->PhaseBanner().ClearGpuMosaicTarget();
		GI->RecordFrame = RecordFrame;
		GI->SoundLog = SoundLog;
	}
	if (GEngine && GEngine->GameViewport)
	{
		if (TacticalHud.IsValid())
		{
			GEngine->GameViewport->RemoveViewportWidgetContent(TacticalHud.ToSharedRef());
		}
		if (Dialog.IsValid())
		{
			GEngine->GameViewport->RemoveViewportWidgetContent(Dialog.ToSharedRef());
		}
	}
	TacticalHud.Reset();
	Dialog.Reset();
	Super::EndPlay(Reason);
}

int32 AStoryDirector::CurrentMapIdForLevel() const
{
	const FString Pkg = UWorld::RemovePIEPrefix(GetWorld()->GetOutermost()->GetName());
	for (const auto& KV : Maps->Values)
	{
		const TSharedPtr<FJsonObject> M = KV.Value->AsObject();
		if (M && M->GetStringField(TEXT("level")) == Pkg) return FCString::Atoi(*KV.Key);
	}
	return -1;
}

void AStoryDirector::SetupMap(const TSharedPtr<FJsonObject>& S)
{
	MapId = S->GetIntegerField(TEXT("map"));
	const TSharedPtr<FJsonObject> M = Maps->GetObjectField(FString::FromInt(MapId));
	Origin = Vec2(M, TEXT("origin"), FVector2D::ZeroVector);
	AxisGX = Vec2(M, TEXT("dx"), FVector2D(100, 0));
	AxisGY = Vec2(M, TEXT("dy"), FVector2D(0, 100));
	CamPitch = M->GetNumberField(TEXT("cam_pitch"));
	CamFov = M->GetNumberField(TEXT("cam_hfov"));
	CamDist = M->GetNumberField(TEXT("cam_dist"));
	CamZ = M->GetNumberField(TEXT("cam_z"));
	UnitScale = M->HasField(TEXT("unit_scale")) ? M->GetNumberField(TEXT("unit_scale")) : 1.f;
	YawOffset = CastData->GetNumberField(TEXT("yaw_offset"));
	GroundMatch.Reset();
	const TArray<TSharedPtr<FJsonValue>>* GroundArr = nullptr;
	if (M->TryGetArrayField(TEXT("ground_match"), GroundArr))
	{
		for (const TSharedPtr<FJsonValue>& V : *GroundArr) GroundMatch.Add(V->AsString());
	}
	UGameInstance* GI = GetGameInstance();
	FString Mpc;
	OccMpc = M->TryGetStringField(TEXT("occ_mpc"), Mpc) ? DragonResolveOrLoad<UMaterialParameterCollection>(GI, ObjPath(Mpc)) : nullptr;
	// 地图的海浪 / 风 / 焦散读 MPC01_Time.Frame（战棋地图出片时由序列逐帧键：帧号 + 48）→ 这里每帧按游戏时间写；风力 MPC 照出片序列的定值
	TimeMpc = M->TryGetStringField(TEXT("time_mpc"), Mpc) ? DragonResolveOrLoad<UMaterialParameterCollection>(GI, ObjPath(Mpc)) : nullptr;
	TimeParam = M->HasField(TEXT("time_param")) ? FName(*M->GetStringField(TEXT("time_param"))) : NAME_None;
	TimeFps = M->HasField(TEXT("time_fps")) ? M->GetNumberField(TEXT("time_fps")) : 30.f;
	TimeOffset = M->HasField(TEXT("time_offset")) ? M->GetNumberField(TEXT("time_offset")) : 0.f;
	const TArray<TSharedPtr<FJsonValue>>* Scalars = nullptr;
	if (M->TryGetArrayField(TEXT("mpc_scalars"), Scalars))
	{
		for (const TSharedPtr<FJsonValue>& V : *Scalars)
		{
			const TArray<TSharedPtr<FJsonValue>>& A = V->AsArray();
			if (UMaterialParameterCollection* C = DragonResolveOrLoad<UMaterialParameterCollection>(GI, ObjPath(A[0]->AsString())))
			{
				UKismetMaterialLibrary::SetScalarParameterValue(this, C, FName(*A[1]->AsString()), A[2]->AsNumber());
			}
		}
	}
	if (UCineCameraComponent* C = Cam.IsValid() ? Cam->GetCineCameraComponent() : nullptr)
	{
		C->PostProcessSettings.bOverride_AutoExposureBias = false;
		C->PostProcessBlendWeight = 0.f;
		C->CurrentFocalLength = 0.5f * C->Filmback.SensorWidth / FMath::Tan(FMath::DegreesToRadians(CamFov * 0.5f));
	}
	View.bEpFlush = false;
	GroundCache.Reset();
	FlatGroundZ.Reset();
	FlatGroundWidth = FlatGroundHeight = 0;
	FlatCursorZ.Reset();
	FlatCursorWidth = FlatCursorHeight = 0;
	ParsedCellOffsets.Reset();
	const TSharedPtr<FJsonObject>* CellOffsetsObj = nullptr;
	if (M->TryGetObjectField(TEXT("cell_offsets"), CellOffsetsObj) && CellOffsetsObj && (*CellOffsetsObj).IsValid())
	{
		for (const TPair<FString, TSharedPtr<FJsonValue>>& KV : (*CellOffsetsObj)->Values)
		{
			FString Left, Right;
			if (KV.Key.Split(TEXT(","), &Left, &Right) && KV.Value.IsValid() && KV.Value->Type == EJson::Array)
			{
				const auto& XYZ = KV.Value->AsArray();
				if (XYZ.Num() >= 3)
					ParsedCellOffsets.Add(FIntPoint(FCString::Atoi(*Left), FCString::Atoi(*Right)), FVector(XYZ[0]->AsNumber(), XYZ[1]->AsNumber(), XYZ[2]->AsNumber()));
			}
		}
	}
	CellZ.Reset();
	const TArray<TSharedPtr<FJsonValue>>* ZRows = nullptr;
	if (M->TryGetArrayField(TEXT("cell_z"), ZRows))
	{
		for (const TSharedPtr<FJsonValue>& RowV : *ZRows)
		{
			TArray<float>& R = CellZ.AddDefaulted_GetRef();
			for (const TSharedPtr<FJsonValue>& V : RowV->AsArray()) R.Add(V->AsNumber());
		}
		if (CellZ.Num() > 0 && CellZ[0].Num() > 0)
		{
			FlatGroundHeight = CellZ.Num();
			FlatGroundWidth = CellZ[0].Num();
			FlatGroundZ.SetNumUninitialized(FlatGroundWidth * FlatGroundHeight);
			for (int32 RY = 0; RY < FlatGroundHeight; ++RY)
			{
				const TArray<float>& R = CellZ[RY];
				for (int32 RX = 0; RX < FlatGroundWidth; ++RX)
					FlatGroundZ[RY * FlatGroundWidth + RX] = R.Num() > 0 ? R[FMath::Clamp(RX, 0, R.Num() - 1)] : CamZ;
			}
		}
	}
	CursorZ.Reset();
	const TArray<TSharedPtr<FJsonValue>>* CursorZRows = nullptr;
	if (M->TryGetArrayField(TEXT("cursor_z"), CursorZRows))
	{
		for (const TSharedPtr<FJsonValue>& RowV : *CursorZRows)
		{
			TArray<float>& R = CursorZ.AddDefaulted_GetRef();
			for (const TSharedPtr<FJsonValue>& V : RowV->AsArray()) R.Add(V->AsNumber());
		}
		if (CursorZ.Num() > 0 && CursorZ[0].Num() > 0)
		{
			FlatCursorHeight = CursorZ.Num();
			FlatCursorWidth = CursorZ[0].Num();
			FlatCursorZ.SetNumUninitialized(FlatCursorWidth * FlatCursorHeight);
			for (int32 RY = 0; RY < FlatCursorHeight; ++RY)
			{
				const TArray<float>& R = CursorZ[RY];
				for (int32 RX = 0; RX < FlatCursorWidth; ++RX)
					FlatCursorZ[RY * FlatCursorWidth + RX] = R.Num() > 0 ? R[FMath::Clamp(RX, 0, R.Num() - 1)] : GroundZ(RX, RY);
			}
		}
	}
	bCamFollowGround = M->HasField(TEXT("cam_follow_ground")) && M->GetBoolField(TEXT("cam_follow_ground"));
	FString GroundUiTheme;
	bSnowGroundUi = (M->TryGetStringField(TEXT("ground_ui_theme"), GroundUiTheme) && GroundUiTheme == TEXT("snow"))
		|| MapId == 15 || MapId == 16;
	SelectionSec0Key = FSelectionRangeCacheKey{};
	CachedOccValues.Reset();
	BattleOutFade = 0.f;
	CamCenterSlot = CamCenterUntil = -1;
	CamCenterHide.Reset();
	const TSharedPtr<FJsonObject>* CamCenter = nullptr;
	if (M->TryGetObjectField(TEXT("cam_center"), CamCenter))
	{
		CamCenterSlot = (*CamCenter)->GetIntegerField(TEXT("slot"));
		CamCenterUntil = (*CamCenter)->GetIntegerField(TEXT("until_step"));
		const TArray<TSharedPtr<FJsonValue>>* Hide = nullptr;
		if ((*CamCenter)->TryGetArrayField(TEXT("hide_slots"), Hide))
		{
			for (const TSharedPtr<FJsonValue>& V : *Hide) CamCenterHide.Add(static_cast<int32>(V->AsNumber()));
		}
	}
	LeanDegBySlot.Reset();
	const TSharedPtr<FJsonObject>* LeanDeg = nullptr;
	if (M->TryGetObjectField(TEXT("lean_deg"), LeanDeg))
	{
		for (const TPair<FString, TSharedPtr<FJsonValue>>& KV : (*LeanDeg)->Values) LeanDegBySlot.Add(FCString::Atoi(*KV.Key), KV.Value->AsNumber());
	}
	Roster = S->GetArrayField(TEXT("roster"));
	Units.Reset();
	for (const TSharedPtr<FJsonValue>& V : S->GetArrayField(TEXT("party")))
	{
		const TSharedPtr<FJsonObject> O = V->AsObject();
		SpawnUnit(O->GetIntegerField(TEXT("form")), O->GetIntegerField(TEXT("x")), O->GetIntegerField(TEXT("y")), false);
	}
	SpawnGroup(0, false);
    if(!bTactical)PrestreamRoster();
    MapClocks.Empty();
    StoryBackgroundScrollSpeed=1;MapClockSpeedScale=1.f;FlightTurbulenceClock=0.f;FlightTurbulenceAmp=0.f;
    const TArray<TSharedPtr<FJsonValue>>* ClocksArr = nullptr;
    if((bTactical || bEndingMode) && M->TryGetArrayField(TEXT("time_mpcs"), ClocksArr))
    {
        for(const auto& V:*ClocksArr)
        {
            const auto Clock=V->AsObject();
            FString ClockPath;
            if(!Clock->TryGetStringField(TEXT("path"),ClockPath))Clock->TryGetStringField(TEXT("mpc"),ClockPath);
            auto* Collection=ClockPath.IsEmpty()?nullptr:DragonResolveOrLoad<UMaterialParameterCollection>(GI,ObjPath(ClockPath));
            if(Collection){Keep.Add(Collection);MapClocks.Add({Collection,FName(*Clock->GetStringField(TEXT("param"))),float(Clock->GetNumberField(TEXT("fps"))),float(Clock->GetNumberField(TEXT("offset")))});}
        }
    }
	bCamSnap = true;
}

FVector AStoryDirector::CellToWorld(float GX, float GY) const
{
	const FVector2D P = Origin + AxisGX * GX + AxisGY * GY;
	return FVector(P.X, P.Y, 0.f);
}

void AStoryDirector::PrewarmGroundGrid(int32 Width, int32 Height)
{
	if (Width <= 0 || Height <= 0) return;
	if (CellZ.Num() > 0 && FlatGroundWidth > 0 && FlatGroundHeight > 0 && FlatGroundZ.Num() == FlatGroundWidth * FlatGroundHeight) return;
	const int32 GridW = Width + 1;
	const int32 GridH = Height + 1;
	if (FlatGroundWidth == GridW && FlatGroundHeight == GridH && FlatGroundZ.Num() == GridW * GridH) return;
	FlatGroundZ.Reset();
	FlatGroundWidth = FlatGroundHeight = 0;
	TArray<float> Grid;
	Grid.SetNumUninitialized(GridW * GridH);
	for (int32 GY = 0; GY < GridH; ++GY)
	{
		for (int32 GX = 0; GX < GridW; ++GX)
		{
			Grid[GY * GridW + GX] = GroundZ(GX, GY);
		}
	}
	FlatGroundWidth = GridW;
	FlatGroundHeight = GridH;
	FlatGroundZ = MoveTemp(Grid);
}

float AStoryDirector::GroundZ(int32 GX, int32 GY)
{
	if (FlatGroundWidth > 0 && FlatGroundHeight > 0 && FlatGroundZ.Num() == FlatGroundWidth * FlatGroundHeight)
	{
		const int32 CX = FMath::Clamp(GX, 0, FlatGroundWidth - 1);
		const int32 CY = FMath::Clamp(GY, 0, FlatGroundHeight - 1);
		return FlatGroundZ[CY * FlatGroundWidth + CX];
	}
	if (const float* Z = GroundCache.Find(FIntPoint(GX, GY))) return *Z;
	// maps.json 给了逐格地面高（cell_z，行 = gy、厘米）：直接用（棋盘外取最近的边格）
	if (CellZ.Num() > 0)
	{
		const int32 Row = FMath::Clamp(GY, 0, CellZ.Num() - 1);
		const TArray<float>& R = CellZ[Row];
		if (R.Num() > 0)
		{
			const float Z = R[FMath::Clamp(GX, 0, R.Num() - 1)];
			GroundCache.Add(FIntPoint(GX, GY), Z);
			return Z;
		}
	}
	if (!GetWorld()) return CamZ;
	const FVector P = CellToWorld(GX, GY);
	FCollisionQueryParams Q(SCENE_QUERY_STAT(PrologueGround), true);
	Q.AddIgnoredActor(this);
	for (const FStoryUnit& U : Units)
	{
		if (U.Actor.IsValid()) Q.AddIgnoredActor(U.Actor.Get());
	}
	float Z = CamZ, FirstZ = CamZ;
	bool bFirst = false;
	for (int32 I = 0; I < 16; ++I)
	{
		FHitResult H;
		++GroundLineTraceCount;
		if (!GetWorld()->LineTraceSingleByChannel(H, P + FVector(0, 0, 20000), P - FVector(0, 0, 20000), ECC_Visibility, Q)) break;
		if (!bFirst) { FirstZ = H.ImpactPoint.Z; bFirst = true; }
		const UPrimitiveComponent* C = H.GetComponent();
		if (GroundMatch.Num() == 0) { Z = H.ImpactPoint.Z; bFirst = false; break; }
		FString Name = C ? C->GetName() : FString();
		if (const UStaticMeshComponent* SM = Cast<UStaticMeshComponent>(C))
		{
			if (SM->GetStaticMesh()) Name += SM->GetStaticMesh()->GetName();
		}
		bool bGround = false;
		for (const FString& G : GroundMatch) bGround |= Name.Contains(G);
		if (bGround) { Z = H.ImpactPoint.Z; bFirst = false; break; }
		if (C) Q.AddIgnoredComponent(C);
		else break;
	}
	if (bFirst) Z = FirstZ;		// 没打到地面网格：用第一下
	GroundCache.Add(FIntPoint(GX, GY), Z);
	return Z;
}

float AStoryDirector::CursorGroundZ(int32 GX, int32 GY)
{
	if (FlatCursorWidth > 0 && FlatCursorHeight > 0 && FlatCursorZ.Num() == FlatCursorWidth * FlatCursorHeight)
	{
		const int32 CX = FMath::Clamp(GX, 0, FlatCursorWidth - 1);
		const int32 CY = FMath::Clamp(GY, 0, FlatCursorHeight - 1);
		return FlatCursorZ[CY * FlatCursorWidth + CX];
	}
	if (CursorZ.Num() > 0)
	{
		const int32 Row = FMath::Clamp(GY, 0, CursorZ.Num() - 1);
		const TArray<float>& R = CursorZ[Row];
		if (R.Num() > 0) return R[FMath::Clamp(GX, 0, R.Num() - 1)];
	}
	return GroundZ(GX, GY);
}

float AStoryDirector::DirYaw(int32 Dir) const
{
	FVector2D V;
	switch (Dir & 3)
	{
	case 0: V = AxisGY; break;
	case 1: V = -AxisGX; break;
	case 2: V = -AxisGY; break;
	default: V = AxisGX; break;
	}
	return FMath::RadiansToDegrees(FMath::Atan2(V.Y, V.X)) + YawOffset;
}

int32 AStoryDirector::SpawnUnit(int32 Form, int32 GX, int32 GY, bool bEntryFx)
{
	FStoryUnit U;
	U.Form = Form;
	U.Cell = FIntPoint(GX, GY);
	U.Yaw = DirYaw(0);
	const TSharedPtr<FJsonObject>* C = nullptr;
	if (!CastData->GetObjectField(TEXT("forms"))->TryGetObjectField(FString::FromInt(Form), C))
	{
		UE_LOG(LogTemp, Warning, TEXT("Prologue: 形象 %d 没有 Q 版资产"), Form);
		return Units.Add(U);
	}
	UGameInstance* GIForSpawn = GetGameInstance();
	USkeletalMesh* Mesh = DragonResolveOrLoad<USkeletalMesh>(GIForSpawn, ObjPath((*C)->GetStringField(TEXT("sk"))));
	U.Idle = DragonResolveOrLoad<UAnimSequence>(GIForSpawn, ObjPath((*C)->GetStringField(TEXT("idle"))));
	U.Walk = DragonResolveOrLoad<UAnimSequence>(GIForSpawn, ObjPath((*C)->GetStringField(TEXT("walk"))));
	Keep.Add(Mesh);
	Keep.Add(U.Idle);
	Keep.Add(U.Walk);
	FString CastAnimPath;
	if ((*C)->TryGetStringField(TEXT("cast"), CastAnimPath) && !CastAnimPath.IsEmpty())
	{
		U.Cast = DragonResolveOrLoad<UAnimSequence>(GIForSpawn, ObjPath(CastAnimPath));
		if (U.Cast) Keep.AddUnique(U.Cast);
	}
	// CC's chapter-29 dragons are full skeletal map units with a fixed
	// authored pose/orientation, not members of the Q-model lean rig.
	double FixedFacing=0;
	U.bFixedFacing=(*C)->TryGetNumberField(TEXT("fixed_yaw"),FixedFacing);
	if(U.bFixedFacing)U.Yaw=U.FixedYaw=FixedFacing;
	(*C)->TryGetBoolField(TEXT("presentation_hidden"),U.bPresentationHidden);
	FString FocusSocket;if((*C)->TryGetStringField(TEXT("focus_socket"),FocusSocket))U.PresentationFocusSocket=FName(*FocusSocket);
	const TArray<TSharedPtr<FJsonValue>>* Offset=nullptr;
	if((*C)->TryGetArrayField(TEXT("presentation_offset_cm"),Offset)&&Offset->Num()==3)
		U.PresentationOffset=FVector((*Offset)[0]->AsNumber(),(*Offset)[1]->AsNumber(),(*Offset)[2]->AsNumber());

	FActorSpawnParameters P;
	P.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
	FVector L = CellToWorld(GX, GY);
	L.Z = GroundZ(GX, GY);
	ASkeletalMeshActor* A = GetWorld()->SpawnActor<ASkeletalMeshActor>(L, FRotator(0, U.Yaw, 0), P);
	USkeletalMeshComponent* SK = A->GetSkeletalMeshComponent();
	SK->SetMobility(EComponentMobility::Movable);
	SK->SetSkeletalMeshAsset(Mesh);
	SK->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	SK->SetLightingChannels(true, true, false);		// 战棋地图的角色补光只照通道 1
	SK->SetAnimationMode(EAnimationMode::AnimationSingleNode);
	SK->VisibilityBasedAnimTickOption = EVisibilityBasedAnimTickOption::OnlyTickPoseWhenRendered;	// （同各章地图：只在渲染时更新姿势）
	if (U.Idle)
	{
		SK->PlayAnimation(U.Idle, true);
		double IdleOffsetSeconds=0;
		if(!(*C)->TryGetNumberField(TEXT("idle_offset_seconds"),IdleOffsetSeconds))IdleOffsetSeconds=FMath::FRand()*U.Idle->GetPlayLength();
		SK->SetPosition(IdleOffsetSeconds,false);
	}
	// 仰头（LEAN_V2P 蒙皮前位置版，ue/scripts/ue_lean_setup.py）：cast.json 形象的 lean = {mi, cpd[11]}，0 号角度可被 maps.json lean_deg 按单位改；
	// 顶点偏移把头往后挪，包围盒放大 3 倍免得被剔
	const TSharedPtr<FJsonObject>* Lean = nullptr;
	if ((*C)->TryGetObjectField(TEXT("lean"), Lean))
	{
		if (UMaterialInterface* LM = DragonResolveOrLoad<UMaterialInterface>(GIForSpawn, ObjPath((*Lean)->GetStringField(TEXT("mi")))))
		{
			Keep.Add(LM);
			SK->SetMaterial(0, LM);
			const TArray<TSharedPtr<FJsonValue>>& Cpd = (*Lean)->GetArrayField(TEXT("cpd"));
			for (int32 i = 0; i < Cpd.Num(); ++i) SK->SetCustomPrimitiveDataFloat(i, Cpd[i]->AsNumber());
			U.LeanBase = Cpd.Num() > 0 ? Cpd[0]->AsNumber() : 0.f;
			if (const float* Deg = LeanDegBySlot.Find(Units.Num()))
			{
				SK->SetCustomPrimitiveDataFloat(0, *Deg);
				U.LeanBase = *Deg;
			}
			U.LeanNow = U.LeanBase;
			SK->SetBoundsScale(1.8f);	// Batch 215: 1.3 -> 1.8 for Ch18 BridgeSway + LeanWorld WPO bounds headroom
		}
	}
    const TArray<TSharedPtr<FJsonValue>>* NativeMaterials=nullptr;
    if((*C)->TryGetArrayField(TEXT("native_materials"),NativeMaterials))
    {
        for(int32 Index=0;Index<NativeMaterials->Num();++Index)
        {auto* Material=DragonResolveOrLoad<UMaterialInterface>(GIForSpawn,ObjPath((*NativeMaterials)[Index]->AsString()));Keep.Add(Material);SK->SetMaterial(Index,Material);}
    }
    if(bTactical && !Lean && !NativeMaterials)
    {
        auto* Master=DragonResolveOrLoad<UMaterialInterface>(GIForSpawn,ObjPath(TacticalMap->GetStringField(TEXT("lean_master"))));
        if(Master)
        {
            for(int32 Index=0;Index<SK->GetNumMaterials();++Index)
            {auto* Dynamic=UMaterialInstanceDynamic::Create(Master,this);Dynamic->CopyMaterialUniformParameters(SK->GetMaterial(Index));Keep.Add(Dynamic);SK->SetMaterial(Index,Dynamic);}
            const auto& Values=(*C)->GetArrayField(TEXT("cpd"));
            for(int32 I=0;I<Values.Num();++I)SK->SetCustomPrimitiveDataFloat(I,Values[I]->AsNumber());
            U.LeanBase=Values.Num()?Values[0]->AsNumber():0;U.LeanNow=U.LeanBase;
        }
    }
    if(bTactical)
    {
        // CPD0--10 are the accepted lean controls; 11 is the shared acted tint.
        SK->SetCustomPrimitiveDataFloat(11,0.f);
        SK->SetCustomPrimitiveDataFloat(12,-1000000.f);SK->SetCustomPrimitiveDataFloat(13,7.f);
        double Hover=0;
        const TSharedPtr<FJsonObject>* HoverObj=nullptr;
        if(TacticalMap && TacticalMap->TryGetObjectField(TEXT("hover_cm"),HoverObj))
            (*HoverObj)->TryGetNumberField(FString::FromInt(Form),Hover);
        U.HoverCm=Hover;
        U.bFlyingJob=(*C)->HasField(TEXT("fly")) && (*C)->GetBoolField(TEXT("fly"));
        SK->SetBoundsScale(1.8f);SK->SetRenderCustomDepth(true);SK->SetCustomDepthStencilValue(1);
    }
	U.BaseScale = UnitScale * ((*C)->HasField(TEXT("scale")) ? (*C)->GetNumberField(TEXT("scale")) : 1.f);
	A->SetActorScale3D(FVector(U.BaseScale));
	if(!U.PresentationOffset.IsNearlyZero())
	{
		// Keep the actor at its rule-owned cell for selection, map impacts and
		// movement. Only the native model carries the CC placement offset.
		const FTransform UnitTransform=A->GetActorTransform();
		auto* Pivot=NewObject<USceneComponent>(A);Pivot->SetMobility(EComponentMobility::Movable);
		A->AddInstanceComponent(Pivot);A->SetRootComponent(Pivot);Pivot->RegisterComponent();Pivot->SetWorldTransform(UnitTransform);
		SK->AttachToComponent(Pivot,FAttachmentTransformRules::KeepWorldTransform);
		SK->SetRelativeTransform(FTransform(FRotator::ZeroRotator,UnitTransform.InverseTransformVector(U.PresentationOffset),FVector::OneVector));
	}
	U.Actor = A;
	const TSharedPtr<FJsonObject>* FP = nullptr;
	if ((*C)->TryGetObjectField(TEXT("float_prop"), FP))
	{
		if (UStaticMesh* PM = DragonResolveOrLoad<UStaticMesh>(GIForSpawn, ObjPath((*FP)->GetStringField(TEXT("mesh")))))
		{
			Keep.AddUnique(PM);
			UStaticMeshComponent* PC = NewObject<UStaticMeshComponent>(A, TEXT("FloatProp"));
			PC->SetStaticMesh(PM);
			FString PropMatPath;
			if (!(*FP)->TryGetStringField(TEXT("mat"), PropMatPath))
			{
				if (UDragonGameInstance* GI = GetGameInstance<UDragonGameInstance>())
					PropMatPath = GI->SkyKeyAssetPath(TEXT("silva_staff_mat"));
			}
			if (!PropMatPath.IsEmpty())
			{
				if (UMaterialInterface* PropMat = DragonResolveOrLoad<UMaterialInterface>(GIForSpawn, ObjPath(PropMatPath)))
				{
					Keep.AddUnique(PropMat);
					PC->SetMaterial(0, PropMat);
				}
			}
			PC->SetMobility(EComponentMobility::Movable);
			PC->SetCollisionEnabled(ECollisionEnabled::NoCollision);
			PC->SetLightingChannels(true, true, false);
			PC->SetRenderCustomDepth(true);
			PC->SetCustomDepthStencilValue(0);
			PC->SetupAttachment(A->GetRootComponent());
			PC->SetAbsolute(true, true, false);
			PC->RegisterComponent();
			A->AddInstanceComponent(PC);
			U.Prop = PC;
			U.PropSide = (*FP)->GetNumberField(TEXT("side"));
			U.PropFront = (*FP)->GetNumberField(TEXT("front"));
			U.PropHeight = (*FP)->GetNumberField(TEXT("height"));
			U.PropBob = (*FP)->GetNumberField(TEXT("bob"));
			U.PropBobHz = (*FP)->GetNumberField(TEXT("bob_hz"));
			U.PropLag = (*FP)->GetNumberField(TEXT("lag"));
			U.PropTiltBack = (*FP)->GetNumberField(TEXT("tilt_back"));
			U.PropTiltOut = (*FP)->GetNumberField(TEXT("tilt_out"));
			U.PropSway = (*FP)->GetNumberField(TEXT("sway"));
			U.PropPhase = FMath::FRand() * 2.f * PI;
		}
	}
	A->SetActorHiddenInGame(U.bPresentationHidden);
	// Batch 215: Force material PSO precache, initial bone pose, and scene proxy creation
	// right after lean/native material setup so off-screen story units (e.g. Ch18 Jonah on bridge)
	// cannot remain proxy-less during opening dialogue on cold-PSO D3D12/Metal transitions.
	SK->PrecachePSOs();
	SK->RefreshBoneTransforms();
	SK->MarkRenderStateDirty();
	if (bEntryFx)
	{
		U.EntryT = 0.f;
		A->SetActorScale3D(FVector(U.BaseScale * 0.05f));
		APointLight* Light = GetWorld()->SpawnActor<APointLight>(L + FVector(0, 0, 80), FRotator::ZeroRotator, P);
		if (Light)
		{
			Light->PointLightComponent->SetMobility(EComponentMobility::Movable);
			Light->PointLightComponent->SetIntensityUnits(ELightUnits::Candelas);
			Light->PointLightComponent->SetIntensity(0.f);
			Light->PointLightComponent->SetAttenuationRadius(260.f);
			Light->PointLightComponent->SetLightColor(FLinearColor(0.7f, 0.85f, 1.f));
			Light->PointLightComponent->SetCastShadows(false);
			Flashes.Add({Light, 0.f});
		}
	}
	return Units.Add(U);
}

void AStoryDirector::PrestreamRoster()
{
	// Q 版贴图是 8K（BaseColor + ORM），换图后边走边流送要好几秒：第一个对白框时人物发灰、没细节（10-30 地图 31 截图）。
	// 换图时（画面还黑着）把本图所有出场形象（含后面才上场的组）的贴图强制留住全部 mip，再阻塞等流送最多 6 秒
	TSet<int32> Forms;
	for (const TSharedPtr<FJsonValue>& V : Roster) Forms.Add(V->AsObject()->GetIntegerField(TEXT("form")));
	for (const FStoryUnit& U : Units) Forms.Add(U.Form);
	int32 NTex = 0;
	UGameInstance* GIRoster = GetGameInstance();
	for (int32 Form : Forms)
	{
		const TSharedPtr<FJsonObject>* C = nullptr;
		if (!CastData->GetObjectField(TEXT("forms"))->TryGetObjectField(FString::FromInt(Form), C)) continue;
		USkeletalMesh* Mesh = DragonResolveOrLoad<USkeletalMesh>(GIRoster, ObjPath((*C)->GetStringField(TEXT("sk"))));
		if (!Mesh) continue;
		Keep.Add(Mesh);
		for (const FSkeletalMaterial& SM : Mesh->GetMaterials())
		{
			if (!SM.MaterialInterface) continue;
			TArray<UTexture*> Tex;
			SM.MaterialInterface->GetUsedTextures(Tex, EMaterialQualityLevel::Num, true, GMaxRHIFeatureLevel, true);
			// 游戏里 GetUsedTextures 可能拿不到（10-30 日志：6 个形象 0 张）→ 直接读材质实例链上的贴图参数
			for (const UMaterialInterface* MI = SM.MaterialInterface; MI && Tex.Num() == 0;)
			{
				const UMaterialInstance* Inst = Cast<UMaterialInstance>(MI);
				if (!Inst) break;
				for (const FTextureParameterValue& P : Inst->TextureParameterValues)
				{
					if (P.ParameterValue) Tex.AddUnique(P.ParameterValue);
				}
				MI = Inst->Parent;
			}
			for (UTexture* T : Tex)
			{
				if (UTexture2D* T2 = Cast<UTexture2D>(T))
				{
					T2->SetForceMipLevelsToBeResident(30.f);
					++NTex;
				}
			}
		}
	}
	// 本图对白要用的头像（到下一个换图为止的每段：上框朝左 L、下框朝右 R，各 4 帧）也常驻：透明 PNG 的低档 mip 几乎全透明，
	// 第一次用时还没流送到位就像没有头像（10-30 地图 31 首个对白）
	int32 NPor = 0;
	for (int32 I = Step + 1; Steps.IsValidIndex(I); ++I)
	{
		const TSharedPtr<FJsonObject> St = StepObj(I);
		const FString Op = St->GetStringField(TEXT("op"));
		if (Op == TEXT("load_map")) break;
		if (Op != TEXT("dialogue")) continue;
		for (const TSharedPtr<FJsonValue>& SegV : St->GetArrayField(TEXT("segments")))
		{
			const TSharedPtr<FJsonObject> Seg = SegV->AsObject();
			const bool bTopBox = Seg->GetStringField(TEXT("box")) == TEXT("top");
			for (int32 F = 0; F < 4; ++F)
			{
				if (UTexture2D* T = PortraitTex(Seg->GetIntegerField(TEXT("portrait")), bTopBox, F))
				{
					T->SetForceMipLevelsToBeResident(30.f);
					++NPor;
				}
			}
		}
	}
	// Batch 205: never hard-block GameThread in StreamAllResources(6.f) or FinishAllCompilation;
	// kick non-blocking streaming evaluation and delegate readiness convergence to EPhase::Fade's RenderReadiness gate.
	if (!IStreamingManager::HasShutdown())
	{
		IStreamingManager::Get().UpdateResourceStreaming(0.0f, true);
	}
	PrestreamWait = FMath::Max(PrestreamWait, 1);
	VsmRebuild = 2;		// 树 / 草影子锁成 Rigid：等流送完重建一次虚拟阴影缓存（否则低 mip 的实心块锁进缓存，rigid-shadow-cache-rebuild-after-streaming）
	UE_LOG(LogTemp, Display, TEXT("Prologue: 异步预流送 %d 个形象的 %d 张贴图、头像 %d 张"), Forms.Num(), NTex, NPor);
}

void AStoryDirector::SpawnGroup(int32 Group, bool bEntryFx)
{
	bool bAny = false;
	for (const TSharedPtr<FJsonValue>& V : Roster)
	{
		const TSharedPtr<FJsonObject> R = V->AsObject();
		if (R->GetIntegerField(TEXT("group")) != Group) continue;
		SpawnUnit(R->GetIntegerField(TEXT("form")), R->GetIntegerField(TEXT("x")), R->GetIntegerField(TEXT("y")), bEntryFx);
		bAny = true;
	}
	if (bEntryFx && bAny && EntrySound)
	{
		UGameplayStatics::PlaySound2D(this, EntrySound,GetGameInstance()->GetSubsystem<UDragonSettings>()->SfxGain());	// 原版第 1 帧要求音效 95
		LogSound(TEXT("entry95"));
	}
}

void AStoryDirector::SetWalk(FStoryUnit& U, bool bWalk)
{
	if (U.bWalkAnim == bWalk || !U.Actor.IsValid()) return;
	U.bWalkAnim = bWalk;
	USkeletalMeshComponent* SK = U.Actor->GetSkeletalMeshComponent();
	if (UAnimSequence* A = bWalk ? U.Walk : U.Idle) SK->PlayAnimation(A, true);
}

void AStoryDirector::SnapUnitSmoothWalk(FStoryUnit& U, const FVector2D& Grid, double NowSec)
{
	U.SmoothPrevGrid = Grid;
	U.SmoothCurrGrid = Grid;
	U.SmoothVisualGrid = Grid;
	U.SmoothSampleTimeSec = NowSec;
	U.SmoothPeriodSec = Tick18;
	U.bSmoothWalkActive = false;
	U.bSmoothWalkInitialized = true;
	U.SubCellOffset = FVector2D::ZeroVector;
}

void AStoryDirector::PushUnitSmoothWalkSample(FStoryUnit& U, const FVector2D& GoalGrid, double NowSec)
{
	if (!U.bSmoothWalkInitialized || FVector2D::DistSquared(GoalGrid, U.SmoothCurrGrid) > 2.25f)
	{
		SnapUnitSmoothWalk(U, GoalGrid, NowSec);
		return;
	}
	if (!GoalGrid.Equals(U.SmoothCurrGrid, 1e-4f))
	{
		const float PrevAlpha = FMath::Clamp(
			static_cast<float>((NowSec - U.SmoothSampleTimeSec) / FMath::Max(U.SmoothPeriodSec, 0.010f)),
			0.f, 1.f);
		U.SmoothVisualGrid = FMath::Lerp(U.SmoothPrevGrid, U.SmoothCurrGrid, PrevAlpha);
		const double MeasuredDt = NowSec - U.SmoothSampleTimeSec;
		if (MeasuredDt > 0.014 && MeasuredDt < 0.115)
		{
			U.SmoothPeriodSec = FMath::Lerp(U.SmoothPeriodSec, static_cast<float>(MeasuredDt), 0.25f);
		}
		U.SmoothPrevGrid = U.SmoothVisualGrid;
		U.SmoothCurrGrid = GoalGrid;
		U.SmoothSampleTimeSec = NowSec;
		U.bSmoothWalkActive = true;
		U.WalkAnimGraceSec = 0.12f;
	}
}

void AStoryDirector::AdvanceUnitSmoothWalk(FStoryUnit& U, double NowSec, float Dt)
{
	if (U.WalkAnimGraceSec > 0.f && Dt > 0.f)
	{
		U.WalkAnimGraceSec = FMath::Max(0.f, U.WalkAnimGraceSec - Dt);
	}
	if (!U.bSmoothWalkActive) return;
	const float Alpha = FMath::Clamp(
		static_cast<float>((NowSec - U.SmoothSampleTimeSec) / FMath::Max(U.SmoothPeriodSec, 0.010f)),
		0.f, 1.f);
	U.SmoothVisualGrid = FMath::Lerp(U.SmoothPrevGrid, U.SmoothCurrGrid, Alpha);
	U.SubCellOffset = U.SmoothVisualGrid - FVector2D(U.Cell);
	if (Alpha >= 1.f && U.SmoothCurrGrid.Equals(FVector2D(U.Cell), 1e-4f))
	{
		U.bSmoothWalkActive = false;
		U.SubCellOffset = FVector2D::ZeroVector;
	}
}

APointLight* AStoryDirector::AcquireEntryFlashLight(const FVector& Location)
{
	if (!GetWorld()) return nullptr;
	for (TWeakObjectPtr<APointLight>& WeakL : PooledEntryLights)
	{
		if (APointLight* L = WeakL.Get(); L && L->IsHidden())
		{
			L->SetActorLocation(Location);
			L->SetActorHiddenInGame(false);
			L->PointLightComponent->SetVisibility(true);
			L->PointLightComponent->SetIntensity(0.f);
			return L;
		}
	}
	FActorSpawnParameters FlashP;
	FlashP.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
	APointLight* Light = GetWorld()->SpawnActor<APointLight>(Location, FRotator::ZeroRotator, FlashP);
	if (Light)
	{
		Light->PointLightComponent->SetMobility(EComponentMobility::Movable);
		Light->PointLightComponent->SetIntensityUnits(ELightUnits::Candelas);
		Light->PointLightComponent->SetIntensity(0.f);
		Light->PointLightComponent->SetAttenuationRadius(260.f);
		Light->PointLightComponent->SetLightColor(FLinearColor(.7f, .85f, 1.f));
		Light->PointLightComponent->SetCastShadows(false);
		if (PooledEntryLights.Num() < 8) PooledEntryLights.Add(Light);
	}
	return Light;
}

void AStoryDirector::PlaceUnit(FStoryUnit& U, float Dt)
{
	if (!U.Actor.IsValid()) return;
	auto UnitGroundZ = [&](int32 CX, int32 CY) -> float
	{
		const float GZ = GroundZ(CX, CY);
		if (U.bFlyingJob)
		{
			const float CZ = CursorGroundZ(CX, CY);
			if (CZ > GZ + 8.f) return CZ;
		}
		return GZ;
	};
	const float FX = static_cast<float>(U.Cell.X) + static_cast<float>(U.SubCellOffset.X);
	const float FY = static_cast<float>(U.Cell.Y) + static_cast<float>(U.SubCellOffset.Y);
	FVector L = CellToWorld(FX, FY);
	auto SampleSmoothGroundZ = [&](float GFX, float GFY) -> float
	{
		const int32 X0 = FMath::FloorToInt(GFX);
		const int32 Y0 = FMath::FloorToInt(GFY);
		const float Tx = FMath::Clamp(GFX - static_cast<float>(X0), 0.f, 1.f);
		const float Ty = FMath::Clamp(GFY - static_cast<float>(Y0), 0.f, 1.f);
		if (Tx < 1e-3f && Ty < 1e-3f) return UnitGroundZ(X0, Y0);
		const float Z00 = UnitGroundZ(X0, Y0);
		const float Z10 = UnitGroundZ(X0 + 1, Y0);
		const float Z01 = UnitGroundZ(X0, Y0 + 1);
		const float Z11 = UnitGroundZ(X0 + 1, Y0 + 1);
		const float ZMin = FMath::Min(FMath::Min(Z00, Z10), FMath::Min(Z01, Z11));
		const float ZMax = FMath::Max(FMath::Max(Z00, Z10), FMath::Max(Z01, Z11));
		if (ZMax - ZMin > 180.f) return UnitGroundZ(U.Cell.X, U.Cell.Y);
		return FMath::Lerp(FMath::Lerp(Z00, Z10, Tx), FMath::Lerp(Z01, Z11, Tx), Ty);
	};
	L.Z = (!U.SubCellOffset.IsNearlyZero() ? SampleSmoothGroundZ(FX, FY) : UnitGroundZ(U.Cell.X, U.Cell.Y)) + U.HoverCm;
    if(bTactical)
    {
        if(const FVector* Off=ParsedCellOffsets.Find(U.Cell))
        {
            L.X+=Off->X;L.Y+=Off->Y;L.Z=Off->Z+U.HoverCm;
        }
    }
	if (U.bMoving)
	{
        if(bTactical)
        {
            FVector A=CellToWorld(U.MoveFrom.X,U.MoveFrom.Y);A.Z=UnitGroundZ(U.MoveFrom.X,U.MoveFrom.Y)+U.HoverCm;
            L=FMath::Lerp(A,L,U.MoveT);
        }
        else
        {
		const FIntPoint To = U.Cell + DirStep(U.Facing);
		FVector B = CellToWorld(To.X, To.Y);
		B.Z = GroundZ(To.X, To.Y);
		L = FMath::Lerp(L, B, U.MoveT);
        }
	}
	if (U.HopT >= 0.f) L.Z += 25.f * FMath::Sin(PI * FMath::Clamp(U.HopT / (3.f * Tick18), 0.f, 1.f));	// 0x80：3 tick 的跳（原版抬 12 像素 = 半格）
	const float GoalYaw = U.bFixedFacing?U.FixedYaw:DirYaw(U.Facing);
	U.Yaw = FMath::FixedTurn(U.Yaw, GoalYaw, 900.f * Dt);
	float ShowYaw = U.Yaw;
	if (U.SpinT >= 0.f)
	{
		const float U01 = FMath::Clamp(U.SpinT / (22.f / 24.f), 0.f, 1.f);
		const float SS = U01 * U01 * (3.f - 2.f * U01);
		ShowYaw += 360.f * 3.7f * U01 * U01;
		L.Z += 34.f * SS;
		const float ShrinkU = FMath::Clamp((U01 - 0.5f) / 0.5f, 0.f, 1.f);
		const float ShrinkSS = ShrinkU * ShrinkU * (3.f - 2.f * ShrinkU);
		U.Actor->SetActorScale3D(FVector(U.BaseScale * (U01 <= 0.5f ? 1.f : FMath::Max(0.02f, 1.f - ShrinkSS))));
	}
	U.Actor->SetActorLocationAndRotation(L + U.TransientFxOffset, FRotator(0, ShowYaw, 0));
	if (UStaticMeshComponent* PC = U.Prop.Get())
	{
		const FVector2D SR2 = AxisGX.GetSafeNormal(), SD2 = AxisGY.GetSafeNormal();
		const FVector SR(SR2, 0.f), SD(SD2, 0.f), Up(0, 0, 1);
		const float T = GetWorld()->GetTimeSeconds();
		const float W = 2.f * PI * U.PropBobHz * T + U.PropPhase;
		const float Shrink = U.Actor->GetActorScale3D().Z / FMath::Max(U.BaseScale, 0.01f);
		const float SpinDeg = ShowYaw - U.Yaw;
		const FVector Off = (SR * U.PropSide + SD * U.PropFront + Up * (U.PropHeight + U.PropBob * FMath::Sin(W))) * Shrink;
		const FVector Goal = L + Off.RotateAngleAxis(SpinDeg, Up);
		if (U.PropPos.IsZero() || U.SpinT >= 0.f || U.EntryT >= 0.f || FVector::DistSquared(U.PropPos, Goal) > FMath::Square(250.f)) U.PropPos = Goal;
		else U.PropPos = FMath::VInterpTo(U.PropPos, Goal, Dt, U.PropLag);
		const float FaceYaw = FMath::Atan2(-SD2.X, SD2.Y);
		const FQuat Own(Up, FaceYaw + FMath::DegreesToRadians(U.PropSway * FMath::Sin(W * 0.61f)));
		const FQuat Back(FVector::CrossProduct(SD, Up), FMath::DegreesToRadians(U.PropTiltBack));
		const FQuat Out(FVector::CrossProduct(Up, SR), FMath::DegreesToRadians(U.PropTiltOut + 1.5f * FMath::Sin(W * 0.83f)));
		PC->SetWorldLocationAndRotation(U.PropPos, FQuat(Up, FMath::DegreesToRadians(SpinDeg)) * Out * Back * Own);
	}
	// 仰头（用户 10-28：「idle 的时候这样子，然后左右上走动就保持不抬头，向下走保持头上」）；背对镜头站着也不抬（后脑勺抬了没用）
	if (U.LeanBase > 0.f)
	{
		const bool bFlat = U.Facing == 2 || ((U.bMoving || !U.SubCellOffset.IsNearlyZero()) && U.Facing != 0);
		const float Goal = bFlat ? 0.f : U.LeanBase;
		if (!FMath::IsNearlyEqual(U.LeanNow, Goal, 0.01f))
		{
			U.LeanNow = FMath::FInterpConstantTo(U.LeanNow, Goal, Dt, 140.f);
			U.Actor->GetSkeletalMeshComponent()->SetCustomPrimitiveDataFloat(0, U.LeanNow);
		}
	}
}

void AStoryDirector::UpdateUnits(float Dt)
{
    const float Speed = bFast && !bTactical ? 4.f : 1.f;
    const float DeathStepDt = FMath::Min(Dt * Speed, 1.5f / 24.f);
    const double NowSec = GetWorld() ? GetWorld()->GetTimeSeconds() : FPlatformTime::Seconds();
	for (FStoryUnit& U : Units)
	{
		// Batch 205: evaluate 1-tick smooth walk unconditionally every render frame (decoupled from PollStep)
		AdvanceUnitSmoothWalk(U, NowSec, Dt);
		if (U.bMoving)
		{
			U.MoveT += Dt * Speed / (TileTicks * Tick18);
            if(bTactical && U.MoveT>=1.f){U.bMoving=false;U.MoveT=0;U.WalkAnimGraceSec=0.12f;}
			while (U.MoveT >= 1.f && U.bMoving)
			{
				U.Cell += DirStep(U.Facing);
				U.MoveT -= 1.f;
				if (--U.TilesLeft <= 0)
				{
					U.bMoving = false;
					U.MoveT = 0.f;
					SetWalk(U, false);
				}
			}
		}
		if (bTactical && !U.bMoving && !U.bSmoothWalkActive && U.WalkAnimGraceSec <= 0.f && U.bWalkAnim)
		{
			SetWalk(U, false);
		}
		if (U.HopT >= 0.f)
		{
			U.HopT += Dt * Speed;
			if (U.HopT > 3.f * Tick18) U.HopT = -1.f;
		}
		if (U.SpinT >= 0.f && U.Actor.IsValid())
		{
			U.SpinT += DeathStepDt;
			if (U.SpinT >= 22.f / 24.f)
			{
				U.SpinT = -1.f;
				U.bRetired = true;
				U.Actor->SetActorHiddenInGame(true);
				U.Actor->SetActorScale3D(FVector(U.BaseScale));
			}
		}
		if (U.EntryT >= 0.f && U.Actor.IsValid())
		{
			// 原版出场特效 9：12 帧、每帧 1 tick
			U.EntryT += Dt * Speed;
			const float K = FMath::Clamp(U.EntryT / (12.f * Tick18), 0.f, 1.f);
			U.Actor->SetActorScale3D(FVector(U.BaseScale * FMath::InterpEaseOut(0.05f, 1.f, K, 3.f)));
			if (K >= 1.f) U.EntryT = -1.f;
		}
		PlaceUnit(U, Dt);
	}
	// 出场闪光
	for (int32 I = Flashes.Num() - 1; I >= 0; --I)
	{
		FFlash& F = Flashes[I];
		F.Age += Dt * Speed;
		const float K = F.Age / (12.f * Tick18);
		APointLight* L = F.Light.Get();
		if (!L || K >= 1.f)
		{
			if (L)
			{
				L->PointLightComponent->SetIntensity(0.f);
				L->PointLightComponent->SetVisibility(false);
				L->SetActorHiddenInGame(true);
				if (!PooledEntryLights.Contains(L)) L->Destroy();
			}
			Flashes.RemoveAt(I);
			continue;
		}
		L->PointLightComponent->SetIntensity(5.f * FMath::Sin(PI * K));		// 60 cd 四个一起亮会把沙滩照爆（录像 f600）
	}
	UpdateUnitDeaths(DeathStepDt);
	// 树林视线镂空：单位位置写进 MPC（战棋地图 MPC01c_Occ.U00–U15 / MPC11c_Occ.U00–U47，xyz 厘米、w = 1 生效）。
	// 槽要全写：MPC 的默认值是那一章出片时单位的站位（w = 1），没写到的槽会在别处的树上开洞
	if (OccMpc)
	{
		const int32 NSlot = OccMpc->VectorParameters.Num();
		const bool bOccCacheValid = (CachedOccValues.Num() == NSlot);
		if (!bOccCacheValid) CachedOccValues.SetNum(NSlot);
		TArray<TPair<float, FVector>> Near;
		for (const FStoryUnit& U : Units)
		{
			if (U.Actor.IsValid() && !U.bRetired && !U.Actor->IsHidden())
			{
				const FVector P = U.Actor->GetActorLocation();
				Near.Add(TPair<float, FVector>(FVector::DistSquared2D(P, CamTarget), P));
			}
		}
		Near.Sort([](const TPair<float, FVector>& A, const TPair<float, FVector>& B) { return A.Key < B.Key; });
		static const TArray<FName>& OccParamNames = []() -> const TArray<FName>&
		{
			static TArray<FName> Names;
			Names.Reserve(64);
			for (int32 Idx = 0; Idx < 64; ++Idx) Names.Add(FName(*FString::Printf(TEXT("U%02d"), Idx)));
			return Names;
		}();
		auto WriteOccSlot = [&](int32 SlotIdx, const FLinearColor& Val)
		{
			if (bOccCacheValid &&
				FMath::IsNearlyEqual(CachedOccValues[SlotIdx].R, Val.R, 0.05f) &&
				FMath::IsNearlyEqual(CachedOccValues[SlotIdx].G, Val.G, 0.05f) &&
				FMath::IsNearlyEqual(CachedOccValues[SlotIdx].B, Val.B, 0.05f) &&
				FMath::IsNearlyEqual(CachedOccValues[SlotIdx].A, Val.A, 1e-3f))
			{
				return;
			}
			CachedOccValues[SlotIdx] = Val;
			const FName ParamName = SlotIdx < OccParamNames.Num() ? OccParamNames[SlotIdx] : FName(*FString::Printf(TEXT("U%02d"), SlotIdx));
			UKismetMaterialLibrary::SetVectorParameterValue(this, OccMpc, ParamName, Val);
		};
		int32 K = 0;
		for (const TPair<float, FVector>& N : Near)
		{
			if (K >= NSlot) break;
			WriteOccSlot(K, FLinearColor(N.Value.X, N.Value.Y, N.Value.Z, 1.f));
			++K;
		}
		for (; K < NSlot; ++K)
		{
			WriteOccSlot(K, FLinearColor(0, 0, -100000.f, 0));
		}
	}
}

void AStoryDirector::StartDramaSegment()
{
	const TSharedPtr<FJsonObject> M = DramaMoves[DramaIndex]->AsObject();
	const int32 Flags = M->GetIntegerField(TEXT("flags"));
	const bool bMove = M->GetStringField(TEXT("kind")) == TEXT("move");
	for (const TSharedPtr<FJsonValue>& PV : M->GetArrayField(TEXT("pairs")))
	{
		const TArray<TSharedPtr<FJsonValue>>& Pair = PV->AsArray();
		const int32 Slot = Pair[0]->AsNumber(), Dir = Pair[1]->AsNumber();
		if (!Units.IsValidIndex(Slot)) continue;
		FStoryUnit& U = Units[Slot];
		U.Facing = Dir & 3;
		if (bMove)
		{
			U.TilesLeft = Flags & 0x7f;
			U.bMoving = U.TilesLeft > 0;
			U.MoveT = 0.f;
			SetWalk(U, U.bMoving);
		}
		else if (Flags & 0x80)
		{
			U.HopT = 0.f;
		}
	}
	DramaHold = bMove ? 0.f : M->GetIntegerField(TEXT("frames")) * Tick18;
}

bool AStoryDirector::DramaBusy() const
{
	if (DramaHold > 0.f) return true;
	for (const FStoryUnit& U : Units)
	{
		if (U.bMoving) return true;
	}
	return false;
}

FVector2D AStoryDirector::ComputeTacticalAiCameraCell(FVector2D ActorGrid, int32 MapWidth, int32 MapHeight)
{
    const float MaxCamX = FMath::Max(0.f, float(FMath::Max(13, MapWidth) - 13));
    const float MaxCamY = FMath::Max(0.f, float(FMath::Max(8, MapHeight) - 8));
    return FVector2D(
        FMath::Clamp(ActorGrid.X - 6.f, 0.f, MaxCamX),
        FMath::Clamp(ActorGrid.Y - 3.5f, 0.f, MaxCamY));
}

TSharedRef<FJsonObject> AStoryDirector::AiCameraTrackDiagnostics() const
{
    auto O = MakeShared<FJsonObject>();
    O->SetBoolField(TEXT("active"), bAiCamTracking);
    O->SetNumberField(TEXT("slot"), AiCamTrackedSlot);
    O->SetNumberField(TEXT("tracked_cell_x"), AiCamTrackedCell.X);
    O->SetNumberField(TEXT("tracked_cell_y"), AiCamTrackedCell.Y);
    O->SetNumberField(TEXT("cam_cell_x"), CamCell.X);
    O->SetNumberField(TEXT("cam_cell_y"), CamCell.Y);
    O->SetNumberField(TEXT("cam_target_x"), CamTarget.X);
    O->SetNumberField(TEXT("cam_target_y"), CamTarget.Y);
    return O;
}

void AStoryDirector::UpdateCamera(float Dt)
{
	if (!Cam.IsValid() || MapId < 0) return;
	if (bCamOverride)
	{
		Cam->SetActorLocationAndRotation(CamOvLoc, CamOvRot);
		if (UCineCameraComponent* CC = Cam->GetCineCameraComponent())
		{
			CC->CurrentFocalLength = 0.5f * CC->Filmback.SensorWidth / FMath::Tan(FMath::DegreesToRadians(CamOvFov * 0.5f));
		}
		return;
	}
	const float ShakeZ = ShakeLeft > 0.f ? ShakeAmp * ((FMath::FloorToInt(ShakeClock / 0.02f) & 1) ? 1.f : -1.f) : 0.f;
    if(bTactical)
    {
        // Normal play follows the original scroll. During a real poison
        // receipt, translate to each visible group without writing source
        // cursor/scroll or changing the accepted angle/lens/height/distance.
        FVector Goal=CellToWorld(CamCell.X+6.f,CamCell.Y+3.5f);Goal.Z=CamZ;
        const bool bTurnPoison=GetGameInstance<UDragonGameInstance>()->TurnPoisonBusy();
        if(bTurnPoison&&PoisonPageGoals.IsValidIndex(PoisonPageIndex))
            Goal=PoisonPageGoals[PoisonPageIndex];
        if(bTeleportView)Goal=TeleportGoal;
        if(bMapCastView)Goal=MapCastGoal;
        // Loading may finish quickly in a cooked build. Restore the source
        // scroll under the cover, so returning from battle never reveals a
        // camera still travelling from the new actor's default position.
        // Once visible, retain the original smooth horizontal map follow
        // (with slightly snappier convergence while tracking acting enemy/NPC units).
        const bool bSpecialCamera=bTurnPoison||bTeleportView||bMapCastView;
        const float InterpRate=(bAiCamTracking&&!bSpecialCamera)?6.5f:3.5f;
        CamTarget=(bCamSnap||!bTacticalReady)?Goal:FMath::VInterpTo(CamTarget,Goal,Dt,InterpRate);bCamSnap=false;
        const FVector Up2D=FVector(-AxisGY.X,-AxisGY.Y,0).GetSafeNormal();
        const float Pitch=FMath::DegreesToRadians(CamPitch);
        const FVector Loc=CamTarget-Up2D*FMath::Cos(Pitch)*CamDist+FVector(0,0,FMath::Sin(Pitch)*CamDist);
        FVector TurbOffset=FVector::ZeroVector;
        if(FlightTurbulenceAmp>0.01f)
        {
            const float T=FlightTurbulenceClock;
            TurbOffset.X=FlightTurbulenceAmp*0.55f*(FMath::Sin(T*19.3f)*0.65f+FMath::Sin(T*31.7f)*0.35f);
            TurbOffset.Y=FlightTurbulenceAmp*0.45f*(FMath::Cos(T*15.7f)*0.65f+FMath::Sin(T*27.1f)*0.35f);
            TurbOffset.Z=FlightTurbulenceAmp*(FMath::Sin(T*23.1f)*0.60f+FMath::Cos(T*37.9f)*0.40f);
        }
        Cam->SetActorLocationAndRotation(Loc+FVector(0,0,ShakeZ)+TurbOffset,FRotator(-CamPitch,Up2D.Rotation().Yaw,0));
        auto* C=Cam->GetCineCameraComponent();
        C->CurrentFocalLength=.5f*C->Filmback.SensorWidth/FMath::Tan(FMath::DegreesToRadians(CamFov*.5f));
        return;
    }

	// 看图用：-PrologueCam=cx,cy[,距离厘米] 把镜头格钉住（检查王座、后墙等原版镜头照不到的地方）
	if (PinCam.IsEmpty() && Tour.Num() == 0) FParse::Value(FCommandLine::Get(), TEXT("PrologueCam="), PinCam, false);	// 值里有逗号：别在分隔符处截断
	if (!PinCam.IsEmpty())
	{
		TArray<FString> P;
		PinCam.ParseIntoArray(P, TEXT(","));
		if (P.Num() >= 2)
		{
			CamCell = FVector2D(FCString::Atof(*P[0]), FCString::Atof(*P[1]));
			FollowSlot = -1;
			if (P.Num() >= 3) CamDist = FCString::Atof(*P[2]);
		}
	}
	// walk_up_follow：原版 0x108CD 每走一格，人物离画面上沿不到 1 格就把镜头上移（镜头格 y = min(镜头 y, 人物 y − 1)）
	if (FollowSlot >= 0 && Units.IsValidIndex(FollowSlot))
	{
		const FStoryUnit& U = Units[FollowSlot];
		const float Y = U.Cell.Y + (U.bMoving ? DirStep(U.Facing).Y * U.MoveT : 0.f);
		CamCell.Y = FMath::Min(CamCell.Y, Y - 1.f);
	}
	// 原版画面 13 × 8 格（格 24 像素、画面 312 × 192）：镜头格 = 画面左上角格，画面中心 = 格 (cx + 6, cy + 3.5)
	FVector2D Center(CamCell.X + 6.f, CamCell.Y + 3.5f);
	// maps.json cam_center：16:9 比原版画面扁，照原版镜头格拍不到王座上的国王 → 画面中心一直跟着这个单位（走路时按插值位置）；钉机位看图时不跟
	if (PinCam.IsEmpty() && CamCenterSlot >= 0 && Step < CamCenterUntil && Units.IsValidIndex(CamCenterSlot))
	{
		const FStoryUnit& U = Units[CamCenterSlot];
		Center = FVector2D(U.Cell) + (U.bMoving ? FVector2D(DirStep(U.Facing)) * U.MoveT : FVector2D::ZeroVector);
	}
	// 跟随期间藏起后面那场的人（皇宫：宫门口那几步会照到第 46 行宫门外那场的索爾 / 亞雷斯，原版镜头格照不到）
	for (int32 Slot : CamCenterHide)
	{
		if (Units.IsValidIndex(Slot) && Units[Slot].Actor.IsValid() && !Units[Slot].bRetired)
		{
			Units[Slot].Actor->SetActorHiddenInGame(Step < CamCenterUntil);
		}
	}
	FVector Goal = CellToWorld(Center.X, Center.Y);
	Goal.Z = CamZ;
	if (bCamFollowGround)
	{
		// 有高差的图（皇宫台阶）：镜头目标跟着画面中心一带的地面高（中心格和上下各两格取平均），构图和平地一致
		float Sum = 0.f;
		int32 N = 0;
		const int32 CX = FMath::RoundToInt(Center.X);
		for (int32 DY = -2; DY <= 2; ++DY)
		{
			Sum += GroundZ(CX, FMath::RoundToInt(Center.Y) + DY);
			++N;
		}
		Goal.Z += Sum / N;
	}
	if (bCamSnap)
	{
		CamTarget = Goal;
		bCamSnap = false;
	}
	else
	{
		CamTarget = CamDrift > 0.f
			? FMath::VInterpConstantTo(CamTarget, Goal, Dt, CamDrift * (bFast ? 4.f : 1.f))
			: FMath::VInterpTo(CamTarget, Goal, Dt, bFast ? 12.f : (CamPanRate > 0.f ? CamPanRate : 3.5f));
	}
	FVector Up2D = FVector(-AxisGY.X, -AxisGY.Y, 0.f).GetSafeNormal();	// 画面上方 = 原版的「上」（gy 减小）
	// 看图用：-PrologueCamYaw=度 让镜头绕目标转（从侧面查仰头有没有顶进王座靠背；仰头方向仍按游戏镜头算）
	static float CamYawDbg = 0.f;
	static bool bYawParsed = false;
	if (!bYawParsed)
	{
		bYawParsed = true;
		FParse::Value(FCommandLine::Get(), TEXT("PrologueCamYaw="), CamYawDbg);
	}
	if (CamYawDbg != 0.f) Up2D = Up2D.RotateAngleAxis(CamYawDbg, FVector::UpVector);
	static float CamPitchDbg = 0.f;			// -PrologueCamPitch=度：同上，压低俯角平视
	static bool bPitchParsed = false;
	if (!bPitchParsed)
	{
		bPitchParsed = true;
		FParse::Value(FCommandLine::Get(), TEXT("PrologueCamPitch="), CamPitchDbg);
	}
	const float Pitch = FMath::DegreesToRadians(CamPitchDbg > 0.f ? CamPitchDbg : CamPitch);
	const FVector Loc = CamTarget - Up2D * FMath::Cos(Pitch) * CamDist + FVector(0, 0, FMath::Sin(Pitch) * CamDist);
	Cam->SetActorLocationAndRotation(Loc + FVector(0, 0, ShakeZ), (CamTarget - Loc).Rotation());
}

UTexture2D* AStoryDirector::PortraitTex(int32 Id, bool bFacingLeft, int32 Frame)
{
	if (Id < 0) return nullptr;
	const FString CacheKey = FString::Printf(TEXT("%s_%03d_%s%d"), bEndingMode ? TEXT("CC") : TEXT("PR"), Id, bFacingLeft ? TEXT("L") : TEXT("R"), Frame);
	if (UTexture2D** Cached = PortraitCache.Find(CacheKey))
	{
		if (*Cached) return *Cached;
	}
	UTexture2D* T = nullptr;
	if (!bEndingMode)
	{
		const FString P = FString::Printf(TEXT("/Game/Prologue/Portraits/T_P%03d_%s%d"), Id, bFacingLeft ? TEXT("L") : TEXT("R"), Frame);
		const FString FullObjPath = ObjPath(P);
		T = Cast<UTexture2D>(FSoftObjectPath(FullObjPath).ResolveObject());
		if (!T && FPackageName::DoesPackageExist(P))
			T = DragonResolveOrLoad<UTexture2D>(GetGameInstance(), FullObjPath);
		if (T) { T->Filter = TF_Trilinear; T->AddressX = TA_Clamp; T->AddressY = TA_Clamp; }
	}
	if (!T && GetGameInstance())
	{
		if (UDragonUiResources* UI = GetGameInstance()->GetSubsystem<UDragonUiResources>())
		{
			UI->PrepareDialoguePortrait(Id, bFacingLeft);
			T = UI->DialoguePortrait(Frame);
		}
	}
	PortraitCache.Add(CacheKey, T);
	if (T) Keep.AddUnique(T);
	return T;
}

void AStoryDirector::OpenSegment()
{
	const TSharedPtr<FJsonObject> S = Segments[SegIndex]->AsObject();
	View.bOpen = true;
	View.bTop = S->GetStringField(TEXT("box")) == TEXT("top");
	View.Name = FText::FromString(S->GetStringField(TEXT("speaker")));
	PortraitId = S->GetIntegerField(TEXT("portrait"));
	PageIndex = 0;
	bShotTaken = false;
	OpenPage();
}

void AStoryDirector::OpenPage()
{
	const TSharedPtr<FJsonObject> S = Segments[SegIndex]->AsObject();
	const TArray<TSharedPtr<FJsonValue>>& Pages = S->GetArrayField(TEXT("pages"));
	// 原版每行 13 字是 4:3 窄框的断法：一页的几行连起来（续行开头的全角空格是对齐『的缩进，去掉），按 16:9 宽框一行 23 字重排；
	// 行首不放「，。、！？』…」等标点（挂到上一行）
	FString Joined;
	int32 LineNo = 0;
	for (const TSharedPtr<FJsonValue>& L : Pages[PageIndex]->AsArray())
	{
		FString Line = L->AsString();
		if (LineNo++ > 0) { while (Line.StartsWith(TEXT("\u3000"))) Line.RightChopInline(1); }
		Joined += Line;
	}
	static const FString NoStart = TEXT("，。、！？』…）」：；");
	constexpr int32 CharsPerLine = 23;
	PageText.Reset();
	int32 Col = 0;
	for (TCHAR Ch : Joined)
	{
		if (Col >= CharsPerLine && !NoStart.Contains(FString::Chr(Ch)))
		{
			PageText.AppendChar(TEXT('\n'));
			Col = 0;
		}
		PageText.AppendChar(Ch);
		++Col;
	}
	PageGlyphs = 0;
	for (TCHAR Ch : PageText) PageGlyphs += Ch != TEXT('\n');
	Shown = 0;
	LastBuiltDialogueShown = -1;
	TypeTimer = 0.f;
	AutoTimer = 0.f;
}

void AStoryDirector::UpdateDialogue(float Dt)
{
	// Original text clock and mouth cycle; CC text_tick sounds every two glyphs.
	int32 Mouth = 0;
	if (Shown < PageGlyphs)
	{
		TypeTimer += Dt * (bFast ? 8.f : GetGameInstance()->GetSubsystem<UDragonSettings>()->TextSpeed());
		while (TypeTimer >= Tick18 && Shown < PageGlyphs)
		{
			TypeTimer -= Tick18;
			++Shown;
			if (Shown%2==0 && !bFast)
			{
				GetGameInstance()->GetSubsystem<UDragonSettings>()->PlayCue(TEXT("text_tick"));
				LogSound(TEXT("letter"));
			}
		}
		static const int32 Cycle[4] = {0, 1, 2, 1};
		Mouth = Shown < PageGlyphs ? Cycle[(Shown / 2) % 4] : 0;
	}
	// 眨眼：原版 0x1439F 倒数 rand % 30 + 2 次观察（每次 ≥ 2 tick），到 0 换第 3 帧
	BlinkTimer -= Dt;
	if (BlinkTimer <= 0.f)
	{
		BlinkHold = 2.f * Tick18;
		BlinkTimer = (FMath::RandRange(0, 29) + 2) * 2.f * Tick18;
	}
	int32 Frame = Mouth;
	if (BlinkHold > 0.f)
	{
		BlinkHold -= Dt;
		if (Mouth == 0) Frame = 3;
	}
	// Batch 205: only rebuild FText when the visible glyph count or page/segment actually changes,
	// avoiding per-frame 86 pt HarfBuzz text shaping & layout at 120-240 Hz.
	if (Shown != LastBuiltDialogueShown || PageIndex != LastBuiltDialoguePage || SegIndex != LastBuiltDialogueSeg)
	{
		FString Visible;
		Visible.Reserve(PageText.Len());
		int32 N = 0;
		for (TCHAR Ch : PageText)
		{
			if (Ch != TEXT('\n'))
			{
				if (N >= Shown) break;
				++N;
			}
			Visible.AppendChar(Ch);
		}
		View.Text = FText::FromString(Visible);
		LastBuiltDialogueShown = Shown;
		LastBuiltDialoguePage = PageIndex;
		LastBuiltDialogueSeg = SegIndex;
	}
	View.bArrow = Shown >= PageGlyphs;
	View.Portrait = PortraitTex(PortraitId, View.bTop, Frame);		// 上框头像在右边、朝左；下框在左边、朝右
	if (View.bArrow)
	{
		if (bShots && !bShotTaken && PageIndex == 0)
		{
			bShotTaken = true;
			const TSharedPtr<FJsonObject> St = StepObj(Step);
			Shot(FString::Printf(TEXT("s%02d_c%02d_e%02d_g%02d"), Step, St->GetIntegerField(TEXT("chunk")), St->GetIntegerField(TEXT("entry")), SegIndex));
		}
		if (AutoDelay >= 0.f)
		{
			AutoTimer += Dt;
			if (AutoTimer >= AutoDelay) Advance();
		}
	}
}

void AStoryDirector::Advance()
{
    if(bTactical){TacticalKey(EKeys::Enter);return;}
	if (Phase == EPhase::Center)
	{
		View.CenterA = 0.f;
		View.CenterText = FText::GetEmpty();
		Phase = EPhase::Run;
		++Step;
		return;
	}
	if (Phase == EPhase::Epilogue)
	{
		const float TypeDoneT = float(EpFull.Len()) / 22.f;
		if (EpT < TypeDoneT)
		{
			EpT = FMath::Max(TypeDoneT, 0.36f);
			View.EpBody = FText::FromString(EpFull);
			View.EpA = 1.f;
			return;
		}
		if (++EpPage < EpPages.Num())
		{
			EpFull = EpPages[EpPage];
			EpT = 0.f;
			return;
		}
		View.EpA = 0.f;
		View.EpPortrait = nullptr;
		Phase = EPhase::Run;
		++Step;
		return;
	}
	if (Phase == EPhase::StoryEnd)
	{
		bTheEndFadingOut = true;
		return;
	}
	if (Phase != EPhase::Dialogue) return;
	if (Shown < PageGlyphs)
	{
		Shown = PageGlyphs;		// 打字中点一下：整页出完（原版按键后不再逐字等）
		return;
	}
	const TSharedPtr<FJsonObject> S = Segments[SegIndex]->AsObject();
	if (++PageIndex < S->GetArrayField(TEXT("pages")).Num())
	{
		OpenPage();
		return;
	}
	if (++SegIndex < Segments.Num())
	{
		OpenSegment();
		return;
	}
	View.bOpen = false;
	Phase = EPhase::Run;
	++Step;
}

void AStoryDirector::PlayMusic(int32 Span)
{
	UDragonGameInstance* GI = GetGameInstance<UDragonGameInstance>();
	if (!GI) return;
	if (Span < 0)
	{
		GI->GetSubsystem<UDragonMusic>()->Stop(bEndingMode ? 2.4f : 0.4f);
	}
	else if (bEndingMode && GI->EndingData)
	{
		const TSharedPtr<FJsonObject>* SpanMap = nullptr;
		FString Track;
		if (GI->EndingData->TryGetObjectField(TEXT("music_span_map"), SpanMap) && (*SpanMap)->TryGetStringField(FString::FromInt(Span), Track))
		{
			if (Track == TEXT("stop")) GI->GetSubsystem<UDragonMusic>()->Stop();
			else GI->GetSubsystem<UDragonMusic>()->Play(Track);
		}
	}
	else
	{
		GI->GetSubsystem<UDragonMusic>()->Play(TEXT("prologue"));
	}
	GI->MusicSpan = Span;
	LogSound(FString::Printf(TEXT("music%02d"), Span));
}

void AStoryDirector::LogSound(const FString& Key)
{
	if (!bRecord) return;
	SoundLog.Add(FString::Printf(TEXT("%d,%s"), RecordFrame, *Key));
	FFileHelper::SaveStringToFile(FString::Join(SoundLog, TEXT("\n")) + TEXT("\n"), *(FPaths::ProjectSavedDir() / TEXT("PrologueRecord/sounds.csv")));
}

void AStoryDirector::Shot(const FString& Name)
{
	FScreenshotRequest::RequestScreenshot(FPaths::ProjectSavedDir() / TEXT("PrologueShots") / Name + TEXT(".png"), true, false);
}

void AStoryDirector::ExecuteStep(const TSharedPtr<FJsonObject>& S)
{
	const FString Op = S->GetStringField(TEXT("op"));
	if (Op == TEXT("load_map"))
	{
		const int32 Id = S->GetIntegerField(TEXT("map"));
		if (CurrentMapIdForLevel() != Id)
		{
			const TSharedPtr<FJsonObject>* M = nullptr;
			if (!Maps->TryGetObjectField(FString::FromInt(Id), M))
			{
				UE_LOG(LogTemp, Warning, TEXT("Prologue: 地图 %d 还没做，跳到下一张"), Id);
				for (++Step; Steps.IsValidIndex(Step) && StepObj(Step)->GetStringField(TEXT("op")) != TEXT("load_map"); ++Step) {}
				return;
			}
			if (UDragonGameInstance* GI = GetGameInstance<UDragonGameInstance>())
			{
				GI->PendingStep = Step;
				GI->Fade = 1.f;
				if (bEndingMode) GI->EndingStage = (Id == 30) ? TEXT("field30_epilogue") : TEXT("golden_castle");
				Phase = EPhase::Loading;
				GI->TravelToLevel(FName(*(*M)->GetStringField(TEXT("level"))), TEXT("game=/Script/DragonSwords.PrologueGameMode"));
				return;
			}
			Phase = EPhase::Loading;
			UGameplayStatics::OpenLevel(this, FName(*(*M)->GetStringField(TEXT("level"))), true, TEXT("game=/Script/DragonSwords.PrologueGameMode"));
			return;
		}
		SetupMap(S);
		if (UDragonGameInstance* GI = GetGameInstance<UDragonGameInstance>(); GI && bEndingMode)
		{
			GI->EndingStage = (Id == 30) ? TEXT("field30_epilogue") : TEXT("golden_castle");
		}
		// 原版 1DD22 先淡入，下一条 camera 才切镜头：照搬的话淡入这 0.35 秒拍的是地图左上角，接着硬切（v1 第二、三场开头闪一下）。下一步是 camera 就淡入前摆好
		if (Steps.IsValidIndex(Step + 1) && StepObj(Step + 1)->GetStringField(TEXT("op")) == TEXT("camera"))
		{
			const TArray<TSharedPtr<FJsonValue>>& FirstCam = StepObj(Step + 1)->GetArrayField(TEXT("cell"));
			CamCell = FVector2D(FirstCam[0]->AsNumber(), FirstCam[1]->AsNumber());
			bCamSnap = true;
		}
		GetGameInstance()->GetSubsystem<UDragonRenderReadiness>()->Begin(bEndingMode ? TEXT("Ending") : TEXT("Opening"));
		PrestreamWait = 3;
		FadeGoal = (S->HasField(TEXT("stay_black")) && S->GetBoolField(TEXT("stay_black"))) ? 1.f : 0.f;
		FadeSpeed = 1.f / 0.35f;
		Phase = EPhase::Fade;
		++Step;
		return;
	}
	if (Op == TEXT("cam_exposure"))
	{
		if (ACineCameraActor* CC = Cam.Get())
		{
			if (UCineCameraComponent* CCC = CC->GetCineCameraComponent())
			{
				CCC->PostProcessSettings.bOverride_AutoExposureBias = true;
				CCC->PostProcessSettings.AutoExposureBias = S->GetNumberField(TEXT("bias"));
				CCC->PostProcessBlendWeight = 1.f;
			}
		}
		View.bEpFlush = true;
		++Step;
		return;
	}
	if (Op == TEXT("camera"))
	{
		const TArray<TSharedPtr<FJsonValue>>& C = S->GetArrayField(TEXT("cell"));
		const FVector2D NewCell(C[0]->AsNumber(), C[1]->AsNumber());
		CamDrift = S->HasField(TEXT("drift")) ? float(S->GetNumberField(TEXT("drift"))) : 0.f;
		if (CamDrift > 0.f)
		{
			CamPanRate = 0.f;
		}
		else if (S->HasField(TEXT("pan")))
		{
			CamPanRate = float(S->GetNumberField(TEXT("pan")));
		}
		else
		{
			CamPanRate = 0.f;
			if (FVector2D::Distance(NewCell, CamCell) > 10.f || View.Fade > 0.5f) bCamSnap = true;	// 远跳 / 黑屏时直接切
		}
		CamCell = NewCell;
		FollowSlot = -1;
		++Step;
		return;
	}
	if (Op == TEXT("drama"))
	{
		DramaMoves = S->GetArrayField(TEXT("moves"));
		DramaIndex = 0;
		if (DramaMoves.Num()) StartDramaSegment();
		Phase = EPhase::Drama;
		return;
	}
	if (Op == TEXT("walk_up_follow"))
	{
		const int32 Slot = S->GetIntegerField(TEXT("slot"));
		DramaMoves.Reset();
		DramaIndex = 0;
		DramaHold = 0.f;
		if (Units.IsValidIndex(Slot))
		{
			FStoryUnit& U = Units[Slot];
			U.Facing = 2;
			U.TilesLeft = S->GetIntegerField(TEXT("tiles"));
			U.bMoving = true;
			U.MoveT = 0.f;
			SetWalk(U, true);
			FollowSlot = Slot;
		}
		Phase = EPhase::Drama;
		return;
	}
	if (Op == TEXT("dialogue"))
	{
		Segments = S->GetArrayField(TEXT("segments"));
		SegIndex = 0;
		if (Segments.Num())
		{
			OpenSegment();
			Phase = EPhase::Dialogue;
		}
		else
		{
			++Step;
		}
		return;
	}
	if (Op == TEXT("caption"))
	{
		View.Title = FText::FromString(S->GetStringField(TEXT("text")));
		CaptionT = 0.f;
		CaptionDur = S->GetNumberField(TEXT("sec"));
		Phase = EPhase::Caption;
		return;
	}
	if (Op == TEXT("fade_out"))
	{
		FadeGoal = 1.f;
		FadeSpeed = 1.f / (S->HasField(TEXT("sec")) ? FMath::Max(float(S->GetNumberField(TEXT("sec"))), 0.01f) : 0.128f);
		Phase = EPhase::Fade;
		++Step;
		return;
	}
	if (Op == TEXT("white"))
	{
		WhiteFrom = S->HasField(TEXT("from")) ? float(S->GetNumberField(TEXT("from"))) : View.White;
		WhiteTo = S->GetNumberField(TEXT("to"));
		WhiteDur = S->GetNumberField(TEXT("sec"));
		WhiteT = 0.f;
		View.White = WhiteDur > 0.f ? WhiteFrom : WhiteTo;
		if (WhiteDur > 0.f)
		{
			WaitLeft = WhiteDur;
			Phase = EPhase::Wait;
			return;
		}
		++Step;
		return;
	}
	if (Op == TEXT("overlay_set"))
	{
		FString N;
		if (S->TryGetStringField(TEXT("sky"), N)) View.OvSky = LoadUi(N);
		if (S->TryGetStringField(TEXT("city"), N)) View.OvCity = LoadUi(N);
		if (S->TryGetStringField(TEXT("end"), N)) View.OvEnd = LoadUi(N);
		++Step;
		return;
	}
	if (Op == TEXT("overlay_fade"))
	{
		const FString Layer = S->GetStringField(TEXT("layer"));
		float* V = Layer == TEXT("sky") ? &View.OvSkyA : (Layer == TEXT("city") ? &View.OvCityA : (Layer == TEXT("dim") ? &View.EpDimA : &View.OvEndA));
		OvFadeTo(*V, S->GetNumberField(TEXT("to")), S->GetNumberField(TEXT("sec")));
		++Step;
		return;
	}
	if (Op == TEXT("center_text"))
	{
		View.CenterText = FText::FromString(S->GetStringField(TEXT("text")));
		CenterT = 0.f;
		CenterDur = S->GetNumberField(TEXT("sec"));
		CenterIn = S->GetNumberField(TEXT("fade_in"));
		CenterOut = S->GetNumberField(TEXT("fade_out"));
		if (UDragonGameInstance* GI = GetGameInstance<UDragonGameInstance>()) GI->EndingStage = TEXT("center_text");
		Phase = EPhase::Center;
		return;
	}
	if (Op == TEXT("epilogue"))
	{
		StartEpilogue(S);
		return;
	}
	if (Op == TEXT("story_end"))
	{
		View.Title = FText::GetEmpty();
		TheEndHold = 0.f;
		bTheEndFadingOut = false;
		if (UDragonGameInstance* GI = GetGameInstance<UDragonGameInstance>())
		{
			GI->bTheEndVisible = true;
			GI->EndingStage = TEXT("the_end");
		}
		Phase = EPhase::StoryEnd;
		++Step;
		return;
	}
	if (Op == TEXT("music")) { PlayMusic(S->GetIntegerField(TEXT("span"))); ++Step; return; }
	if (Op == TEXT("wait_ms")) { WaitLeft = S->GetNumberField(TEXT("ms")) / 1000.f; Phase = EPhase::Wait; return; }
	if (Op == TEXT("fade_in")) { FadeGoal = 0.f; FadeSpeed = 1.f / 0.128f; Phase = EPhase::Fade; ++Step; return; }	// 原版 64 级、每级 2 ms
	if (Op == TEXT("drama_fade")) { bDramaFade = S->GetBoolField(TEXT("on")); ++Step; return; }
	if (Op == TEXT("activate_group")) { SpawnGroup(S->GetIntegerField(TEXT("group")), false); ++Step; return; }
	if (Op == TEXT("group_entry_fx"))
	{
		SpawnGroup(S->GetIntegerField(TEXT("group")), true);
		WaitLeft = 12.f * Tick18;
		Phase = EPhase::Wait;
		return;
	}
	if (Op == TEXT("retire_slot"))
	{
		const int32 Slot = S->GetIntegerField(TEXT("slot"));
		if (Units.IsValidIndex(Slot))
		{
			Units[Slot].bRetired = true;
			if (Units[Slot].Actor.IsValid()) Units[Slot].Actor->SetActorHiddenInGame(true);
		}
		++Step;
		return;
	}
	if (Op == TEXT("reset_facing"))
	{
		for (FStoryUnit& U : Units) U.Facing = 0;
		++Step;
		return;
	}
	if (Op == TEXT("focus_actor"))
	{
		const int32 Slot = S->GetIntegerField(TEXT("slot"));
		if (Units.IsValidIndex(Slot)) CamCell = FVector2D(Units[Slot].Cell.X - 6, Units[Slot].Cell.Y - 4);
		View.Title = FText::FromString(TEXT("第一章　初試身手"));
		Phase = EPhase::Done;
		++Step;
		return;
	}
	++Step;		// party_join / redraw / 其他：画面上不用做
}

void AStoryDirector::RunSteps()
{
	int32 Guard = 0;
	while (Phase == EPhase::Run && Steps.IsValidIndex(Step) && ++Guard < 256)
	{
		if (bPerf && Step != PerfLastStep)
		{
			PerfLastStep = Step;
			CSV_EVENT_GLOBAL(TEXT("STEP_%d"), Step);
		}
		if (StopStep >= 0 && Step >= StopStep)
		{
			if (bPerf && GEngine) GEngine->Exec(GetWorld(), TEXT("csvprofile stop"));
			// -PrologueStop=N：跑到第 N 步就停：等 1.5 秒（刚换图时第一帧还没渲染）截一张，再过 1 秒退出（只检查一场）
			StopTimer = 2.5f;
			StopStep = -1;
			Phase = EPhase::Done;
			bQuitAtEnd = false;
			return;
		}
		ExecuteStep(StepObj(Step));
	}
	if (Phase == EPhase::Run && !Steps.IsValidIndex(Step)) Phase = EPhase::Done;
}

void AStoryDirector::Tick(float Dt)
{
	Super::Tick(Dt);
	if (!Script) return;
    if(bTactical){TickTactical(Dt);return;}
	if (VsmRebuild > 0 && GEngine)
	{
		GEngine->Exec(GetWorld(), VsmRebuild == 2 ? TEXT("r.Shadow.Virtual.Cache 0") : TEXT("r.Shadow.Virtual.Cache 1"));
		--VsmRebuild;
	}
	const float Speed = bFast ? 4.f : 1.f;
	UpdateFx(Dt * Speed);
	const EPhase PhaseAtStart = Phase;
	switch (Phase)
	{
	case EPhase::Run:
		RunSteps();
		break;
	case EPhase::Drama:
		if (bDramaFade) View.Fade = FMath::Min(1.f, View.Fade + Dt * Speed / (64.f * Tick18));	// 0x3AFB：每 tick 暗 1/64
		if (DramaHold > 0.f) DramaHold -= Dt * Speed;
		if (!DramaBusy())
		{
			if (++DramaIndex < DramaMoves.Num())
			{
				StartDramaSegment();
			}
			else
			{
				FollowSlot = -1;
				Phase = EPhase::Run;
				++Step;
			}
		}
		break;
	case EPhase::Dialogue:
		UpdateDialogue(Dt);
		break;
	case EPhase::Wait:
		WaitLeft -= Dt * Speed;
		if (WaitLeft <= 0.f) { Phase = EPhase::Run; ++Step; }
		break;
	case EPhase::Fade:
		// Render the authored opening camera under the cover while PSOs and mip
		// streaming finish; never block the game thread in StreamAllResources.
		if (PrestreamWait > 0)
		{
			if (GetGameInstance()->GetSubsystem<UDragonRenderReadiness>()->Update(bEndingMode ? TEXT("Ending") : TEXT("Opening")))
			{
				PrestreamWait=0;
				VsmRebuild = 2;
			}
			break;
		}
		if (VsmRebuild>0)break;
		View.Fade = FMath::FInterpConstantTo(View.Fade, FadeGoal, Dt, FadeSpeed);
		if (FMath::IsNearlyEqual(View.Fade, FadeGoal)) Phase = EPhase::Run;
		break;
	case EPhase::Caption:
		CaptionT += Dt * Speed;
		View.TitleAlpha = FMath::Min(FMath::Min(1.f, CaptionT / 0.2f), FMath::Max(0.f, (CaptionDur - CaptionT) / 0.2f));
		if (CaptionT >= CaptionDur)
		{
			View.TitleAlpha = 0.f;
			Phase = EPhase::Run;
			++Step;
		}
		break;
	case EPhase::Ritual:
		UpdateRitual(Dt);
		break;
	case EPhase::Center:
		CenterT += Dt * Speed;
		View.CenterA = FMath::Min(FMath::Min(1.f, CenterT / FMath::Max(CenterIn, 0.01f)), FMath::Max(0.f, (CenterDur - CenterT) / FMath::Max(CenterOut, 0.01f)));
		if (CenterT >= CenterDur)
		{
			View.CenterA = 0.f;
			View.CenterText = FText::GetEmpty();
			Phase = EPhase::Run;
			++Step;
		}
		break;
	case EPhase::Epilogue:
		UpdateEpilogue(Dt * Speed);
		break;
	case EPhase::StoryEnd:
		TheEndHold += Dt * Speed;
		if (!bTheEndFadingOut && TheEndHold >= 7.0f)
		{
			bTheEndFadingOut = true;
		}
		if (bTheEndFadingOut)
		{
			View.Fade = 1.f;
			View.OvEndA = FMath::FInterpConstantTo(View.OvEndA, 0.f, Dt, 1.f / 0.8f);
			if (View.OvEndA <= 0.001f)
			{
				if (UDragonGameInstance* GI = GetGameInstance<UDragonGameInstance>())
				{
					GI->FinishEndingToTitle();
					return;
				}
			}
		}
		break;
	case EPhase::Done:
		if (Tour.Num() > 0 && StopTimer > -0.5f)
		{
			StopTimer = 1000.f;		// 巡视期间不走 -PrologueStop 的退出倒计时
			View.Fade = 0.f;		// （停在淡出途中也看得见）
			if (TourIdx < 0)
			{
				TourIdx = 0;
				PinCam = Tour[0];
				bCamSnap = true;
				TourT = 0.f;
			}
			TourT += Dt;
			if (!bTourShot && TourT > TourWait)
			{
				Shot(FString::Printf(TEXT("tour_%d_%02d"), MapId, TourIdx));
				if (GEngine && FParse::Param(FCommandLine::Get(), TEXT("PrologueTourList"))) GEngine->Exec(GetWorld(), TEXT("ListTextures"));		// 查贴图实际加载的尺寸（连续演出 vs 直接开场）
				FString TourExec;
				if (GEngine && FParse::Value(FCommandLine::Get(), TEXT("PrologueTourExec="), TourExec, false))
				{
					TArray<FString> TourCmds;
					TourExec.ParseIntoArray(TourCmds, TEXT(";"));
					for (const FString& C : TourCmds) GEngine->Exec(GetWorld(), *C);
				}
				bTourShot = true;
				TourT = 0.f;
			}
			else if (bTourShot && TourT > 0.4f)
			{
				bTourShot = false;
				TourT = 0.f;
				if (++TourIdx >= Tour.Num())
				{
					if (APlayerController* PC = UGameplayStatics::GetPlayerController(this, 0)) PC->ConsoleCommand(TEXT("quit"));
					Tour.Reset();
				}
				else
				{
					PinCam = Tour[TourIdx];
					bCamSnap = true;
				}
			}
			break;
		}
		if (StopTimer > 0.f)
		{
			const float Before = StopTimer;
			StopTimer -= Dt;
			if (Before > 1.f && StopTimer <= 1.f && bShots) Shot(FString::Printf(TEXT("zz_stop_s%02d"), Step));
			if (StopTimer <= 0.f)
			{
				if (APlayerController* PC = UGameplayStatics::GetPlayerController(this, 0)) PC->ConsoleCommand(TEXT("quit"));
			}
			break;
		}
		View.TitleAlpha = FMath::Min(1.f, View.TitleAlpha + Dt * 0.8f);
		if (Step >= Steps.Num() && View.TitleAlpha >= 1.f && !bQuitAtEnd)
		{
			if (UDragonGameInstance* GI=GetGameInstance<UDragonGameInstance>(); GI && GI->bOpening)
				GI->FinishOpening();
		}
		if (bPerf && bQuitAtEnd && View.TitleAlpha >= 1.f)
		{
			if (GEngine) GEngine->Exec(GetWorld(), TEXT("csvprofile stop"));
			bQuitAtEnd = false;
			StopTimer = 4.f;		// CSV 落盘
			break;
		}
		if (bQuitAtEnd && View.TitleAlpha >= 1.f)
		{
			if (bShots) Shot(TEXT("zz_end"));
			if (APlayerController* PC = UGameplayStatics::GetPlayerController(this, 0)) PC->ConsoleCommand(TEXT("quit"));
			bQuitAtEnd = false;
		}
		break;
	default:
		break;
	}
	if (Phase == EPhase::Run && PhaseAtStart != EPhase::Run) RunSteps();
	if (TimeMpc && !TimeParam.IsNone())
	{
		UKismetMaterialLibrary::SetScalarParameterValue(this, TimeMpc, TimeParam, TimeOffset + GetWorld()->GetTimeSeconds() * TimeFps);
	}
	for (const auto& Clock : MapClocks)
	{
		UKismetMaterialLibrary::SetScalarParameterValue(this, Clock.Collection, Clock.Parameter, Clock.Offset + GetWorld()->GetTimeSeconds() * Clock.Fps);
	}
	UpdateUnits(Dt);
	UpdateCamera(Dt);
	UpdateKeyFloat(Dt);
	if (bRecord)
	{
		FScreenshotRequest::RequestScreenshot(FPaths::ProjectSavedDir() / FString::Printf(TEXT("PrologueRecord/f%05d.png"), RecordFrame++), true, false);
	}
}

void AStoryDirector::AddGroundFx(FIntPoint Cell, FLinearColor Halo, FLinearColor Core)
{
	if (!GetWorld()) return;
	GroundFxEvents.Add({Cell, Halo, Core, float(GetWorld()->GetTimeSeconds())});
}

void AStoryDirector::PulseTacticalUnit(int32 Slot, FLinearColor Color)
{
	if (!GetWorld()) return;
	const int32* Found = TacticalSlots.Find(Slot);
	if (!Found || !Units.IsValidIndex(*Found)) return;
	FStoryUnit& U = Units[*Found];
	if (!U.Actor.IsValid()) return;
	if (U.HopT < 0.f) U.HopT = 0.f;
	FActorSpawnParameters FlashP;
	FlashP.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
	const FVector Loc = U.Actor->GetActorLocation() + FVector(0.f, 0.f, 85.f);
	if (APointLight* Light = GetWorld()->SpawnActor<APointLight>(Loc, FRotator::ZeroRotator, FlashP))
	{
		Light->PointLightComponent->SetMobility(EComponentMobility::Movable);
		Light->PointLightComponent->SetIntensityUnits(ELightUnits::Candelas);
		Light->PointLightComponent->SetIntensity(0.f);
		Light->PointLightComponent->SetAttenuationRadius(280.f);
		Light->PointLightComponent->SetLightColor(Color);
		Light->PointLightComponent->SetCastShadows(false);
		Flashes.Add({Light, 0.f});
	}
}

bool AStoryDirector::BeginLaserItemFx(int32 ActorSlot, const TArray<FLaserMapTargetSpec>& InTargets)
{
	EndLaserItemFx();
	if (!GetWorld() || InTargets.IsEmpty()) return false;

	FIntPoint ActorCell = FIntPoint::ZeroValue;
	FVector ActorGround = FVector::ZeroVector;
	if (const int32* Idx = TacticalSlots.Find(ActorSlot); Idx && Units.IsValidIndex(*Idx))
	{
		ActorCell = Units[*Idx].Cell;
		ActorGround = CellToWorld(ActorCell.X, ActorCell.Y);
		ActorGround.Z = GroundZ(ActorCell.X, ActorCell.Y);
		if (const FVector* Off = ParsedCellOffsets.Find(ActorCell))
		{
			ActorGround.X += Off->X;
			ActorGround.Y += Off->Y;
			ActorGround.Z = Off->Z;
		}
	}
	else
	{
		return false;
	}

	TArray<FLaserMapTargetSpec> Resolved = InTargets;
	int32 MaxDist = 1;
	FIntPoint FurthestCell = Resolved[0].Cell;
	for (FLaserMapTargetSpec& T : Resolved)
	{
		FVector G = CellToWorld(T.Cell.X, T.Cell.Y);
		G.Z = GroundZ(T.Cell.X, T.Cell.Y);
		if (const FVector* Off = ParsedCellOffsets.Find(T.Cell))
		{
			G.X += Off->X;
			G.Y += Off->Y;
			G.Z = Off->Z;
		}
		T.GroundPos = G;
		const int32 Dist = FMath::Max(1, FMath::Abs(T.Cell.X - ActorCell.X) + FMath::Abs(T.Cell.Y - ActorCell.Y));
		T.DistTiles = Dist;
		if (Dist >= MaxDist)
		{
			MaxDist = Dist;
			FurthestCell = T.Cell;
		}
	}

	// Build corridor tile ground points along the cardinal ray (dist = 1 .. MaxDist) for warning pads & floor glow.
	const FIntPoint Delta = FurthestCell - ActorCell;
	const FIntPoint RayStep(
		FMath::Abs(Delta.X) >= FMath::Abs(Delta.Y) ? (Delta.X > 0 ? 1 : (Delta.X < 0 ? -1 : 0)) : 0,
		FMath::Abs(Delta.Y) > FMath::Abs(Delta.X) ? (Delta.Y > 0 ? 1 : (Delta.Y < 0 ? -1 : 0)) : 0);
	TArray<FVector> CorridorGrounds;
	for (int32 D = 1; D <= MaxDist; ++D)
	{
		const FIntPoint C = ActorCell + RayStep * D;
		FVector W = CellToWorld(C.X, C.Y);
		W.Z = CursorGroundZ(C.X, C.Y);
		if (const FVector* Off = ParsedCellOffsets.Find(C))
		{
			W.X += Off->X;
			W.Y += Off->Y;
			W.Z = FMath::Max(W.Z, Off->Z);
		}
		CorridorGrounds.Add(W);
	}

	UDragonLaserMapVfx* Comp = NewObject<UDragonLaserMapVfx>(this);
	if (!Comp) return false;
	AddInstanceComponent(Comp);
	Comp->RegisterComponent();
	if (!Comp->Initialize(this, Cam.Get(), ActorSlot, ActorCell, ActorGround, UnitScale, Resolved, CorridorGrounds))
	{
		Comp->DestroyComponent();
		return false;
	}
	LaserMapVfx = Comp;
	return true;
}

void AStoryDirector::UpdateLaserItemFx(float ElapsedSeconds)
{
	if (LaserMapVfx)
	{
		LaserMapVfx->Update(ElapsedSeconds);
	}
}

void AStoryDirector::EndLaserItemFx()
{
	if (LaserMapVfx)
	{
		LaserMapVfx->Cleanup();
		LaserMapVfx->DestroyComponent();
		LaserMapVfx = nullptr;
	}
	ClearTacticalUnitLaserOverrides();
}

void AStoryDirector::SetTacticalUnitLaserAim(int32 Slot, int32 RayDirIndex)
{
	const int32* Found = TacticalSlots.Find(Slot);
	if (!Found || !Units.IsValidIndex(*Found)) return;
	const int32 Idx = *Found;
	bool bAlreadyBackedUp = false;
	for (const FLaserAimBackup& B : LaserAimBackups)
	{
		if (B.UnitIndex == Idx) { bAlreadyBackedUp = true; break; }
	}
	if (!bAlreadyBackedUp)
	{
		LaserAimBackups.Add({Idx, Units[Idx].bFixedFacing, Units[Idx].FixedYaw});
	}
	Units[Idx].bFixedFacing = true;
	Units[Idx].FixedYaw = DirYaw(RayDirIndex);
}

void AStoryDirector::SetTacticalUnitTransientOffset(int32 Slot, const FVector& Offset)
{
	const int32* Found = TacticalSlots.Find(Slot);
	if (!Found || !Units.IsValidIndex(*Found)) return;
	Units[*Found].TransientFxOffset = Offset;
}

void AStoryDirector::ClearTacticalUnitLaserOverrides()
{
	for (const FLaserAimBackup& B : LaserAimBackups)
	{
		if (Units.IsValidIndex(B.UnitIndex))
		{
			Units[B.UnitIndex].bFixedFacing = B.bPrevFixedFacing;
			Units[B.UnitIndex].FixedYaw = B.PrevFixedYaw;
		}
	}
	LaserAimBackups.Empty();
	for (FStoryUnit& U : Units)
	{
		U.TransientFxOffset = FVector::ZeroVector;
	}
}

void AStoryDirector::TriggerTacticalShake(float DurationSeconds, float AmplitudeCm)
{
	ShakeLeft = FMath::Max(ShakeLeft, DurationSeconds);
	ShakeAmp = FMath::Max(ShakeAmp, AmplitudeCm);
	ShakeClock = 0.f;
}

float AStoryDirector::GetLaserTargetImpactTime(int32 TargetSlot) const
{
	return LaserMapVfx ? LaserMapVfx->GetTargetImpactTime(TargetSlot) : 0.78f;
}

float AStoryDirector::GetLaserFirstImpactTime() const
{
	return LaserMapVfx ? LaserMapVfx->GetFirstImpactTime() : 0.78f;
}

float AStoryDirector::GetLaserTotalDuration() const
{
	return LaserMapVfx ? LaserMapVfx->GetTotalDuration() : UDragonLaserMapVfx::DefaultTotalDuration;
}

TSharedPtr<FJsonObject> AStoryDirector::LaserMapVfxDiagnostics() const
{
	return LaserMapVfx ? LaserMapVfx->Diagnostics().ToSharedPtr() : nullptr;
}

AStoryDirector::FUnitDeathFx AStoryDirector::CreateUnitDeathFxActors()
{
	FUnitDeathFx Fx;
	if (!GetWorld()) return Fx;
	UGameInstance* GIDeath = GetGameInstance();
	UStaticMesh* QuadMesh = DragonResolveOrLoad<UStaticMesh>(GIDeath, TEXT("/Game/Shared/StaticMesh/a8e629056a79/SM_SYGemCore.SM_SYGemCore"));
	UMaterialInterface* StarMat = DragonResolveOrLoad<UMaterialInterface>(GIDeath, TEXT("/Game/Shared/MaterialInstanceConstant/415df51623a7/MI_SYStar_yellow.MI_SYStar_yellow"));
	UMaterialInterface* GlowMat = DragonResolveOrLoad<UMaterialInterface>(GIDeath, TEXT("/Game/Shared/MaterialInstanceConstant/ef427fa4f311/MI_GSMDeath_Glow_ffbc51.MI_GSMDeath_Glow_ffbc51"));
	UNiagaraSystem* EmberSys = DragonResolveOrLoad<UNiagaraSystem>(GIDeath, TEXT("/Game/Shared/NiagaraSystem/a305fa34830e/NS_Holy_Potion_NoLight_U5222.NS_Holy_Potion_NoLight_U5222"));
	if (QuadMesh) Keep.AddUnique(QuadMesh);
	if (StarMat) Keep.AddUnique(StarMat);
	if (GlowMat) Keep.AddUnique(GlowMat);
	if (EmberSys) Keep.AddUnique(EmberSys);

	UMaterialInstanceDynamic* StarMid = StarMat ? UMaterialInstanceDynamic::Create(StarMat, this) : nullptr;
	if (StarMid)
	{
		StarMid->SetScalarParameterValue(TEXT("Glow"), 4.0f);
		Keep.AddUnique(StarMid);
	}
	UMaterialInstanceDynamic* GlowMid = GlowMat ? UMaterialInstanceDynamic::Create(GlowMat, this) : nullptr;
	if (GlowMid)
	{
		GlowMid->SetScalarParameterValue(TEXT("G"), 3.5f);
		Keep.AddUnique(GlowMid);
	}

	FActorSpawnParameters SP;
	SP.ObjectFlags |= RF_Transient;
	SP.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;

	auto SpawnQuad = [&](UMaterialInterface* Mat, int32 SortPrio) -> AStaticMeshActor*
	{
		if (!QuadMesh || !Mat) return nullptr;
		AStaticMeshActor* A = GetWorld()->SpawnActor<AStaticMeshActor>(FVector(0.f, 0.f, -50000.f), FRotator::ZeroRotator, SP);
		if (!A) return nullptr;
		UStaticMeshComponent* C = A->GetStaticMeshComponent();
		C->SetMobility(EComponentMobility::Movable);
		C->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		C->SetStaticMesh(QuadMesh);
		C->SetMaterial(0, Mat);
		C->SetCastShadow(false);
		C->SetReceivesDecals(false);
		C->bAffectDynamicIndirectLighting = false;
		C->bAffectDistanceFieldLighting = false;
		C->SetBoundsScale(8.f);
		C->TranslucencySortPriority = SortPrio;
		C->PrecachePSOs();
		A->SetActorHiddenInGame(true);
		return A;
	};

	Fx.StarQuad = SpawnQuad(StarMid ? static_cast<UMaterialInterface*>(StarMid) : StarMat, 9);
	Fx.GlowQuad = SpawnQuad(GlowMid ? static_cast<UMaterialInterface*>(GlowMid) : GlowMat, 8);

	if (EmberSys)
	{
		if (ANiagaraActor* EA = GetWorld()->SpawnActor<ANiagaraActor>(FVector(0.f, 0.f, -50000.f), FRotator::ZeroRotator, SP))
		{
			EA->SetDestroyOnSystemFinish(false);
			EA->SetActorScale3D(FVector(0.15 * FMath::Max(1.0, double(UnitScale))));
			EA->SetActorHiddenInGame(true);
			UNiagaraComponent* N = EA->GetNiagaraComponent();
			N->SetMobility(EComponentMobility::Movable);
			N->bAutoActivate = false;
			N->SetAsset(EmberSys);
			N->SetBoundsScale(8.f);
			N->SetForceSolo(true);
			N->SetAgeUpdateMode(ENiagaraAgeUpdateMode::DesiredAge);
			N->SetSeekDelta(1.f / 24.f);
			N->SetAllowScalability(false);
			N->SetLockDesiredAgeDeltaTimeToSeekDelta(false);
			N->SetVariableLinearColor(FName(TEXT("User.All Change Color")), FLinearColor(1.f, 0.74f, 0.32f, 1.f));
			N->DeactivateImmediate();
			N->SetRenderingEnabled(false);
			N->PrecachePSOs();
			Fx.EmberActor = EA;
			Fx.EmberComp = N;
		}
	}

	if (APointLight* Light = GetWorld()->SpawnActor<APointLight>(FVector(0.f, 0.f, -50000.f), FRotator::ZeroRotator, SP))
	{
		Light->PointLightComponent->SetMobility(EComponentMobility::Movable);
		Light->PointLightComponent->SetIntensityUnits(ELightUnits::Candelas);
		Light->PointLightComponent->SetIntensity(0.f);
		Light->PointLightComponent->SetAttenuationRadius(320.f);
		Light->PointLightComponent->SetLightColor(FLinearColor(1.f, 0.76f, 0.36f));
		Light->PointLightComponent->SetCastShadows(false);
		Fx.FlashLight = Light;
	}
	return Fx;
}

void AStoryDirector::ResetAndPoolUnitDeathFx(FUnitDeathFx& Fx)
{
	Fx.Slot = -1;
	Fx.Elapsed = 0.f;
	Fx.LastStarSz = 0.0;
	Fx.LastGlowSz = 0.0;
	Fx.bEmberActivated = false;
	if (Fx.StarQuad.IsValid())
	{
		Fx.StarQuad->SetActorHiddenInGame(true);
		Fx.StarQuad->SetActorLocation(FVector(0.f, 0.f, -50000.f));
	}
	if (Fx.GlowQuad.IsValid())
	{
		Fx.GlowQuad->SetActorHiddenInGame(true);
		Fx.GlowQuad->SetActorLocation(FVector(0.f, 0.f, -50000.f));
	}
	if (Fx.EmberComp.IsValid())
	{
		Fx.EmberComp->DeactivateImmediate();
		Fx.EmberComp->SetRenderingEnabled(false);
	}
	if (Fx.EmberActor.IsValid())
	{
		Fx.EmberActor->SetActorHiddenInGame(true);
		Fx.EmberActor->SetActorLocation(FVector(0.f, 0.f, -50000.f));
	}
	if (Fx.FlashLight.IsValid())
	{
		Fx.FlashLight->PointLightComponent->SetIntensity(0.f);
		Fx.FlashLight->SetActorLocation(FVector(0.f, 0.f, -50000.f));
	}
	if (PooledUnitDeaths.Num() < 4 && Fx.StarQuad.IsValid() && Fx.GlowQuad.IsValid())
	{
		PooledUnitDeaths.Add(MoveTemp(Fx));
	}
	else
	{
		if (Fx.StarQuad.IsValid()) Fx.StarQuad->Destroy();
		if (Fx.GlowQuad.IsValid()) Fx.GlowQuad->Destroy();
		if (Fx.EmberActor.IsValid()) Fx.EmberActor->Destroy();
		if (Fx.FlashLight.IsValid()) Fx.FlashLight->Destroy();
	}
}

bool AStoryDirector::WarmUnitDeathAssets()
{
	if (bUnitDeathAssetsReady)
	{
		if (GetWorld())
		{
			PooledUnitDeaths.RemoveAll([](const FUnitDeathFx& E) { return !E.StarQuad.IsValid() || !E.GlowQuad.IsValid(); });
			while (PooledUnitDeaths.Num() + UnitDeaths.Num() < 2)
			{
				PooledUnitDeaths.Add(CreateUnitDeathFxActors());
			}
		}
		return true;
	}
	UGameInstance* GI = GetGameInstance();
	UStaticMesh* QuadMesh = DragonResolveOrLoad<UStaticMesh>(GI, TEXT("/Game/Shared/StaticMesh/a8e629056a79/SM_SYGemCore.SM_SYGemCore"));
	UMaterialInterface* StarMat = DragonResolveOrLoad<UMaterialInterface>(GI, TEXT("/Game/Shared/MaterialInstanceConstant/415df51623a7/MI_SYStar_yellow.MI_SYStar_yellow"));
	UMaterialInterface* GlowMat = DragonResolveOrLoad<UMaterialInterface>(GI, TEXT("/Game/Shared/MaterialInstanceConstant/ef427fa4f311/MI_GSMDeath_Glow_ffbc51.MI_GSMDeath_Glow_ffbc51"));
	UNiagaraSystem* EmberSys = DragonResolveOrLoad<UNiagaraSystem>(GI, TEXT("/Game/Shared/NiagaraSystem/a305fa34830e/NS_Holy_Potion_NoLight_U5222.NS_Holy_Potion_NoLight_U5222"));
	if (QuadMesh) Keep.AddUnique(QuadMesh);
	if (StarMat) Keep.AddUnique(StarMat);
	if (GlowMat) Keep.AddUnique(GlowMat);
	if (EmberSys) Keep.AddUnique(EmberSys);
	if (!QuadMesh || !StarMat || !GlowMat || !EmberSys)
	{
		bUnitDeathAssetsReady = false;
		return false;
	}

	if (GetWorld())
	{
		PooledUnitDeaths.RemoveAll([](const FUnitDeathFx& E) { return !E.StarQuad.IsValid() || !E.GlowQuad.IsValid(); });
		while (PooledUnitDeaths.Num() + UnitDeaths.Num() < 2)
		{
			PooledUnitDeaths.Add(CreateUnitDeathFxActors());
		}
	}

	bool bReady = true;
#if WITH_EDITORONLY_DATA
	if (EmberSys->NeedsRequestCompile()) EmberSys->RequestCompile(false);
	EmberSys->PollForCompilationComplete();
	bReady &= !EmberSys->HasOutstandingCompilationRequests(true);
#endif
	bReady &= EmberSys->IsReadyToRun();

#if WITH_EDITOR
	TArray<UMaterialInterface*> Mats = {StarMat, GlowMat};
	if (EmberSys->IsReadyToRun())
	{
		for (const auto& Handle : EmberSys->GetEmitterHandles())
		{
			if (const auto* Emitter = Handle.GetInstance().GetEmitterData())
			{
				for (auto* Renderer : Emitter->GetRenderers())
				{
					TArray<UMaterialInterface*> Used;
					Renderer->GetUsedMaterials(nullptr, Used);
					for (auto* M : Used)
					{
						if (M)
						{
							Mats.AddUnique(M);
							Keep.AddUnique(M);
						}
					}
				}
			}
		}
	}
	for (UMaterialInterface* M : Mats)
	{
		if (!M) continue;
		FMaterialResource* Res = M->GetMaterialResource(GMaxRHIShaderPlatform);
		if (!Res || !Res->IsGameThreadShaderMapComplete())
		{
			bReady = false;
			if (Res && !RequestedDeathShaders.Contains(M))
			{
				RequestedDeathShaders.Add(M);
				Res->SubmitCompileJobs_GameThread(EShaderCompileJobPriority::High);
			}
		}
	}
#endif
	bUnitDeathAssetsReady = bReady;
	if (bReady && GetWorld())
	{
		PooledUnitDeaths.RemoveAll([](const FUnitDeathFx& E) { return !E.StarQuad.IsValid() || !E.GlowQuad.IsValid(); });
		while (PooledUnitDeaths.Num() + UnitDeaths.Num() < 2)
		{
			PooledUnitDeaths.Add(CreateUnitDeathFxActors());
		}
	}
	return bReady;
}

void AStoryDirector::BeginUnitDeath(int32 Slot, FStoryUnit& U)
{
	if (!GetWorld()) return;
	// Scripted invisible map guardians (e.g. Ch25 Fire Dragon inside the Dragon Sword rock)
	// must retire silently without unhiding or spinning on the tactical map.
	if (U.bPresentationHidden)
	{
		U.SpinT = -1.f;
		U.bRetired = true;
		U.bMoving = false;
		U.MoveT = 0.f;
		SetWalk(U, false);
		if (U.Actor.IsValid()) U.Actor->SetActorHiddenInGame(true);
		return;
	}
	for (const FUnitDeathFx& Existing : UnitDeaths)
	{
		if (Existing.Slot == Slot && Existing.Elapsed * 24.f < 44.f) return;
	}
	U.SpinT = 0.f;
	U.bRetired = false;
	U.bMoving = false;
	U.MoveT = 0.f;
	SetWalk(U, false);
	if (U.Actor.IsValid())
	{
		U.Actor->SetActorHiddenInGame(false);
		U.Actor->SetActorScale3D(FVector(U.BaseScale));
	}

	FVector GroundPos = CellToWorld(U.Cell.X + U.SubCellOffset.X, U.Cell.Y + U.SubCellOffset.Y);
	GroundPos.Z = FMath::Max(GroundZ(U.Cell.X, U.Cell.Y) + U.HoverCm, CursorGroundZ(U.Cell.X, U.Cell.Y));
	if (bTactical)
	{
		if (const FVector* Off = ParsedCellOffsets.Find(U.Cell))
		{
			GroundPos.X += Off->X;
			GroundPos.Y += Off->Y;
			GroundPos.Z = Off->Z + U.HoverCm;
		}
	}

	FUnitDeathFx Fx;
	bool bFromPool = false;
	while (!PooledUnitDeaths.IsEmpty())
	{
		FUnitDeathFx Cand = MoveTemp(PooledUnitDeaths.Last());
		PooledUnitDeaths.Pop(EAllowShrinking::No);
		if (Cand.StarQuad.IsValid() && Cand.GlowQuad.IsValid())
		{
			Fx = MoveTemp(Cand);
			bFromPool = true;
			break;
		}
	}
	if (!bFromPool)
	{
		++UnitDeathRuntimeSpawnCount;
		Fx = CreateUnitDeathFxActors();
	}

	Fx.Slot = Slot;
	Fx.GroundPos = GroundPos;
	Fx.Elapsed = 0.f;
	Fx.LastStarSz = 0.0;
	Fx.LastGlowSz = 0.0;
	Fx.bEmberActivated = false;
	if (Fx.StarQuad.IsValid()) Fx.StarQuad->SetActorHiddenInGame(true);
	if (Fx.GlowQuad.IsValid()) Fx.GlowQuad->SetActorHiddenInGame(true);
	if (Fx.EmberActor.IsValid())
	{
		Fx.EmberActor->SetActorLocationAndRotation(GroundPos + FVector(0.f, 0.f, 20.f), FRotator::ZeroRotator);
		Fx.EmberActor->SetActorScale3D(FVector(0.15 * FMath::Max(1.0, double(UnitScale))));
		Fx.EmberActor->SetActorHiddenInGame(true);
	}
	if (Fx.EmberComp.IsValid())
	{
		Fx.EmberComp->DeactivateImmediate();
		Fx.EmberComp->SetRenderingEnabled(false);
	}
	if (Fx.FlashLight.IsValid())
	{
		Fx.FlashLight->SetActorLocation(GroundPos + FVector(0.f, 0.f, 85.f));
		Fx.FlashLight->PointLightComponent->SetIntensity(0.f);
	}

	UnitDeaths.Add(MoveTemp(Fx));
	++TotalUnitDeathsStarted;
	UnitDeathHistorySlots.Add(Slot);
	if (UnitDeathHistorySlots.Num() > 64) UnitDeathHistorySlots.RemoveAt(0);

	float ScreenPan = 0.f;
	if (GEngine && GEngine->GameViewport && GEngine->GameViewport->Viewport && GetWorld()->GetFirstPlayerController())
	{
		FVector2D ScreenPos = FVector2D::ZeroVector;
		if (UGameplayStatics::ProjectWorldToScreen(GetWorld()->GetFirstPlayerController(), GroundPos + FVector(0.f, 0.f, 70.f), ScreenPos))
		{
			const float VW = FMath::Max(1.f, float(GEngine->GameViewport->Viewport->GetSizeXY().X));
			ScreenPan = FMath::Clamp((ScreenPos.X / VW) * 2.f - 1.f, -0.65f, 0.65f);
		}
	}
	if (UDragonGameInstance* GI = GetGameInstance<UDragonGameInstance>())
	{
		GI->GetSubsystem<UDragonSfx>()->PlayMapUnitDeath(Slot, ScreenPan);
	}
}

void AStoryDirector::UpdateUnitDeaths(float Dt)
{
	if (UnitDeaths.IsEmpty()) return;
	FVector CamLoc = Cam.IsValid() ? Cam->GetActorLocation() : FVector::ZeroVector;
	if (CamLoc.IsZero() && GetWorld() && GetWorld()->GetFirstPlayerController() && GetWorld()->GetFirstPlayerController()->PlayerCameraManager)
	{
		CamLoc = GetWorld()->GetFirstPlayerController()->PlayerCameraManager->GetCameraLocation();
	}
	auto SampleQuad = [](double F, std::initializer_list<FVector2D> Keys) -> double
	{
		auto First = Keys.begin(), Last = Keys.end() - 1;
		if (F < First->X || F > Last->X) return 0.0;
		for (auto A = First, B = First + 1; B != Keys.end(); ++A, ++B)
		{
			if (F <= B->X) return FMath::Lerp(A->Y, B->Y, (F - A->X) / FMath::Max(1e-6, B->X - A->X));
		}
		return Last->Y;
	};

	for (int32 I = UnitDeaths.Num() - 1; I >= 0; --I)
	{
		FUnitDeathFx& Fx = UnitDeaths[I];
		Fx.Elapsed += Dt;
		const double F = double(Fx.Elapsed) * 24.0;
		if (F >= 45.0)
		{
			ResetAndPoolUnitDeathFx(Fx);
			UnitDeaths.RemoveAt(I);
			++TotalUnitDeathsCompleted;
			continue;
		}

		const FVector P = Fx.GroundPos + FVector(0.0, 0.0, 68.0);
		const FRotator FaceCam = FRotationMatrix::MakeFromYZ(CamLoc - P, FVector::UpVector).Rotator();

		if (AStaticMeshActor* Star = Fx.StarQuad.Get())
		{
			const double Sz = SampleQuad(F, {{16.5, 0.001}, {20.0, 1.05}, {23.5, 0.65}, {30.0, 0.001}});
			Fx.LastStarSz = Sz;
			if (Sz <= 0.0015) Star->SetActorHiddenInGame(true);
			else
			{
				Star->SetActorHiddenInGame(false);
				Star->SetActorLocationAndRotation(P, FaceCam);
				Star->SetActorScale3D(FVector(Sz, 1.0, Sz));
			}
		}
		if (AStaticMeshActor* Glow = Fx.GlowQuad.Get())
		{
			const double Sz = SampleQuad(F, {{15.5, 0.001}, {20.0, 0.95}, {25.5, 0.42}, {32.0, 0.001}});
			Fx.LastGlowSz = Sz;
			if (Sz <= 0.0015) Glow->SetActorHiddenInGame(true);
			else
			{
				Glow->SetActorHiddenInGame(false);
				Glow->SetActorLocationAndRotation(P, FaceCam);
				Glow->SetActorScale3D(FVector(Sz, 1.0, Sz));
			}
		}
		if (UNiagaraComponent* N = Fx.EmberComp.Get())
		{
			if (F < 17.5)
			{
				N->DeactivateImmediate();
				N->SetRenderingEnabled(false);
			}
			else
			{
				if (Fx.EmberActor.IsValid()) Fx.EmberActor->SetActorHiddenInGame(false);
				N->SetRenderingEnabled(true);
				if (!Fx.bEmberActivated) { N->Activate(true); Fx.bEmberActivated = true; }
				if (auto Controller = N->GetSystemInstanceController(); Controller.IsValid() && Controller->IsValid())
				{
					Controller->SetRequestedExecutionState_Deferred(F < 44.0 ? ENiagaraExecutionState::Active : ENiagaraExecutionState::Inactive);
					if (!Controller->IsComplete())
					{
						const float Age = FMath::RoundToFloat(float((F - 17.5) / 24.0) * 10000.f) / 10000.f;
						N->SetDesiredAge(Age);
					}
				}
			}
		}
		if (APointLight* Light = Fx.FlashLight.Get())
		{
			if (F >= 15.5 && F <= 31.0)
			{
				const float K = FMath::Clamp(float((F - 15.5) / 15.5), 0.f, 1.f);
				Light->PointLightComponent->SetIntensity(10.f * FMath::Sin(PI * K));
			}
			else
			{
				Light->PointLightComponent->SetIntensity(0.f);
			}
		}
	}
}

void AStoryDirector::CleanupUnitDeaths()
{
	for (FUnitDeathFx& Fx : UnitDeaths)
	{
		if (Fx.StarQuad.IsValid()) Fx.StarQuad->Destroy();
		if (Fx.GlowQuad.IsValid()) Fx.GlowQuad->Destroy();
		if (Fx.EmberActor.IsValid()) Fx.EmberActor->Destroy();
		if (Fx.FlashLight.IsValid()) Fx.FlashLight->Destroy();
	}
	UnitDeaths.Empty();
	for (FUnitDeathFx& Fx : PooledUnitDeaths)
	{
		if (Fx.StarQuad.IsValid()) Fx.StarQuad->Destroy();
		if (Fx.GlowQuad.IsValid()) Fx.GlowQuad->Destroy();
		if (Fx.EmberActor.IsValid()) Fx.EmberActor->Destroy();
		if (Fx.FlashLight.IsValid()) Fx.FlashLight->Destroy();
	}
	PooledUnitDeaths.Empty();
	if (UDragonGameInstance* GI = GetGameInstance<UDragonGameInstance>())
	{
		if (UDragonSfx* Sfx = GI->GetSubsystem<UDragonSfx>()) Sfx->StopMapUnitDeaths();
	}
}

bool AStoryDirector::HasBlockingUnitDeath() const
{
	for (const FStoryUnit& U : Units)
	{
		if (U.SpinT >= 0.f && U.Actor.IsValid()) return true;
	}
	for (const FUnitDeathFx& Fx : UnitDeaths)
	{
		if (Fx.Elapsed * 24.f < 30.f) return true;
	}
	return false;
}

TSharedRef<FJsonObject> AStoryDirector::UnitDeathDiagnostics() const
{
	auto O = MakeShared<FJsonObject>();
	O->SetNumberField(TEXT("active_count"), UnitDeaths.Num());
	O->SetBoolField(TEXT("blocking"), HasBlockingUnitDeath());
	O->SetBoolField(TEXT("assets_ready"), bUnitDeathAssetsReady);
	O->SetNumberField(TEXT("total_started"), TotalUnitDeathsStarted);
	O->SetNumberField(TEXT("total_completed"), TotalUnitDeathsCompleted);
	TArray<TSharedPtr<FJsonValue>> ActiveRows, HistoryRows;
	for (const FUnitDeathFx& Fx : UnitDeaths)
	{
		auto R = MakeShared<FJsonObject>();
		R->SetNumberField(TEXT("slot"), Fx.Slot);
		R->SetNumberField(TEXT("frame"), double(Fx.Elapsed) * 24.0);
		R->SetBoolField(TEXT("star_visible"), Fx.StarQuad.IsValid() && !Fx.StarQuad->IsHidden());
		R->SetBoolField(TEXT("glow_visible"), Fx.GlowQuad.IsValid() && !Fx.GlowQuad->IsHidden());
		R->SetNumberField(TEXT("star_sz"), Fx.LastStarSz);
		R->SetNumberField(TEXT("glow_sz"), Fx.LastGlowSz);
		R->SetBoolField(TEXT("ember_active"), Fx.bEmberActivated && Fx.EmberComp.IsValid() && Fx.EmberComp->GetRenderingEnabled());
		R->SetNumberField(TEXT("light_cd"), Fx.FlashLight.IsValid() ? Fx.FlashLight->PointLightComponent->Intensity : 0.f);
		ActiveRows.Add(MakeShared<FJsonValueObject>(R));
	}
	for (int32 S : UnitDeathHistorySlots) HistoryRows.Add(MakeShared<FJsonValueNumber>(S));
	O->SetArrayField(TEXT("active"), ActiveRows);
	O->SetArrayField(TEXT("history_slots"), HistoryRows);
	return O;
}

void AStoryDirector::RefreshTacticalState()
{
	if (auto* GI = GetGameInstance<UDragonGameInstance>())
	{
		TacticalState = GI->GetDiagnosticsJsonObject();
		TacticalClock = 100.f;
		UpdateTacticalChests();
	}
}

void AStoryDirector::BindTacticalChests()
{
	if (GetWorld() && TacticalState && (TacticalChests.Num() > 0 || Ch25DragonSwordMeshes.Num() > 0))
	{
		bool bSameWorldValid = true;
		for (const FTacticalChestBinding& B : TacticalChests)
		{
			if (!B.Component.IsValid() || B.Component->GetWorld() != GetWorld() || !IsValid(B.ClosedMesh) || !IsValid(B.OpenMesh))
			{
				bSameWorldValid = false;
				break;
			}
		}
		if (bSameWorldValid && MapId == 24)
		{
			if (Ch25DragonSwordMeshes.Num() == 0) bSameWorldValid = false;
			for (const auto& M : Ch25DragonSwordMeshes)
			{
				if (!M.IsValid() || M->GetWorld() != GetWorld()) { bSameWorldValid = false; break; }
			}
		}
		if (bSameWorldValid)
		{
			return;
		}
	}
	for (FTacticalChestBinding& B : TacticalChests)
	{
		if (!B.SpawnedProxy.IsValid() && B.Component.IsValid() && IsValid(B.ClosedMesh))
		{
			B.Component->SetStaticMesh(B.ClosedMesh.Get());
			if (B.SavedMat0) B.Component->SetMaterial(0, B.SavedMat0);
			B.Component->MarkRenderStateDirty();
		}
		if (B.SpawnedProxy.IsValid()) B.SpawnedProxy->Destroy();
	}
	TacticalChests.Reset();
	for (const auto& M : Ch25DragonSwordMeshes)
	{
		if (UStaticMeshComponent* SMC = M.Get())
		{
			SMC->SetVisibility(true, true);
			SMC->SetHiddenInGame(false, true);
		}
	}
	for (const auto& L : Ch25DragonSwordLights)
	{
		if (UPointLightComponent* PLC = L.Light.Get())
		{
			PLC->SetIntensity(L.InitialIntensity);
			PLC->SetVisibility(true, true);
		}
	}
	Ch25DragonSwordMeshes.Reset();
	Ch25DragonSwordLights.Reset();
	bCh25DragonSwordHidden = false;
	if (!GetWorld() || !TacticalState) return;

	const TArray<TSharedPtr<FJsonValue>>* Treasures = nullptr;
	if (!TacticalState->TryGetArrayField(TEXT("map_treasures"), Treasures) || !Treasures) return;

	struct FCandidate
	{
		UStaticMeshComponent* Component = nullptr;
		UInstancedStaticMeshComponent* SourceISMC = nullptr;
		int32 InstanceIndex = -1;
		FTransform InstanceWorldXf;
		UStaticMesh* ClosedMesh = nullptr;
		UStaticMesh* OpenMesh = nullptr;
		UMaterialInterface* Mat0 = nullptr;
		FVector WorldLoc = FVector::ZeroVector;
		FString Variant;
	};
	TArray<FCandidate> Candidates;

	auto ClassifyVariant = [](const FString& MeshName, FString& OutVariant, FString& OutOpenPath) -> bool
	{
		if (MeshName.EndsWith(TEXT("_Open"))) return false;
		if (MeshName.Contains(TEXT("Chest_BlueLeather")))
		{
			OutVariant = TEXT("BlueLeather");
			OutOpenPath = TEXT("/Game/Shared/Chests/SM_Chest_BlueLeather_LP_Open.SM_Chest_BlueLeather_LP_Open");
			return true;
		}
		if (MeshName.Contains(TEXT("Chest_RedLeather")))
		{
			OutVariant = TEXT("RedLeather");
			OutOpenPath = TEXT("/Game/Shared/Chests/SM_Chest_RedLeather_LP_Open.SM_Chest_RedLeather_LP_Open");
			return true;
		}
		if (MeshName.Contains(TEXT("Chest_Oak")))
		{
			OutVariant = TEXT("Oak");
			OutOpenPath = TEXT("/Game/Shared/Chests/SM_Chest_Oak_LP_Open.SM_Chest_Oak_LP_Open");
			return true;
		}
		return false;
	};

	for (TActorIterator<AActor> It(GetWorld()); It; ++It)
	{
		if (*It == this || It->IsHidden()) continue;
		TInlineComponentArray<UStaticMeshComponent*> Comps(*It);
		for (UStaticMeshComponent* SMC : Comps)
		{
			if (!SMC || !SMC->IsVisible()) continue;
			UStaticMesh* Mesh = SMC->GetStaticMesh();
			if (!Mesh) continue;
			const FString MeshName = Mesh->GetName();
			if (MapId == 24 && (MeshName.Equals(TEXT("SM_Map25_Sword")) || MeshName.Equals(TEXT("SM_Map25_SwordFire"))))
			{
				Ch25DragonSwordMeshes.AddUnique(SMC);
				continue;
			}
			FString Variant, OpenPath;
			if (!ClassifyVariant(MeshName, Variant, OpenPath)) continue;
			UStaticMesh* OpenMesh = DragonResolveOrLoad<UStaticMesh>(GetGameInstance(), OpenPath);
			if (!OpenMesh) continue;
			Keep.AddUnique(Mesh);
			Keep.AddUnique(OpenMesh);
			UMaterialInterface* Mat0 = SMC->GetMaterial(0);
			if (Mat0) Keep.AddUnique(Mat0);

			if (UInstancedStaticMeshComponent* ISMC = Cast<UInstancedStaticMeshComponent>(SMC))
			{
				const int32 NumInst = ISMC->GetInstanceCount();
				for (int32 Idx = 0; Idx < NumInst; ++Idx)
				{
					FTransform InstXf;
					if (!ISMC->GetInstanceTransform(Idx, InstXf, true)) continue;
					if (InstXf.GetScale3D().IsNearlyZero()) continue;
					Candidates.Add({nullptr, ISMC, Idx, InstXf, Mesh, OpenMesh, Mat0, InstXf.GetLocation(), Variant});
				}
			}
			else
			{
				Candidates.Add({SMC, nullptr, -1, FTransform::Identity, Mesh, OpenMesh, Mat0, SMC->GetComponentLocation(), Variant});
			}
		}
	}

	const float MaxDist = FMath::Max(250.f, float(AxisGX.Size()) * 2.5f);
	TSet<int32> UsedTreasureIndices;
	for (const FCandidate& Cand : Candidates)
	{
		int32 BestIdx = -1;
		float BestDist = MaxDist;
		for (int32 Pass = 0; Pass < 2 && BestIdx < 0; ++Pass)
		{
			for (int32 TIdx = 0; TIdx < Treasures->Num(); ++TIdx)
			{
				if (UsedTreasureIndices.Contains(TIdx)) continue;
				const TSharedPtr<FJsonObject> TObj = (*Treasures)[TIdx]->AsObject();
				if (!TObj) continue;
				if (Pass == 0 && TObj->GetBoolField(TEXT("hidden"))) continue;
				const int32 TX = TObj->GetIntegerField(TEXT("x"));
				const int32 TY = TObj->GetIntegerField(TEXT("y"));
				const float Dist = FVector2D::Distance(FVector2D(Cand.WorldLoc), FVector2D(CellToWorld(TX, TY)));
				if (Dist <= BestDist)
				{
					BestDist = Dist;
					BestIdx = TIdx;
				}
			}
		}
		if (BestIdx >= 0)
		{
			UStaticMeshComponent* BoundSMC = Cand.Component;
			AActor* BoundProxy = nullptr;
			if (Cand.SourceISMC && Cand.InstanceIndex >= 0)
			{
				FActorSpawnParameters SP;
				SP.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
				AStaticMeshActor* Proxy = GetWorld()->SpawnActor<AStaticMeshActor>(Cand.InstanceWorldXf.GetLocation(), Cand.InstanceWorldXf.Rotator(), SP);
				if (!Proxy) continue;
				Proxy->SetActorScale3D(Cand.InstanceWorldXf.GetScale3D());
				BoundSMC = Proxy->GetStaticMeshComponent();
				BoundSMC->SetMobility(EComponentMobility::Movable);
				BoundSMC->SetStaticMesh(Cand.ClosedMesh);
				if (Cand.Mat0) BoundSMC->SetMaterial(0, Cand.Mat0);
				BoundSMC->SetCastShadow(Cand.SourceISMC->CastShadow);
				BoundSMC->LightingChannels = Cand.SourceISMC->LightingChannels;
				Cand.SourceISMC->UpdateInstanceTransform(Cand.InstanceIndex, FTransform(FRotator::ZeroRotator, FVector(0.f, 0.f, -1000000.f), FVector::ZeroVector), true, true, true);
				BoundProxy = Proxy;
			}
			if (!BoundSMC) continue;
			UsedTreasureIndices.Add(BestIdx);
			const TSharedPtr<FJsonObject> TObj = (*Treasures)[BestIdx]->AsObject();
			FTacticalChestBinding B;
			B.Component = BoundSMC;
			B.SpawnedProxy = BoundProxy;
			B.ClosedMesh = Cand.ClosedMesh;
			B.OpenMesh = Cand.OpenMesh;
			B.SavedMat0 = Cand.Mat0;
			B.Cell = FIntPoint(TObj->GetIntegerField(TEXT("x")), TObj->GetIntegerField(TEXT("y")));
			B.Plane = TObj->GetIntegerField(TEXT("plane"));
			B.Variant = Cand.Variant;
			B.bOpened = false;
			TacticalChests.Add(MoveTemp(B));
		}
	}
	if (MapId == 24)
	{
		const FVector2D SwordCell2D(CellToWorld(10, 0));
		for (TActorIterator<APointLight> It(GetWorld()); It; ++It)
		{
			if (!It->PointLightComponent || It->IsHidden()) continue;
			const FVector2D Light2D(It->GetActorLocation());
			if (It->GetName().Contains(TEXT("LampSword")) || FVector2D::Distance(Light2D, SwordCell2D) <= 65.f)
			{
				Ch25DragonSwordLights.Add({It->PointLightComponent, It->PointLightComponent->Intensity});
			}
		}
	}
}

void AStoryDirector::UpdateTacticalChests()
{
	if (!TacticalState || (TacticalChests.Num() == 0 && Ch25DragonSwordMeshes.Num() == 0 && Ch25DragonSwordLights.Num() == 0)) return;
	const TArray<TSharedPtr<FJsonValue>>* Treasures = nullptr;
	if (!TacticalState->TryGetArrayField(TEXT("map_treasures"), Treasures) || !Treasures) return;

	for (FTacticalChestBinding& B : TacticalChests)
	{
		UStaticMeshComponent* SMC = B.Component.Get();
		if (!SMC) continue;
		bool bFound = false;
		bool bWantOpen = B.bOpened;
		for (const auto& V : *Treasures)
		{
			const auto TObj = V->AsObject();
			if (!TObj) continue;
			const int32 Plane = TObj->GetIntegerField(TEXT("plane"));
			const int32 TX = TObj->GetIntegerField(TEXT("x"));
			const int32 TY = TObj->GetIntegerField(TEXT("y"));
			if ((B.Plane >= 0 && Plane == B.Plane && TX == B.Cell.X && TY == B.Cell.Y) ||
				(B.Plane < 0 && TX == B.Cell.X && TY == B.Cell.Y))
			{
				bWantOpen = TObj->GetBoolField(TEXT("opened"));
				bFound = true;
				break;
			}
		}
		if (!bFound)
		{
			for (const auto& V : *Treasures)
			{
				const auto TObj = V->AsObject();
				if (TObj && B.Plane >= 0 && TObj->GetIntegerField(TEXT("plane")) == B.Plane)
				{
					bWantOpen = TObj->GetBoolField(TEXT("opened"));
					break;
				}
			}
		}
		UStaticMesh* Desired = bWantOpen ? B.OpenMesh.Get() : B.ClosedMesh.Get();
		if (Desired && (B.bOpened != bWantOpen || SMC->GetStaticMesh() != Desired))
		{
			if (SMC->Mobility != EComponentMobility::Movable)
			{
				SMC->SetMobility(EComponentMobility::Movable);
			}
			SMC->SetStaticMesh(Desired);
			if (B.SavedMat0)
			{
				SMC->SetMaterial(0, B.SavedMat0);
			}
			SMC->MarkRenderStateDirty();
			B.bOpened = bWantOpen;
		}
	}

	if (MapId == 24 && (Ch25DragonSwordMeshes.Num() > 0 || Ch25DragonSwordLights.Num() > 0))
	{
		bool bWantHideSword = false;
		for (const auto& V : *Treasures)
		{
			const auto TObj = V->AsObject();
			if (!TObj) continue;
			if (TObj->GetIntegerField(TEXT("x")) == 10 && TObj->GetIntegerField(TEXT("y")) == 0 && TObj->GetIntegerField(TEXT("plane")) == 0)
			{
				bWantHideSword = TObj->GetBoolField(TEXT("consumed")) || TObj->GetBoolField(TEXT("opened"));
				break;
			}
		}
		if (bCh25DragonSwordHidden != bWantHideSword)
		{
			for (const auto& M : Ch25DragonSwordMeshes)
			{
				if (UStaticMeshComponent* SMC = M.Get())
				{
					if (SMC->Mobility != EComponentMobility::Movable) SMC->SetMobility(EComponentMobility::Movable);
					SMC->SetVisibility(!bWantHideSword, true);
					SMC->SetHiddenInGame(bWantHideSword, true);
					SMC->MarkRenderStateDirty();
				}
			}
			for (const auto& L : Ch25DragonSwordLights)
			{
				if (UPointLightComponent* PLC = L.Light.Get())
				{
					if (PLC->Mobility != EComponentMobility::Movable) PLC->SetMobility(EComponentMobility::Movable);
					PLC->SetIntensity(bWantHideSword ? 0.f : L.InitialIntensity);
					PLC->SetVisibility(!bWantHideSword, true);
					PLC->MarkRenderStateDirty();
				}
			}
			bCh25DragonSwordHidden = bWantHideSword;
		}
	}
}

TSharedRef<FJsonObject> AStoryDirector::TacticalChestsDiagnostics() const
{
	auto Out = MakeShared<FJsonObject>();
	Out->SetNumberField(TEXT("count"), TacticalChests.Num());
	Out->SetNumberField(TEXT("ch25_sword_bound_meshes"), Ch25DragonSwordMeshes.Num());
	Out->SetNumberField(TEXT("ch25_sword_bound_lights"), Ch25DragonSwordLights.Num());
	Out->SetBoolField(TEXT("ch25_sword_hidden"), bCh25DragonSwordHidden);
	TArray<TSharedPtr<FJsonValue>> Rows;
	for (const FTacticalChestBinding& B : TacticalChests)
	{
		auto R = MakeShared<FJsonObject>();
		auto C = MakeShared<FJsonObject>();
		C->SetNumberField(TEXT("x"), B.Cell.X);
		C->SetNumberField(TEXT("y"), B.Cell.Y);
		R->SetObjectField(TEXT("cell"), C);
		R->SetNumberField(TEXT("plane"), B.Plane);
		R->SetStringField(TEXT("variant"), B.Variant);
		R->SetBoolField(TEXT("opened"), B.bOpened);
		const UStaticMeshComponent* SMC = B.Component.Get();
		R->SetStringField(TEXT("current_mesh"), SMC ? GetPathNameSafe(SMC->GetStaticMesh()) : FString());
		R->SetStringField(TEXT("material_0"), SMC ? GetPathNameSafe(SMC->GetMaterial(0)) : FString());
		Rows.Add(MakeShared<FJsonValueObject>(R));
	}
	Out->SetArrayField(TEXT("chests"), Rows);
	return Out;
}
