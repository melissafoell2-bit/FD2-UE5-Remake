#include "TownGameMode.h"
#include "DragonGameInstance.h"
#include "DragonRenderReadiness.h"
#include "DragonSfx.h"
#include "DragonCanvas.h"
#include "Animation/AnimSequence.h"
#include "Animation/SkeletalMeshActor.h"
#include "Components/SkeletalMeshComponent.h"
#include "CineCameraActor.h"
#include "CineCameraComponent.h"
#include "Engine/DirectionalLight.h"
#include "Components/DirectionalLightComponent.h"
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "EngineUtils.h"
#include "GameFramework/PlayerController.h"
#include "HAL/IConsoleManager.h"
#include "LevelSequence.h"
#include "LevelSequenceActor.h"
#include "LevelSequencePlayer.h"
#include "Serialization/JsonSerializer.h"
#include "Widgets/SLeafWidget.h"
#include "STownHud.h"

namespace {
FString ObjectPath(FString P){return P.Contains(TEXT("."))?P:P+TEXT(".")+FPaths::GetBaseFilename(P);}
FVector Vector(const TArray<TSharedPtr<FJsonValue>>& A){return {A[0]->AsNumber(),A[1]->AsNumber(),A[2]->AsNumber()};}
}
ATownGameMode::ATownGameMode(){DefaultPawnClass=nullptr;PrimaryActorTick.bCanEverTick=true;PrimaryActorTick.TickGroup=TG_PostUpdateWork;}
void ATownGameMode::StartPlay()
{
    Super::StartPlay();auto* GI=GetGameInstance<UDragonGameInstance>();Place=GI->PlaceData();PlaceKey=GI->CurrentPlace();State=GI->OriginalTownState();
    Hud=SNew(SDragonTownHud).Town(this);GEngine->GameViewport->AddViewportWidgetContent(Hud.ToSharedRef(),20);
    GI->GetSubsystem<UDragonRenderReadiness>()->Begin(TEXT("Place"));
    auto Fail=[&](const FString& Why){Error=Why;GI->FlowError=Why;};
    if(!Place||!State){Fail(TEXT("城鎮場景資料缺失"));return;}
    // Match UE 5.8 LightGridInjection's fallback (priority, then squared
    // colored brightness) and make its selected light explicit. This retains
    // the authored illumination while resolving the forward/fog ambiguity.
    UDirectionalLightComponent* ForwardLight=nullptr;int32 Priority=MIN_int32,EqualPriority=0;double Brightness=-1;
    for(TActorIterator<ADirectionalLight> It(GetWorld());It;++It)
    {
        auto* Light=It->FindComponentByClass<UDirectionalLightComponent>();if(!Light||!Light->bAffectsWorld||!Light->IsVisible())continue;
        const auto Color=Light->GetColoredLightBrightness();const double B=FVector(Color.R,Color.G,Color.B).SizeSquared();
        if(Light->ForwardShadingPriority>Priority){Priority=Light->ForwardShadingPriority;EqualPriority=1;ForwardLight=Light;Brightness=B;}
        else if(Light->ForwardShadingPriority==Priority){++EqualPriority;if(B>Brightness){ForwardLight=Light;Brightness=B;}}
    }
    if(ForwardLight&&EqualPriority>1){ForwardLight->SetForwardShadingPriority(Priority+1);UE_LOG(LogTemp,Display,TEXT("Town forward light selected: %s; native brightness %.6f"),*GetNameSafe(ForwardLight->GetOwner()),Brightness);}
    auto* PC=GetWorld()->GetFirstPlayerController();PC->bShowMouseCursor=true;
    if(PlaceKey==TEXT("skip")){Camera=GetWorld()->SpawnActor<ACineCameraActor>();}
    else
    {
        const auto C=Place->GetObjectField(TEXT("camera"));
        for(TActorIterator<ACineCameraActor> It(GetWorld());It;++It)if(It->GetName()==C->GetStringField(TEXT("name"))){Camera=*It;break;}
        if(!Camera.IsValid()){Fail(TEXT("找不到 CC 城鎮固定機位"));return;}
        BaseFocalLength=Camera->GetCineCameraComponent()->CurrentFocalLength;
        double Zoom=1.0;if(Place->TryGetNumberField(TEXT("zoom_16x9"),Zoom))CameraZoom=FMath::Max(0.5f,float(Zoom));
        ApplyCamera16x9();
    }
    PC->SetViewTarget(Camera.Get());
    if(PlaceKey.StartsWith(TEXT("town/")))
    {
        const auto& Party=State->GetArrayField(TEXT("party"));
        const int32 Form=Party[0]->AsObject()->GetIntegerField(TEXT("form"));const auto Art=GI->TownLeaderData(Form);
        if(!Art){Fail(TEXT("隊長的 CC Q 版形態尚未接入"));return;}
        auto* SK=Cast<USkeletalMesh>(FSoftObjectPath(ObjectPath(Art->GetStringField(TEXT("sk")))).ResolveObject());
        auto* Idle=Cast<UAnimSequence>(FSoftObjectPath(ObjectPath(Art->GetStringField(TEXT("idle")))).ResolveObject());
        if(!SK||!Idle){Fail(TEXT("隊長模型或待機動作未載入"));return;}
        auto* A=GetWorld()->SpawnActor<ASkeletalMeshActor>();Leader=A;
        A->SetActorScale3D(FVector(Place->GetNumberField(TEXT("leader_scale"))));
        A->SetActorRotation(FRotator(0,Place->GetNumberField(TEXT("leader_yaw")),0));
        auto* M=A->GetSkeletalMeshComponent();M->SetMobility(EComponentMobility::Movable);M->SetCollisionEnabled(ECollisionEnabled::NoCollision);
        M->SetSkeletalMeshAsset(SK);M->SetLightingChannels(true,true,false);M->SetBoundsScale(1.3);M->PlayAnimation(Idle,true);M->PrecachePSOs();
    }
    for(const auto& V:Place->GetArrayField(TEXT("sequences")))
    {
        auto* Sequence=Cast<ULevelSequence>(FSoftObjectPath(ObjectPath(V->AsString())).ResolveObject());
        if(!Sequence){Fail(TEXT("商店人物或環境動畫未載入"));return;}
        FMovieSceneSequencePlaybackSettings Settings;Settings.bDisableCameraCuts=true;Settings.LoopCount.Value=-1;
        ALevelSequenceActor* Actor=nullptr;auto* Player=ULevelSequencePlayer::CreateLevelSequencePlayer(GetWorld(),Sequence,Settings,Actor);Players.Add(Player);
        if(PlaceKey==TEXT("shop/church"))Player->SetPlaybackPosition(FMovieSceneSequencePlaybackParams(FFrameTime(60),EUpdatePositionMethod::Jump));
        else Player->Play();
    }
    GAreScreenMessagesEnabled = false;
    for(TActorIterator<AActor> It(GetWorld());It;++It)
    {
        TInlineComponentArray<USkeletalMeshComponent*> SkelComps(*It);
        for(USkeletalMeshComponent* Comp:SkelComps)
        {
            if(!Comp)continue;
            // Ensure small animated hand props (e.g. Keeper_K130_Props glass beaker behind the shop counter)
            // are never HZB occlusion-culled or bone-refresh-skipped at their unposed bind origin.
            Comp->SetBoundsScale(FMath::Max(Comp->BoundsScale,25.0f));
            Comp->VisibilityBasedAnimTickOption=EVisibilityBasedAnimTickOption::AlwaysTickPoseAndRefreshBones;
            Comp->bNeverDistanceCull=true;
            Comp->UpdateBounds();
        }
    }
    if(PlaceKey==TEXT("shop/church")&&!GI->GetSubsystem<UDragonUiResources>()->PreparePromotionBand())
    {Fail(TEXT("轉職共用光帶材質未預載"));return;}
    RefreshState();
}
void ATownGameMode::RefreshState()
{
    auto* GI=GetGameInstance<UDragonGameInstance>();const auto Next=GI->OriginalTownState();if(!Next||!Next->GetBoolField(TEXT("active")))return;
    PreviousState=State;State=Next;auto* Sfx=GI->GetSubsystem<UDragonSfx>();auto Cue=[&](const TCHAR* K){Sfx->PlayUI(K);};
    if(PreviousState&&bReady)
    {
        const int32 Page=State->GetIntegerField(TEXT("page")),OldPage=PreviousState->GetIntegerField(TEXT("page"));
        if(Page!=OldPage)
        {
            PageAt=MessageAt=Clock;PreviousSelection=State->GetIntegerField(TEXT("selection"));PreviousFirst=State->GetIntegerField(TEXT("first_visible"));
            if(State->GetStringField(TEXT("interior"))==PreviousState->GetStringField(TEXT("interior")))
                Cue((Page==14||Page==15||Page==19)&&(OldPage==14||OldPage==15||OldPage==19)?TEXT("page"):Page<=1?TEXT("panel_close"):TEXT("panel_open"));
        }
        if(State->GetIntegerField(TEXT("message_id"))!=PreviousState->GetIntegerField(TEXT("message_id")))MessageAt=Clock;
        if(State->GetIntegerField(TEXT("town_option"))!=PreviousState->GetIntegerField(TEXT("town_option")))Cue(State->GetIntegerField(TEXT("town_option"))==5?TEXT("secret_found"):TEXT("cursor_map"));
        const TCHAR* SelectionKey=Page==0?TEXT("town_option"):Page==1?TEXT("menu_index"):Page==11?TEXT("confirmation_index"):TEXT("selection");
        if(Page==OldPage&&State->GetIntegerField(SelectionKey)!=PreviousState->GetIntegerField(SelectionKey))
        {PreviousSelection=PreviousState->GetIntegerField(SelectionKey);SelectionAt=Clock;if(Page!=0)Cue(TEXT("cursor"));}
        if(State->GetIntegerField(TEXT("first_visible"))!=PreviousState->GetIntegerField(TEXT("first_visible")))
        {PreviousFirst=PreviousState->GetIntegerField(TEXT("first_visible"));ScrollAt=Clock;}
        const FString Gold=State->GetStringField(TEXT("gold_exact")),OldGold=PreviousState->GetStringField(TEXT("gold_exact"));
        if(Gold!=OldGold){GoldBefore=OldGold;GoldAt=Clock;}
        // Revival timing is owned by AdvancePresentation, beginning at the paid cash call.
        if(Page==14||Page==15||Page==19)
        {
            const int32 I=State->GetIntegerField(TEXT("party_index"));const auto& Party=State->GetArrayField(TEXT("party"));
            if(Party.IsValidIndex(I))GI->GetSubsystem<UDragonUiResources>()->PrepareInformationPortrait(Party[I]->AsObject()->GetIntegerField(TEXT("form")));
        }
    }
    const int32 CurrentPage=State->GetIntegerField(TEXT("page"));
    if(State->GetBoolField(TEXT("promotion_text_active")))
    {PromotionPrompt.Empty();for(const auto& V:State->GetObjectField(TEXT("promotion_text"))->GetArrayField(TEXT("lines")))
     {if(!PromotionPrompt.IsEmpty())PromotionPrompt+=TEXT("\n");PromotionPrompt+=GI->GetSubsystem<UDragonUiResources>()->Tokens(V->AsArray());}}
    if(CurrentPage==8)
    {
        const auto& Rows=State->GetArrayField(TEXT("rows"));const int32 Selection=State->GetIntegerField(TEXT("selection"));
        if(Rows.IsValidIndex(Selection))
        {
            const auto Row=Rows[Selection]->AsObject();const int32 Member=Row->GetIntegerField(TEXT("party_index"));
            int32 New=-1;
            if(Row->TryGetNumberField(TEXT("promotion_target_form"),New))
            {
                const int32 Old=State->GetArrayField(TEXT("party"))[Member]->AsObject()->GetIntegerField(TEXT("form"));
                if(Old!=PreparedPromotionOld||New!=PreparedPromotionNew)
                {PreparedPromotionOld=Old;PreparedPromotionNew=New;
                 if(!GI->GetSubsystem<UDragonUiResources>()->PreparePromotionResources(Old,New))Error=GI->FlowError=TEXT("轉職形態或對話肖像未接入");}
            }
        }
    }
    if(CurrentPage==10)
    {
        const bool WasDeploy=PreviousState&&PreviousState->GetIntegerField(TEXT("page"))==10;
        if(!WasDeploy){DeploymentAt=Clock;DeploymentToggles.Empty();}
        else
        {
            TMap<int32,bool> Before;
            for(const auto& V:PreviousState->GetArrayField(TEXT("party")))
            {const auto P=V->AsObject();Before.Add(P->GetIntegerField(TEXT("identity")),P->GetBoolField(TEXT("deployed")));}
            for(const auto& V:State->GetArrayField(TEXT("party")))
            {
                const auto P=V->AsObject();const int32 Identity=P->GetIntegerField(TEXT("identity"));
                if(const bool* Old=Before.Find(Identity))if(*Old!=P->GetBoolField(TEXT("deployed")))DeploymentToggles.Add(Identity,Clock);
            }
        }
    }
    if(GoldBefore.IsEmpty())GoldBefore=State->GetStringField(TEXT("gold_exact"));
    if(Leader.IsValid())
    {
        const auto& Markers=Place->GetArrayField(TEXT("markers"));const int32 I=State->GetIntegerField(TEXT("town_option"));
        if(Markers.IsValidIndex(I))Leader->SetActorLocation(Vector(Markers[I]->AsArray()));
    }
}
void ATownGameMode::Tick(float Dt)
{
    Super::Tick(Dt);if(!Error.IsEmpty())return;ApplyCamera16x9();RefreshState();
    if(!bReady)
    {
        if(bCacheReset){GEngine->Exec(GetWorld(),*FString::Printf(TEXT("r.Shadow.Virtual.Cache %d"),CacheOriginal));bCacheReset=false;return;}
        if(GetGameInstance()->GetSubsystem<UDragonRenderReadiness>()->Update(TEXT("Place")))++StableFrames;else StableFrames=0;
        if(StableFrames<3)return;
        if(PlaceKey==TEXT("shop/church")&&!GetGameInstance()->GetSubsystem<UDragonUiResources>()->ValidatePromotionBand(Error))
        {GetGameInstance<UDragonGameInstance>()->FlowError=Error;return;}
        if(CacheOriginal<0)
        {
            auto* Cache=IConsoleManager::Get().FindConsoleVariable(TEXT("r.Shadow.Virtual.Cache"));CacheOriginal=Cache?Cache->GetInt():0;
            if(CacheOriginal){GEngine->Exec(GetWorld(),TEXT("r.Shadow.Virtual.Cache 0"));bCacheReset=true;return;}
        }
        bReady=true;GetGameInstance<UDragonGameInstance>()->PlaceWorldReady();
        if(PlaceKey.StartsWith(TEXT("shop/")))GetGameInstance()->GetSubsystem<UDragonSfx>()->PlayUI(TEXT("enter_shop"));
    }
    Clock+=Dt;const float FadeT=FMath::Clamp(float(Clock/.4),0.f,1.f);Fade=1-FadeT*FadeT*(3-2*FadeT);
    const int32 Page=State->GetIntegerField(TEXT("page"));
    const bool ExternalText=State->GetBoolField(TEXT("promotion_text_active"));
    const bool Dialog=!ExternalText&&(Page==1||Page==11||Page==12);
    if(ExternalText)
    {
        const auto E=State->GetObjectField(TEXT("promotion_text"));const auto& Lines=E->GetArrayField(TEXT("lines"));
        const FString Key=TEXT("promotion/")+FString::FromInt(E->GetIntegerField(TEXT("calls")));
        if(AudioTextKey!=Key){AudioTextKey=Key;AudioGlyphs=0;}
        const int32 Glyphs=Lines.IsEmpty()?0:GetGameInstance<UDragonGameInstance>()->GetSubsystem<UDragonUiResources>()->Tokens(Lines.Last()->AsArray()).Len();
        if(E->GetBoolField(TEXT("printing"))&&Glyphs/2>AudioGlyphs/2)GetGameInstance()->GetSubsystem<UDragonSfx>()->PlayUI(TEXT("text_tick"));
        AudioGlyphs=Glyphs;
    }
    FString Text=Dialog?GetGameInstance<UDragonGameInstance>()->GetSubsystem<UDragonUiResources>()->Tokens(State->GetArrayField(TEXT("message_tokens"))):FString();
    Text.ReplaceInline(TEXT("\n"),TEXT(""));
    const FString TextKey=FString::FromInt(Page)+TEXT("/")+Text;
    if(!ExternalText&&TextKey!=AudioTextKey){AudioTextKey=TextKey;AudioGlyphs=0;}
    const int32 Glyphs=FMath::Min(Text.Len(),FMath::FloorToInt(FMath::Max(0.,Clock-MessageAt)*45));
    if(Dialog&&Glyphs<Text.Len()&&Glyphs/2>AudioGlyphs/2)GetGameInstance()->GetSubsystem<UDragonSfx>()->PlayUI(TEXT("text_tick"));
    if(!ExternalText)AudioGlyphs=Glyphs;
    if(PlaceKey==TEXT("shop/church"))
    {
        double Frame=60;
        if(bRevivalPresenting)Frame=195+FMath::Min(RevivalVisual,RevivalDuration)*39;
        else if(bPromotionPresenting)Frame=500+FMath::Min(PromotionVisual,PromotionNunDuration)*39;
        for(auto P:Players)P->SetPlaybackPosition(FMovieSceneSequencePlaybackParams(FFrameTime::FromDecimal(Frame),EUpdatePositionMethod::Jump));
        if(bPromotionPresenting&&PromotionVisual>=PromotionNunDuration)
        {
            const double Band=PromotionVisual-PromotionNunDuration,X=FMath::Clamp(Band<3.5?Band/.35:(Band-3.5)/.35,0.,1.),Smooth=X*X*(3-2*X);
            GetGameInstance()->GetSubsystem<UDragonUiResources>()->UpdatePromotionBand(Clock,Band<3.5?Smooth:1-Smooth);
        }
    }
    ApplyCamera16x9();
}
void ATownGameMode::ApplyCamera16x9()
{
    if(!Camera.IsValid()||PlaceKey==TEXT("skip"))return;
    if(auto* Comp=Camera->GetCineCameraComponent())
    {
        const float H=Comp->Filmback.SensorHeight>0.f?Comp->Filmback.SensorHeight:22.5f;
        Comp->Filmback.SensorHeight=H;
        Comp->Filmback.SensorWidth=H*(16.f/9.f);
        Comp->SetConstraintAspectRatio(false);
        if(BaseFocalLength>0.f)Comp->CurrentFocalLength=BaseFocalLength*CameraZoom;
    }
}
bool ATownGameMode::AdvancePresentation(float& RuleDelta)
{
    if(!bReady||!Error.IsEmpty())return false;
    const auto Original=GetGameInstance<UDragonGameInstance>()->OriginalTownState();
    const TSharedPtr<FJsonObject>* Data=nullptr;
    if(!Original)return false;
    if(Original->TryGetObjectField(TEXT("revival_ceremony"),Data))
    {
        const double Started=(*Data)->GetNumberField(TEXT("started"));
        if(!bRevivalPresenting||Started!=RevivalSourceId)
        {bRevivalPresenting=true;RevivalVisual=0;RevivalSourceId=Started;RevivalAt=Clock;GetGameInstance()->GetSubsystem<UDragonSfx>()->PlayUI(TEXT("revive_light"));}
        RevivalVisual=FMath::Min(RevivalDuration,RevivalVisual+FMath::Clamp(double(RuleDelta),0.,.1));
        const double Cash=(*Data)->GetNumberField(TEXT("cash_duration")),Total=(*Data)->GetNumberField(TEXT("duration")),CashVisual=Cash*(.11/.09);
        const double Target=Cash>0&&RevivalVisual<CashVisual?Cash*RevivalVisual/CashVisual:
            Cash+(Total-Cash)*FMath::Clamp((RevivalVisual-CashVisual)/(RevivalDuration-CashVisual),0.,1.);
        RuleDelta=FMath::Max(0.,Target-(*Data)->GetNumberField(TEXT("elapsed")));if(RevivalVisual>=RevivalDuration)RuleDelta+=.000001f;return true;
    }
    if(bRevivalPresenting){bRevivalPresenting=false;RevivalReturnAt=Clock;}
    if(Original->TryGetObjectField(TEXT("promotion_ceremony"),Data))
    {
        const double Started=(*Data)->GetNumberField(TEXT("started"));auto* UI=GetGameInstance()->GetSubsystem<UDragonUiResources>();
        if(!bPromotionPresenting||Started!=PromotionSourceId)
        {
            PromotionOldForm=(*Data)->GetIntegerField(TEXT("old_form"));PromotionNewForm=(*Data)->GetIntegerField(TEXT("new_form"));
            PromotionOldJob=(*Data)->GetIntegerField(TEXT("old_job"));PromotionNewJob=(*Data)->GetIntegerField(TEXT("new_job"));
            if(!UI->PreparePromotionResources(PromotionOldForm,PromotionNewForm))
            {Error=GetGameInstance<UDragonGameInstance>()->FlowError=TEXT("轉職共用演出資源缺失");return false;}
            bPromotionPresenting=true;bPromotionBandCue=false;PromotionVisual=0;PromotionSourceId=Started;PromotionAt=Clock;
            GetGameInstance()->GetSubsystem<UDragonSfx>()->PlayUI(TEXT("promote_light"));
        }
        PromotionVisual=FMath::Min(PromotionDuration,PromotionVisual+FMath::Clamp(double(RuleDelta),0.,.1));
        const double Band=PromotionVisual-PromotionNunDuration;
        if(Band>=0)
        {
            if(!bPromotionBandCue){bPromotionBandCue=true;GetGameInstance()->GetSubsystem<UDragonSfx>()->PlayUI(TEXT("promote_band"));}
            const double X=FMath::Clamp((Band<3.5?Band/.35:(Band-3.5)/.35),0.,1.),Smooth=X*X*(3-2*X);
            UI->UpdatePromotionBand(Clock,Band<3.5?Smooth:1-Smooth);
        }
        const double Target=(*Data)->GetNumberField(TEXT("duration"))*PromotionVisual/PromotionDuration;
        RuleDelta=FMath::Max(0.,Target-(*Data)->GetNumberField(TEXT("elapsed")));if(PromotionVisual>=PromotionDuration)RuleDelta+=.000001f;return true;
    }
    if(bPromotionPresenting)
    {bPromotionPresenting=false;PromotionReturnAt=Clock;GetGameInstance()->GetSubsystem<UDragonUiResources>()->PrepareTownResources(Original);}
    return true;
}
bool ATownGameMode::Input(const FKey& Key,bool Shift,bool Ctrl,bool Alt)
{
    if(!bReady||!Error.IsEmpty())return false;
    if(bRevivalPresenting||bPromotionPresenting||State->GetBoolField(TEXT("promotion_active"))||State->GetBoolField(TEXT("cash_active"))||State->GetBoolField(TEXT("revival_active")))return true;
    const bool Result=GetGameInstance<UDragonGameInstance>()->HandleKey(Key,Shift,Ctrl,Alt);
    if(Key==EKeys::Enter||Key==EKeys::SpaceBar||Key==EKeys::Escape)GetGameInstance()->GetSubsystem<UDragonSfx>()->PlayUI(Key==EKeys::Escape?TEXT("cancel"):TEXT("confirm"));
    RefreshState();return Result;
}
void ATownGameMode::Pointer(FVector2D P,bool Click)
{
    if(!bReady||bRevivalPresenting||bPromotionPresenting||State->GetBoolField(TEXT("promotion_active"))||State->GetBoolField(TEXT("cash_active"))||State->GetBoolField(TEXT("revival_active")))return;GetGameInstance<UDragonGameInstance>()->HandlePointer(P,Click,false);
    if(Click)GetGameInstance()->GetSubsystem<UDragonSfx>()->PlayUI(TEXT("confirm"));RefreshState();
}
void ATownGameMode::EndPlay(const EEndPlayReason::Type Reason)
{
    if(bCacheReset&&GEngine)GEngine->Exec(GetWorld(),*FString::Printf(TEXT("r.Shadow.Virtual.Cache %d"),CacheOriginal));
    GetGameInstance()->GetSubsystem<UDragonRenderReadiness>()->Release(TEXT("Place"));
    if(Hud&&GEngine&&GEngine->GameViewport)GEngine->GameViewport->RemoveViewportWidgetContent(Hud.ToSharedRef());Hud.Reset();
    for(auto P:Players)if(P)P->Stop();Players.Empty();Super::EndPlay(Reason);
}
TSharedRef<FJsonObject> ATownGameMode::Diagnostics()const
{
    auto O=MakeShared<FJsonObject>();O->SetStringField(TEXT("place"),PlaceKey);O->SetBoolField(TEXT("ready"),bReady);O->SetStringField(TEXT("error"),Error);
    O->SetNumberField(TEXT("clock"),Clock);O->SetNumberField(TEXT("fade"),Fade);O->SetNumberField(TEXT("sequence_players"),Players.Num());
    O->SetBoolField(TEXT("revival_presenting"),bRevivalPresenting);O->SetNumberField(TEXT("revival_visual_seconds"),RevivalVisual);
    O->SetNumberField(TEXT("revival_duration"),RevivalDuration);
    O->SetBoolField(TEXT("promotion_presenting"),bPromotionPresenting);O->SetNumberField(TEXT("promotion_visual_seconds"),PromotionVisual);
    O->SetNumberField(TEXT("promotion_duration"),PromotionDuration);O->SetBoolField(TEXT("promotion_band_cue"),bPromotionBandCue);
    O->SetNumberField(TEXT("promotion_old_form"),PromotionOldForm);O->SetNumberField(TEXT("promotion_new_form"),PromotionNewForm);
    O->SetBoolField(TEXT("promotion_material_ready"),GetGameInstance()->GetSubsystem<UDragonUiResources>()->PromotionBand()!=nullptr);
    O->SetNumberField(TEXT("church_frame"),bRevivalPresenting?195+FMath::Min(RevivalVisual,RevivalDuration)*39:bPromotionPresenting?500+FMath::Min(PromotionVisual,PromotionNunDuration)*39:60);
    if(Leader.IsValid()){O->SetStringField(TEXT("leader_location"),Leader->GetActorLocation().ToString());O->SetStringField(TEXT("leader_mesh"),GetPathNameSafe(Leader->GetSkeletalMeshComponent()->GetSkeletalMeshAsset()));}
    return O;
}
