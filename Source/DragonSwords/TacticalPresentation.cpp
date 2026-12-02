#include "StoryDirector.h"
#include "SPrologueDialog.h"
#include "DragonMapSpellVfx.h"
#include "DragonUnitStatusVfx.h"
#include "DragonRenderReadiness.h"
#include "DragonGameInstance.h"
#include "DragonSettings.h"
#include "DragonMusic.h"
#include "DragonResidencySubsystem.h"
#include "ContentStreaming.h"
#include "ShaderCompiler.h"
#include "HAL/IConsoleManager.h"
#include "DragonUiResources.h"
#include "DragonCanvas.h"
#include "DragonTreasureUi.h"
#include "DragonItemFxUi.h"
#include "DragonLevelUpUi.h"
#include "DragonFonts.h"
#include "Engine/World.h"
#include "Engine/StaticMeshActor.h"
#include "Engine/PointLight.h"
#include "Components/PointLightComponent.h"
#include "Components/SceneCaptureComponent2D.h"
#include "Sound/SoundBase.h"
#include "CineCameraActor.h"
#include "CineCameraComponent.h"
#include "Camera/PlayerCameraManager.h"
#include "Animation/SkeletalMeshActor.h"
#include "Components/SkeletalMeshComponent.h"
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "Engine/LocalPlayer.h"
#include "Engine/TextureRenderTarget2D.h"
#include "ProceduralMeshComponent.h"
#include "SceneView.h"
#include "Framework/Application/SlateApplication.h"
#include "Kismet/GameplayStatics.h"
#include "Kismet/KismetMaterialLibrary.h"
#include "Rendering/DrawElements.h"
#include "Serialization/JsonSerializer.h"
#include "Widgets/SLeafWidget.h"
#include "Styling/CoreStyle.h"
#include "UnrealClient.h"
#include "Fonts/FontMeasure.h"
#include "Rendering/SlateRenderer.h"
#include "Widgets/SOverlay.h"
#include "Widgets/Layout/SBackgroundBlur.h"
#include "Widgets/Layout/SBox.h"
#include "Materials/MaterialInterface.h"

