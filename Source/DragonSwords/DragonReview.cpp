#include "DragonGameInstance.h"
#include "DragonBattleStageManager.h"
#include "TownGameMode.h"
#include "DragonResidencySubsystem.h"
#include "DragonRenderReadiness.h"
#include "HAL/FileManager.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Serialization/JsonSerializer.h"
#include "UnrealClient.h"
#include "Engine/World.h"
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "Widgets/SViewport.h"
#include "Widgets/SWindow.h"
#include "GameFramework/PlayerController.h"
#include "CineCameraActor.h"
#include "CineCameraComponent.h"
#include "StoryDirector.h"
#include "EngineUtils.h"
#include "ProceduralMeshComponent.h"
#include "Framework/Application/SlateApplication.h"
#include "TitleGameMode.h"
#include "DragonSettings.h"
#include "DragonMetalFX.h"
#include "DragonMusic.h"
#include "DragonSfx.h"
#include "BattleDirector.h"
#include "DragonMapSpellVfx.h"
#include "DragonUnitStatusVfx.h"
#include "AudioMixerBlueprintLibrary.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "SceneViewExtension.h"
#include "SceneView.h"
#include "Engine/PostProcessVolume.h"
#include "Components/DirectionalLightComponent.h"
#include "Components/SkyLightComponent.h"
#include "Components/LightComponentBase.h"
#include "Components/ReflectionCaptureComponent.h"

#if !UE_BUILD_SHIPPING
namespace
{
// Read the final blended view, rather than mistaking a camera component value
// for the value consumed by Lumen. Only explicit component QA creates this.
class FDragonReviewView final : public FWorldSceneViewExtension
{
public:
    FDragonReviewView(const FAutoRegister& Register,UWorld* World):FWorldSceneViewExtension(Register,World){}
    TSharedPtr<FJsonObject> Last;
    virtual void SetupView(FSceneViewFamily& Family,FSceneView& View) override
    {
        auto O=MakeShared<FJsonObject>();const auto& PP=View.FinalPostProcessSettings;
        O->SetNumberField(TEXT("frame"),double(GFrameCounter));
        O->SetStringField(TEXT("world"),GetPathNameSafe(GetWorld()));
        O->SetBoolField(TEXT("gi_screen_traces_enabled"),PP.LumenFinalGatherScreenTraces);
        O->SetBoolField(TEXT("gi_screen_traces_show_flag"),Family.EngineShowFlags.LumenScreenTraces);
        O->SetBoolField(TEXT("camera_cut"),View.bCameraCut);
        O->SetNumberField(TEXT("dynamic_gi_method"),int32(PP.DynamicGlobalIlluminationMethod));
        O->SetNumberField(TEXT("bloom_intensity"),PP.BloomIntensity);
        O->SetNumberField(TEXT("auto_exposure_bias"),PP.AutoExposureBias);
        O->SetNumberField(TEXT("tone_curve_amount"),PP.ToneCurveAmount);
        O->SetNumberField(TEXT("white_temp"),PP.WhiteTemp);
        O->SetNumberField(TEXT("auto_exposure_min"),PP.AutoExposureMinBrightness);
        O->SetNumberField(TEXT("auto_exposure_max"),PP.AutoExposureMaxBrightness);
        if(UWorld* W=GetWorld())
        {
            int32 DirCount=0,SkyCount=0,LocalCount=0,PpvCount=0,ReflCount=0;
            double DirSum=0.,SkySum=0.,LocalSum=0.;
            TArray<TSharedPtr<FJsonValue>> PpvNames;
            for(TActorIterator<AActor> It(W);It;++It)
            {
                if(auto* Ppv=Cast<APostProcessVolume>(*It); Ppv && Ppv->bEnabled)
                {
                    ++PpvCount;
                    PpvNames.Add(MakeShared<FJsonValueString>(FString::Printf(TEXT("%s(p=%.0f,b=%.2f)"),*Ppv->GetName(),Ppv->Priority,Ppv->Settings.AutoExposureBias)));
                }
                TInlineComponentArray<UActorComponent*> Comps(*It);
                for(UActorComponent* C:Comps)
                {
                    if(auto* L=Cast<ULightComponentBase>(C); L && L->IsVisible() && L->bAffectsWorld)
                    {
                        if(L->IsA<UDirectionalLightComponent>()){++DirCount;DirSum+=L->Intensity;}
                        else if(L->IsA<USkyLightComponent>()){++SkyCount;SkySum+=L->Intensity;}
                        else {++LocalCount;LocalSum+=L->Intensity;}
                    }
                    else if(auto* RC=Cast<UReflectionCaptureComponent>(C); RC && RC->IsVisible())
                    {
                        ++ReflCount;
                    }
                }
            }
            O->SetNumberField(TEXT("dir_light_count"),DirCount);O->SetNumberField(TEXT("dir_light_sum"),DirSum);
            O->SetNumberField(TEXT("sky_light_count"),SkyCount);O->SetNumberField(TEXT("sky_light_sum"),SkySum);
            O->SetNumberField(TEXT("local_light_count"),LocalCount);O->SetNumberField(TEXT("local_light_sum"),LocalSum);
            O->SetNumberField(TEXT("enabled_ppv_count"),PpvCount);O->SetArrayField(TEXT("enabled_ppv"),PpvNames);
            O->SetNumberField(TEXT("visible_refl_count"),ReflCount);
        }
        Last=O;
    }
};
TSharedPtr<FDragonReviewView,ESPMode::ThreadSafe> ReviewView;
TWeakObjectPtr<UWorld> ReviewViewWorld;
}
#endif