namespace {
bool IsTacticalStoryCutscene(const TSharedPtr<FJsonObject>& State)
{
    return FDragonPhaseBannerUi::IsStoryCutsceneState(State);
}
UDragonUnitStatusVfxComponent* EnsureTacticalStatusVfx(AStoryDirector* Director)
{
    if(!Director)return nullptr;
    if(auto* Existing=Director->FindComponentByClass<UDragonUnitStatusVfxComponent>())return Existing;
    auto* Created=NewObject<UDragonUnitStatusVfxComponent>(Director,TEXT("TacticalUnitStatusVfx"));
    Director->AddInstanceComponent(Created);
    Created->RegisterComponent();
    return Created;
}
void GatherBusyStatusExclusions(UDragonGameInstance* GI,TSet<int32>& OutPauseSuspend,TSet<int32>& OutHideParalyze,TSet<int32>& OutHideForbid)
{
    OutPauseSuspend.Reset();OutHideParalyze.Reset();OutHideForbid.Reset();
    if(!GI)return;
    if(GI->MapCastBusy())
    {
        const int32 SpellId=GI->CastReceipt().SpellId();
        if(const auto Caster=GI->CastCaster())OutPauseSuspend.Add(Caster->GetIntegerField(TEXT("slot")));
        for(const auto& Target:GI->CastReceipt().Results())
        {
            OutPauseSuspend.Add(Target.Slot);
            if(SpellId==21||SpellId==27||SpellId==33||SpellId==35)OutHideParalyze.Add(Target.Slot);
            if(SpellId==22||SpellId==33||SpellId==35)OutHideForbid.Add(Target.Slot);
        }
        for(const auto& Pass:GI->CastReceipt().GroupResults())for(const auto& Target:Pass.Targets)
        {
            OutPauseSuspend.Add(Target.Slot);
            if(SpellId==35||Pass.SpellId==21||Pass.SpellId==27)OutHideParalyze.Add(Target.Slot);
            if(SpellId==35||Pass.SpellId==22)OutHideForbid.Add(Target.Slot);
        }
    }
    if(GI->TurnPoisonBusy())
    {
        for(const auto& Target:GI->TurnPoisonTargets())OutPauseSuspend.Add(Target.Slot);
    }
}
class STacticalHud : public SLeafWidget
{
public:
    SLATE_BEGIN_ARGS(STacticalHud){} SLATE_ARGUMENT(AStoryDirector*,Director) SLATE_END_ARGS()
    void Construct(const FArguments& A){Director=A._Director;}
    virtual FVector2D ComputeDesiredSize(float)const override{return FVector2D(1920,1080);}
    virtual bool SupportsKeyboardFocus()const override{return true;}
    void Cue(const TCHAR* Name)const
    {if(Director.IsValid())Director->GetGameInstance()->GetSubsystem<UDragonSettings>()->PlayCue(Name);}
    void ObserveAudio()
    {
        if(!Director.IsValid()||!Director->IsTacticalReady()||!Director->TacticalState)return;
        if(Director->GetGameInstance()->GetSubsystem<UDragonSettings>()->IsOpen())
        {AudioPage=-1;AudioRingGroup.Empty();return;}
        const auto D=Director->TacticalState,M=D->GetObjectField(TEXT("source_menu")),Story=D->GetObjectField(TEXT("story"));
        const int32 Page=M->GetBoolField(TEXT("active"))?M->GetIntegerField(TEXT("page")):-1;
        const FString Group=M->GetStringField(TEXT("command_group"));const int32 Sel=M->GetIntegerField(TEXT("selected"));
        const bool Dialog=Story->GetBoolField(TEXT("dialog_visible"))&&!Treasure.Modal()&&!Story->GetBoolField(TEXT("source_reward_active"));
        const bool SameInfo=(AudioPage==4||AudioPage==5)&&(Page==4||Page==5);
        const bool Changed=Page!=AudioPage||(Page==1&&Group!=AudioRingGroup);
        if(Changed)
        {
            if(AudioPage==1&&!bRingCloseSoundSent)Cue(TEXT("ring_close"));
            if(Page==1)Cue(TEXT("ring_open"));
            if(SameInfo)Cue(TEXT("page"));
            else
            {
                if(AudioPage>=2)Cue(TEXT("panel_close"));
                if(Page>=2)Cue(TEXT("panel_open"));
            }
            bRingCloseSoundSent=false;
        }
        else if(Page>=1&&Sel!=AudioSelection)Cue(TEXT("cursor"));
        if(Dialog!=bAudioDialog)Cue(Dialog?TEXT("panel_open"):TEXT("panel_close"));
        const auto& Tokens=Story->GetArrayField(TEXT("text_tokens"));int32 Glyphs=0;
        for(const auto& V:Tokens)Glyphs+=V->AsNumber()<65532;
        if(Glyphs<AudioGlyphs||!bAudioDialog)AudioGlyphs=0;
        // No catch-up burst when the player skips to the end of a sentence.
        if(Dialog&&Story->GetBoolField(TEXT("text_printing"))&&Glyphs/2>AudioGlyphs/2)Cue(TEXT("text_tick"));
        const bool EndChoice=Story->GetBoolField(TEXT("end_phase_choice_active"));
        const int32 EndSel=Story->GetIntegerField(TEXT("end_phase_choice_selected"));
        if(EndChoice&&bAudioEndChoice&&EndSel!=AudioEndSelection)Cue(TEXT("cursor"));
        bAudioEndChoice=EndChoice;AudioEndSelection=EndSel;
        AudioGlyphs=Glyphs;bAudioDialog=Dialog;AudioPage=Page;AudioSelection=Sel;AudioRingGroup=Group;
    }
    void FlushPendingRingInput()
    {
        if(!PendingRingInput||!Director.IsValid())return;
        const auto M=Director->TacticalState?Director->TacticalState->GetObjectField(TEXT("source_menu")):nullptr;
        if(M&&M->GetBoolField(TEXT("active"))&&M->GetIntegerField(TEXT("page"))==1&&M->GetStringField(TEXT("command_group"))==PendingRingGroup)
        {
            if(!bRingCloseSoundSent){Cue(TEXT("ring_close"));bRingCloseSoundSent=true;}
            if(PendingRingIndex>=0)Director->TacticalMenuChoice(PendingRingIndex,true,false);
            else Director->TacticalKey(PendingRingKey,false);
        }
        PendingRingInput=false;RingCloseTime=RingPressTime=-1;bRingVisible=false;
        LastHoveredHitIndex=INDEX_NONE;
    }
    bool BeginRingInput(FKey Key,int32 ClickIndex=-1)
    {
        if(PendingRingInput)FlushPendingRingInput();
        if(!Director.IsValid()||!Director->IsTacticalReady()||!Director->TacticalState)return false;
        const auto M=Director->TacticalState->GetObjectField(TEXT("source_menu"));
        if(!M->GetBoolField(TEXT("active"))||M->GetIntegerField(TEXT("page"))!=1)return false;
        const bool Confirm=Key==EKeys::Enter||Key==EKeys::SpaceBar;
        if(!Confirm&&Key!=EKeys::Escape)return false;
        const int32 Index=ClickIndex>=0?ClickIndex:M->GetIntegerField(TEXT("selected"));
        const auto& Rows=M->GetArrayField(TEXT("rows"));
        if(Confirm&&(!Rows.IsValidIndex(Index)||!Rows[Index]->AsObject()->GetBoolField(TEXT("enabled"))))return false;
        if(ClickIndex>=0)Director->TacticalMenuChoice(ClickIndex,false);
        const float Now=Director->GetWorld()->GetTimeSeconds();
        // Batch 205: tighten ring press+close feedback from 320 ms to 90 ms (cancel 55 ms)
        // and never swallow follow-up inputs (FlushPendingRingInput fires immediately on next key/click).
        PendingRingInput=true;PendingRingKey=Key;PendingRingIndex=ClickIndex;PendingRingGroup=M->GetStringField(TEXT("command_group"));
        RingPressTime=Confirm?Now:-1;RingCloseTime=Now+(Confirm?.035f:0.f);RingInputDue=RingCloseTime+.055f;
        Cue(Confirm?TEXT("confirm"):TEXT("cancel"));bRingCloseSoundSent=false;
        return true;
    }
    virtual void Tick(const FGeometry& G,double T,float Dt)override
    {
        SLeafWidget::Tick(G,T,Dt);
        if(Director.IsValid()&&Director->IsSuspendedForStreamedBattle())return;
        if(Director.IsValid()&&Director->IsTacticalReady())
        {
            Treasure.Tick(Director.Get());Director->TreasureUiDiagnostics=Treasure.Diagnostics();
            ItemFx.Tick(Director.Get());Director->ItemFxUiDiagnostics=ItemFx.Diagnostics();ItemFx.CollectActiveSlots(Director->ItemFxActiveSlots);
            if(!Treasure.Modal()||LevelUp.Modal()){LevelUp.Tick(Director.Get());Director->LevelUpUiDiagnostics=LevelUp.Diagnostics();}
        }
        ObserveAudio();
        if(PendingRingInput&&Director.IsValid()&&!bRingCloseSoundSent&&Director->GetWorld()->GetTimeSeconds()>=RingCloseTime)
        {Cue(TEXT("ring_close"));bRingCloseSoundSent=true;}
        if(!PendingRingInput||!Director.IsValid()||Director->GetWorld()->GetTimeSeconds()<RingInputDue)return;
        FlushPendingRingInput();
    }
    bool HandleCastKey(FKey Key)
    {
        if(!Director.IsValid()||!Director->TacticalState)return false;
        const auto M=Director->TacticalState->GetObjectField(TEXT("source_menu"));
        if(!M->GetBoolField(TEXT("active"))||M->GetIntegerField(TEXT("page"))!=3)return false;
        const auto& Rows=M->GetArrayField(TEXT("rows"));TArray<int32> Indices;
        const bool Switch=Key==EKeys::Left||Key==EKeys::Right||Key==EKeys::Tab;
        if(Switch)
        {
            const bool NewTab=Key==EKeys::Tab?!Director->bCastSkillsTab:Key==EKeys::Right;
            if(NewTab!=Director->bCastSkillsTab)Cue(TEXT("tab"));Director->bCastSkillsTab=NewTab;
        }
        for(const auto& V:Rows)if(V->AsObject()->GetBoolField(TEXT("skill"))==Director->bCastSkillsTab)Indices.Add(V->AsObject()->GetIntegerField(TEXT("index")));
        if(Switch){if(Indices.Num())Director->TacticalMenuChoice(Indices[0],false);return true;}
        if(Key==EKeys::Up||Key==EKeys::Down)
        {
            if(Indices.Num()){int32 I=Indices.Find(M->GetIntegerField(TEXT("selected")));I=(FMath::Max(0,I)+(Key==EKeys::Up?-1:1)+Indices.Num())%Indices.Num();Director->TacticalMenuChoice(Indices[I],false);}
            return true;
        }
        if(Indices.IsEmpty()&&(Key==EKeys::Enter||Key==EKeys::SpaceBar)){Cue(TEXT("error"));return true;}return false;
    }
    virtual FReply OnKeyDown(const FGeometry&,const FKeyEvent& E)override
    {
        if(Director.IsValid())if(auto* GI=Director->GetGameInstance<UDragonGameInstance>())if(GI->PhaseBanner().BlocksFieldInput())return FReply::Handled();
        if(PendingRingInput)FlushPendingRingInput();
        LastHoveredHitIndex=INDEX_NONE;
        if(!LevelUp.Key(E.GetKey())&&!ItemFx.Key(E.GetKey())&&!Treasure.Key(E.GetKey())&&!BeginRingInput(E.GetKey())&&!HandleCastKey(E.GetKey())&&Director.IsValid())Director->TacticalKey(E.GetKey());
        return FReply::Handled();
    }
    virtual FReply OnMouseMove(const FGeometry& G,const FPointerEvent& E)override
    {
        if(PendingRingInput)return FReply::Handled();
        if(!Director.IsValid())return FReply::Unhandled();
        if(auto* GI=Director->GetGameInstance<UDragonGameInstance>())if(GI->PhaseBanner().BlocksFieldInput())return FReply::Handled();
        const FVector2D P=G.AbsoluteToLocal(E.GetScreenSpacePosition());
        const FVector2D RefP=P/(G.GetLocalSize().Y/1080.f);
        if(LevelUp.Pointer(RefP,false)||ItemFx.Pointer(RefP,false)||Treasure.Pointer(RefP,false))return FReply::Handled();
        // Batch 205: deduplicate hovered hit index so 1000-8000 Hz mouse jitter within the same
        // menu button triggers zero redundant TacticalMenuChoice / GetDiagnosticsJson round-trips.
        int32 CurPage=-1,CurSel=-1;
        FString CurGroup;
        bool bEndChoiceActive=false;
        if(Director->TacticalState)
        {
            const auto M=Director->TacticalState->GetObjectField(TEXT("source_menu"));
            const auto St=Director->TacticalState->GetObjectField(TEXT("story"));
            bEndChoiceActive=St->GetBoolField(TEXT("end_phase_choice_active"));
            if(bEndChoiceActive)
            {
                CurPage=-100;
                CurSel=St->GetIntegerField(TEXT("end_phase_choice_selected"));
            }
            else if(M->GetBoolField(TEXT("active")))
            {
                CurPage=M->GetIntegerField(TEXT("page"));
                CurSel=M->GetIntegerField(TEXT("selected"));
                CurGroup=M->GetStringField(TEXT("command_group"));
            }
        }
        for(const auto& H:Hits)if(H.Rect.ContainsPoint(P))
        {
            if(H.Index>=0)
            {
                const bool bSameHover=(H.Index==LastHoveredHitIndex && CurPage==LastHoveredMenuPage && CurGroup==LastHoveredMenuGroup && CurSel==H.Index);
                if(!bSameHover)
                {
                    LastHoveredHitIndex=H.Index;
                    LastHoveredMenuPage=CurPage;
                    LastHoveredMenuGroup=CurGroup;
                    Director->TacticalMenuChoice(H.Index,false);
                }
            }
            return FReply::Handled();
        }
        LastHoveredHitIndex=INDEX_NONE;
        return FReply::Unhandled();
    }
    virtual FReply OnMouseButtonDown(const FGeometry& G,const FPointerEvent& E)override
    {
        if(PendingRingInput)FlushPendingRingInput();
        LastHoveredHitIndex=INDEX_NONE;
        if(!Director.IsValid())return FReply::Unhandled();
        if(auto* GI=Director->GetGameInstance<UDragonGameInstance>())if(GI->PhaseBanner().BlocksFieldInput())return FReply::Handled();
        const FVector2D LocalP=G.AbsoluteToLocal(E.GetScreenSpacePosition());
        const FVector2D RefP=LocalP/(G.GetLocalSize().Y/1080.f);
        const bool bLeft=E.GetEffectingButton()==EKeys::LeftMouseButton,bRight=E.GetEffectingButton()==EKeys::RightMouseButton;
        if(LevelUp.Pointer(RefP,bLeft,bRight)||ItemFx.Pointer(RefP,bLeft,bRight)||Treasure.Pointer(RefP,bLeft,bRight))return FReply::Handled();
        if(bRight)
        {
            if(!BeginRingInput(EKeys::Escape))
            {
                bool bUseEscape=false;
                if(Director->TacticalState)
                {
                    const auto Menu=Director->TacticalState->GetObjectField(TEXT("source_menu"));
                    const auto Story=Director->TacticalState->GetObjectField(TEXT("story"));
                    bUseEscape=Menu->GetBoolField(TEXT("active")) || Story->GetBoolField(TEXT("end_phase_choice_active")) || Story->GetBoolField(TEXT("active"));
                }
                Director->TacticalKey(bUseEscape?EKeys::Escape:EKeys::BackSpace);
            }
            return FReply::Handled();
        }
        if(!bLeft)return FReply::Unhandled();
        FVector2D P=LocalP;
        for(const auto& H:Hits)if(H.Rect.ContainsPoint(P))
        {if(H.Index<0)HandleCastKey(H.Index==-11?EKeys::Right:EKeys::Left);else if(!BeginRingInput(EKeys::Enter,H.Index))Director->TacticalMenuChoice(H.Index,true);return FReply::Handled();}
        const auto D=Director->TacticalState;
        if(D)
        {
            const auto Menu=D->GetObjectField(TEXT("source_menu")),Story=D->GetObjectField(TEXT("story"));
            const bool bYesNo=(Menu->GetBoolField(TEXT("active"))&&Menu->GetIntegerField(TEXT("page"))==8)||Story->GetBoolField(TEXT("end_phase_choice_active"));
            if(bYesNo)return FReply::Handled();
            if(Menu->GetBoolField(TEXT("active")) || Story->GetBoolField(TEXT("dialog_visible")) || IsTacticalStoryCutscene(D))
            {Director->TacticalKey(EKeys::Enter);return FReply::Handled();}
        }
        FIntPoint Size=GEngine->GameViewport->Viewport->GetSizeXY();P*=FVector2D(Size)/G.GetLocalSize();
        Director->TacticalClick(P);return FReply::Handled();
    }
    virtual int32 OnPaint(const FPaintArgs&,const FGeometry& G,const FSlateRect&,FSlateWindowElementList& Out,int32 L,const FWidgetStyle&,bool)const override
    {
        Hits.Empty();if(!Director.IsValid())return L;
        auto* UI=Director->GetGameInstance()->GetSubsystem<UDragonUiResources>();
        if(!Director->IsTacticalReady())
        {
            const FString Err=!Director->TacticalError.IsEmpty()?Director->TacticalError:Director->GetGameInstance<UDragonGameInstance>()->FlowError;
            FDragonCanvas C(G,Out,L,UI);
            C.Rect(0,0,C.W,1080,FLinearColor::Black,0);
            if(!Director->IsFastBattleReturn() || !Err.IsEmpty())
            {
                const float X=(C.W-900)*.5f;
                C.Panel(TEXT("loading_panel"),X,420);
                C.Text(X+450,456,Err.IsEmpty()?TEXT("正在準備場景……"):TEXT("場景準備遇到問題"),32,C.RGB(244,248,255),true,false,.5);
                C.Text(X+450,536,Err.IsEmpty()?TEXT("載入人物、材質與地圖"):Err,18,C.RGB(150,166,196),false,false,.5);
            }
            return L+10;
        }
        auto D=Director->TacticalState;if(!D)return L;
        if(Director->GetGameInstance<UDragonGameInstance>()->MapEffectsBusy())
        {FDragonCanvas C(G,Out,L,UI);if(auto* Fx=Director->GetGameInstance<UDragonGameInstance>()->TurnPoisonBusy()?Director->TurnPoisonEffect():Director->MapSpell())Fx->Draw(C);return L+10;}
        if(IsTacticalStoryCutscene(D) || Director->IsRitualActive())return L;
        const float S=G.GetLocalSize().Y/1080.f,W=G.GetLocalSize().X/S;
        const FSlateBrush* White=FCoreStyle::Get().GetBrush("WhiteBrush");
        auto Geo=[&](float X,float Y,float BW,float BH){return G.ToPaintGeometry(FVector2D(BW*S,BH*S),FSlateLayoutTransform(FVector2D(X*S,Y*S)));};
        auto RGB=[](int32 R,int32 G,int32 B){return FLinearColor::FromSRGBColor(FColor(R,G,B));};
        const auto WhiteText=RGB(244,248,255),LabelColor=RGB(150,200,255),Green=RGB(150,236,150);
        float MenuOpacity=1,RowOpacity=1;
        auto Text=[&](float X,float Y,const FString& T,FLinearColor C=FLinearColor::White,int32 Size=24,bool Bold=false,bool Number=false,bool Right=false)
        {
            C.A*=MenuOpacity*RowOpacity;
            auto Font=Number?DragonFonts::Numeral(FMath::RoundToInt(Size*S*.75f)):DragonFonts::Text(FMath::RoundToInt(Size*S*.75f),Bold?2:0);
            const auto Metrics=FSlateApplication::Get().GetRenderer()->GetFontMeasureService();
            // PIL's CC 'la' anchor excludes hhea lineGap; Slate includes it (Hiragino: 500/1000 em).
            const float PixelEm=Font.Size*(4.f/3.f);
            Y+=(FMath::CeilToFloat(PixelEm*(Number?.921f:.88f))-Metrics->GetMaxCharacterHeight(Font)-Metrics->GetBaseline(Font))/S;
            if(Right)X-=FSlateApplication::Get().GetRenderer()->GetFontMeasureService()->Measure(T,Font).X/S;
            FSlateDrawElement::MakeText(Out,L+4,Geo(X+2,Y+2,W,80),T,Font,ESlateDrawEffect::None,FLinearColor(0,0,0,.67*C.A));
            FSlateDrawElement::MakeText(Out,L+5,Geo(X,Y,W,80),T,Font,ESlateDrawEffect::None,C);
        };
        auto Measure=[&](const FString& T,int32 Size,bool Bold=false,bool Number=false)
        {const auto Font=Number?DragonFonts::Numeral(FMath::RoundToInt(Size*S*.75f)):DragonFonts::Text(FMath::RoundToInt(Size*S*.75f),Bold?2:0);return FSlateApplication::Get().GetRenderer()->GetFontMeasureService()->Measure(T,Font).X/S;};
        auto Exact=[](const TSharedPtr<FJsonObject>& Obj,const TCHAR* Key)
        {return Obj->GetObjectField(TEXT("exact_numbers"))->GetStringField(Key);};
        auto FittedNumber=[&](float Right,float Y,const FString& Value,float Width,int32 Size,FLinearColor Color)
        {const int32 Fit=FMath::Max(8,FMath::FloorToInt(Size*FMath::Min(1.f,Width/FMath::Max(1.f,float(Measure(Value,Size,false,true))))));Text(Right,Y+(Size-Fit)*.5f,Value,Color,Fit,false,true,true);};
        auto Line=[&](float X,float Y,float X2,float Y2,float Thickness,FLinearColor C)
        {TArray<FVector2D> Points={FVector2D(X*S,Y*S),FVector2D(X2*S,Y2*S)};FSlateDrawElement::MakeLines(Out,L+3,G.ToPaintGeometry(),Points,ESlateDrawEffect::None,C,true,Thickness*S);};
        auto Diamond=[&](float X,float Y,float Radius,FLinearColor C)
        {TArray<FVector2D> P={{(X-Radius)*S,Y*S},{X*S,(Y-Radius)*S},{(X+Radius)*S,Y*S},{X*S,(Y+Radius)*S},{(X-Radius)*S,Y*S}};FSlateDrawElement::MakeLines(Out,L+3,G.ToPaintGeometry(),P,ESlateDrawEffect::None,C,true,1.4f*S);};
        auto Art=[&](const FString& Key,float X,float Y,float Scale=1.f,int32 Layer=1)
        {if(const auto* B=UI->ThemeBrush(Key))FSlateDrawElement::MakeBox(Out,L+Layer,Geo(X,Y,B->ImageSize.X*Scale,B->ImageSize.Y*Scale),B,ESlateDrawEffect::None,FLinearColor(1,1,1,MenuOpacity*RowOpacity));};
        auto Panel=[&](const FString& Key,float X,float Y){Art(Key,X-39,Y-39);};
        auto Bar=[&](const FString& Key,float X,float Y,float Value,float Max,float Scale=1.f)
        {
            Art(Key+TEXT("_empty"),X,Y,Scale,3);
            if(const auto* B=UI->ThemeBrush(Key+TEXT("_full")))
            {
                const float Frac=Max>0?FMath::Clamp(Value/Max,0.f,1.f):0;
                Out.PushClip(FSlateClippingZone(G.ToPaintGeometry(FVector2D(294*S*Frac*Scale,13*S*Scale),FSlateLayoutTransform(FVector2D(X*S,Y*S)))));
                Art(Key+TEXT("_full"),X,Y,Scale,4);Out.PopClip();
            }
        };
        auto Hit=[&](float X,float Y,float BW,float BH,int32 I){Hits.Add({FSlateRect(X*S,Y*S,(X+BW)*S,(Y+BH)*S),I});};
        const float Now=Director->GetWorld()->GetTimeSeconds();
        auto Button=[&](float CX,float CY,int32 Id,bool Enabled,bool Selected,int32 Index,float Scale=1.f,float Alpha=1.f,int32 Frame=0)
        {
            if(const auto* B=UI->CommandBrush(Id,Enabled,Selected,Frame))
            {
                const FVector2D Size=B->ImageSize*.5f*Scale;
                FSlateDrawElement::MakeBox(Out,L+7,Geo(CX-Size.X*.5f,CY-Size.Y*.5f,Size.X,Size.Y),B,ESlateDrawEffect::None,FLinearColor(1,1,1,Alpha));
                if(Enabled)Hit(CX-Size.X*.5f,CY-Size.Y*.5f,Size.X,Size.Y,Index);
            }
        };
        const auto Cursor=D->GetObjectField(TEXT("cursor"));
        const FVector2D SP=Director->TacticalGridScreen(Cursor->GetNumberField(TEXT("x")),Cursor->GetNumberField(TEXT("y")));
        const FVector2D VS(GEngine->GameViewport->Viewport->GetSizeXY());
        const FVector2D CP=SP/VS*G.GetLocalSize()/S;
        TSharedPtr<FJsonObject> Hovered;
        for(const auto& V:D->GetArrayField(TEXT("units")))
        {
            const auto U=V->AsObject(),C=U->GetObjectField(TEXT("cell"));
            if(U->GetBoolField(TEXT("alive")) && C->GetIntegerField(TEXT("x"))==Cursor->GetIntegerField(TEXT("x")) && C->GetIntegerField(TEXT("y"))==Cursor->GetIntegerField(TEXT("y"))){Hovered=U;break;}
        }
        const auto Field=D->GetObjectField(TEXT("field_presentation"));
        const auto TreasureMenu=Treasure.InventoryView();
        const auto Menu=TreasureMenu?TreasureMenu:D->GetObjectField(TEXT("source_menu"));
        const int32 CurrentPage=Menu->GetBoolField(TEXT("active"))?Menu->GetIntegerField(TEXT("page")):0;
        auto* GI=Director->GetGameInstance<UDragonGameInstance>();
        const bool bPhaseVisual=GI&&GI->PhaseBanner().VisualActive();
        const bool FullPanel=Treasure.Modal()||LevelUp.Modal()||ItemFx.Modal()||(CurrentPage>=2 && CurrentPage!=3)||D->GetObjectField(TEXT("story"))->GetBoolField(TEXT("dialog_visible"));
        if(!FullPanel && !bPhaseVisual && GI)
        {
            FDragonCanvas HudTurnCanvas(G,Out,L,UI);
            GI->PhaseBanner().DrawHudTurnBadge(HudTurnCanvas);
        }
        if(!FullPanel && !bPhaseVisual && D->GetBoolField(TEXT("field_unit_info")) && Field->GetBoolField(TEXT("hud_visible")))
        {
            if(Hovered && CurrentPage!=3)
            {
                auto U=Hovered;Panel(TEXT("unit_panel"),30,26);
                if(U->GetIntegerField(TEXT("camp"))==0)
                {
                    Text(52,28,UI->String(U->GetIntegerField(TEXT("name_sid"))),WhiteText,34,true);
                    Text(382,35,TEXT("LV"),LabelColor,20,false,true);FittedNumber(456,26,Exact(U,TEXT("level")),46,34,WhiteText);
                    for(int32 I=0;I<2;++I)
                    {
                        const bool MP=I==1;const double V=U->GetNumberField(MP?TEXT("mp"):TEXT("hp")),Max=U->GetNumberField(MP?TEXT("max_mp"):TEXT("max_hp"));
                        const float Y=68+I*27;Text(52,Y-2,MP?TEXT("MP"):TEXT("HP"),LabelColor,20,false,true);
                        Bar(MP?TEXT("mp"):TEXT("hp"),96,Y+5,V,Max);FittedNumber(456,Y-5,Exact(U,MP?TEXT("mp"):TEXT("hp")),74,26,V==Max?WhiteText:Green);
                    }
                    const float EY=122;
                    Text(52,EY-2,TEXT("EX"),LabelColor,20,false,true);
                    Bar(TEXT("exp"),96,EY+5,U->GetNumberField(TEXT("experience")),100.f);
                    FittedNumber(456,EY-5,Exact(U,TEXT("experience")),74,26,RGB(162,218,255));
                }
                else
                {
                    Text(52,40,UI->String(U->GetIntegerField(TEXT("name_sid"))),WhiteText,36,true);
                    Text(382,48,TEXT("LV"),LabelColor,22,false,true);FittedNumber(456,38,Exact(U,TEXT("level")),46,38,WhiteText);
                    for(int32 I=0;I<2;++I)
                    {
                        const bool MP=I==1;const double V=U->GetNumberField(MP?TEXT("mp"):TEXT("hp")),Max=U->GetNumberField(MP?TEXT("max_mp"):TEXT("max_hp"));
                        const float Y=88+I*30;Text(52,Y-2,MP?TEXT("MP"):TEXT("HP"),LabelColor,22,false,true);
                        Bar(MP?TEXT("mp"):TEXT("hp"),96,Y+6,V,Max);FittedNumber(456,Y-6,Exact(U,MP?TEXT("mp"):TEXT("hp")),74,30,V==Max?WhiteText:Green);
                    }
                }
            }
            const bool Right=(CP.X<W*.3f && CP.Y>648) || CurrentPage==3;const float X=Right?W-310:30,Y=922;
            Panel(TEXT("terrain_panel"),X,Y);
            if(const auto* B=Director->TerrainPreviewBrush())FSlateDrawElement::MakeBox(Out,L+3,Geo(X+16,Y+16,96,96),B);
            for(int32 I=0;I<2;++I)
            {
                int32 V=0;Field->TryGetNumberField(I?TEXT("defense_percent"):TEXT("attack_percent"),V);
                Text(X+138,Y+26+44*I,I?TEXT("D"):TEXT("A"),LabelColor,26,false,true);
                Text(X+262,Y+22+44*I,FString::Printf(TEXT("%s%d%%"),V>=0?TEXT("+"):TEXT("−"),FMath::Abs(V)),V>=0?WhiteText:RGB(255,150,150),32,false,true,true);
            }
            if(Hovered)
            {
                FSlateDrawElement::MakeBox(Out,L+4,Geo(X+16,Y+86,96,26),White,ESlateDrawEffect::None,FLinearColor(.001,.003,.01,.75));
                Text(X+22,Y+88,TEXT("HP"),LabelColor,16,false,true);
                FittedNumber(X+106,Y+85,Exact(Hovered,TEXT("hp")),55,22,Exact(Hovered,TEXT("hp"))==Exact(Hovered,TEXT("max_hp"))?WhiteText:Green);
            }
        }
        if(Menu->GetBoolField(TEXT("active")))
        {
            const int32 Page=Menu->GetIntegerField(TEXT("page")),Sel=TreasureMenu&&!Treasure.InventoryInteractive()?-1:Menu->GetIntegerField(TEXT("selected"));
            const auto& Rows=Menu->GetArrayField(TEXT("rows"));
            if(Page==1)
            {
                const FString Group=Menu->GetStringField(TEXT("command_group"));
                if(Group!=LastRingGroup || !bRingVisible){RingOpenTime=Now;SelectionTime=Now;LastRingGroup=Group;}
                if(Sel!=LastSelection){SelectionTime=Now;LastSelection=Sel;}bRingVisible=true;
                const FVector2D Center=Hovered?Director->TacticalUnitScreen(Hovered->GetIntegerField(TEXT("slot")))/VS*G.GetLocalSize()/S:CP;
                const FVector2D A(FMath::Clamp(Center.X,205.f,W-205.f),FMath::Clamp(Center.Y,205.f,810.f));
                const FVector2D Off[4]={{0,-131},{-131,0},{131,0},{0,128}};
                auto Back=[](float V){const float X=FMath::Clamp(V,0.f,1.f)-1;return 1+2.9f*X*X*X+1.9f*X*X;};
                const bool Closing=PendingRingInput&&Now>=RingCloseTime;
                for(const auto& V:Rows)
                {
                    const auto R=V->AsObject();const int32 I=R->GetIntegerField(TEXT("index"));if(I>=4)continue;
                    const float K=Closing?1-FMath::Square(FMath::Clamp((Now-RingCloseTime-.006f*I)/.055f,0.f,1.f)):Back((Now-RingOpenTime-.04f*I)/.26f);if(K<=.001f)continue;
                    const bool Selected=I==Sel&&!Closing;const float Elapsed=Now-FMath::Max(SelectionTime,RingOpenTime+.2f);
                    float Scale=Selected?(Elapsed>=0 && Elapsed<.16f?1.06f+.1f*FMath::Sin(PI*Elapsed/.16f):1.06f):1;
                    const float PressElapsed=Now-RingPressTime;
                    if(Selected&&PendingRingInput&&RingPressTime>=0&&PressElapsed<.04f)Scale*=1-.1f*FMath::Sin(PI*PressElapsed/.04f);
                    const int32 Frame=FMath::FloorToInt(FMath::Max(0.f,Elapsed)/(2.f*65536.f/1193182.f))%4;
                    Button(A.X+Off[I].X*K,A.Y+Off[I].Y*K,R->GetIntegerField(TEXT("id")),R->GetBoolField(TEXT("enabled")),Selected,I,Scale*FMath::Max(.35f,K),FMath::Min(1.f,K*1.6f),Frame);
                    if(Selected && K>.9f)if(const auto* B=UI->CommandLabelBrush(R->GetIntegerField(TEXT("id"))))
                        FSlateDrawElement::MakeBox(Out,L+8,Geo(A.X-B->ImageSize.X*.5f,A.Y+220-B->ImageSize.Y*.5f,B->ImageSize.X,B->ImageSize.Y),B,ESlateDrawEffect::None,FLinearColor(1,1,1,FMath::Clamp((Now-SelectionTime)/.12f+.35f,0.f,1.f)));
                }
            }
            else if(Page==8)
            {bRingVisible=false;}
            else if(Page==7)
            {
                bRingVisible=false;
                FSlateDrawElement::MakeBox(Out,L,Geo(0,0,W,1080),White,ESlateDrawEffect::None,FLinearColor(0,0,0,.58));
                const float X=(W-1120)*.5f,Y=190;Panel(TEXT("conditions_panel"),X,Y);
                const int32 Ch=D->GetIntegerField(TEXT("chapter"));
                FString Chapter=Ch>1?UI->String(513+Ch).Replace(TEXT("　"),TEXT("")):TEXT("");
                Text(X+64,Y+40,Chapter,WhiteText,56,true);
                Text(X+92+Measure(Chapter,56,true),Y+56,UI->String(549+Ch),LabelColor,38);
                const FString Turn=FString::Printf(TEXT("%02d"),D->GetIntegerField(TEXT("turn")));
                Text(X+1056,Y+28,Turn,WhiteText,68,false,true,true);
                Text(X+1038-Measure(Turn,68,false,true),Y+56,TEXT("TURN"),LabelColor,30,false,true,true);
                Art(TEXT("conditions_divider"),X+44-39,Y+142-39);
                for(int32 I=0;I<2;++I)
                {
                    const float HY=Y+172+I*168;const auto C=I?RGB(255,150,130):RGB(255,214,110);
                    const FString Head=I?TEXT("失敗條件"):TEXT("勝利條件");
                    Text(X+94,HY,Head,C,34,true);
                    Diamond(X+73,HY+21,9,C);Diamond(X+133+Measure(Head,34,true),HY+21,9,C);
                    TArray<FString> Lines;UI->String(Menu->GetIntegerField(I?TEXT("defeat_sid"):TEXT("victory_sid"))).ParseIntoArrayLines(Lines,false);
                    int32 Row=0;for(const auto& Paragraph:Lines)for(int32 J=0;J<Paragraph.Len();J+=15)Text(X+118,HY+58+74*Row++,Paragraph.Mid(J,15),WhiteText,58);
                }
                Art(TEXT("conditions_divider"),X+44-39,Y+528-39);
                const int32 Camps[3]={2,0,1};const TCHAR* Kinds[3]={TEXT("enemy"),TEXT("friend"),TEXT("npc")};
                const TCHAR* Labels[3]={TEXT("ENEMY"),TEXT("FRIEND"),TEXT("NPC")};
                for(int32 I=0;I<3;++I)
                {
                    const float CX=X+64+238*I;const FString Key=FString(TEXT("camp_"))+Kinds[I];
                    const auto* B=UI->ThemeBrush(Key);const float EW=B?B->ImageSize.X*58.f/84.f:58;
                    Art(Key,CX,Y+572,58.f/84.f,3);
                    Text(CX+EW+16,Y+562,Labels[I],LabelColor,26,false,true);
                    Text(CX+EW+16,Y+590,FString::Printf(TEXT("%02d"),int32(Menu->GetArrayField(TEXT("camp_counts"))[Camps[I]]->AsNumber())),WhiteText,58,false,true);
                }
                const FString Gold=D->GetStringField(TEXT("gold_exact"));
                Art(TEXT("coin"),X+1016-FMath::Min(208.f,float(Measure(Gold,58,false,true)))-68,Y+592,1,3);
                FittedNumber(X+1016,Y+590,Gold,208,58,RGB(255,214,110));
                Text(X+1056,Y+608,TEXT("元"),LabelColor,32,false,false,true);
            }
            else if(Page==2 || Page==4 || Page==5 || Page==10)
            {
                bRingVisible=false;
                MenuOpacity=TreasureMenu?Treasure.InventoryAlpha():1;
                FSlateDrawElement::MakeBox(Out,L,Geo(0,0,W,1080),White,ESlateDrawEffect::None,FLinearColor(0,0,0,.58*MenuOpacity));
                Panel(TEXT("info_panel"),40,40);
                // CC info_video.BLINK: original accepted portrait cycle, including promoted forms.
                static const float Durations[]={1.428f,.110f,.989f,.110f,2.417f,.110f,1.099f,.110f,3.515f,.110f};
                float BT=FMath::Fmod(Now+(Menu->GetIntegerField(TEXT("unit_name_sid"))-1)*.7f,9.998f);bool Closed=false;
                for(int32 I=0;I<10;++I){if(BT<Durations[I]){Closed=I%2!=0;break;}BT-=Durations[I];}
                if(const auto* B=UI->InformationPortrait(Closed))FSlateDrawElement::MakeBox(Out,L+2,Geo(40,40,560,1000),B,ESlateDrawEffect::None,FLinearColor(1,1,1,MenuOpacity));
                const FString Camp=Menu->GetIntegerField(TEXT("unit_camp"))==2?TEXT("camp_enemy"):TEXT("camp_friend");
                const auto* Emblem=UI->ThemeBrush(Camp);Art(Camp,644,72,1,3);
                const float NX=644+(Emblem?Emblem->ImageSize.X:84)+26;
                const FString Name=UI->String(Menu->GetIntegerField(TEXT("unit_name_sid"))),Race=UI->String(Menu->GetIntegerField(TEXT("unit_race_sid")));
                Text(NX,70,Name,WhiteText,56,true);
                const float RX=NX+Measure(Name,56,true)+34;Text(RX,90,Race,LabelColor,34);
                Text(RX+Measure(Race,34)+26,90,UI->String(Menu->GetIntegerField(TEXT("unit_job_sid"))),LabelColor,34);
                Art(TEXT("info_divider"),605,145);
                const auto& Status=Menu->GetArrayField(TEXT("unit_status"));
                auto Stat=[&](float X,float Y,const TCHAR* Label,const TCHAR* Key,int32 Buff=-1)
                {
                    Text(X,Y+8,Label,LabelColor,30,false,true);
                    FittedNumber(X+150,Y-2,Exact(Menu,Key),86,46,Buff>=0&&Status[Buff]->AsNumber()>0?RGB(255,214,110):WhiteText);
                };
                Stat(644,214,TEXT("LV"),TEXT("unit_level"));Stat(644,276,TEXT("EX"),TEXT("unit_experience"));Stat(644,338,TEXT("MV"),TEXT("unit_move"));
                Stat(844,214,TEXT("AP"),TEXT("unit_attack"),0);Stat(844,276,TEXT("DP"),TEXT("unit_defense"),1);
                Stat(1044,214,TEXT("DX"),TEXT("unit_dexterity"));Stat(1044,276,TEXT("HIT"),TEXT("unit_hit"),2);Stat(1044,338,TEXT("EV"),TEXT("unit_evade"),2);
                const bool bFriendInfo=Menu->GetIntegerField(TEXT("unit_camp"))==0;
                const int32 BarRows=bFriendInfo?3:2;
                for(int32 I=0;I<BarRows;++I)
                {
                    const float Y=214+I*(bFriendInfo?62:78);
                    if(I<2)
                    {
                        const double V=Menu->GetNumberField(I?TEXT("unit_mp"):TEXT("unit_hp")),Max=Menu->GetNumberField(I?TEXT("unit_max_mp"):TEXT("unit_max_hp"));
                        Text(1264,Y+8,I?TEXT("MP"):TEXT("HP"),LabelColor,30,false,true);
                        Bar(I?TEXT("mp"):TEXT("hp"),1334,Y+24,V,Max,248.f/280.f);
                        const FString MaxText=TEXT("/ ")+Exact(Menu,I?TEXT("unit_max_mp"):TEXT("unit_max_hp"));
                        const float MaxWidth=FMath::Min(118.f,float(Measure(MaxText,30,false,true)));
                        FittedNumber(1836,Y+8,MaxText,118,30,RGB(190,205,230));
                        FittedNumber(1826-MaxWidth,Y-2,Exact(Menu,I?TEXT("unit_mp"):TEXT("unit_hp")),230-MaxWidth,46,V==Max?WhiteText:Green);
                    }
                    else
                    {
                        const double ExpV=Menu->GetNumberField(TEXT("unit_experience"));
                        Text(1264,Y+8,TEXT("EX"),LabelColor,30,false,true);
                        Bar(TEXT("exp"),1334,Y+24,ExpV,100.f,248.f/280.f);
                        const FString MaxText=TEXT("/ 100");
                        const float MaxWidth=FMath::Min(118.f,float(Measure(MaxText,30,false,true)));
                        FittedNumber(1836,Y+8,MaxText,118,30,RGB(190,205,230));
                        FittedNumber(1826-MaxWidth,Y-2,Exact(Menu,TEXT("unit_experience")),230-MaxWidth,46,RGB(162,218,255));
                    }
                }
                const TCHAR* StatusNames[3]={TEXT("poison"),TEXT("paralyze"),TEXT("forbid")};
                for(int32 I=0;I<3;++I)if(Status[I+3]->AsNumber()>0)Art(FString(TEXT("tile_"))+StatusNames[I],844+62*I,336,52.f/62.f,3);
                Art(TEXT("info_divider"),605,393);Text(644,456,Page==5?TEXT("法術"):TEXT("道具"),WhiteText,42,true);
                if(Page==2)
                {
                    static const TCHAR* Captions[]={TEXT("使用"),TEXT("交給"),TEXT("裝備"),TEXT("丟棄"),TEXT("交換")};
                    const int32 Purpose=FMath::Clamp(Menu->GetIntegerField(TEXT("inventory_purpose")),0,4);
                    FString BadgeText=TreasureMenu?Treasure.InventoryCaption():FString(Captions[Purpose]);
                    FString SubPrompt=TreasureMenu?Treasure.InventorySubPrompt():FString();
                    FString NewTileKey=TreasureMenu?Treasure.NewItemTileKey():FString();
                    const TSharedPtr<FJsonObject>* GivePtr=nullptr;
                    if(!TreasureMenu && Purpose==4 && D->TryGetObjectField(TEXT("player_give_info"),GivePtr) && GivePtr && (*GivePtr).IsValid() && (*GivePtr)->GetBoolField(TEXT("active")))
                    {
                        const int32 GiveId=(*GivePtr)->GetIntegerField(TEXT("item_id"));
                        const FString GiveName=UI->ItemName(GiveId);
                        if(!GiveName.IsEmpty())BadgeText=TEXT("交換：")+GiveName;
                        FString GiveStat,GiveKind;int32 GiveAmt=0;
                        (*GivePtr)->TryGetStringField(TEXT("item_stat"),GiveStat);
                        (*GivePtr)->TryGetStringField(TEXT("item_kind"),GiveKind);
                        (*GivePtr)->TryGetNumberField(TEXT("item_amount"),GiveAmt);
                        const FString StatPart=!GiveStat.IsEmpty()?FString::Printf(TEXT("（%s %d）"),*GiveStat,GiveAmt):FString();
                        SubPrompt=FString::Printf(TEXT("對方已滿（8/8） · 交給：%s%s · 選一件交換回交（Esc 取消）"),*GiveName,*StatPart);
                        if(!GiveKind.IsEmpty())NewTileKey=TEXT("tile_")+GiveKind;
                    }
                    if(!BadgeText.IsEmpty())
                    {
                        const float TextW=float(Measure(BadgeText,34,true));
                        const float BW=FMath::Max(136.f,TextW+72.f),BH=62.f,BX=1836.f-BW,BY=66.f;
                        FSlateDrawElement::MakeBox(Out,L+2,Geo(BX,BY,BW,BH),White,ESlateDrawEffect::None,FLinearColor(.002f,.006f,.025f,.72f*MenuOpacity));
                        const FLinearColor EdgeC(0.68f,0.85f,1.f,0.86f*MenuOpacity);
                        Line(BX,BY,BX+BW,BY,1.5f,EdgeC);
                        Line(BX,BY+BH,BX+BW,BY+BH,1.5f,EdgeC);
                        Diamond(BX,BY,4.5f,EdgeC);Diamond(BX+BW,BY,4.5f,EdgeC);
                        Text(BX+(BW-TextW)*.5f,BY+14.f,BadgeText,WhiteText,34,true);
                    }
                    if(!SubPrompt.IsEmpty())
                    {
                        Text(1836,462,SubPrompt,LabelColor,26,true,false,true);
                        if(!NewTileKey.IsEmpty())
                        {
                            const float PromptW=float(Measure(SubPrompt,26,true));
                            Art(NewTileKey,1836.f-PromptW-56.f,452.f,44.f/62.f,3);
                        }
                    }
                    else
                    {
                        Text(1836,456,BadgeText,LabelColor,34,true,false,true);
                    }
                }
                const bool Spells=Page==5;const float CW=Spells?400:600;
                for(const auto& V:Rows)
                {
                    const auto R=V->AsObject();const int32 I=R->GetIntegerField(TEXT("index")),Id=R->GetIntegerField(TEXT("id"));
                    RowOpacity=TreasureMenu?Treasure.RowAlpha(I):1;
                    const float X=664+(I/4)*CW,Y=530+(I%4)*108;const bool Selected=Page==2 && I==Sel,Enabled=Page!=2||R->GetBoolField(TEXT("enabled"));
                    if(Selected)Art(Spells?TEXT("selection_spells"):TEXT("selection_items"),X-24-39,Y-6-39,1,3);
                    const auto C=Enabled?(Selected?WhiteText:RGB(214,226,246)):RGB(120,132,156);
                    if(Spells)
                    {
                        Text(X,Y+14,UI->SpellName(Id),C,40);Text(X+200,Y+22,TEXT("−MP"),LabelColor,30,false,true);
                        Text(X+350,Y+8,FString::FromInt(R->GetIntegerField(TEXT("mp_cost"))),WhiteText,46,false,true,true);
                    }
                    else
                    {
                        Art(TEXT("tile_")+R->GetStringField(TEXT("kind"))+((R->GetIntegerField(TEXT("flags"))&0x40)?TEXT("_equipped"):TEXT("")),X,Y+6,1,3);
                        Text(X+92,Y+14,UI->ItemName(Id),C,40);
                        const FString Lab=R->GetStringField(TEXT("stat"));
                        if(!Lab.IsEmpty()){Text(X+360,Y+22,Lab,LabelColor,30,false,true);Text(X+540,Y+8,FString::FromInt(R->GetIntegerField(TEXT("amount"))),C,46,false,true,true);}
                    }
                    if(Page==2)Hit(X-24,Y-6,CW-30,90,I);
                }
                MenuOpacity=RowOpacity=1;
            }
            else if(Page==3)
            {
                bRingVisible=false;
                TArray<TSharedPtr<FJsonObject>> Entries;int32 Spells=0,Skills=0;
                for(const auto& V:Rows){const auto R=V->AsObject();const bool Skill=R->GetBoolField(TEXT("skill"));if(Skill)++Skills;else ++Spells;if(Skill==Director->bCastSkillsTab)Entries.Add(R);}
                const int32 RowCount=FMath::Clamp(FMath::Max(Spells,Skills),0,12);const float Height=76+RowCount*58+128;
                const FVector2D Center=Director->TacticalUnitScreen(Menu->GetIntegerField(TEXT("runtime_slot")))/VS*G.GetLocalSize()/S;
                const float X=FMath::Clamp(Center.X-650,30.f,W-530.f),Y=FMath::Clamp(Center.Y-Height*.5f,30.f,1050.f-Height);
                Panel(FString::Printf(TEXT("cast_panel_%d"),RowCount),X,Y);
                Text(X+24,Y+(Director->bCastSkillsTab?20:16),TEXT("法術"),Director->bCastSkillsTab?LabelColor:WhiteText,Director->bCastSkillsTab?30:34,!Director->bCastSkillsTab);
                Text(X+126,Y+(Director->bCastSkillsTab?16:20),TEXT("技能"),Director->bCastSkillsTab?WhiteText:LabelColor,Director->bCastSkillsTab?34:30,Director->bCastSkillsTab);
                const float TX=X+(Director->bCastSkillsTab?126:24);Line(TX,Y+60,TX+68,Y+60,2,RGB(180,222,255));
                Hit(X+16,Y+8,96,62,-10);Hit(X+118,Y+8,96,62,-11);
                const double MP=Menu->GetNumberField(TEXT("unit_mp")),Max=Menu->GetNumberField(TEXT("unit_max_mp"));
                const FString MaxText=TEXT("/ ")+Exact(Menu,TEXT("unit_max_mp")),MPText=Exact(Menu,TEXT("unit_mp"));
                FittedNumber(X+476,Y+26,MaxText,90,22,RGB(190,205,230));
                const float MX=X+468-FMath::Min(90.f,float(Measure(MaxText,22,false,true)));FittedNumber(MX,Y+16,MPText,90,34,MP==Max?WhiteText:Green);
                Text(MX-12-FMath::Min(90.f,float(Measure(MPText,34,false,true))),Y+26,TEXT("MP"),LabelColor,24,false,true,true);
                TSharedPtr<FJsonObject> Chosen;
                for(int32 I=0;I<Entries.Num()&&I<RowCount;++I)
                {
                    const auto R=Entries[I];const int32 Index=R->GetIntegerField(TEXT("index")),Cost=R->GetIntegerField(TEXT("mp_cost"));
                    const float RY=Y+84+I*58;const bool Enabled=Cost<=MP;
                    if(Index==Sel){Chosen=R;Art(TEXT("selection_cast"),X+14-39,RY-4-39,1,3);}
                    Text(X+34,RY+4,UI->SpellName(R->GetIntegerField(TEXT("id"))),Enabled?(Index==Sel?WhiteText:RGB(214,226,246)):RGB(120,132,156),34);
                    Text(X+380,RY+12,TEXT("−MP"),Enabled?LabelColor:RGB(120,132,156),24,false,true);
                    Text(X+474,RY+2,FString::FromInt(Cost),Enabled?WhiteText:RGB(255,130,130),36,false,true,true);
                    Hit(X+14,RY-4,472,50,Index);
                }
                const float DY=Y+98+RowCount*58;Art(TEXT("cast_divider"),X+24-39,DY-39);
                if(Chosen)
                {
                    const bool Enemy=Chosen->GetBoolField(TEXT("enemy"));const int32 Dist=Chosen->GetIntegerField(TEXT("distance")),Area=Chosen->GetIntegerField(TEXT("area")),Power=Chosen->GetIntegerField(TEXT("damage")),Id=Chosen->GetIntegerField(TEXT("id"));
                    const FString Range=Dist?FString::Printf(TEXT("射程 %d"),Dist):TEXT("自身");
                    const FString AreaText=Chosen->GetBoolField(TEXT("line"))?TEXT("直線"):Area?FString::Printf(TEXT("範圍 半徑 %d"),Area):TEXT("單體");
                    Text(X+24,DY+16,FString(Enemy?TEXT("對敵"):TEXT("對己"))+TEXT(" · ")+Range+TEXT(" · ")+AreaText,LabelColor,26);
                    FString Effect;
                    if(Power){Effect=FString(Enemy?TEXT("威力 "):TEXT("回復 "))+FString::FromInt(Power);if(Enemy&&Chosen->GetIntegerField(TEXT("hit")))Effect+=FString::Printf(TEXT("　命中 %d%%"),Chosen->GetIntegerField(TEXT("hit")));}
                    else if(Id==24 || (Id>=28&&Id<=30))Effect=TEXT("劍技 · 威力看攻擊力");
                    else if(Id>=32&&Id<=35)Effect=TEXT("召喚");
                    else{const TMap<int32,FString> Effects={{17,TEXT("攻擊上升")},{18,TEXT("防禦上升")},{19,TEXT("速度上升")},{20,TEXT("解毒")},{21,TEXT("解除麻痺")},{22,TEXT("封印法術")},{23,TEXT("傳送")},{25,TEXT("再行動")},{26,TEXT("中毒")},{27,TEXT("麻痺")}};if(const auto* E=Effects.Find(Id))Effect=*E;}
                    Text(X+24,DY+58,Effect,WhiteText,30,true);
                }
            }
            else if(Page==6)
            {
                bRingVisible=false;const float Y=1080-572;
                Art(TEXT("save_panel"),-14,Y);const bool Save=Menu->GetBoolField(TEXT("saving"));
                Text(76,Y+62,Save?TEXT("戰場記錄"):TEXT("戰場讀取"),WhiteText,44,true);
                Text(286,Y+74,Save?TEXT("選擇要記錄的戰場槽位（獨立 4 槽位）"):TEXT("選擇要讀取的戰場記錄（獨立 4 槽位）"),RGB(150,166,196),28);
                Line(76,Y+120,252,Y+120,2,RGB(180,222,255));
                for(const auto& V:Rows)
                {
                    const auto R=V->AsObject();const int32 I=R->GetIntegerField(TEXT("index")),Ch=R->GetIntegerField(TEXT("chapter")),Turn=R->GetIntegerField(TEXT("turn"));
                    const bool Occupied=R->GetBoolField(TEXT("occupied"));const float RY=Y+134+104*I;
                    if(I==Sel)Art(TEXT("selection_slot"),76-39,RY-6-39,1,3);
                    Text(126,RY+14,FString::FromInt(I+1),I==Sel?RGB(255,214,110):LabelColor,56,false,true,true);
                    if(Occupied)
                    {
                        Art(FString::Printf(TEXT("chapter_thumb_%d"),Ch),160,RY+2,1,3);
                        const FString ChTurn=(Ch>1?UI->String(513+Ch).Replace(TEXT("　"),TEXT("")):TEXT("第一章"))+(Turn>0?FString::Printf(TEXT(" · 第 %d 回合"),Turn):FString());
                        Text(360,RY+4,ChTurn,LabelColor,30);
                        Text(360,RY+40,UI->String(549+Ch),I==Sel?WhiteText:RGB(220,230,246),46,true);
                        const FString Diff=R->GetStringField(TEXT("difficulty")),ModeLabel=R->GetStringField(TEXT("mode"));
                        if(!ModeLabel.IsEmpty())Text(1610,RY+30,ModeLabel+TEXT("模式"),Diff==TEXT("easy")?RGB(255,214,110):Diff==TEXT("beginner")?RGB(150,236,170):LabelColor,28,true,false,true);
                        Text(1830,RY+30,R->GetStringField(TEXT("modified")),RGB(170,186,214),32,false,true,true);
                    }
                    else
                    {
                        FSlateDrawElement::MakeBox(Out,L+3,Geo(160,RY+2,150,84),White,ESlateDrawEffect::None,RGB(6,14,34));
                        Text(360,RY+22,UI->String(514).Replace(TEXT("<"),TEXT("")).Replace(TEXT(">"),TEXT("")),RGB(130,146,176),40);
                    }
                    Line(160,RY+2,310,RY+2,1.2,LabelColor*.5f);Line(310,RY+2,310,RY+86,1.2,LabelColor*.5f);
                    Line(310,RY+86,160,RY+86,1.2,LabelColor*.5f);Line(160,RY+86,160,RY+2,1.2,LabelColor*.5f);
                    Hit(76,RY-6,1780,92,I);
                }
            }
            LastPage=Page;
        }
        if(!Menu->GetBoolField(TEXT("active"))){bRingVisible=false;LastPage=-1;}
        const auto StoryObj=D->GetObjectField(TEXT("story"));
        const bool bMenuYesNo=Menu->GetBoolField(TEXT("active"))&&Menu->GetIntegerField(TEXT("page"))==8;
        const bool bEndPhaseChoice=StoryObj->GetBoolField(TEXT("end_phase_choice_active"));
        if(bMenuYesNo || bEndPhaseChoice)
        {
            const int32 YesNoSel=bEndPhaseChoice?StoryObj->GetIntegerField(TEXT("end_phase_choice_selected")):Menu->GetIntegerField(TEXT("selected"));
            if(!bYesNoVisible){YesNoOpenTime=Now;YesNoSelectTime=Now;LastYesNoSel=YesNoSel;bYesNoVisible=true;}
            if(YesNoSel!=LastYesNoSel){YesNoSelectTime=Now;LastYesNoSel=YesNoSel;}
            auto Back=[](float V){const float X=FMath::Clamp(V,0.f,1.f)-1;return 1+2.9f*X*X*X+1.9f*X*X;};
            for(int32 I=0;I<2;++I)
            {
                const float K=Back((Now-YesNoOpenTime-.04f*I)/.22f);if(K<=.001f)continue;
                const bool Selected=(YesNoSel==I);
                const float Elapsed=Now-FMath::Max(YesNoSelectTime,YesNoOpenTime+.16f);
                const float Scale=Selected?(Elapsed>=0&&Elapsed<.16f?1.06f+.1f*FMath::Sin(PI*Elapsed/.16f):1.06f):1.f;
                const int32 Frame=Selected?(FMath::FloorToInt(FMath::Max(0.f,Now-YesNoOpenTime)/(2.f*65536.f/1193182.f))%4):0;
                Button(I==0?W-282:W-122,950,16+I,true,Selected,I,Scale*FMath::Max(.35f,K),FMath::Min(1.f,K*1.6f),Frame);
            }
        }
        else {bYesNoVisible=false;LastYesNoSel=-1;}
        if(!Director->TacticalError.IsEmpty())Text(30,120,Director->TacticalError,FLinearColor(1,.3,.3));
        FDragonCanvas TreasureCanvas(G,Out,L+12,UI);Treasure.Draw(TreasureCanvas);
        FDragonCanvas ItemCanvas(G,Out,L+18,UI);ItemFx.Draw(ItemCanvas);
        FDragonCanvas LevelUpCanvas(G,Out,L+24,UI);LevelUp.Draw(LevelUpCanvas);
        if(bPhaseVisual)
        {
            FDragonCanvas PhaseCanvas(G,Out,L+30,UI);
            GI->PhaseBanner().DrawTransition(PhaseCanvas);
        }
        return L+40;
    }
    struct FHit {FSlateRect Rect;int32 Index;};
    mutable TArray<FHit> Hits;
    mutable FString LastRingGroup;
    mutable float RingOpenTime=0,SelectionTime=0,YesNoOpenTime=0,YesNoSelectTime=0;
    mutable int32 LastSelection=-1,LastYesNoSel=-1;
    mutable bool bRingVisible=false,bYesNoVisible=false;
    bool PendingRingInput=false;
    FKey PendingRingKey;int32 PendingRingIndex=-1;FString PendingRingGroup;
    float RingPressTime=-1,RingCloseTime=-1,RingInputDue=0;
    int32 AudioPage=-1,AudioSelection=0,AudioGlyphs=0,AudioEndSelection=0;
    FString AudioRingGroup;
    bool bAudioDialog=false,bAudioEndChoice=false,bRingCloseSoundSent=false;
    int32 LastHoveredHitIndex=INDEX_NONE,LastHoveredMenuPage=-1;
    FString LastHoveredMenuGroup;
    mutable int32 LastPage=-1;
    TWeakObjectPtr<AStoryDirector> Director;
    FDragonTreasureUi Treasure;
    FDragonItemFxUi ItemFx;
    FDragonLevelUpUi LevelUp;
};
}
void AStoryDirector::InitTacticalHud()
{
    if(!SelectionMesh)InitMapSelection();
    if(!FindObjectFast<USceneCaptureComponent2D>(this,TEXT("PhaseMosaicCapture")))
    {
        auto* MosaicTarget=NewObject<UTextureRenderTarget2D>(this,TEXT("PhaseMosaicTarget"));
        MosaicTarget->RenderTargetFormat=RTF_RGBA8_SRGB;
        MosaicTarget->InitCustomFormat(640,360,PF_B8G8R8A8,false);
        MosaicTarget->SRGB=true;
        MosaicTarget->Filter=TF_Nearest;
        MosaicTarget->AddressX=TA_Clamp;
        MosaicTarget->AddressY=TA_Clamp;
        MosaicTarget->UpdateResourceImmediate(true);
        Keep.AddUnique(MosaicTarget);
        auto* MosaicCapture=NewObject<USceneCaptureComponent2D>(this,TEXT("PhaseMosaicCapture"));
        MosaicCapture->RegisterComponent();
        MosaicCapture->TextureTarget=MosaicTarget;
        MosaicCapture->CaptureSource=SCS_FinalColorLDR;
        MosaicCapture->bCaptureEveryFrame=false;
        MosaicCapture->bCaptureOnMovement=false;
        MosaicCapture->FOVAngle=42.f;
        MosaicCapture->bAlwaysPersistRenderingState=true;
        if(SelectionMesh)MosaicCapture->HiddenComponents.Add(SelectionMesh);
    }
    if(!PhaseMosaicMaterial)
    {
        PhaseMosaicMaterial=Cast<UMaterialInterface>(FSoftObjectPath(TEXT("/Game/Remake/UI/M_PhaseMosaic.M_PhaseMosaic")).ResolveObject());
        if(!PhaseMosaicMaterial)PhaseMosaicMaterial=LoadObject<UMaterialInterface>(nullptr,TEXT("/Game/Remake/UI/M_PhaseMosaic.M_PhaseMosaic"));
        if(PhaseMosaicMaterial)
        {
            PhaseMosaicMaterial->EnsureIsComplete();
            Keep.AddUnique(PhaseMosaicMaterial);
        }
    }
    if(auto* GI=GetGameInstance<UDragonGameInstance>())
    {
        if(!CachedStoryBeamSfx)
        {
            const FString BeamPath=GI->SkyKeyAssetPath(TEXT("sfx_beam"));
            if(!BeamPath.IsEmpty())CachedStoryBeamSfx=Cast<USoundBase>(FSoftObjectPath(BeamPath).ResolveObject());
            if(CachedStoryBeamSfx)Keep.AddUnique(CachedStoryBeamSfx);
        }
        if(!CachedStoryTeleportSfx)
        {
            const FString TelPath=GI->SkyKeyAssetPath(TEXT("sfx_teleport"));
            if(!TelPath.IsEmpty())CachedStoryTeleportSfx=Cast<USoundBase>(FSoftObjectPath(TelPath).ResolveObject());
            if(CachedStoryTeleportSfx)Keep.AddUnique(CachedStoryTeleportSfx);
        }
    }
    TSharedPtr<STacticalHud> Controls;
    const TWeakObjectPtr<AStoryDirector> WeakThis(this);
    const auto UiScale=[WeakThis]{const AStoryDirector* Self=WeakThis.Get();return (Self&&Self->TacticalHud.IsValid())?Self->TacticalHud->GetCachedGeometry().GetLocalSize().Y/1080.f:1.f;};
    TacticalHud=SNew(SOverlay)
    +SOverlay::Slot()[SNew(SBackgroundBlur).BlurStrength_Lambda([WeakThis,UiScale]
    {
        const AStoryDirector* Self=WeakThis.Get();
        if(!Self || !Self->TacticalState || IsTacticalStoryCutscene(Self->TacticalState) || Self->IsRitualActive())return 0.f;
        float PhaseBlur=0.f;
        if(const auto* GI=Self->GetGameInstance<UDragonGameInstance>())PhaseBlur=GI->PhaseBanner().BackgroundBlurStrength(UiScale());
        const auto M=Self->TacticalState->GetObjectField(TEXT("source_menu"));const int32 P=M->GetIntegerField(TEXT("page"));
        bool TreasureInventory=false;if(Self->TreasureUiDiagnostics)Self->TreasureUiDiagnostics->TryGetBoolField(TEXT("inventory_visible"),TreasureInventory);
        const float MenuBlur=TreasureInventory||(M->GetBoolField(TEXT("active"))&&(P==2||P==4||P==5||P==7||P==10))?3.f:0.f;
        return FMath::Max(MenuBlur,PhaseBlur);
    }).Visibility(EVisibility::HitTestInvisible)]
    +SOverlay::Slot().VAlign(VAlign_Bottom).Padding(TAttribute<FMargin>::CreateLambda([UiScale]{const float S=UiScale();return FMargin(30*S,0,30*S,11*S);}))
    [SNew(SBox).HeightOverride_Lambda([UiScale]{return FOptionalSize(300*UiScale());})[SNew(SBackgroundBlur).BlurStrength_Lambda([UiScale]{return 9.f*UiScale();}).Visibility_Lambda([WeakThis]
    {
        const AStoryDirector* Self=WeakThis.Get();
        if(!Self)return EVisibility::Collapsed;
        const auto SafeBool=[](const TSharedPtr<FJsonObject>& Obj,const TCHAR* Key){bool bVal=false;return Obj&&Obj->TryGetBoolField(Key,bVal)&&bVal;};
        const bool bTreasureBlur=SafeBool(Self->TreasureUiDiagnostics,TEXT("modal"))&&!SafeBool(Self->TreasureUiDiagnostics,TEXT("inventory_visible"));
        const bool bLevelUpBlur=SafeBool(Self->LevelUpUiDiagnostics,TEXT("active"))&&!SafeBool(Self->LevelUpUiDiagnostics,TEXT("closing"));
        return (bTreasureBlur||bLevelUpBlur)?EVisibility::HitTestInvisible:EVisibility::Collapsed;
    })]]
    +SOverlay::Slot()[SAssignNew(Controls,STacticalHud).Director(this)];
    TacticalHudFocusTarget=Controls;
    if(GEngine&&GEngine->GameViewport)GEngine->GameViewport->AddViewportWidgetContent(TacticalHud.ToSharedRef(),20);
    if(FSlateApplication::IsInitialized()&&Controls.IsValid())FSlateApplication::Get().SetKeyboardFocus(Controls);
    if(auto* PC=GetWorld()->GetFirstPlayerController())PC->bShowMouseCursor=true;
}
void AStoryDirector::SuspendForStreamedBattle()
{
    bSuspendedForBattle=true;
    BattleOutFade=0.f;
    if(TacticalHud.IsValid())TacticalHud->SetVisibility(EVisibility::Collapsed);
    if(Dialog.IsValid())Dialog->SetVisibility(EVisibility::Collapsed);
    if(SelectionMesh)SelectionMesh->SetVisibility(false,true);
    if(auto* StatusVfx=FindComponentByClass<UDragonUnitStatusVfxComponent>())StatusVfx->ClearAll();
}
void AStoryDirector::ResumeFromStreamedBattle()
{
    bSuspendedForBattle=false;
    bFastBattleReturn=true;
    BattleOutFade=0.f;
    TacticalWarmFade=0.25f;
    TacticalClock=100.f;
    if(SelectionMesh)SelectionMesh->SetVisibility(true,true);
    if(TacticalHud.IsValid())TacticalHud->SetVisibility(EVisibility::Visible);
    if(Dialog.IsValid())Dialog->SetVisibility(EVisibility::Visible);
    if(UWorld* W=GetWorld())
    {
        if(APlayerController* PC=W->GetFirstPlayerController())
        {
            if(Cam.IsValid())PC->SetViewTarget(Cam.Get());
            PC->bShowMouseCursor=true;
            if(PC->PlayerCameraManager)PC->PlayerCameraManager->SetGameCameraCutThisFrame();
        }
    }
    if(FSlateApplication::IsInitialized()&&TacticalHudFocusTarget.IsValid())
        FSlateApplication::Get().SetKeyboardFocus(TacticalHudFocusTarget);
}
void AStoryDirector::TickTactical(float Dt)
{
    if(bSuspendedForBattle)return;
    auto* GI=GetGameInstance<UDragonGameInstance>();if(!GI)return;
    if(!GI->FlowError.IsEmpty()){TacticalError=GI->FlowError;return;}
    TacticalClock+=Dt;
    bool bFastPhasePoll=GI->PhaseBanner().IsActive();
    if(!bFastPhasePoll && TacticalState)
    {
        bFastPhasePoll=TacticalState->GetIntegerField(TEXT("phase"))!=0 || TacticalState->GetIntegerField(TEXT("source_phase_stage"))!=0;
        const TSharedPtr<FJsonObject>* PrevTreasure=nullptr;
        if(!bFastPhasePoll && TacticalState->TryGetObjectField(TEXT("treasure"),PrevTreasure) && PrevTreasure && PrevTreasure->IsValid())
            bFastPhasePoll=(*PrevTreasure)->GetBoolField(TEXT("active"));
        const TSharedPtr<FJsonObject>* PrevStory=nullptr;
        if(!bFastPhasePoll && TacticalState->TryGetObjectField(TEXT("story"),PrevStory) && PrevStory && PrevStory->IsValid())
        {
            bFastPhasePoll=(*PrevStory)->GetBoolField(TEXT("source_phase_presentation_active"))
                ||(*PrevStory)->GetBoolField(TEXT("source_rest_presentation_active"))
                ||(*PrevStory)->GetBoolField(TEXT("source_player_phase_caller_active"))
                ||(*PrevStory)->GetBoolField(TEXT("source_end_phase_menu_active"))
                ||(*PrevStory)->GetBoolField(TEXT("source_movement_active"))
                ||(*PrevStory)->GetBoolField(TEXT("external_source_focus"))
                ||(*PrevStory)->GetBoolField(TEXT("physical_cleanup_active"))
                ||(*PrevStory)->GetBoolField(TEXT("spell_cleanup_active"))
                ||(*PrevStory)->GetBoolField(TEXT("item_cleanup_active"))
                ||(*PrevStory)->GetBoolField(TEXT("dialog_visible"))
                ||(*PrevStory)->GetBoolField(TEXT("source_reward_active"))
                ||(*PrevStory)->GetBoolField(TEXT("awaiting_source_choice"));
        }
    }
    const float PollStep=bFastPhasePoll?0.f:((bLastStoryActive||IsRitualActive())?.016f:.05f);
    if(TacticalClock>=PollStep || !TacticalState)
    {
        TacticalClock=0;
        TacticalState=GI->GetDiagnosticsJsonObject();
        if(TacticalState)
        {
            TacticalError=GI->RuntimeError();
            UpdateTacticalChests();
            const auto Story=TacticalState->GetObjectField(TEXT("story"));
            if(Story->GetBoolField(TEXT("ending_raster_active")))
            {
                GI->BeginEndingSequence(TacticalState);
                return;
            }
            if(GI->DesiredTacticalMap(TacticalState)!=MapId)
            {
                if(!GI->IsTacticalPreparing())GI->EnterTacticalMap();
                View.Fade=1;TacticalWarmFade=1.f;return;
            }
            const bool bStoryCutscene=IsTacticalStoryCutscene(TacticalState);
            TSet<int32> Live;bTacticalRosterReady=true;
            if(!bStoryCutscene)
            {
                if(bLastStoryActive)
                {
                    bLastStoryActive=false;bLastStoryBeam=false;bLastStoryShake=false;bLastStoryTeleport=false;
                    StoryBackgroundScrollSpeed=1;
                    LastStoryTelOrigin=LastStoryTelDest=FIntPoint(-1,-1);LastStoryTelSlot=-1;
                    PrevStoryCamCell=FVector2D(-999.f,-999.f);
                    StoryTriggeredEntries.Reset();StoryTriggeredSpins.Reset();
                    const double NowSec=GetWorld()?GetWorld()->GetTimeSeconds():FPlatformTime::Seconds();
                    for(FStoryUnit& U:Units)SnapUnitSmoothWalk(U,FVector2D(U.Cell),NowSec);
                    EndBeam();
                    if(!IsRitualActive())View.White=0.f;
                    const bool bOngoingTactical=TacticalState->GetIntegerField(TEXT("outcome"))==0&&TacticalState->GetIntegerField(TEXT("source_boundary_work"))==0;
                    if(LastStoryMusicSpan==-1&&bOngoingTactical)
                        GI->GetSubsystem<UDragonMusic>()->Play(FString::Printf(TEXT("ch%02d"),FMath::Clamp(TacticalState->GetIntegerField(TEXT("chapter")),1,30)));
                    LastStoryMusicSpan=-999;
                    bCamSnap=true;
                    if(!bOngoingTactical){View.Fade=1.f;TacticalWarmFade=1.f;return;}
                }
                const int32 StoryPrim=Story->GetIntegerField(TEXT("primitive"));
                const bool bRewardEventFocus=Story->GetBoolField(TEXT("physical_reward_vm_running"))
                    &&(Story->GetBoolField(TEXT("source_story_drama_active"))||Story->GetBoolField(TEXT("source_story_walk_active"))||StoryPrim==0x104c3||StoryPrim==0x10432);
                const bool bSourceMoveOrFocus=Story->GetBoolField(TEXT("source_movement_active"))
                    ||Story->GetBoolField(TEXT("external_source_focus"))
                    ||bRewardEventFocus;
                const bool bSourceWalking=Story->GetBoolField(TEXT("source_walking_active"))
                    ||Story->GetBoolField(TEXT("source_story_drama_active"))
                    ||Story->GetBoolField(TEXT("source_story_walk_active"));
                int32 SourceMoveActorSlot=-1;
                Story->TryGetNumberField(TEXT("source_move_actor"),SourceMoveActorSlot);
                TMap<int32,TSharedPtr<FJsonObject>> MovingStoryActors;
                if(bSourceWalking)
                {
                    for(const auto& AV:Story->GetArrayField(TEXT("actors")))
                    {
                        const auto AObj=AV->AsObject();
                        if(!AObj)continue;
                        const int32 ASlot=AObj->GetIntegerField(TEXT("runtime_slot"));
                        if(ASlot==SourceMoveActorSlot || AObj->GetIntegerField(TEXT("walk_phase"))>0)
                            MovingStoryActors.Add(ASlot,AObj);
                    }
                }
                TSet<int32> HelperRotatingSlots;
                for(const auto& DV:Story->GetArrayField(TEXT("death_rotating_slots")))HelperRotatingSlots.Add(int32(DV->AsNumber()));
                TMap<int32,UDragonGameInstance::FPendingMapCasualty> PendingCasualtyMap;
                for(const auto& PC:GI->GetPendingBattleCasualties())PendingCasualtyMap.Add(PC.Slot,PC);
                TSet<int32> SeenAliveThisPoll;
                auto EnsureTacticalUnit=[&](int32 Slot,int32 Form,FIntPoint Cell,int32 Facing,int32 Camp,bool bAllowMove,bool bActedBit,bool bUpdateActed)->FStoryUnit*
                {
                    if(Cell.X<0||Cell.Y<0)return nullptr;
                    const auto Paths=GI->TacticalFormAssets(MapId,Form);
                    if(Paths.IsEmpty()){bTacticalRosterReady=false;TacticalError=FString::Printf(TEXT("No registered Q form %d"),Form);return nullptr;}
                    bool Ready=true;for(const auto& P:Paths)Ready &= P.ResolveObject()!=nullptr;
                    if(!Ready)
                    {
                        bTacticalRosterReady=false;
                        const FName Scope(*FString::Printf(TEXT("TacticalForm_%d"),Form));
                        auto* Residency=GI->GetSubsystem<UDragonResidencySubsystem>();Residency->Request(Scope,Paths,EDragonResidencyTier::Transient);
                        const FString Failure=Residency->Error(Scope);if(!Failure.IsEmpty())TacticalError=Failure;return nullptr;
                    }
                    Live.Add(Slot);
                    int32* Found=TacticalSlots.Find(Slot);
                    if(!Found)
                    {
                        TacticalSlots.Add(Slot,SpawnUnit(Form,Cell.X,Cell.Y,false));
                        Found=TacticalSlots.Find(Slot);
                        const TArray<int32> SingleForm={Form};
                        GI->GetSubsystem<UDragonUiResources>()->PrewarmDialoguePortraitsForForms(SingleForm);
                    }
                    if(Units[*Found].Form!=Form)
                    {
                        if(Units[*Found].Actor.IsValid())Units[*Found].Actor->Destroy();
                        *Found=SpawnUnit(Form,Cell.X,Cell.Y,false);
                        const TArray<int32> SingleForm={Form};
                        GI->GetSubsystem<UDragonUiResources>()->PrewarmDialoguePortraitsForForms(SingleForm);
                    }
                    auto& Current=Units[*Found];
                    if(!Current.Actor.IsValid() || !Current.Actor->GetSkeletalMeshComponent()->GetSkeletalMeshAsset() || !Current.Idle || !Current.Walk)
                    {bTacticalRosterReady=false;TacticalError=FString::Printf(TEXT("Q form %d has an incomplete mesh/animation binding"),Form);return nullptr;}
                    if(Current.SpinT<0.f)
                    {
                        const double NowSec=GetWorld()?GetWorld()->GetTimeSeconds():FPlatformTime::Seconds();
                        const TSharedPtr<FJsonObject>* WalkActorPtr=bAllowMove?MovingStoryActors.Find(Slot):nullptr;
                        if(WalkActorPtr && (*WalkActorPtr).IsValid())
                        {
                            const auto& WA=*WalkActorPtr;
                            const FIntPoint WalkCell(WA->GetIntegerField(TEXT("x")),WA->GetIntegerField(TEXT("y")));
                            const float PixX=float(WA->GetNumberField(TEXT("pixel_offset_x")));
                            const float PixY=float(WA->GetNumberField(TEXT("pixel_offset_y")));
                            const FVector2D GoalVisualGrid(WalkCell.X+PixX/24.f,WalkCell.Y+PixY/24.f);
                            if(!Current.bSmoothWalkInitialized)SnapUnitSmoothWalk(Current,FVector2D(Current.Cell),NowSec);
                            PushUnitSmoothWalkSample(Current,GoalVisualGrid,NowSec);
                            Current.Cell=WalkCell;
                            Current.SubCellOffset=Current.SmoothVisualGrid-FVector2D(WalkCell);
                            Current.bMoving=false;
                            Current.MoveT=0.f;
                            Current.Facing=WA->GetIntegerField(TEXT("facing"))&3;
                            SetWalk(Current,true);
                        }
                        else
                        {
                            if(Current.bSmoothWalkActive)
                            {
                                const FVector2D TargetGrid(Cell);
                                if(FVector2D::DistSquared(Current.SmoothVisualGrid,TargetGrid)<=2.25f)
                                {
                                    PushUnitSmoothWalkSample(Current,TargetGrid,NowSec);
                                    Current.Cell=Cell;
                                    Current.SubCellOffset=Current.SmoothVisualGrid-TargetGrid;
                                    Current.bMoving=false;
                                    Current.MoveT=0.f;
                                }
                                else
                                {
                                    SnapUnitSmoothWalk(Current,TargetGrid,NowSec);
                                    Current.Cell=Cell;Current.bMoving=false;Current.MoveT=0.f;SetWalk(Current,false);
                                }
                            }
                            else
                            {
                                Current.SubCellOffset=FVector2D::ZeroVector;
                                if(Current.Cell!=Cell)
                                {
                                    if(bAllowMove && FMath::Abs(Current.Cell.X-Cell.X)+FMath::Abs(Current.Cell.Y-Cell.Y)==1)
                                    {
                                        Current.MoveFrom=Current.Cell;
                                        Current.bMoving=true;
                                        Current.MoveT=0;Current.Cell=Cell;Current.WalkAnimGraceSec=0.12f;SetWalk(Current,true);
                                    }
                                    else
                                    {
                                        SnapUnitSmoothWalk(Current,FVector2D(Cell),NowSec);
                                        Current.Cell=Cell;Current.bMoving=false;Current.MoveT=0;Current.WalkAnimGraceSec=0.f;SetWalk(Current,false);
                                    }
                                }
                            }
                            if(bAllowMove)Current.Facing=Facing;
                        }
                    }
                    Current.bRetired=false;
                    if(bUpdateActed && Current.bActed!=bActedBit)
                    {
                        Current.bActed=bActedBit;
                        Current.Actor->GetSkeletalMeshComponent()->SetCustomPrimitiveDataFloat(11,bActedBit?1.f:0.f);
                        Current.Actor->GetSkeletalMeshComponent()->SetCustomPrimitiveDataFloat(12,-1000000.f);
                        Current.Actor->GetSkeletalMeshComponent()->SetCustomPrimitiveDataFloat(14,0.f);
                    }
                    if(Current.Actor.IsValid())
                    {
                        Current.Actor->SetActorHiddenInGame(Current.bPresentationHidden||(PoisonCompletedHidden.Contains(Slot)&&Current.SpinT<0.f));
                        Current.Actor->GetSkeletalMeshComponent()->SetCustomDepthStencilValue(Camp==2?2:Camp==0?1:3);
                    }
                    return &Current;
                };
                for(const auto& V:TacticalState->GetArrayField(TEXT("units")))
                {
                    const int32 Slot=V->AsObject()->GetIntegerField(TEXT("slot"));
                    const auto* Held=GI->HeldMapTarget(Slot);
                    const auto U=Held?Held->Unit:V->AsObject();
                    const bool bVisuallyAlive=U->GetBoolField(TEXT("alive"))||Held!=nullptr||ItemFxActiveSlots.Contains(Slot);
                    const int32* Existing=TacticalSlots.Find(Slot);
                    const bool bAlreadySpinning=Existing&&Units.IsValidIndex(*Existing)&&Units[*Existing].SpinT>=0.f;
                    const auto* PendingCas=PendingCasualtyMap.Find(Slot);
                    const bool bTransitioningToDeath=!bVisuallyAlive&&(PreviouslyAliveSlots.Contains(Slot)||HelperRotatingSlots.Contains(Slot));
                    if(!bVisuallyAlive&&!bAlreadySpinning&&!PendingCas&&!bTransitioningToDeath)continue;
                    if(!bVisuallyAlive&&!PendingCas&&!bAlreadySpinning)
                    {
                        if(GI->ConsumeMapSpellHandledDeath(Slot)||PoisonTriggeredDeaths.Remove(Slot)>0||StoryTriggeredSpins.Contains(Slot))
                        {PreviouslyAliveSlots.Remove(Slot);continue;}
                    }
                    int32 Form=U->GetIntegerField(TEXT("form"));
                    const auto C=U->GetObjectField(TEXT("cell"));
                    FIntPoint Cell(C->GetIntegerField(TEXT("x")),C->GetIntegerField(TEXT("y")));
                    int32 Facing=U->GetIntegerField(TEXT("facing"));
                    int32 Camp=U->GetIntegerField(TEXT("camp"));
                    if(PendingCas&&(Cell.X<0||Cell.Y<0||Form<0))
                    {Form=PendingCas->Form;Cell=PendingCas->Cell;Facing=PendingCas->Facing;Camp=PendingCas->Camp;}
                    else if(PendingCas)
                    {Facing=PendingCas->Facing;}
                    bool Acted=U->GetBoolField(TEXT("acted"));
                    if(GI->MapEffectsBusy())
                    {
                        if(Held&&Held->Unit)Acted=Held->Unit->GetBoolField(TEXT("acted"));
                        const auto Caster=GI->MapCastBusy()?GI->CastCaster():nullptr;
                        if(Caster&&Caster->GetIntegerField(TEXT("slot"))==Slot)Acted=Caster->GetBoolField(TEXT("acted"));
                    }
                    FStoryUnit* Current=EnsureTacticalUnit(Slot,Form,Cell,Facing,Camp,bVisuallyAlive,Acted,bVisuallyAlive);
                    if(!Current)continue;
                    int32 JobCode=-1;
                    U->TryGetNumberField(TEXT("job"),JobCode);
                    Current->bFlyingJob=Current->bFlyingJob || (JobCode==0 || JobCode==15 || JobCode==19);
                    if(bVisuallyAlive)
                    {
                        SeenAliveThisPoll.Add(Slot);
                        StoryTriggeredSpins.Remove(Slot);
                    }
                    else if(!PendingCas&&!bAlreadySpinning&&!StoryTriggeredSpins.Contains(Slot)&&bTacticalReady)
                    {
                        StoryTriggeredSpins.Add(Slot);
                        BeginUnitDeath(Slot,*Current);
                    }
                }
                for(const auto& Pair:PendingCasualtyMap)
                {
                    if(Live.Contains(Pair.Key))continue;
                    const auto& PC=Pair.Value;
                    if(FStoryUnit* Current=EnsureTacticalUnit(PC.Slot,PC.Form,PC.Cell,PC.Facing,PC.Camp,false,false,false))
                    {
                        Current->Facing=PC.Facing;
                        Current->Yaw=DirYaw(PC.Facing);
                    }
                }
                if(bTacticalReady && View.Fade<=0.35f && !GI->GetPendingBattleCasualties().IsEmpty())
                {
                    const auto Casualties=GI->ConsumePendingBattleCasualties();
                    for(const auto& PC:Casualties)
                    {
                        GI->ConsumeMapSpellHandledDeath(PC.Slot);
                        PoisonTriggeredDeaths.Remove(PC.Slot);
                        if(const int32* Found=TacticalSlots.Find(PC.Slot))
                        {
                            if(Units.IsValidIndex(*Found))
                            {
                                StoryTriggeredSpins.Add(PC.Slot);
                                BeginUnitDeath(PC.Slot,Units[*Found]);
                                Live.Add(PC.Slot);
                            }
                        }
                    }
                }
                for(int32 PrevSlot:PreviouslyAliveSlots)
                {
                    if(SeenAliveThisPoll.Contains(PrevSlot)||Live.Contains(PrevSlot))continue;
                    if(GI->ConsumeMapSpellHandledDeath(PrevSlot)||PoisonTriggeredDeaths.Remove(PrevSlot)>0||StoryTriggeredSpins.Contains(PrevSlot))continue;
                    if(const int32* Found=TacticalSlots.Find(PrevSlot))
                    {
                        if(Units.IsValidIndex(*Found)&&Units[*Found].Actor.IsValid()&&bTacticalReady)
                        {
                            StoryTriggeredSpins.Add(PrevSlot);
                            BeginUnitDeath(PrevSlot,Units[*Found]);
                            Live.Add(PrevSlot);
                        }
                    }
                }
                PreviouslyAliveSlots=MoveTemp(SeenAliveThisPoll);
                for(const auto& Pair:TacticalSlots)
                {
                    if(Units.IsValidIndex(Pair.Value)&&Units[Pair.Value].SpinT>=0.f)Live.Add(Pair.Key);
                }
                for(const auto& Pair:TacticalSlots)if(!Live.Contains(Pair.Key))
                {auto& U=Units[Pair.Value];U.bRetired=true;if(U.Actor.IsValid())U.Actor->SetActorHiddenInGame(true);}
                const int32 TacticalPhase=TacticalState->GetIntegerField(TEXT("phase"));
                const bool bPhaseBannerVis=GI->PhaseBanner().VisualActive();
                const int32 MapW=FMath::Max(13,TacticalState->GetIntegerField(TEXT("map_width")));
                const int32 MapH=FMath::Max(8,TacticalState->GetIntegerField(TEXT("map_height")));
                int32 ActiveAiSlot=-1;
                FVector2D ActiveAiGrid=FVector2D::ZeroVector;
                bool bHasActiveAiGrid=false;
                if(TacticalPhase!=0 && !bPhaseBannerVis && TacticalState->GetIntegerField(TEXT("outcome"))==0)
                {
                    if(bSourceMoveOrFocus && SourceMoveActorSlot>=0)
                    {
                        ActiveAiSlot=SourceMoveActorSlot;
                    }
                    if(ActiveAiSlot<0)
                    {
                        const auto ItemReceipt=GI->OriginalItemReceipt();
                        if(ItemReceipt->GetBoolField(TEXT("active")))
                        {
                            const int32 ItemActor=ItemReceipt->GetIntegerField(TEXT("actor"));
                            const int32 ItemEffKind=ItemReceipt->GetIntegerField(TEXT("effect_kind"));
                            const int32 ItemId=ItemReceipt->GetIntegerField(TEXT("item_id"));
                            const bool bLaserRayItem=(ItemEffKind==24 || ItemId==79);
                            if(ItemActor>=0)ActiveAiSlot=ItemActor;
                            // For long-range ray items (e.g. Ch27 Item 79 laser beam up to 15 tiles),
                            // hold camera on the firing turret during muzzle charge-up (0..0.56s),
                            // then smoothly glide along the laser ray into the struck targets (0.56..1.02s)
                            // so charge, beam flight, explosion, and floating damage numbers stay framed.
                            double ItemFxElapsed=-1.0;
                            if(ItemFxUiDiagnostics)ItemFxUiDiagnostics->TryGetNumberField(TEXT("elapsed"),ItemFxElapsed);
                            const double GlideStart=bLaserRayItem?0.66:0.45;
                            if(ItemFxElapsed>=GlideStart)
                            {
                                const TArray<TSharedPtr<FJsonValue>>* TargetsArr=nullptr;
                                if(ItemReceipt->TryGetArrayField(TEXT("targets"),TargetsArr) && TargetsArr && TargetsArr->Num()>0)
                                {
                                    FVector2D SumCell=FVector2D::ZeroVector;
                                    int32 ValidTargets=0;
                                    for(const auto& TV:*TargetsArr)
                                    {
                                        const auto TObj=TV->AsObject();
                                        const TSharedPtr<FJsonObject>* CPtr=nullptr;
                                        if(TObj && TObj->TryGetObjectField(TEXT("cell"),CPtr) && CPtr && CPtr->IsValid())
                                        {
                                            SumCell+=FVector2D(float((*CPtr)->GetNumberField(TEXT("x"))),float((*CPtr)->GetNumberField(TEXT("y"))));
                                            ++ValidTargets;
                                        }
                                    }
                                    if(ValidTargets>0)
                                    {
                                        const FVector2D TargetCenter=SumCell/float(ValidTargets);
                                        FVector2D ActorCell=TargetCenter;
                                        if(const int32* AIdx=TacticalSlots.Find(ItemActor); AIdx && Units.IsValidIndex(*AIdx))
                                            ActorCell=FVector2D(Units[*AIdx].Cell);
                                        const float RayDist=FVector2D::Distance(ActorCell,TargetCenter);
                                        if(bLaserRayItem || RayDist>3.5f)
                                        {
                                            float Alpha=1.f;
                                            if(bLaserRayItem)
                                            {
                                                const float U=FMath::Clamp(float((ItemFxElapsed-GlideStart)/0.46),0.f,1.f);
                                                Alpha=U*U*(3.f-2.f*U);
                                            }
                                            ActiveAiSlot=-1;
                                            ActiveAiGrid=FMath::Lerp(ActorCell,TargetCenter,Alpha);
                                            bHasActiveAiGrid=true;
                                        }
                                    }
                                }
                            }
                        }
                    }
                    if(ActiveAiSlot<0 && !bHasActiveAiGrid)
                    {
                        const TSharedPtr<FJsonObject>* PhysPtr=nullptr;
                        if(TacticalState->TryGetObjectField(TEXT("physical_step"),PhysPtr) && PhysPtr && PhysPtr->IsValid() && (*PhysPtr)->GetBoolField(TEXT("active")))
                        {
                            const int32 PhysActor=(*PhysPtr)->GetIntegerField(TEXT("actor"));
                            if(PhysActor>=0)ActiveAiSlot=PhysActor;
                        }
                    }
                    if(ActiveAiSlot<0 && !bHasActiveAiGrid)
                    {
                        const TSharedPtr<FJsonObject>* ActPtr=nullptr;
                        if(TacticalState->TryGetObjectField(TEXT("source_action"),ActPtr) && ActPtr && ActPtr->IsValid() && (*ActPtr)->GetBoolField(TEXT("active")))
                        {
                            const int32 ActActor=(*ActPtr)->GetIntegerField(TEXT("actor"));
                            if(ActActor>=0)ActiveAiSlot=ActActor;
                            else
                            {
                                const TSharedPtr<FJsonObject>* CenterPtr=nullptr;
                                if((*ActPtr)->TryGetObjectField(TEXT("center"),CenterPtr) && CenterPtr && CenterPtr->IsValid())
                                {
                                    ActiveAiGrid=FVector2D(float((*CenterPtr)->GetNumberField(TEXT("x"))),float((*CenterPtr)->GetNumberField(TEXT("y"))));
                                    bHasActiveAiGrid=true;
                                }
                            }
                        }
                    }
                    if(ActiveAiSlot<0 && !bHasActiveAiGrid)
                    {
                        for(const auto& V:TacticalState->GetArrayField(TEXT("units")))
                        {
                            const auto UObj=V->AsObject();
                            if(!UObj || !UObj->GetBoolField(TEXT("alive")))continue;
                            if(UObj->GetIntegerField(TEXT("camp"))!=TacticalPhase)continue;
                            const int32 USlot=UObj->GetIntegerField(TEXT("slot"));
                            if(const int32* UIdx=TacticalSlots.Find(USlot); UIdx && Units.IsValidIndex(*UIdx))
                            {
                                const FStoryUnit& SU=Units[*UIdx];
                                if(SU.bMoving || !SU.SubCellOffset.IsNearlyZero())
                                {
                                    ActiveAiSlot=USlot;
                                    break;
                                }
                            }
                        }
                    }
                    if(ActiveAiSlot>=0)
                    {
                        if(const int32* UIdx=TacticalSlots.Find(ActiveAiSlot); UIdx && Units.IsValidIndex(*UIdx))
                        {
                            const FStoryUnit& SU=Units[*UIdx];
                            ActiveAiGrid=SU.bMoving
                                ?FMath::Lerp(FVector2D(SU.MoveFrom),FVector2D(SU.Cell),SU.MoveT)
                                :(FVector2D(SU.Cell)+SU.SubCellOffset);
                            bHasActiveAiGrid=true;
                        }
                        else
                        {
                            for(const auto& V:TacticalState->GetArrayField(TEXT("units")))
                            {
                                const auto UObj=V->AsObject();
                                if(UObj && UObj->GetIntegerField(TEXT("slot"))==ActiveAiSlot)
                                {
                                    const auto C=UObj->GetObjectField(TEXT("cell"));
                                    ActiveAiGrid=FVector2D(float(C->GetNumberField(TEXT("x"))),float(C->GetNumberField(TEXT("y"))));
                                    bHasActiveAiGrid=true;
                                    break;
                                }
                            }
                        }
                    }
                }
                if(TacticalPhase==0)
                {
                    bAiCamTracking=false;
                    AiCamTrackedSlot=-1;
                }
                if(bHasActiveAiGrid)
                {
                    bAiCamTracking=true;
                    AiCamTrackedSlot=ActiveAiSlot;
                    AiCamTrackedCell=ActiveAiGrid;
                    CamCell=ComputeTacticalAiCameraCell(ActiveAiGrid,MapW,MapH);
                }
                else if(bAiCamTracking && TacticalPhase!=0 && !bPhaseBannerVis)
                {
                    CamCell=ComputeTacticalAiCameraCell(AiCamTrackedCell,MapW,MapH);
                }
                else if(bSourceMoveOrFocus)
                {
                    CamCell=FVector2D(
                        Story->GetNumberField(TEXT("camera_x"))+Story->GetNumberField(TEXT("camera_pixel_offset_x"))/24.f,
                        Story->GetNumberField(TEXT("camera_y"))+Story->GetNumberField(TEXT("camera_pixel_offset_y"))/24.f);
                }
                else
                {
                    const auto Scroll=TacticalState->GetObjectField(TEXT("camera"));
                    CamCell=FVector2D(Scroll->GetNumberField(TEXT("x_pixels"))/TacticalState->GetNumberField(TEXT("cell_width")),Scroll->GetNumberField(TEXT("y_pixels"))/TacticalState->GetNumberField(TEXT("cell_height")));
                }
            }
            else
            {
                bAiCamTracking=false;
                AiCamTrackedSlot=-1;
                const bool bJustEnteredStory=!bLastStoryActive;
                bLastStoryActive=true;
                StoryBackgroundScrollSpeed=FMath::Max(1,Story->GetIntegerField(TEXT("background_scroll_speed")));
                TSet<int32> RotatingSlots;
                for(const auto& DV:Story->GetArrayField(TEXT("death_rotating_slots")))RotatingSlots.Add(int32(DV->AsNumber()));
                bool bAnyEntrySound=false;
                const int32 SilvaIdx=FindSilvaUnitIndex();
                for(const auto& AV:Story->GetArrayField(TEXT("actors")))
                {
                    const auto A=AV->AsObject();
                    const int32 Slot=A->GetIntegerField(TEXT("runtime_slot"));
                    const int32 Form=A->GetIntegerField(TEXT("form"));
                    const FIntPoint Cell(A->GetIntegerField(TEXT("x")),A->GetIntegerField(TEXT("y")));
                    const int32* Existing=TacticalSlots.Find(Slot);
                    const bool bSpinning=RotatingSlots.Contains(Slot)||(Existing&&Units.IsValidIndex(*Existing)&&Units[*Existing].SpinT>=0.f);
                    const bool bTeleportingOut=(Beam.T>=0.f && Beam.TeleportSlot==Slot && !Beam.bTeleportIn);
                    if(Form<0 || (A->GetBoolField(TEXT("dead")) && !bSpinning && !bTeleportingOut))continue;
                    if((Cell.X<0 || Cell.Y<0 || Cell.X>=200 || Cell.Y>=200) && !bTeleportingOut)continue;
                    Live.Add(Slot);
                    const auto Paths=GI->TacticalFormAssets(MapId,Form);
                    if(Paths.IsEmpty()){bTacticalRosterReady=false;TacticalError=FString::Printf(TEXT("No registered Q form %d"),Form);continue;}
                    bool Ready=true;for(const auto& P:Paths)Ready &= P.ResolveObject()!=nullptr;
                    if(!Ready)
                    {
                        bTacticalRosterReady=false;
                        const FName Scope(*FString::Printf(TEXT("TacticalForm_%d"),Form));
                        auto* Residency=GI->GetSubsystem<UDragonResidencySubsystem>();Residency->Request(Scope,Paths,EDragonResidencyTier::Transient);
                        const FString Failure=Residency->Error(Scope);if(!Failure.IsEmpty())TacticalError=Failure;continue;
                    }
                    int32* Found=TacticalSlots.Find(Slot);
                    const FIntPoint SpawnCell=(Cell.X>=0&&Cell.Y>=0&&Cell.X<200&&Cell.Y<200)?Cell:FIntPoint::ZeroValue;
                    if(!Found){TacticalSlots.Add(Slot,SpawnUnit(Form,SpawnCell.X,SpawnCell.Y,false));Found=TacticalSlots.Find(Slot);}
                    if(Units[*Found].Form!=Form){if(Units[*Found].Actor.IsValid())Units[*Found].Actor->Destroy();*Found=SpawnUnit(Form,SpawnCell.X,SpawnCell.Y,false);}
                    auto& Current=Units[*Found];
                    if(!Current.Actor.IsValid() || !Current.Actor->GetSkeletalMeshComponent()->GetSkeletalMeshAsset() || !Current.Idle || !Current.Walk)
                    {bTacticalRosterReady=false;TacticalError=FString::Printf(TEXT("Q form %d has an incomplete mesh/animation binding"),Form);continue;}
                    const double NowSec=GetWorld()?GetWorld()->GetTimeSeconds():FPlatformTime::Seconds();
                    const FIntPoint PrevStoryCell=Current.Cell;
                    if(!bTeleportingOut && Cell.X>=0 && Cell.Y>=0 && Cell.X<200 && Cell.Y<200)Current.Cell=Cell;
                    Current.bMoving=false;Current.MoveT=0.f;
                    const int32 WalkPhase=A->GetIntegerField(TEXT("walk_phase"));
                    const float PixX=float(A->GetNumberField(TEXT("pixel_offset_x"))),PixY=float(A->GetNumberField(TEXT("pixel_offset_y")));
                    const int32 EntryFrame=A->GetIntegerField(TEXT("entry_effect_frame"));
                    if(WalkPhase>0)
                    {
                        const FVector2D GoalVisualGrid(Current.Cell.X+PixX/24.f,Current.Cell.Y+PixY/24.f);
                        if(!Current.bSmoothWalkInitialized)SnapUnitSmoothWalk(Current,FVector2D(PrevStoryCell),NowSec);
                        PushUnitSmoothWalkSample(Current,GoalVisualGrid,NowSec);
                        Current.SubCellOffset=Current.SmoothVisualGrid-FVector2D(Current.Cell);
                        SetWalk(Current,true);
                    }
                    else
                    {
                        const FVector2D TargetGrid(Current.Cell);
                        if(Current.bSmoothWalkActive && EntryFrame<0 && FVector2D::DistSquared(Current.SmoothVisualGrid,TargetGrid)<=2.25f)
                        {
                            PushUnitSmoothWalkSample(Current,TargetGrid,NowSec);
                            Current.SubCellOffset=Current.SmoothVisualGrid-TargetGrid;
                        }
                        else
                        {
                            SnapUnitSmoothWalk(Current,TargetGrid,NowSec);
                            if(!(IsRitualActive() && CastEnd>=0.f && *Found==SilvaIdx))SetWalk(Current,false);
                        }
                        if(EntryFrame<0 && PixY<=-10.f && Current.HopT<0.f)Current.HopT=0.f;
                    }
                    if(EntryFrame>=0)
                    {
                        if(!StoryTriggeredEntries.Contains(Slot))
                        {
                            StoryTriggeredEntries.Add(Slot);
                            SnapUnitSmoothWalk(Current,FVector2D(Current.Cell),NowSec);
                            Current.EntryT=0.f;
                            if(Current.Actor.IsValid())Current.Actor->SetActorScale3D(FVector(Current.BaseScale*.05f));
                            FVector FL=CellToWorld(Current.Cell.X,Current.Cell.Y);FL.Z=GroundZ(Current.Cell.X,Current.Cell.Y)+80.f;
                            if(APointLight* Light=AcquireEntryFlashLight(FL))
                            {
                                Flashes.Add({Light,0.f});
                            }
                            bAnyEntrySound=true;
                        }
                    }
                    else StoryTriggeredEntries.Remove(Slot);
                    if(RotatingSlots.Contains(Slot) && !StoryTriggeredSpins.Contains(Slot))
                    {StoryTriggeredSpins.Add(Slot);BeginUnitDeath(Slot,Current);}
                    if(Current.SpinT<0.f)Current.Facing=A->GetIntegerField(TEXT("facing"))&3;
                    if(!bSpinning || Current.SpinT>=0.f)Current.bRetired=false;
                    if(Current.bActed)
                    {
                        Current.bActed=false;
                        Current.Actor->GetSkeletalMeshComponent()->SetCustomPrimitiveDataFloat(11,0.f);
                        Current.Actor->GetSkeletalMeshComponent()->SetCustomPrimitiveDataFloat(12,-1000000.f);
                        Current.Actor->GetSkeletalMeshComponent()->SetCustomPrimitiveDataFloat(14,0.f);
                    }
                    if(Current.Actor.IsValid() && !(Beam.T>=0.f && Beam.TeleportSlot==Slot) && !Current.bRetired)
                    {
                        Current.Actor->SetActorHiddenInGame(Current.bPresentationHidden);
                        const int32 RawCamp=A->GetIntegerField(TEXT("raw_camp"));
                        if(USkeletalMeshComponent* UnitSk=Current.Actor->GetSkeletalMeshComponent())
                        {
                            UnitSk->SetCustomDepthStencilValue(RawCamp==2?2:RawCamp==0?1:3);
                            // Batch 215: Guarantee visible story units always have an active SceneProxy
                            // during dialogue (prevents cold-PSO proxy-skip invisibility until dialogue ends).
                            if(!Current.bPresentationHidden && GetWorld() && GetWorld()->Scene && UnitSk->IsRegistered()
                                && (!UnitSk->IsRenderStateCreated() || UnitSk->GetSceneProxy()==nullptr))
                            {
                                UnitSk->RefreshBoneTransforms();
                                UnitSk->MarkRenderStateDirty();
                            }
                        }
                    }
                }
                if(bAnyEntrySound && EntrySound)
                    UGameplayStatics::PlaySound2D(this,EntrySound,GI->GetSubsystem<UDragonSettings>()->SfxGain());
                for(const auto& Pair:TacticalSlots)if(!Live.Contains(Pair.Key))
                {auto& U=Units[Pair.Value];U.bRetired=true;if(U.Actor.IsValid())U.Actor->SetActorHiddenInGame(true);}
                const FVector2D StoryCam(
                    Story->GetNumberField(TEXT("camera_x"))+Story->GetNumberField(TEXT("camera_pixel_offset_x"))/24.f,
                    Story->GetNumberField(TEXT("camera_y"))+Story->GetNumberField(TEXT("camera_pixel_offset_y"))/24.f);
                if(bJustEnteredStory || FVector2D::Distance(StoryCam,CamCell)>6.f || View.Fade>.5f || View.White>.5f)bCamSnap=true;
                CamCell=StoryCam;PrevStoryCamCell=StoryCam;
                if(MapId==20 && Story->GetBoolField(TEXT("source_movie_active")) && !bStoryRitualTriggered)
                {bStoryRitualTriggered=true;PrepareKey();StartRitual();}
                const bool bBeamNow=Story->GetBoolField(TEXT("source_beam_active"));
                if(bBeamNow && !bLastStoryBeam)
                {
                    const float BeamCellX=(float(Story->GetNumberField(TEXT("beam_center_x")))-16.f)/24.f+CamCell.X;
                    const float BeamCellY=(float(Story->GetNumberField(TEXT("beam_center_y")))-16.f)/24.f+CamCell.Y;
                    FVector Foot=CellToWorld(BeamCellX,BeamCellY);
                    Foot.Z=GroundZ(FMath::RoundToInt(BeamCellX),FMath::RoundToInt(BeamCellY));
                    const int32 Rad=Story->GetIntegerField(TEXT("beam_radius")),StepPx=Story->GetIntegerField(TEXT("beam_radius_step")),EndPx=Rad+8*StepPx;
                    const float Dur=9.f*.005f+.5f+32.f*.004f;
                    StartBeam(Foot,Rad*(100.f/24.f),EndPx*(100.f/24.f),Dur,Dur-32.f*.004f,MapId==26?1.2f:1.f,FLinearColor(.72f,.86f,1.f),-1);
                    Beam.bWhiteEnd=true;
                    if((MapId==27||MapId==29) && EndPx>=70)
                    {
                        Beam.WidePx=float(EndPx);Beam.bKeepWhite=(MapId==29);
                        if(Beam.Column.IsValid())Beam.Column->Destroy();
                        if(Beam.Ring.IsValid())Beam.Ring->Destroy();
                    }
                    if(!CachedStoryBeamSfx)
                    {
                        const FString BeamSfx=GI->SkyKeyAssetPath(TEXT("sfx_beam"));
                        if(!BeamSfx.IsEmpty())
                        {
                            CachedStoryBeamSfx=Cast<USoundBase>(FSoftObjectPath(BeamSfx).ResolveObject());
                            if(!CachedStoryBeamSfx)CachedStoryBeamSfx=LoadObject<USoundBase>(nullptr,*BeamSfx);
                            if(CachedStoryBeamSfx)Keep.AddUnique(CachedStoryBeamSfx);
                        }
                    }
                    if(CachedStoryBeamSfx)
                        UGameplayStatics::PlaySound2D(this,CachedStoryBeamSfx,GI->GetSubsystem<UDragonSettings>()->SfxGain());
                }
                bLastStoryBeam=bBeamNow;
                const bool bTelNow=Story->GetBoolField(TEXT("teleport_active"));
                if(bTelNow)
                {
                    const int32 TelSlot=Story->GetIntegerField(TEXT("teleport_slot"));
                    const FIntPoint TelOrig(Story->GetIntegerField(TEXT("teleport_origin_x")),Story->GetIntegerField(TEXT("teleport_origin_y")));
                    const FIntPoint TelDest(Story->GetIntegerField(TEXT("teleport_dest_x")),Story->GetIntegerField(TEXT("teleport_dest_y")));
                    if(!bLastStoryTeleport || TelSlot!=LastStoryTelSlot || TelOrig!=LastStoryTelOrigin || TelDest!=LastStoryTelDest)
                    {
                        LastStoryTelSlot=TelSlot;LastStoryTelOrigin=TelOrig;LastStoryTelDest=TelDest;
                        const bool bTelIn=(TelOrig==TelDest);
                        FVector Foot=CellToWorld(TelOrig.X,TelOrig.Y);Foot.Z=GroundZ(TelOrig.X,TelOrig.Y);
                        if(bTelIn)if(const int32* Found=TacticalSlots.Find(TelSlot))if(Units.IsValidIndex(*Found)&&Units[*Found].Actor.IsValid())
                        {Units[*Found].Cell=TelOrig;Units[*Found].bRetired=false;Units[*Found].Actor->SetActorHiddenInGame(true);}
                        StartBeam(Foot,28.f,62.f,1.56f,-1.f,1.f,FLinearColor(.75f,.9f,1.f),TelSlot);
                        Beam.bTeleportIn=bTelIn;
                        if(!CachedStoryTeleportSfx)
                        {
                            const FString TelSfx=GI->SkyKeyAssetPath(TEXT("sfx_teleport"));
                            if(!TelSfx.IsEmpty())
                            {
                                CachedStoryTeleportSfx=Cast<USoundBase>(FSoftObjectPath(TelSfx).ResolveObject());
                                if(!CachedStoryTeleportSfx)CachedStoryTeleportSfx=LoadObject<USoundBase>(nullptr,*TelSfx);
                                if(CachedStoryTeleportSfx)Keep.AddUnique(CachedStoryTeleportSfx);
                            }
                        }
                        if(CachedStoryTeleportSfx)
                            UGameplayStatics::PlaySound2D(this,CachedStoryTeleportSfx,GI->GetSubsystem<UDragonSettings>()->SfxGain());
                    }
                }
                else {LastStoryTelSlot=-1;LastStoryTelOrigin=LastStoryTelDest=FIntPoint(-1,-1);}
                bLastStoryTeleport=bTelNow;
                if(Story->GetBoolField(TEXT("source_shake_active"))){ShakeLeft=.08f;ShakeAmp=8.f;}
                if(Story->GetBoolField(TEXT("source_unit_flash_active")))
                {const auto& FS=Story->GetArrayField(TEXT("unit_flash_slots"));if(FS.Num()>0){BlinkSlot=int32(FS[0]->AsNumber());BlinkLeft=.08f;}}
                if(!IsRitualActive() && !(Beam.T>=0.f && Beam.FlashFrom>=0.f && Beam.T>=Beam.FlashFrom))
                    View.White=FMath::Clamp(float(Story->GetNumberField(TEXT("palette_add_level")))/63.f,0.f,1.f);
                const int32 Span=Story->GetIntegerField(TEXT("music_span"));
                if(Span!=-2 && Span!=LastStoryMusicSpan)
                {
                    LastStoryMusicSpan=Span;
                    const int32 ChapterNum=FMath::Clamp(TacticalState->GetIntegerField(TEXT("chapter")),1,30);
                    const bool bTrueEndingMaraField=(MapId==30 && TacticalState->GetIntegerField(TEXT("outcome"))!=0);
                    if(Span==-1)
                    {
                        if(bTrueEndingMaraField)
                            GI->GetSubsystem<UDragonMusic>()->Play(TEXT("ending_true"),0.25f);
                        else if(TacticalState->GetIntegerField(TEXT("outcome"))!=0)
                            GI->GetSubsystem<UDragonMusic>()->Stop(1.2f);
                        else
                            GI->GetSubsystem<UDragonMusic>()->Play(FString::Printf(TEXT("ch%02d"),ChapterNum));
                    }
                    else if(Span==14)GI->GetSubsystem<UDragonMusic>()->Play(TEXT("ending_normal"));
                    else if(Span==15)GI->GetSubsystem<UDragonMusic>()->Play(TEXT("ending_true"));
                    else if(Span>=0)GI->GetSubsystem<UDragonMusic>()->Play(FString::Printf(TEXT("ch%02d"),ChapterNum));
                }
            }
            auto* UI=GI->GetSubsystem<UDragonUiResources>();
            const auto Menu=TacticalState->GetObjectField(TEXT("source_menu"));
            const int32 Page=Menu->GetIntegerField(TEXT("page"));
            const int32 ActivePage=Menu->GetBoolField(TEXT("active"))?Page:-1;
            if(ActivePage==3 && TacticalLastMenuPage!=3)
            {const auto& Rows=Menu->GetArrayField(TEXT("rows"));const int32 Selected=Menu->GetIntegerField(TEXT("selected"));bCastSkillsTab=Rows.IsValidIndex(Selected)&&Rows[Selected]->AsObject()->GetBoolField(TEXT("skill"));}
            TacticalLastMenuPage=ActivePage;
            if(Page==2 || Page==4 || Page==5 || Page==10)UI->PrepareInformationPortrait(Menu->GetIntegerField(TEXT("unit_form")));
            View.bOpen=Menu->GetBoolField(TEXT("active")) && (Page==8 || Page==9);
            if(View.bOpen)
            {
                View.bTop=false;View.Name=FText::GetEmpty();
                FString Message=UI->Tokens(Menu->GetArrayField(TEXT("prompt_tokens")));
                const int32 Follow=Menu->GetIntegerField(TEXT("followup_sid"));if(Follow>=0)Message+=TEXT("\n")+UI->Tokens(Menu->GetArrayField(TEXT("followup_tokens")));
                View.Text=FText::FromString(Message);View.bArrow=Page==9;
                View.Portrait=Menu->GetIntegerField(TEXT("portrait_form"))==75?UI->SystemPortrait(0):nullptr;
            }
            else if(Story->GetBoolField(TEXT("dialog_visible")) && !Story->GetBoolField(TEXT("source_reward_active")) && !([this]{bool bModal=false;return TreasureUiDiagnostics&&TreasureUiDiagnostics->TryGetBoolField(TEXT("modal"),bModal)&&bModal;}()))
            {
                View.bOpen=true;View.bTop=Story->GetBoolField(TEXT("dialog_top"));View.Name=FText::GetEmpty();
                View.Text=FText::FromString(UI->ReflowDialogue(UI->Tokens(Story->GetArrayField(TEXT("text_tokens")))));
                const int32 Identity=Story->GetIntegerField(TEXT("speaker_identity"));
                const bool RuntimeSpeaker=Story->GetStringField(TEXT("speaker_domain"))==TEXT("runtime_slot");
                auto NormalizeSpeaker=[](const FString& Raw){return Raw.Replace(TEXT("\u3000"),TEXT(" ")).TrimStartAndEnd();};
                FString SpeakerStr;
                for(const auto& V:TacticalState->GetArrayField(RuntimeSpeaker?TEXT("units"):TEXT("party")))
                {
                    const auto U=V->AsObject();
                    if(U->GetIntegerField(RuntimeSpeaker?TEXT("slot"):TEXT("character_id"))==Identity)
                    {
                        U->TryGetStringField(TEXT("name"),SpeakerStr);
                        SpeakerStr=NormalizeSpeaker(SpeakerStr);
                        if(SpeakerStr.IsEmpty())SpeakerStr=NormalizeSpeaker(UI->String(U->GetIntegerField(TEXT("name_sid"))));
                        break;
                    }
                }
                if(SpeakerStr.IsEmpty() && RuntimeSpeaker)
                {
                    for(const auto& AV:Story->GetArrayField(TEXT("actors")))
                    {
                        const auto A=AV->AsObject();
                        if(A->GetIntegerField(TEXT("runtime_slot"))==Identity)
                        {
                            const int32 Cid=A->GetIntegerField(TEXT("character_id"));
                            if(Cid>=0 && Cid<149)SpeakerStr=NormalizeSpeaker(UI->String(1+Cid));
                            break;
                        }
                    }
                }
                else if(SpeakerStr.IsEmpty() && !RuntimeSpeaker && Identity>=0 && Identity<149)
                {
                    SpeakerStr=NormalizeSpeaker(UI->String(1+Identity));
                }
                View.Name=FText::FromString(SpeakerStr);
                View.bArrow=!Story->GetBoolField(TEXT("text_printing"))&&!Story->GetBoolField(TEXT("source_end_phase_menu_active"));
                const int32 Form=Story->GetIntegerField(TEXT("speaker_portrait")),Frame=Story->GetIntegerField(TEXT("portrait_frame"));
                if(Form<0)View.Portrait=nullptr;
                else if(Form==75){View.Portrait=UI->SystemPortrait(Frame);if(!View.Portrait)View.Portrait=UI->SystemPortrait(0);}
                else {UI->PrepareDialoguePortrait(Form,View.bTop);View.Portrait=UI->DialoguePortrait(Frame);}
            }
        }
    }
    if(TimeMpc && !TimeParam.IsNone())UKismetMaterialLibrary::SetScalarParameterValue(this,TimeMpc,TimeParam,TimeOffset+GetWorld()->GetTimeSeconds()*TimeFps);
    const bool bCh24FlightAccel=(MapId==23 && bLastStoryActive && StoryBackgroundScrollSpeed>1);
    const float TargetClockScale=bCh24FlightAccel
        ?FMath::Clamp(1.f+float(StoryBackgroundScrollSpeed-1)*1.15f,1.f,16.f)
        :1.f;
    MapClockSpeedScale=FMath::FInterpTo(MapClockSpeedScale,TargetClockScale,Dt,5.f);
    const float TargetTurbAmp=bCh24FlightAccel
        ?FMath::Clamp(float(StoryBackgroundScrollSpeed-1)/8.f,0.f,1.f)*3.2f
        :0.f;
    FlightTurbulenceAmp=FMath::FInterpTo(FlightTurbulenceAmp,TargetTurbAmp,Dt,4.f);
    if(FlightTurbulenceAmp>0.01f)FlightTurbulenceClock+=Dt*(1.f+0.12f*MapClockSpeedScale);
    for(auto& Clock:MapClocks)
    {
        if(!Clock.bInitialized)
        {
            Clock.AccumulatedFrames=double(Clock.Offset)+GetWorld()->GetTimeSeconds()*double(Clock.Fps);
            Clock.bInitialized=true;
        }
        else
        {
            Clock.AccumulatedFrames+=double(Dt)*double(Clock.Fps)*double(MapClockSpeedScale);
        }
        UKismetMaterialLibrary::SetScalarParameterValue(this,Clock.Collection,Clock.Parameter,float(Clock.AccumulatedFrames));
    }
    UpdateFx(Dt);
    if(IsRitualActive())UpdateRitual(Dt);
    UpdateUnits(Dt);UpdateTurnPoisonCamera();UpdateTeleportCamera();UpdateMapCastCamera();UpdateCamera(Dt);UpdateKeyFloat(Dt);AdvanceTeleportPresentation(Dt);UpdateMapSelection();UpdateTerrainPreview(Dt);
    auto* StatusVfx=EnsureTacticalStatusVfx(this);
    TSet<int32> StatusPauseSuspend,StatusHideParalyze,StatusHideForbid;
    GatherBusyStatusExclusions(GI,StatusPauseSuspend,StatusHideParalyze,StatusHideForbid);
    if(StatusVfx&&(!StatusPauseSuspend.IsEmpty()||!StatusHideParalyze.IsEmpty()||!StatusHideForbid.IsEmpty()))
        StatusVfx->SuspendTacticalSlots(StatusPauseSuspend,StatusHideParalyze,StatusHideForbid);
    if(GI->MapCastBusy()&&bTacticalRosterReady&&!MapSpellVfx)PrepareMapSpell();
    if(GI->MapCastBusy()&&MapSpellVfx&&bTacticalReady&&View.Fade<=0&&MapSpellVfx->WarmupReady())
    {
        MapSpellVfx->SetRockViewReady(FVector::DistSquared(CamTarget,MapCastGoal)<.25);
        if(!MapSpellVfx->Advance(Dt,TacticalError)){GI->FlowError=TacticalError;return;}
        if(MapSpellVfx->Finished())
        {
            // Batch 205 P2: destroy completed MapSpellVfx component so subsequent same-world
            // AoE casts (without OpenLevel) cleanly recreate PrepareMapSpell().
            MapSpellVfx->DestroyComponent();
            MapSpellVfx=nullptr;
            bMapCastView=false;
            MapCastPages.Reset();
            MapCastPageGoals.Reset();
            GI->FinishMapCast();
        }
    }
    if(GI->TurnPoisonBusy()&&bPoisonPageWaitingDeaths)
    {
        if(!HasBlockingUnitDeath())
        {
            bPoisonPageWaitingDeaths=false;
            ++PoisonPageIndex;
            for(const int32 Slot:PoisonCompletedHidden)if(const int32* I=TacticalSlots.Find(Slot))
                if(Units.IsValidIndex(*I)&&Units[*I].Actor.IsValid()&&Units[*I].SpinT<0.f)Units[*I].Actor->SetActorHiddenInGame(true);
            if(PoisonPageIndex==PoisonPages.Num())GI->FinishTurnPoison();
        }
    }
    else
    {
        if(GI->TurnPoisonBusy()&&bTacticalRosterReady&&!PoisonTickVfx&&TurnPoisonCameraReady())PrepareTurnPoison();
        if(GI->TurnPoisonBusy()&&PoisonTickVfx&&bTacticalReady&&View.Fade<=0&&PoisonTickVfx->WarmupReady())
        {
            if(!PoisonTickVfx->Advance(Dt,TacticalError)){GI->FlowError=TacticalError;return;}
            if(PoisonTickVfx->Finished())FinishTurnPoisonPage();
        }
    }
    if(StatusVfx)
    {
        GatherBusyStatusExclusions(GI,StatusPauseSuspend,StatusHideParalyze,StatusHideForbid);
        if(!TacticalState||IsTacticalStoryCutscene(TacticalState)||IsRitualActive()||!bTacticalRosterReady)
        {
            StatusVfx->ClearAll();
        }
        else
        {
            TArray<FDragonTacticalStatusInput> StatusInputs;
            for(const auto& V:TacticalState->GetArrayField(TEXT("units")))
            {
                const auto RawUnit=V->AsObject();
                const int32 Slot=RawUnit->GetIntegerField(TEXT("slot"));
                const int32* FoundIdx=TacticalSlots.Find(Slot);
                if(!FoundIdx||!Units.IsValidIndex(*FoundIdx))continue;
                const FStoryUnit& Current=Units[*FoundIdx];
                if(!Current.Actor.IsValid()||Current.bRetired||Current.SpinT>=0.f||Current.Actor->IsHidden())continue;
                const auto* Held=GI->HeldMapTarget(Slot);
                const auto UnitJson=(Held&&Held->Unit)?Held->Unit:RawUnit;
                const FDragonUnitStatusFlags Flags=DragonExtractUnitStatus(UnitJson);
                if(!Flags.bAlive||(!Flags.bParalyzed&&!Flags.bForbid))continue;
                FDragonTacticalStatusInput Input;
                Input.Slot=Slot;
                Input.Form=Current.Form;
                Input.UnitActor=Current.Actor.Get();
                Input.bParalyzed=Flags.bParalyzed;
                Input.bForbid=Flags.bForbid;
                Input.bAllowBodyFreezeAndJerk=!StatusPauseSuspend.Contains(Slot)&&!Current.bMoving&&Current.EntryT<0.f&&Current.HopT<0.f;
                Input.bHideParalyzeVfx=StatusHideParalyze.Contains(Slot);
                Input.bHideForbidVfx=StatusHideForbid.Contains(Slot);
                StatusInputs.Add(Input);
            }
            const FVector StatusCamLoc=Cam.IsValid()?Cam->GetActorLocation():(CamTarget+FVector(-600.0,-600.0,950.0));
            StatusVfx->UpdateTactical(Dt,StatusCamLoc,StatusInputs);
        }
    }
    if(!bTacticalReady)
    {
        ++TacticalWarmFrames;
        GI->GetSubsystem<UDragonUiResources>()->WarmCachedPortraitTextures(16,false);
        // Batch 215: Ensure every visible spawned map/story unit has finished component PSO
        // precaching and created its SceneProxy before lifting the tactical loading curtain.
        bool bUnitsRenderReady=bTacticalRosterReady;
        if(bUnitsRenderReady)
        {
            const bool bHasScene=(GetWorld()!=nullptr && GetWorld()->Scene!=nullptr);
            for(const FStoryUnit& Unit:Units)
            {
                if(!Unit.Actor.IsValid()||Unit.bRetired||Unit.bPresentationHidden)continue;
                if(USkeletalMeshComponent* UnitSk=Unit.Actor->GetSkeletalMeshComponent())
                {
                    if(!UnitSk->IsRegistered()||UnitSk->GetSkeletalMeshAsset()==nullptr)continue;
                    if(UnitSk->IsPSOPrecaching())
                    {
                        bUnitsRenderReady=false;
                        break;
                    }
                    if(bHasScene && (!UnitSk->IsRenderStateCreated() || UnitSk->GetSceneProxy()==nullptr))
                    {
                        UnitSk->RefreshBoneTransforms();
                        UnitSk->MarkRenderStateDirty();
                        bUnitsRenderReady=false;
                        break;
                    }
                }
            }
        }
        const bool EffectsReady=(!MapSpellVfx||MapSpellVfx->WarmupReady())&&(!StatusVfx||StatusVfx->WarmupReady())&&WarmUnitDeathAssets();
        const bool StreamingReady=GI->GetSubsystem<UDragonRenderReadiness>()->Update(TEXT("Tactical"),bUnitsRenderReady&&TacticalError.IsEmpty()&&TacticalState.IsValid()&&EffectsReady);
        TacticalStreamingReadyFrames=StreamingReady?TacticalStreamingReadyFrames+1:0;
        const int32 MinWarmFrames=bFastBattleReturn?2:12;
        const int32 MinStreamFrames=bFastBattleReturn?1:3;
        if(VsmRebuild>0)
        {
            // This runs even if streaming becomes busy again: never leave the global cache disabled.
            if(GEngine)GEngine->Exec(GetWorld(),*FString::Printf(TEXT("r.Shadow.Virtual.Cache %d"),TacticalShadowCacheOriginal));
            VsmRebuild=0;
        }
        else if(TacticalWarmFrames>MinWarmFrames && TacticalStreamingReadyFrames>=MinStreamFrames && bTacticalRosterReady && TacticalError.IsEmpty() && TacticalState)
        {
            if(!bFastBattleReturn && TacticalShadowCacheOriginal<0)
            {
                const auto* Cache=IConsoleManager::Get().FindConsoleVariable(TEXT("r.Shadow.Virtual.Cache"));
                TacticalShadowCacheOriginal=Cache?Cache->GetInt():0;
                if(TacticalShadowCacheOriginal!=0 && GEngine)
                {GEngine->Exec(GetWorld(),TEXT("r.Shadow.Virtual.Cache 0"));VsmRebuild=1;}
            }
            else {bTacticalReady=true;GI->TacticalWorldReady();}
        }
    }
    else
    {
        GI->GetSubsystem<UDragonUiResources>()->WarmCachedPortraitTextures(2,false);
    }
    if(TacticalState)
    {
        const auto SafeBool=[](const TSharedPtr<FJsonObject>& Obj,const TCHAR* Key){bool bVal=false;return Obj&&Obj->TryGetBoolField(Key,bVal)&&bVal;};
        const bool bOverlayModal=
            SafeBool(TreasureUiDiagnostics,TEXT("modal"))
            ||SafeBool(LevelUpUiDiagnostics,TEXT("active"))
            ||SafeBool(ItemFxUiDiagnostics,TEXT("modal"));
        const bool bPhaseHudAllowed=bTacticalReady && !IsTacticalStoryCutscene(TacticalState) && !IsRitualActive() && !GI->MapEffectsBusy() && !bOverlayModal;
        GI->AdvancePhaseBanner(TacticalState,Dt,bPhaseHudAllowed);
        if(auto* MosaicCapture=FindObjectFast<USceneCaptureComponent2D>(this,TEXT("PhaseMosaicCapture")))
        {
            auto SyncAndCapturePhaseScene=[&]()->bool
            {
                if(!Cam.IsValid()||!MosaicCapture->TextureTarget||!GetWorld())return false;
                if(SelectionMesh)MosaicCapture->HiddenComponents.AddUnique(SelectionMesh);
                auto* PC=GetWorld()->GetFirstPlayerController();
                auto* Viewport=(GEngine&&GEngine->GameViewport)?GEngine->GameViewport->Viewport:nullptr;
                FSceneViewProjectionData Projection;
                if(PC&&PC->GetLocalPlayer()&&Viewport&&PC->GetLocalPlayer()->GetProjectionData(Viewport,Projection))
                {
                    MosaicCapture->bUseCustomProjectionMatrix=true;
                    MosaicCapture->CustomProjectionMatrix=Projection.ProjectionMatrix;
                }
                else
                {
                    MosaicCapture->bUseCustomProjectionMatrix=false;
                }
                MosaicCapture->SetWorldLocationAndRotation(Cam->GetActorLocation(),Cam->GetActorRotation());
                if(auto* CineComp=Cam->GetCineCameraComponent())
                {
                    MosaicCapture->FOVAngle=CineComp->GetHorizontalFieldOfView();
                    MosaicCapture->PostProcessSettings=CineComp->PostProcessSettings;
                    MosaicCapture->PostProcessBlendWeight=CineComp->PostProcessBlendWeight;
                }
                MosaicCapture->CaptureScene();
                return true;
            };
            static TWeakObjectPtr<AStoryDirector> WarmOwner;
            static float WarmClock=0.f;
            if(WarmOwner.Get()!=this){WarmOwner=this;WarmClock=999.f;}
            WarmClock+=Dt;
            if(!bTacticalReady&&!GI->PhaseBanner().VisualActive()&&bTacticalRosterReady&&WarmClock>=0.08f)
            {
                WarmClock=0.f;
                SyncAndCapturePhaseScene();
            }
            if(GI->PhaseBanner().NeedsBaseCapture()&&SyncAndCapturePhaseScene())
            {
                // Batch 205: Pure GPU mosaic material path — zero ReadPixels(), zero FlushRenderingCommands(),
                // zero CPU pixel quantize, and zero per-step UTexture2D::CreateTransient()!
                if(!PhaseMosaicMaterial)
                {
                    PhaseMosaicMaterial=Cast<UMaterialInterface>(FSoftObjectPath(TEXT("/Game/Remake/UI/M_PhaseMosaic.M_PhaseMosaic")).ResolveObject());
                    if(!PhaseMosaicMaterial)PhaseMosaicMaterial=LoadObject<UMaterialInterface>(nullptr,TEXT("/Game/Remake/UI/M_PhaseMosaic.M_PhaseMosaic"));
                    if(PhaseMosaicMaterial)Keep.AddUnique(PhaseMosaicMaterial);
                }
                const bool bGpuMosaicOk=PhaseMosaicMaterial && GI->PhaseBanner().SetGpuMosaicTarget(MosaicCapture->TextureTarget,PhaseMosaicMaterial,this);
                if(!bGpuMosaicOk)
                {
                    if(auto* RTRes=MosaicCapture->TextureTarget->GameThread_GetRenderTargetResource())
                    {
                        TArray<FColor> Pixels;
                        FReadSurfaceDataFlags ReadFlags(RCM_MinMax);
                        if(RTRes->ReadPixels(Pixels,ReadFlags))
                        {
                            const int32 W=MosaicCapture->TextureTarget->SizeX;
                            const int32 H=MosaicCapture->TextureTarget->SizeY;
                            if(Pixels.Num()==W*H)
                            {
                                for(FColor& Px:Pixels)Px.A=255;
                                GI->PhaseBanner().SetBaseCapture(W,H,MoveTemp(Pixels));
                            }
                        }
                    }
                }
            }
            const int32 RefW=(TacticalHud.IsValid()&&TacticalHud->GetCachedGeometry().GetLocalSize().Y>1.f)
                ?FMath::RoundToInt(TacticalHud->GetCachedGeometry().GetLocalSize().X/(TacticalHud->GetCachedGeometry().GetLocalSize().Y/1080.f))
                :1920;
            GI->PhaseBanner().UpdateMosaicTexture(RefW);
        }
    }
    TacticalWarmFade=bTacticalReady?FMath::Max(0.f,TacticalWarmFade-Dt*(bFastBattleReturn?8.f:3.f)):1.f;
    BattleOutFade=(bTacticalReady && GI->IsPendingBattleTravel())?FMath::Min(1.f,BattleOutFade+FMath::Max(Dt*10.f,0.35f)):0.f;
    float StoryFade=0.f;
    if(bLastStoryActive && TacticalState)
        StoryFade=FMath::Clamp(float(TacticalState->GetObjectField(TEXT("story"))->GetNumberField(TEXT("fade_to_black"))),0.f,1.f);
    View.Fade=bTacticalReady?FMath::Max3(StoryFade,TacticalWarmFade,BattleOutFade):1.f;
}
void AStoryDirector::TacticalKey(FKey Key,bool PlayInputCue)
{
    if(!bTacticalReady||GetGameInstance<UDragonGameInstance>()->MapEffectsBusy()||GetGameInstance<UDragonGameInstance>()->PhaseBanner().BlocksFieldInput())return;
    if(auto* GI=GetGameInstance<UDragonGameInstance>())
    {
        const auto Menu=TacticalState->GetObjectField(TEXT("source_menu"));
        const auto Story=TacticalState->GetObjectField(TEXT("story"));
        const bool bEndChoice=Story->GetBoolField(TEXT("end_phase_choice_active"));
        const int32 EndChoiceSel=Story->GetIntegerField(TEXT("end_phase_choice_selected"));
        const auto& Rows=Menu->GetArrayField(TEXT("rows"));const int32 Selected=Menu->GetIntegerField(TEXT("selected"));
        if((Key==EKeys::Enter||Key==EKeys::SpaceBar)&&Menu->GetBoolField(TEXT("active"))&&Menu->GetIntegerField(TEXT("page"))==1&&Rows.IsValidIndex(Selected)&&Rows[Selected]->AsObject()->GetIntegerField(TEXT("id"))==6)
        {if(PlayInputCue)GI->GetSubsystem<UDragonSettings>()->PlayCue(TEXT("confirm"));GI->GetSubsystem<UDragonSettings>()->Open();return;}
        const bool Confirm=Key==EKeys::Enter||Key==EKeys::SpaceBar;
        if(Confirm&&Menu->GetBoolField(TEXT("active"))&&Rows.IsValidIndex(Selected)&&!Rows[Selected]->AsObject()->GetBoolField(TEXT("enabled")))
        {if(PlayInputCue)GI->GetSubsystem<UDragonSettings>()->PlayCue(TEXT("error"));return;}
        // Batch 205: reuse in-memory TacticalState as Before (eliminating redundant pre-input GetDiagnosticsJson)
        // and deserialize After at most once, immediately publishing it to TacticalState to avoid triple JSON round-trips.
        const TSharedPtr<FJsonObject> Before=TacticalState;
        const bool bFieldCursorOrCancel=!Menu->GetBoolField(TEXT("active"))&&!bEndChoice&&
            (Key==EKeys::Left||Key==EKeys::Right||Key==EKeys::Up||Key==EKeys::Down||
             Key==EKeys::Escape||Key==EKeys::BackSpace||Key==EKeys::Delete||Key==EKeys::NumPadFive);
        const bool bWasIdleField=Before &&
            !Story->GetBoolField(TEXT("active")) &&
            Before->GetIntegerField(TEXT("menu"))==0 &&
            Before->GetIntegerField(TEXT("target_mode"))==0 &&
            !Before->GetBoolField(TEXT("move_preview_active")) &&
            !Before->GetObjectField(TEXT("player_target_selection"))->GetBoolField(TEXT("active")) &&
            !Before->GetObjectField(TEXT("treasure"))->GetBoolField(TEXT("active")) &&
            Before->GetIntegerField(TEXT("confirmation"))==0;
        const bool bWasAiming=Before && Before->GetObjectField(TEXT("player_target_selection"))->GetBoolField(TEXT("active"));
        const FKey ForwardKey=(Key==EKeys::BackSpace&&(Menu->GetBoolField(TEXT("active"))||bEndChoice||Story->GetBoolField(TEXT("awaiting_source_choice"))||Story->GetBoolField(TEXT("active"))))?EKeys::Escape:Key;
        const bool Handled=GI->HandleKey(ForwardKey);
        if(Handled)TacticalClock=100.f;
        if(PlayInputCue&&Handled)
        {
            auto* Settings=GI->GetSubsystem<UDragonSettings>();
            auto RefreshAfter=[&]()->TSharedPtr<FJsonObject>
            {
                TSharedPtr<FJsonObject> After=GI->GetDiagnosticsJsonObject();
                if(After)
                {
                    TacticalState=After;
                    TacticalClock=0.f;
                    UpdateTacticalChests();
                }
                return After;
            };
            if(Confirm)
            {
                bool bRejectedTarget=false;
                if(bWasAiming&&!Menu->GetBoolField(TEXT("active"))&&!bEndChoice)
                {
                    if(const auto After=RefreshAfter())
                    {
                        const auto AfterTarget=After->GetObjectField(TEXT("player_target_selection"));
                        bRejectedTarget=AfterTarget->GetBoolField(TEXT("active"))&&AfterTarget->HasField(TEXT("cursor_accepted"))&&!AfterTarget->GetBoolField(TEXT("cursor_accepted"));
                    }
                }
                const bool bCancel=(bEndChoice&&EndChoiceSel==1);
                Settings->PlayCue(bRejectedTarget?TEXT("error"):(bCancel?TEXT("cancel"):TEXT("confirm")));
            }
            else if((Key==EKeys::Escape||Key==EKeys::BackSpace||Key==EKeys::Delete)&&!bWasIdleField)
            {
                Settings->PlayCue(TEXT("cancel"));
            }
            else if(bFieldCursorOrCancel&&Before)
            {
                if(const auto After=RefreshAfter())
                {
                    const auto A=Before->GetObjectField(TEXT("cursor")),B=After->GetObjectField(TEXT("cursor"));
                    if(A->GetIntegerField(TEXT("x"))!=B->GetIntegerField(TEXT("x"))||A->GetIntegerField(TEXT("y"))!=B->GetIntegerField(TEXT("y")))Settings->PlayCue(TEXT("cursor_map"));
                }
            }
        }
    }
}
void AStoryDirector::TacticalClick(FVector2D Screen)
{
    if(!bTacticalReady||GetGameInstance<UDragonGameInstance>()->MapEffectsBusy()||GetGameInstance<UDragonGameInstance>()->PhaseBanner().BlocksFieldInput())return;
    auto* PC=GetWorld()->GetFirstPlayerController();auto* GI=GetGameInstance<UDragonGameInstance>();if(!PC||!GI)return;
    FVector Start,Dir;if(!PC->DeprojectScreenPositionToWorld(Screen.X,Screen.Y,Start,Dir)||FMath::IsNearlyZero(Dir.Z))return;
    const double Det=AxisGX.X*AxisGY.Y-AxisGX.Y*AxisGY.X;if(FMath::IsNearlyZero(Det))return;
    if(!TacticalState)return;
    float Best=MAX_flt;FIntPoint Selected(-1,-1);
    // Intersect each authored cell surface, so a bridge/stair/water/chasm retains its visual cell identity.
    for(int32 Y=0;Y<TacticalState->GetIntegerField(TEXT("map_height"));++Y)for(int32 X=0;X<TacticalState->GetIntegerField(TEXT("map_width"));++X)
    {
        const float T=(CursorGroundZ(X,Y)-Start.Z)/Dir.Z;if(T<0||T>=Best)continue;
        const FVector2D Delta=FVector2D(Start+Dir*T)-Origin;
        const float GX=(Delta.X*AxisGY.Y-Delta.Y*AxisGY.X)/Det,GY=(AxisGX.X*Delta.Y-AxisGX.Y*Delta.X)/Det;
        if(FMath::Abs(GX-X)<=.5f&&FMath::Abs(GY-Y)<=.5f){Best=T;Selected=FIntPoint(X,Y);}
    }
    const bool bWasAiming=TacticalState->GetObjectField(TEXT("player_target_selection"))->GetBoolField(TEXT("active"));
    if(Selected.X>=0&&GI->HandleGridCell(Selected.X,Selected.Y,true))
    {
        TacticalClock=100.f;
        bool bRejectedTarget=false;
        if(bWasAiming)
        {
            TSharedPtr<FJsonObject> After=GI->GetDiagnosticsJsonObject();
            if(After)
            {
                const auto AfterTarget=After->GetObjectField(TEXT("player_target_selection"));
                bRejectedTarget=AfterTarget->GetBoolField(TEXT("active"))&&AfterTarget->HasField(TEXT("cursor_accepted"))&&!AfterTarget->GetBoolField(TEXT("cursor_accepted"));
            }
        }
        GI->GetSubsystem<UDragonSettings>()->PlayCue(bRejectedTarget?TEXT("error"):TEXT("confirm"));
    }
}