// Explicit development QA transport, inactive unless launched with -DragonReview.
// Inputs still pass through the same rule/input owners as the player's controls.
void UDragonGameInstance::ReviewTick(float Dt)
{
#if !UE_BUILD_SHIPPING
    if(ReviewDir.IsEmpty())return;
    if(FParse::Param(FCommandLine::Get(),TEXT("DragonComponentAudit"))&&ReviewViewWorld!=GetWorld())
    {
        ReviewViewWorld=GetWorld();ReviewView=FSceneViewExtensions::NewExtension<FDragonReviewView>(GetWorld());
    }
    float Interval=.25f;
    if(FParse::Param(FCommandLine::Get(),TEXT("DragonComponentAudit")))FParse::Value(FCommandLine::Get(),TEXT("DragonReviewInterval="),Interval);
    if(!bReviewRecordVideo){ReviewClock+=Dt;if(ReviewClock<FMath::Clamp(Interval,1.f/60,.25f))return;ReviewClock=0;}
    else if(GFrameCounter==ReviewRecordLastFrame)return;
    else ReviewRecordLastFrame=GFrameCounter;
    IFileManager::Get().MakeDirectory(*ReviewDir,true);
    auto Save=[&](const FString& Name,const FString& Text)
    {
        const FString P=ReviewDir/Name;
        if(FFileHelper::SaveStringToFile(Text,*(P+TEXT(".tmp")),FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM))
            IFileManager::Get().Move(*P,*(P+TEXT(".tmp")),true);
    };
    FString Text;TSharedPtr<FJsonObject> Request;
    if(FFileHelper::LoadFileToString(Text,*(ReviewDir/TEXT("request.json"))) && FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text),Request) && Request)
    {
        double Id=-1;Request->TryGetNumberField(TEXT("id"),Id);
        if(Id>ReviewRequestId)
        {
            ReviewRequestId=Id;auto Reply=MakeShared<FJsonObject>();Reply->SetNumberField(TEXT("id"),Id);
            FString Key;
            if(Request->TryGetStringField(TEXT("start"),Key))Reply->SetStringField(TEXT("start_error"),BeginCampaign(Key));
            if(Request->TryGetStringField(TEXT("key"),Key))
            {
                HandleKey(FKey(*Key));
                if((bEndingActive||bOpening)&&(Key==TEXT("Enter")||Key==TEXT("SpaceBar"))&&GetWorld())
                {TActorIterator<AStoryDirector> DirIt(GetWorld());if(DirIt)DirIt->Advance();}
            }
            if(Request->TryGetStringField(TEXT("ui_key"),Key))Reply->SetBoolField(TEXT("ui_handled"),FSlateApplication::Get().ProcessKeyDownEvent(FKeyEvent(FKey(*Key),FModifierKeysState(),0,false,0,0)));
            const TSharedPtr<FJsonObject>* Pointer=nullptr;
            if(FParse::Param(FCommandLine::Get(),TEXT("DragonComponentAudit"))&&Request->TryGetObjectField(TEXT("ui_pointer"),Pointer))
            {
                // Real Slate event path in an isolated review viewport. Never
                // move the operating-system pointer or invoke a rules command.
                const auto Widget=GEngine->GameViewport->GetGameViewportWidget();const auto Window=GEngine->GameViewport->GetWindow();
                if(Widget&&Window)
                {
                    const auto& G=Widget->GetCachedGeometry();
                    const FVector2D P=G.LocalToAbsolute(FVector2D((*Pointer)->GetNumberField(TEXT("x")),(*Pointer)->GetNumberField(TEXT("y")))*(G.GetLocalSize().Y/1080.f));
                    auto& App=FSlateApplication::Get();const TSet<FKey> Empty;
                    App.ProcessMouseMoveEvent(FPointerEvent(0,P,P,Empty,EKeys::Invalid,0,FModifierKeysState()),true);
                    bool Click=false,RightClick=false;
                    (*Pointer)->TryGetBoolField(TEXT("click"),Click);
                    (*Pointer)->TryGetBoolField(TEXT("right_click"),RightClick);
                    if(Click||RightClick)
                    {
                        const FKey Btn=RightClick?EKeys::RightMouseButton:EKeys::LeftMouseButton;
                        const TSet<FKey> Down={Btn};
                        Reply->SetBoolField(TEXT("ui_pointer_handled"),App.ProcessMouseButtonDownEvent(Window->GetNativeWindow(),FPointerEvent(0,P,P,Down,Btn,0,FModifierKeysState())));
                        App.ProcessMouseButtonUpEvent(FPointerEvent(0,P,P,Empty,Btn,0,FModifierKeysState()));
                    }
                }
            }
            int32 TitleChoice=-1;
            if(Request->TryGetNumberField(TEXT("title"),TitleChoice))if(auto* Title=GetWorld()->GetAuthGameMode<ATitleGameMode>())Title->ActivateSelection(TitleChoice);
            const TSharedPtr<FJsonObject>* Cell=nullptr;
            if(Request->TryGetObjectField(TEXT("cell"),Cell))HandleGridCell((*Cell)->GetIntegerField(TEXT("x")),(*Cell)->GetIntegerField(TEXT("y")),true);
            const TSharedPtr<FJsonObject>* Command=nullptr;
            if(Request->TryGetObjectField(TEXT("command"),Command))
            {FString C;FJsonSerializer::Serialize((*Command).ToSharedRef(),TJsonWriterFactory<>::Create(&C));Reply->SetStringField(TEXT("result"),SubmitCommandJson(C));}
            int32 Slot;
            if(Request->TryGetNumberField(TEXT("load"),Slot))
            {
                bool bFieldPool=false;Request->TryGetBoolField(TEXT("field_pool"),bFieldPool);
                const FString Result=LoadCampaign(Slot,bFieldPool);Reply->SetStringField(TEXT("result"),Result);
                TSharedPtr<FJsonObject> R;FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Result),R);
                if(R && R->GetBoolField(TEXT("ok")))EnterTacticalMap();
            }
            bool bEnterTactical=false;
            if(FParse::Param(FCommandLine::Get(),TEXT("DragonComponentAudit"))&&Request->TryGetBoolField(TEXT("enter_tactical"),bEnterTactical)&&bEnterTactical)
            {
                SpellReceipt.Reset();SpellCaster.Reset();bMapCastPlaying=false;bTurnPoisonPlaying=false;PoisonTargets.Reset();bMapTeleportPlaying=false;TeleportTarget={};
                EnterTacticalMap();Reply->SetBoolField(TEXT("enter_tactical_ok"),true);
            }
            bool bDirectorAdvance=false;
            if(FParse::Param(FCommandLine::Get(),TEXT("DragonComponentAudit"))&&Request->TryGetBoolField(TEXT("director_advance"),bDirectorAdvance)&&bDirectorAdvance)
            {
                bool bAdv=false;
                if(GetWorld()){TActorIterator<AStoryDirector> DirIt(GetWorld());if(DirIt){DirIt->Advance();bAdv=true;}}
                Reply->SetBoolField(TEXT("director_advance_ok"),bAdv);
            }
            bool bDirectorFast=false;
            if(FParse::Param(FCommandLine::Get(),TEXT("DragonComponentAudit"))&&Request->HasField(TEXT("director_fast")))
            {
                Request->TryGetBoolField(TEXT("director_fast"),bDirectorFast);
                bool bSet=false;
                if(GetWorld()){TActorIterator<AStoryDirector> DirIt(GetWorld());if(DirIt){DirIt->SetFast(bDirectorFast);bSet=true;}}
                Reply->SetBoolField(TEXT("director_fast_ok"),bSet);
            }
            if(Request->TryGetStringField(TEXT("capture"),Key))
            {
                bool bShowUi=true;Request->TryGetBoolField(TEXT("capture_ui"),bShowUi);
                FScreenshotRequest::RequestScreenshot(ReviewDir/(FPaths::GetBaseFilename(Key)+TEXT(".png")),bShowUi,false);
            }
            const TArray<TSharedPtr<FJsonValue>>* CapturePlan=nullptr;
            if(FParse::Param(FCommandLine::Get(),TEXT("DragonComponentAudit"))&&Request->TryGetArrayField(TEXT("capture_plan"),CapturePlan))
            {
                bool Valid=CapturePlan->Num()>0&&CapturePlan->Num()<=32;TSet<FString> Names;
                for(const auto& Value:*CapturePlan)
                {
                    const auto Row=Value->AsObject();FString Name,Domain;double Frame=-1;
                    if(!Row||!Row->TryGetStringField(TEXT("name"),Name)||Name.IsEmpty()||FPaths::GetBaseFilename(Name)!=Name||
                       !Row->TryGetStringField(TEXT("domain"),Domain)||(Domain!=TEXT("battle")&&Domain!=TEXT("battle_attack")&&Domain!=TEXT("map")&&Domain!=TEXT("unit_death")&&Domain!=TEXT("phase_banner"))||
                       !Row->TryGetNumberField(TEXT("frame"),Frame)||!FMath::IsFinite(Frame)||Frame<0||Names.Contains(Name))
                    {Valid=false;break;}
                    Names.Add(Name);
                }
                if(Valid)
                {
                    double NextBattleSerial=1;
                    TSharedPtr<FJsonObject> CurDiag;
                    if(FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(GetDiagnosticsJson()),CurDiag)&&CurDiag)
                    {
                        const TSharedPtr<FJsonObject>* BP=nullptr;
                        if(CurDiag->TryGetObjectField(TEXT("battle_presentation"),BP))
                        {
                            const double CurPhys=(*BP)->GetNumberField(TEXT("physical_serial"));
                            if(CurPhys>=0)NextBattleSerial=CurPhys+1;
                        }
                    }
                    if(GetWorld()){TActorIterator<ABattleDirector> BattleIt(GetWorld());if(BattleIt){const double BS=BattleIt->Diagnostics()->GetNumberField(TEXT("serial"));if(BS>=0)NextBattleSerial=BS+1;}}
                    const double NextPhaseSerial=double(PhaseBannerUi.ActiveOrNextSerial());
                    ReviewCapturePlan=*CapturePlan;
                    for(const auto& Value:ReviewCapturePlan)
                    {
                        const auto RowObj=Value->AsObject();
                        const FString Domain=RowObj->GetStringField(TEXT("domain"));
                        double StrikeOffset=0;RowObj->TryGetNumberField(TEXT("strike_offset"),StrikeOffset);
                        RowObj->SetNumberField(TEXT("cast_serial"),Domain==TEXT("battle_attack")?(NextBattleSerial+StrikeOffset):double(CastSerial+1));
                        if(Domain==TEXT("phase_banner"))
                        {
                            double SerialOffset=0;RowObj->TryGetNumberField(TEXT("serial_offset"),SerialOffset);
                            RowObj->SetNumberField(TEXT("min_phase_serial"),NextPhaseSerial+SerialOffset);
                        }
                        RowObj->SetBoolField(TEXT("captured"),false);
                    }
                    Reply->SetNumberField(TEXT("capture_cast_serial"),double(CastSerial+1));
                    Reply->SetNumberField(TEXT("capture_battle_serial"),NextBattleSerial);
                    Reply->SetNumberField(TEXT("capture_phase_serial"),NextPhaseSerial);
                }
                Reply->SetBoolField(TEXT("capture_plan_accepted"),Valid);
            }
            bool DumpGPU=false;
            if(FParse::Param(FCommandLine::Get(),TEXT("DragonComponentAudit"))&&Request->TryGetBoolField(TEXT("dump_gpu"),DumpGPU)&&DumpGPU)
            {
                // Explicit local rendering diagnostics. Never upload or open
                // a desktop window from the unattended component review.
                GEngine->Exec(GetWorld(),TEXT("r.DumpGPU.Upload 0"));
                GEngine->Exec(GetWorld(),TEXT("r.DumpGPU.Explore 0"));
                Reply->SetBoolField(TEXT("gpu_dump_requested"),GEngine->Exec(GetWorld(),TEXT("DumpGPU")));
            }
            bool AudioStart=false;
            if(Request->TryGetBoolField(TEXT("audio_capture"),AudioStart))Reply->SetBoolField(TEXT("audio_capture_ok"),GetSubsystem<UDragonSfx>()->Capture(AudioStart,ReviewDir));
            const TSharedPtr<FJsonObject>* RecordVideo=nullptr;
            if(FParse::Param(FCommandLine::Get(),TEXT("DragonComponentAudit"))&&Request->TryGetObjectField(TEXT("record_video"),RecordVideo))
            {
                bool bActive=false;(*RecordVideo)->TryGetBoolField(TEXT("active"),bActive);
                if(bActive)
                {
                    bReviewRecordVideo=true;bReviewRecordStarted=false;ReviewRecordIndex=0;ReviewRecordLastFrame=0;
                    ReviewRecordPrefix=TEXT("clip");(*RecordVideo)->TryGetStringField(TEXT("prefix"),ReviewRecordPrefix);
                    ReviewRecordDomain=TEXT("battle_attack");(*RecordVideo)->TryGetStringField(TEXT("domain"),ReviewRecordDomain);
                    ReviewRecordMaxFrames=300;(*RecordVideo)->TryGetNumberField(TEXT("max_frames"),ReviewRecordMaxFrames);
                    ReviewRecordActingSide=-1;(*RecordVideo)->TryGetNumberField(TEXT("acting_side"),ReviewRecordActingSide);
                    bReviewRecordSkipPng=false;(*RecordVideo)->TryGetBoolField(TEXT("skip_png"),bReviewRecordSkipPng);
                    bReviewRecordAutoAudio=false;(*RecordVideo)->TryGetBoolField(TEXT("auto_audio"),bReviewRecordAutoAudio);
                    ReviewRecordTargetSerial=-1;
                    IFileManager::Get().MakeDirectory(*(ReviewDir/TEXT("frames")),true);
                    IFileManager::Get().Delete(*(ReviewDir/(ReviewRecordPrefix+TEXT("_meta.jsonl"))),false,true,true);
                }
                else
                {
                    if(bReviewRecordAutoAudio&&bReviewRecordStarted)GetSubsystem<UDragonSfx>()->Capture(false,ReviewDir);
                    bReviewRecordVideo=false;bReviewRecordStarted=false;
                }
                Reply->SetBoolField(TEXT("record_video_active"),bReviewRecordVideo);
            }
            if(Request->TryGetBoolField(TEXT("ui_audio_capture"),AudioStart))
            {
                // UI voices use SC_UI and the normal master output, separately
                // from the battle-only submix used by the existing SFX probe.
                if(AudioStart)UAudioMixerBlueprintLibrary::StartRecordingOutput(this,120,nullptr);
                else UAudioMixerBlueprintLibrary::StopRecordingOutput(this,EAudioRecordingExportType::WavFile,TEXT("ui-sfx"),ReviewDir,nullptr);
                Reply->SetBoolField(TEXT("ui_audio_capture_ok"),true);
            }
            if(FParse::Param(FCommandLine::Get(),TEXT("DragonComponentAudit"))&&Request->HasField(TEXT("metalfx_selftest")))
            {
                int32 StressIters=24;Request->TryGetNumberField(TEXT("metalfx_selftest"),StressIters);
                Reply->SetObjectField(TEXT("metalfx_selftest"),FDragonMetalFX::RunStressSelfTest(FMath::Clamp(StressIters,4,64)));
            }
            FJsonSerializer::Serialize(Reply,TJsonWriterFactory<>::Create(&Text));Save(TEXT("reply.json"),Text);
            bool Quit=false;if(Request->TryGetBoolField(TEXT("quit"),Quit) && Quit)FPlatformMisc::RequestExit(false,TEXT("DragonReviewDone"));
        }
    }
    TSharedPtr<FJsonObject> State;FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(GetDiagnosticsJson()),State);
    if(State)
    {
        // Pair a snapshot with the latest command actually processed, rather
        // than asking clients to infer acknowledgement from file timing.
        State->SetNumberField(TEXT("review_request_id"),double(ReviewRequestId));
        State->SetStringField(TEXT("world"),GetWorld()?GetWorld()->GetOutermost()->GetName():FString());
        const auto Focus=FSlateApplication::Get().GetKeyboardFocusedWidget();
        State->SetStringField(TEXT("focused_widget"),Focus?Focus->GetTypeAsString():TEXT("none"));
        State->SetBoolField(TEXT("settings_open"),GetSubsystem<UDragonSettings>()->IsOpen());
        State->SetObjectField(TEXT("settings"),GetSubsystem<UDragonSettings>()->Diagnostics());
        State->SetObjectField(TEXT("metalfx"),FDragonMetalFX::Diagnostics());
        State->SetBoolField(TEXT("opening_visual"),bOpening);
        State->SetStringField(TEXT("preparing"),PreparingDifficulty);
        State->SetStringField(TEXT("flow_error"),FlowError);
        State->SetObjectField(TEXT("music"),GetSubsystem<UDragonMusic>()->Diagnostics());
        State->SetObjectField(TEXT("sfx"),GetSubsystem<UDragonSfx>()->Diagnostics());
        State->SetObjectField(TEXT("ending"),EndingDiagnostics());
        State->SetObjectField(TEXT("render_readiness"),GetSubsystem<UDragonRenderReadiness>()->Diagnostics());
        if(ReviewView&&ReviewViewWorld==GetWorld()&&ReviewView->Last)State->SetObjectField(TEXT("render_view"),ReviewView->Last);
        State->SetNumberField(TEXT("frame"),double(GFrameCounter));
        State->SetObjectField(TEXT("frame_perf"),FramePerfDiagnostics());
        if(const auto* StageMgr=GetSubsystem<UDragonBattleStageManager>())
            State->SetObjectField(TEXT("battle_streaming"),StageMgr->Diagnostics());
        State->SetBoolField(TEXT("item_laser_battle_world"),bItemLaserBattleWorld);
        State->SetNumberField(TEXT("loading_overlay_shown_count"),double(GetLoadingOverlayShownCount()));
        State->SetObjectField(TEXT("cast_receipt"),SpellReceipt.Diagnostics());
        State->SetBoolField(TEXT("map_cast_busy"),bMapCastPlaying);
        State->SetBoolField(TEXT("turn_poison_busy"),bTurnPoisonPlaying);State->SetObjectField(TEXT("source_poison_receipt"),OriginalPoisonReceipt());
        State->SetBoolField(TEXT("teleport_busy"),TeleportBusy());State->SetObjectField(TEXT("source_teleport"),OriginalTeleportState());
        State->SetObjectField(TEXT("source_item_receipt"),OriginalItemReceipt());
        State->SetObjectField(TEXT("source_progression_receipt"),OriginalProgressionReceipt());
        if(GetWorld())if(auto* Title=GetWorld()->GetAuthGameMode<ATitleGameMode>())State->SetObjectField(TEXT("title_3d"),Title->Diagnostics());
        if(auto* Town=GetWorld()->GetAuthGameMode<ATownGameMode>())State->SetObjectField(TEXT("town_3d"),Town->Diagnostics());
        TActorIterator<ABattleDirector> Battle(GetWorld());if(Battle)State->SetObjectField(TEXT("battle_3d"),Battle->Diagnostics());
        TActorIterator<AStoryDirector> It(GetWorld());if(It)
        {
            State->SetBoolField(TEXT("tactical_ready"),It->IsTacticalReady());
            State->SetBoolField(TEXT("fast_battle_return"),It->IsFastBattleReturn());
            State->SetObjectField(TEXT("tactical_special_units"),It->TacticalSpecialUnitsDiagnostics());
            State->SetObjectField(TEXT("tactical_acted"),It->TacticalActedDiagnostics());
            if(const auto* StatusComp=It->FindComponentByClass<UDragonUnitStatusVfxComponent>())
                State->SetObjectField(TEXT("tactical_status_vfx"),StatusComp->Diagnostics());
            State->SetObjectField(TEXT("tactical_chests"),It->TacticalChestsDiagnostics());
            if(It->TreasureUiDiagnostics)State->SetObjectField(TEXT("treasure_ui"),It->TreasureUiDiagnostics);
            if(It->ItemFxUiDiagnostics)State->SetObjectField(TEXT("item_fx_ui"),It->ItemFxUiDiagnostics);
            if(It->LevelUpUiDiagnostics)State->SetObjectField(TEXT("level_up_ui"),It->LevelUpUiDiagnostics);
            if(It->MapSpell())State->SetObjectField(TEXT("map_spell"),It->MapSpell()->Diagnostics());
            State->SetObjectField(TEXT("turn_poison_view"),It->TurnPoisonViewDiagnostics());
            State->SetObjectField(TEXT("teleport_view"),It->TeleportDiagnostics());
            State->SetObjectField(TEXT("ai_camera_track"),It->AiCameraTrackDiagnostics());
            if(It->TurnPoisonEffect())State->SetObjectField(TEXT("turn_poison_effect"),It->TurnPoisonEffect()->Diagnostics());
            State->SetStringField(TEXT("tactical_error"),It->TacticalError);
            State->SetNumberField(TEXT("presentation_fade"),It->GetView().Fade);
            State->SetObjectField(TEXT("story_fx"),It->StoryFxDiagnostics());
            State->SetObjectField(TEXT("unit_deaths"),It->UnitDeathDiagnostics());
            auto A=MakeShared<FJsonObject>();A->SetBoolField(TEXT("actor_hidden"),It->IsHidden());
            if(auto* Mesh=It->FindComponentByClass<UProceduralMeshComponent>())
            {
                A->SetStringField(TEXT("material"),GetPathNameSafe(Mesh->GetMaterial(0)));A->SetBoolField(TEXT("visible"),Mesh->IsVisible());
                A->SetStringField(TEXT("bounds"),Mesh->Bounds.ToString());
                if(const auto* Sec=Mesh->GetProcMeshSection(0))
                {
                    A->SetNumberField(TEXT("vertices"),Sec->ProcVertexBuffer.Num());
                    TArray<TSharedPtr<FJsonValue>> Points;
                    for(int32 I=0;I<FMath::Min(4,Sec->ProcVertexBuffer.Num());++I)Points.Add(MakeShared<FJsonValueString>(Sec->ProcVertexBuffer[I].Position.ToString()));
                    A->SetArrayField(TEXT("first_quad"),Points);
                }
            }
            State->SetObjectField(TEXT("selection_mesh"),A);
        }
        {
            bool bPhaseHudAllowed=false;
            if(It && It->bTactical && It->IsTacticalReady())
            {
                const auto SafeBool=[](const TSharedPtr<FJsonObject>& Obj,const TCHAR* Key){bool bVal=false;return Obj&&Obj->TryGetBoolField(Key,bVal)&&bVal;};
                const bool bOverlayModal=
                    SafeBool(It->TreasureUiDiagnostics,TEXT("modal"))
                    ||SafeBool(It->LevelUpUiDiagnostics,TEXT("active"))
                    ||SafeBool(It->ItemFxUiDiagnostics,TEXT("modal"));
                bPhaseHudAllowed=!FDragonPhaseBannerUi::IsStoryCutsceneState(State) && !It->IsRitualActive() && !MapEffectsBusy() && !bOverlayModal;
            }
            AdvancePhaseBanner(State,0.f,bPhaseHudAllowed);
            State->SetObjectField(TEXT("phase_banner"),PhaseBannerUi.PhaseBannerDiagnostics());
            State->SetObjectField(TEXT("turn_ui"),PhaseBannerUi.TurnUiDiagnostics());
        }
        if(GetWorld() && GetWorld()->GetFirstPlayerController())
        {
            if(auto* Cam=Cast<ACineCameraActor>(GetWorld()->GetFirstPlayerController()->GetViewTarget()))
            {
                auto C=MakeShared<FJsonObject>();const auto P=Cam->GetActorLocation();const auto R=Cam->GetActorRotation();
                C->SetNumberField(TEXT("x"),P.X);C->SetNumberField(TEXT("y"),P.Y);C->SetNumberField(TEXT("z"),P.Z);
                C->SetNumberField(TEXT("pitch"),R.Pitch);C->SetNumberField(TEXT("yaw"),R.Yaw);C->SetNumberField(TEXT("roll"),R.Roll);
                C->SetNumberField(TEXT("focal_mm"),Cam->GetCineCameraComponent()->CurrentFocalLength);
                C->SetNumberField(TEXT("post_process_blend_weight"),Cam->GetCineCameraComponent()->PostProcessBlendWeight);
                State->SetObjectField(TEXT("presentation_camera"),C);
            }
        }

        // Capture at the consumer clock, before this frame is drawn. External
        // polling plus a second IPC request can miss a four-frame lightning
        // peak. Pair the request with this same snapshot without pausing or
        // retiming gameplay, audio, Niagara, materials or the original rules.
        for(const auto& Value:ReviewCapturePlan)
        {
            const auto Row=Value->AsObject();bool Captured=false;
            if(Row->TryGetBoolField(TEXT("captured"),Captured)&&Captured)continue;
            const FString Domain=Row->GetStringField(TEXT("domain"));
            const TSharedPtr<FJsonObject>* Consumer=nullptr;double Frame=-1;
            if(Domain==TEXT("unit_death"))
            {
                const TSharedPtr<FJsonObject>* Deaths=nullptr;
                if(State->TryGetObjectField(TEXT("unit_deaths"),Deaths)&&Deaths)
                {
                    const auto& Active=(*Deaths)->GetArrayField(TEXT("active"));
                    if(!Active.IsEmpty())Active[0]->AsObject()->TryGetNumberField(TEXT("frame"),Frame);
                }
            }
            else if(Domain==TEXT("battle_attack"))
            {
                const TSharedPtr<FJsonObject>* BattleState=nullptr;
                if(!State->TryGetObjectField(TEXT("battle_3d"),BattleState)||(*BattleState)->GetNumberField(TEXT("serial"))!=Row->GetNumberField(TEXT("cast_serial")))continue;
                double Seconds=-1;
                if((*BattleState)->TryGetNumberField(TEXT("action_time"),Seconds)&&Seconds>=0)Frame=Seconds*24.;
            }
            else if(Domain==TEXT("phase_banner"))
            {
                const TSharedPtr<FJsonObject>* PB=nullptr;
                if(!State->TryGetObjectField(TEXT("phase_banner"),PB)||!PB||!(*PB)->GetBoolField(TEXT("visual_active")))continue;
                double MinSerial=0;Row->TryGetNumberField(TEXT("min_phase_serial"),MinSerial);
                if((*PB)->GetNumberField(TEXT("serial"))<MinSerial)continue;
                FString WantSide,WantStage;
                if(Row->TryGetStringField(TEXT("side"),WantSide)&&!WantSide.IsEmpty()&&(*PB)->GetStringField(TEXT("side"))!=WantSide)continue;
                if(Row->TryGetStringField(TEXT("stage"),WantStage)&&!WantStage.IsEmpty())
                {
                    if((*PB)->GetStringField(TEXT("stage"))!=WantStage)continue;
                    double StageSec=-1;if((*PB)->TryGetNumberField(TEXT("stage_elapsed"),StageSec)&&StageSec>=0)Frame=StageSec*24.;
                }
                else
                {
                    double ElapsedSec=-1;if((*PB)->TryGetNumberField(TEXT("elapsed"),ElapsedSec)&&ElapsedSec>=0)Frame=ElapsedSec*24.;
                }
            }
            else
            {
                if(State->GetObjectField(TEXT("cast_receipt"))->GetNumberField(TEXT("serial"))!=Row->GetNumberField(TEXT("cast_serial")))continue;
                if(Domain==TEXT("battle"))
                {
                    const TSharedPtr<FJsonObject>* BattleState=nullptr;
                    if(State->TryGetObjectField(TEXT("battle_3d"),BattleState))
                    {
                        if((*BattleState)->TryGetObjectField(TEXT("spell_vfx"),Consumer))
                            (*Consumer)->TryGetNumberField(TEXT("frame"),Frame);
                        else if((*BattleState)->TryGetObjectField(TEXT("skill_vfx"),Consumer))
                        {
                            double CastSec=-1;
                            if((*BattleState)->TryGetNumberField(TEXT("cast_time"),CastSec)&&CastSec>=0)Frame=CastSec*24.;
                        }
                    }
                }
                else if(State->GetBoolField(TEXT("map_cast_busy"))&&State->TryGetObjectField(TEXT("map_spell"),Consumer))
                {
                    bool Started=false,Finished=true;
                    (*Consumer)->TryGetBoolField(TEXT("started"),Started);(*Consumer)->TryGetBoolField(TEXT("finished"),Finished);
                    double Seconds=-1;if(Started&&!Finished&&(*Consumer)->TryGetNumberField(TEXT("time"),Seconds))Frame=Seconds*24.;
                }
            }
            if(Frame<Row->GetNumberField(TEXT("frame")))continue;
            const FString Name=Row->GetStringField(TEXT("name"));
            Row->SetBoolField(TEXT("captured"),true);Row->SetNumberField(TEXT("actual_frame"),Frame);
            State->SetObjectField(TEXT("review_capture"),Row);
            FJsonSerializer::Serialize(State.ToSharedRef(),TJsonWriterFactory<>::Create(&Text));Save(Name+TEXT(".json"),Text);
            State->RemoveField(TEXT("review_capture"));
            FScreenshotRequest::RequestScreenshot(ReviewDir/(Name+TEXT(".png")),true,false);
            break;
        }
        if(bReviewRecordVideo&&FParse::Param(FCommandLine::Get(),TEXT("DragonComponentAudit")))
        {
            bool bMatch=false;double DomainTime=-1.;
            const TSharedPtr<FJsonObject>* B3d=nullptr;
            if(ReviewRecordDomain==TEXT("battle_attack"))
            {
                if(State->TryGetObjectField(TEXT("battle_3d"),B3d)&&(*B3d)->GetBoolField(TEXT("ready")))
                {
                    const int32 ActSide=int32((*B3d)->GetNumberField(TEXT("acting_side")));
                    double Ser=-1;(*B3d)->TryGetNumberField(TEXT("serial"),Ser);
                    if(ReviewRecordActingSide<0||ActSide==ReviewRecordActingSide)
                    {
                        if(ReviewRecordTargetSerial<0&&Ser>=0)ReviewRecordTargetSerial=Ser;
                        if(Ser>=0&&(ReviewRecordTargetSerial<0||Ser==ReviewRecordTargetSerial))
                        {
                            if((*B3d)->TryGetNumberField(TEXT("action_time"),DomainTime)&&DomainTime>=0.)bMatch=true;
                        }
                    }
                }
            }
            else if(ReviewRecordDomain==TEXT("battle_spell"))
            {
                if(State->TryGetObjectField(TEXT("battle_3d"),B3d)&&(*B3d)->GetBoolField(TEXT("ready")))
                {
                    const TSharedPtr<FJsonObject>* Sub=nullptr;
                    if((*B3d)->TryGetObjectField(TEXT("spell_vfx"),Sub))
                    {
                        double Fr=-1;if((*Sub)->TryGetNumberField(TEXT("frame"),Fr)&&Fr>=0.){bMatch=true;DomainTime=Fr/24.;}
                    }
                    else if((*B3d)->TryGetObjectField(TEXT("skill_vfx"),Sub))
                    {
                        double Cs=-1;if((*B3d)->TryGetNumberField(TEXT("cast_time"),Cs)&&Cs>=0.){bMatch=true;DomainTime=Cs;}
                    }
                }
            }
            else if(ReviewRecordDomain==TEXT("map_spell"))
            {
                const TSharedPtr<FJsonObject>* Ms=nullptr;
                if(State->GetBoolField(TEXT("map_cast_busy"))&&State->TryGetObjectField(TEXT("map_spell"),Ms))
                {
                    bool Started=false,Finished=true;(*Ms)->TryGetBoolField(TEXT("started"),Started);(*Ms)->TryGetBoolField(TEXT("finished"),Finished);
                    if(Started&&!Finished&&(*Ms)->TryGetNumberField(TEXT("time"),DomainTime))bMatch=true;
                }
            }
            if(bMatch&&ReviewRecordIndex<ReviewRecordMaxFrames)
            {
                if(!bReviewRecordStarted)
                {
                    bReviewRecordStarted=true;
                    if(bReviewRecordAutoAudio)GetSubsystem<UDragonSfx>()->Capture(true,ReviewDir);
                }
                if(!bReviewRecordSkipPng)
                {
                    const FString PngPath=ReviewDir/TEXT("frames")/FString::Printf(TEXT("%s_%04d.png"),*ReviewRecordPrefix,ReviewRecordIndex);
                    FScreenshotRequest::RequestScreenshot(PngPath,true,false);
                }
                const FString Line=FString::Printf(TEXT("{\"idx\":%d,\"frame\":%llu,\"t\":%.6f,\"dt\":%.6f}\n"),ReviewRecordIndex,uint64(GFrameCounter),DomainTime,double(Dt));
                FFileHelper::SaveStringToFile(Line,*(ReviewDir/(ReviewRecordPrefix+TEXT("_meta.jsonl"))),FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM,&IFileManager::Get(),FILEWRITE_Append);
                ++ReviewRecordIndex;
            }
            else if(bReviewRecordStarted&&!bMatch)
            {
                if(bReviewRecordAutoAudio)GetSubsystem<UDragonSfx>()->Capture(false,ReviewDir);
                bReviewRecordVideo=false;
            }
            State->SetBoolField(TEXT("record_video_active"),bReviewRecordVideo);
            State->SetNumberField(TEXT("record_video_count"),double(ReviewRecordIndex));
        }
        State->SetArrayField(TEXT("review_captures"),ReviewCapturePlan);
        FJsonSerializer::Serialize(State.ToSharedRef(),TJsonWriterFactory<>::Create(&Text));Save(TEXT("state.json"),Text);
    }
    Save(TEXT("residency.json"),GetSubsystem<UDragonResidencySubsystem>()->Diagnostics());
#endif
}