void AStoryDirector::TacticalMenuChoice(int32 Index,bool Confirm,bool PlayInputCue)
{
    if(!bTacticalReady||GetGameInstance<UDragonGameInstance>()->MapEffectsBusy()||GetGameInstance<UDragonGameInstance>()->PhaseBanner().BlocksFieldInput())return;
    if(auto* GI=GetGameInstance<UDragonGameInstance>())
    {
        if(TacticalState&&TacticalState->GetObjectField(TEXT("story"))->GetBoolField(TEXT("end_phase_choice_active")))
        {
            if(Confirm&&PlayInputCue)GI->GetSubsystem<UDragonSettings>()->PlayCue(Index==0?TEXT("confirm"):TEXT("cancel"));
            GI->HandlePresentationChoice(Index,Confirm);
            RefreshTacticalState();
            return;
        }
        const auto Menu=TacticalState->GetObjectField(TEXT("source_menu"));const auto& Rows=Menu->GetArrayField(TEXT("rows"));
        if(Confirm&&Menu->GetIntegerField(TEXT("page"))==1&&Rows.IsValidIndex(Index)&&Rows[Index]->AsObject()->GetIntegerField(TEXT("id"))==6)
        {if(PlayInputCue)GI->GetSubsystem<UDragonSettings>()->PlayCue(TEXT("confirm"));GI->GetSubsystem<UDragonSettings>()->Open();return;}
        if(Confirm&&(!Rows.IsValidIndex(Index)||!Rows[Index]->AsObject()->GetBoolField(TEXT("enabled"))))
        {if(PlayInputCue)GI->GetSubsystem<UDragonSettings>()->PlayCue(TEXT("error"));return;}
        if(Confirm&&PlayInputCue)GI->GetSubsystem<UDragonSettings>()->PlayCue(TEXT("confirm"));
        GI->HandlePresentationChoice(Index,Confirm);
        RefreshTacticalState();
    }
}
FVector2D AStoryDirector::TacticalUnitScreen(int32 Slot,bool Head)const
{
    const auto* Index=TacticalSlots.Find(Slot);FVector2D P;
    if(Index && Units.IsValidIndex(*Index) && Units[*Index].Actor.IsValid())
    {
        const auto* Mesh=Units[*Index].Actor->GetSkeletalMeshComponent();
        const auto Focus=Units[*Index].PresentationFocusSocket;
        const FVector Location=Head?Mesh->Bounds.Origin+FVector(0,0,Mesh->Bounds.BoxExtent.Z):!Focus.IsNone()&&Mesh->DoesSocketExist(Focus)?Mesh->GetSocketLocation(Focus):Mesh->Bounds.Origin;
        UGameplayStatics::ProjectWorldToScreen(GetWorld()->GetFirstPlayerController(),Location,P);
    }
    return P;
}
TSharedRef<FJsonObject> AStoryDirector::TacticalSpecialUnitsDiagnostics()const
{
    auto Out=MakeShared<FJsonObject>();TArray<TSharedPtr<FJsonValue>> Rows;
    for(const auto& Pair:TacticalSlots)
    {
        if(!Units.IsValidIndex(Pair.Value))continue;const auto& U=Units[Pair.Value];
        if(!U.Actor.IsValid()||U.PresentationFocusSocket.IsNone())continue;
        auto* Mesh=U.Actor->GetSkeletalMeshComponent();auto R=MakeShared<FJsonObject>();
        R->SetNumberField(TEXT("slot"),Pair.Key);R->SetNumberField(TEXT("form"),U.Form);
        R->SetStringField(TEXT("mesh"),GetPathNameSafe(Mesh->GetSkeletalMeshAsset()));R->SetStringField(TEXT("idle"),GetPathNameSafe(U.Idle));
        R->SetStringField(TEXT("actor_location"),U.Actor->GetActorLocation().ToString());R->SetStringField(TEXT("mesh_location"),Mesh->GetComponentLocation().ToString());
        R->SetStringField(TEXT("head_location"),Mesh->GetSocketLocation(U.PresentationFocusSocket).ToString());
        R->SetNumberField(TEXT("yaw"),U.Actor->GetActorRotation().Yaw);R->SetNumberField(TEXT("scale"),U.Actor->GetActorScale3D().X);
        R->SetBoolField(TEXT("hidden"),U.Actor->IsHidden());R->SetBoolField(TEXT("retired"),U.bRetired);
        TArray<TSharedPtr<FJsonValue>> Materials;
        for(int32 I=0;I<Mesh->GetNumMaterials();++I)Materials.Add(MakeShared<FJsonValueString>(GetPathNameSafe(Mesh->GetMaterial(I))));
        R->SetArrayField(TEXT("materials"),Materials);Rows.Add(MakeShared<FJsonValueObject>(R));
    }
    Out->SetArrayField(TEXT("units"),Rows);return Out;
}
TSharedRef<FJsonObject> AStoryDirector::TacticalActedDiagnostics()const
{
    auto Out=MakeShared<FJsonObject>();TArray<TSharedPtr<FJsonValue>> Rows;
    Out->SetNumberField(TEXT("cpd_index"),11);
    Out->SetBoolField(TEXT("dialog_ui_open"),View.bOpen);
    Out->SetBoolField(TEXT("dialog_ui_top"),View.bTop);
    Out->SetBoolField(TEXT("dialog_ui_arrow"),View.bArrow);
    Out->SetBoolField(TEXT("dialog_ui_has_portrait"),View.Portrait!=nullptr);
    Out->SetStringField(TEXT("dialog_ui_name"),View.Name.ToString());
    Out->SetStringField(TEXT("dialog_ui_text"),View.Text.ToString());
    TMap<int32,FDragonUnitStatusFlags> StatusBySlot;
    if(TacticalState.IsValid()&&TacticalState->HasTypedField<EJson::Array>(TEXT("units")))
    {
        for(const auto& V:TacticalState->GetArrayField(TEXT("units")))
        {
            const auto UObj=V->AsObject();
            if(UObj)StatusBySlot.Add(UObj->GetIntegerField(TEXT("slot")),DragonExtractUnitStatus(UObj));
        }
    }
    for(const auto& Pair:TacticalSlots)
    {
        if(!Units.IsValidIndex(Pair.Value))continue;const auto& U=Units[Pair.Value];
        if(!U.Actor.IsValid()||U.bRetired)continue;
        const auto* Mesh=U.Actor->GetSkeletalMeshComponent();const auto& Data=Mesh->GetCustomPrimitiveData().Data;
        const FDragonUnitStatusFlags Flags=StatusBySlot.FindRef(Pair.Key);
        auto Row=MakeShared<FJsonObject>();Row->SetNumberField(TEXT("slot"),Pair.Key);Row->SetNumberField(TEXT("form"),U.Form);
        Row->SetBoolField(TEXT("acted"),U.bActed);Row->SetNumberField(TEXT("stone_parameter"),Data.IsValidIndex(11)?Data[11]:0.f);
        Row->SetNumberField(TEXT("stone_cut_world_z"),Data.IsValidIndex(12)?Data[12]:0.f);
        Row->SetNumberField(TEXT("stone_feather_cm"),Data.IsValidIndex(13)?Data[13]:0.f);
        Row->SetNumberField(TEXT("camp_stencil"),Mesh->CustomDepthStencilValue);
        Row->SetStringField(TEXT("actor_instance"),U.Actor->GetPathName());Row->SetBoolField(TEXT("moving"),U.bMoving);
        Row->SetBoolField(TEXT("anim_paused"),bool(Mesh->bPauseAnims));
        Row->SetNumberField(TEXT("poison_turns"),Flags.PoisonTurns);
        Row->SetNumberField(TEXT("paralyze_turns"),Flags.ParalyzeTurns);
        Row->SetNumberField(TEXT("forbid_turns"),Flags.ForbidTurns);
        TArray<TSharedPtr<FJsonValue>> Materials;for(int32 I=0;I<Mesh->GetNumMaterials();++I)Materials.Add(MakeShared<FJsonValueString>(GetPathNameSafe(Mesh->GetMaterial(I))));
        Row->SetArrayField(TEXT("materials"),Materials);Rows.Add(MakeShared<FJsonValueObject>(Row));
    }
    Out->SetArrayField(TEXT("units"),Rows);
    if(const auto* StatusVfx=FindComponentByClass<UDragonUnitStatusVfxComponent>())
        Out->SetObjectField(TEXT("status_vfx"),StatusVfx->Diagnostics());
    return Out;
}
FVector2D AStoryDirector::TacticalGridScreen(float X,float Y)
{
    FVector P=CellToWorld(X,Y);P.Z=CursorGroundZ(FMath::RoundToInt(X),FMath::RoundToInt(Y))+3;
    FVector2D Screen;UGameplayStatics::ProjectWorldToScreen(GetWorld()->GetFirstPlayerController(),P,Screen);return Screen;
}
