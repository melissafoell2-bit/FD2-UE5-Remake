#include "DragonSettings.h"
#include "DragonMetalFX.h"
#include "DragonGameInstance.h"
#include "DragonSfx.h"
#include "DragonCanvas.h"
#include "Misc/Paths.h"
#include "Misc/FileHelper.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Serialization/JsonSerializer.h"
#include "GameFramework/GameUserSettings.h"
#include "HAL/IConsoleManager.h"
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "GenericPlatform/GenericApplication.h"
#include "Kismet/GameplayStatics.h"
#include "Sound/SoundBase.h"
#include "Widgets/SLeafWidget.h"
#include "Widgets/SOverlay.h"
#include "Widgets/Layout/SBackgroundBlur.h"

namespace {
class SDragonSettings : public SLeafWidget
{
public:
    SLATE_BEGIN_ARGS(SDragonSettings){} SLATE_ARGUMENT(UDragonSettings*,Owner) SLATE_END_ARGS()
    void Construct(const FArguments& A){Owner=A._Owner;Draft=Owner->Values;Opened=FPlatformTime::Seconds();}
    virtual FVector2D ComputeDesiredSize(float)const override{return {1920,1080};}
    virtual bool SupportsKeyboardFocus()const override{return true;}
    TArray<TSharedPtr<FJsonValue>> Items()const{return Owner->Schema->GetArrayField(TEXT("pages"))[Tab]->AsObject()->GetArrayField(TEXT("items"));}
    static float Ease(float V){V=FMath::Clamp(V,0.f,1.f);return V*V*(3-2*V);}
    void Switch(int32 NewTab){TabTime=FPlatformTime::Seconds();Tab=(NewTab+3)%3;Row=0;Owner->PlayCue(TEXT("tab"));}
    void Adjust(int32 Delta)
    {
        const auto It=Items()[Row]->AsObject();const FString Key=It->GetStringField(TEXT("key"));
        PreviousValue=Draft.FindChecked(Key);ChangedKey=Key;
        int32& V=Draft.FindChecked(Key);const bool Slider=It->GetStringField(TEXT("type"))==TEXT("slider");
        V=Slider?FMath::Clamp(V+Delta*5,0,100):(V+Delta+It->GetArrayField(TEXT("values")).Num())%It->GetArrayField(TEXT("values")).Num();
        if(Key==TEXT("resolution")){if(V==2)Draft[TEXT("screen_percentage")]=1;else if(Draft[TEXT("screen_percentage")]==1)Draft[TEXT("screen_percentage")]=3;}
        if(Key==TEXT("quality") && V==0)Draft[TEXT("screen_percentage")]=1;
        Flash=FPlatformTime::Seconds();Applied=-1;
        Owner->PlayCue(Slider?TEXT("slider_tick"):TEXT("toggle"),Slider?FMath::Square(Draft[TEXT("master")]/100.f)*FMath::Square(Draft[TEXT("sfx")]/100.f):-1);
    }
    virtual FReply OnKeyDown(const FGeometry&,const FKeyEvent& E)override
    {
        if(Owner->IsClosing())return FReply::Handled();
        const FKey K=E.GetKey();
        if(K==EKeys::Escape){Owner->PlayCue(TEXT("cancel"));Owner->Close();}
        else if(K==EKeys::Tab||K==EKeys::E)Switch(Tab+1);
        else if(K==EKeys::Q)Switch(Tab-1);
        else if(K==EKeys::Up||K==EKeys::Down){Row=(Row+(K==EKeys::Up?-1:1)+Items().Num())%Items().Num();Owner->PlayCue(TEXT("cursor"));}
        else if(K==EKeys::Left||K==EKeys::Right)Adjust(K==EKeys::Left?-1:1);
        else if(K==EKeys::Enter||K==EKeys::SpaceBar){Owner->Apply(Draft);Applied=FPlatformTime::Seconds();Owner->PlayCue(TEXT("confirm"));}
        return FReply::Handled();
    }
    virtual FReply OnMouseButtonDown(const FGeometry& G,const FPointerEvent& E)override
    {
        if(Owner->IsClosing())return FReply::Handled();
        if(E.GetEffectingButton()==EKeys::RightMouseButton){Owner->PlayCue(TEXT("cancel"));Owner->Close();return FReply::Handled();}
        if(E.GetEffectingButton()!=EKeys::LeftMouseButton)return FReply::Unhandled();
        const auto P=G.AbsoluteToLocal(E.GetScreenSpacePosition())/(G.GetLocalSize().Y/1080.f);const float X=(G.GetLocalSize().X/(G.GetLocalSize().Y/1080.f)-1500)*.5f;
        if(P.X>=X+34&&P.X<X+284)for(int32 I=0;I<3;++I)if(P.Y>=252+92*I&&P.Y<=320+92*I){Switch(I);return FReply::Handled();}
        const int32 NumItems=Items().Num();
        const bool bCompactRows=NumItems>6;
        const float RowStartY=bCompactRows?150.f:164.f;
        const float RowStride=bCompactRows?78.f:94.f;
        const int32 R=FMath::FloorToInt((P.Y-RowStartY)/RowStride);
        if(P.X>=X+344 && P.X<X+1456 && R>=0&&R<NumItems)
        {
            if(Row!=R){Row=R;Owner->PlayCue(TEXT("cursor"));}
            if(P.X>X+956)
            {
                const auto It=Items()[Row]->AsObject();
                if(It->GetStringField(TEXT("type"))==TEXT("slider"))
                {
                    ChangedKey=It->GetStringField(TEXT("key"));PreviousValue=Draft.FindChecked(ChangedKey);Flash=FPlatformTime::Seconds();
                    Draft[ChangedKey]=FMath::Clamp(FMath::RoundToInt((P.X-X-956)/340*100),0,100);Applied=-1;
                    Owner->PlayCue(TEXT("slider_tick"),FMath::Square(Draft[TEXT("master")]/100.f)*FMath::Square(Draft[TEXT("sfx")]/100.f));
                }
                else Adjust(P.X>X+1166?1:-1);
            }
        }
        else if(P.Y>890&&P.Y<950 && P.X>X+344 && P.X<X+1456)
        {Owner->Apply(Draft);Applied=FPlatformTime::Seconds();Owner->PlayCue(TEXT("confirm"));}
        return FReply::Handled();
    }
    static TArray<FString> WrapDescLines(const FDragonCanvas& C,const FString& Text,int32 FontSize,float MaxWidth)
    {
        TArray<FString> Lines;
        if(Text.IsEmpty())return Lines;
        FString Cur;
        for(int32 Idx=0;Idx<Text.Len();++Idx)
        {
            const TCHAR Ch=Text[Idx];
            if(Ch==TEXT('\n')){Lines.Add(Cur);Cur.Empty();continue;}
            const FString Candidate=Cur+Ch;
            if(!Cur.IsEmpty() && C.Measure(Candidate,FontSize)>MaxWidth)
            {
                Lines.Add(Cur);
                Cur.Reset();
                Cur.AppendChar(Ch);
            }
            else Cur=Candidate;
        }
        if(!Cur.IsEmpty())Lines.Add(Cur);
        return Lines;
    }
    virtual int32 OnPaint(const FPaintArgs&,const FGeometry& G,const FSlateRect&,FSlateWindowElementList& Out,int32 L,const FWidgetStyle&,bool)const override
    {
        FDragonCanvas C(G,Out,L,Owner->GetGameInstance()->GetSubsystem<UDragonUiResources>());
        const auto White=C.RGB(244,248,255),Label=C.RGB(150,200,255),Gold=C.RGB(255,214,110),Dim=C.RGB(150,166,196);
        const float X=(C.W-1500)*.5f,Y=120,RX=X+344,RW=1112;
        C.Rect(0,0,C.W,1080,FLinearColor(0,0,0,.64),0);C.Opacity=Ease((FPlatformTime::Seconds()-Opened)/.45);const float PanelOpacity=C.Opacity;C.Panel(TEXT("settings_panel"),X,Y);
        C.Text(X+44,Y+28,TEXT("設定"),54,White,true);
        const auto& Pages=Owner->Schema->GetArrayField(TEXT("pages"));
        for(int32 I=0;I<3;++I)
        {
            const float TY=Y+140+92*I;
            if(I==Tab)C.Panel(TEXT("selection_settings_tab"),X+34,TY-8);
            C.Text(X+68,TY+4,Pages[I]->AsObject()->GetStringField(TEXT("tab")),36,I==Tab?Gold:Label,I==Tab);
        }
        C.Opacity*=Ease((FPlatformTime::Seconds()-TabTime)/.18);
        const auto Entries=Items();
        const bool bCompactRows=Entries.Num()>6;
        const float RowOffsetY=bCompactRows?30.f:44.f;
        const float RowStride=bCompactRows?78.f:94.f;
        const float RowCenterOffset=bCompactRows?34.f:40.f;
        const float PanelRowShift=bCompactRows?-6.f:0.f;
        const int32 LabelFontSize=bCompactRows?31:34;
        const int32 ValueFontSize=bCompactRows?28:30;
        const float DotOffsetY=bCompactRows?24.f:28.f;
        for(int32 I=0;I<Entries.Num();++I)
        {
            const auto It=Entries[I]->AsObject();const bool Selected=I==Row;const float RY=Y+RowOffsetY+RowStride*I,VX=RX+RW-500,CY=RY+RowCenterOffset;
            const int32 V=Draft.FindChecked(It->GetStringField(TEXT("key")));
            if(Selected)C.Panel(TEXT("selection_settings_row"),RX,RY+PanelRowShift);
            C.Text(RX+34,CY-20,It->GetStringField(TEXT("label")),LabelFontSize,Selected?White:C.RGB(214,226,244),Selected);
            if(It->GetStringField(TEXT("type"))==TEXT("slider"))
            {
                const FString Key=It->GetStringField(TEXT("key"));
                const float Shown=Key==ChangedKey?FMath::Lerp(PreviousValue,float(V),Ease((FPlatformTime::Seconds()-Flash)/.3)):float(V);
                C.Image(TEXT("settings_bar_empty"),VX,CY-7);
                Out.PushClip(FSlateClippingZone(C.Geo(VX,CY-7,354*Shown/100.f,18)));
                C.Image(TEXT("settings_bar_full"),VX,CY-7);Out.PopClip();
                C.Text(VX+406,CY-20,FString::FromInt(FMath::RoundToInt(Shown)),32,Selected?Gold:C.RGB(214,226,244),false,true,.5);
            }
            else
            {
                const auto& Choices=It->GetArrayField(TEXT("values"));C.Text(VX+210,CY-19,Choices[V]->AsString(),ValueFontSize,Selected&&FPlatformTime::Seconds()-Flash<.25?Gold:Selected?White:C.RGB(214,226,244),Selected,false,.5);
                if(Selected){C.Image(TEXT("settings_left"),VX-11,CY-10);C.Image(TEXT("settings_right"),VX+409,CY-10);}
                for(int32 J=0;J<Choices.Num();++J)C.Rect(VX+210+(J-(Choices.Num()-1)*.5f)*20-6,CY+DotOffsetY,12,2,J==V?Gold:C.RGB(92,112,150,.78));
            }
        }
        C.Opacity=PanelOpacity;
        const float BY=810;C.Divider(RX,BY,RW);
        const auto It=Entries[Row]->AsObject();const auto Desc=It->Values.FindRef(TEXT("desc"));
        const FString RawDesc=Desc->Type==EJson::String?Desc->AsString():Desc->AsArray()[Draft.FindChecked(It->GetStringField(TEXT("key")))]->AsString();
        const TArray<FString> DescLines=WrapDescLines(C,RawDesc,25,RW-68.f);
        if(DescLines.Num()<=1)
        {
            C.Text(RX+34,BY+24,RawDesc,27,C.RGB(214,226,244));
        }
        else
        {
            for(int32 LineIdx=0;LineIdx<FMath::Min(2,DescLines.Num());++LineIdx)
                C.Text(RX+34,BY+14+34*LineIdx,DescLines[LineIdx],25,C.RGB(214,226,244));
        }
        C.Text(RX+34,BY+92,TEXT("↑↓ 選擇　←→ 調整　Tab 換頁　確定 套用　取消 返回"),24,Dim);
        if(Applied>0){C.Opacity*=Ease((FPlatformTime::Seconds()-Applied)/.15);C.Text(X+1440,Y+36,TEXT("已套用"),30,Gold,true,false,1);}
        return L+10;
    }
    UDragonSettings* Owner=nullptr;TMap<FString,int32> Draft;int32 Tab=0,Row=0;double Opened=0,Flash=-1,Applied=-1,TabTime=-1;float PreviousValue=0;FString ChangedKey;
};
}

void UDragonSettings::Initialize(FSubsystemCollectionBase& Collection)
{
    Super::Initialize(Collection);
    FDragonMetalFX::Initialize();
    FString Text;
    FFileHelper::LoadFileToString(Text,*(FPaths::ProjectContentDir()/TEXT("Remake/Data/settings.json")));
    FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text),Schema);if(!Schema)return;
    for(const auto& Page:Schema->GetArrayField(TEXT("pages")))for(const auto& Entry:Page->AsObject()->GetArrayField(TEXT("items")))
    {
        const auto It=Entry->AsObject();const FString Key=It->GetStringField(TEXT("key"));int32 V=It->GetIntegerField(TEXT("default"));GConfig->GetInt(TEXT("DragonSettings"),*Key,V,GGameUserSettingsIni);
        Values.Add(Key,FMath::Clamp(V,0,It->GetStringField(TEXT("type"))==TEXT("slider")?100:It->GetArrayField(TEXT("values")).Num()-1));
    }
    int32 CliVal=-1;
    if(FParse::Value(FCommandLine::Get(),TEXT("DragonMetalFXTemporal="),CliVal))Values.Add(TEXT("metalfx_temporal"),FMath::Clamp(CliVal,0,1));
    if(FParse::Value(FCommandLine::Get(),TEXT("DragonMetalFXFrameGen="),CliVal))Values.Add(TEXT("metalfx_frame_gen"),FMath::Clamp(CliVal,0,1));
}
void UDragonSettings::Open(TFunction<void()> OnClose)
{
    if(Widget||!Schema||!GEngine||!GEngine->GameViewport)return;
    auto* GI=Cast<UDragonGameInstance>(GetGameInstance());bPreviouslyPaused=GI->AreRulesPaused();GI->SetRulesPaused(true);
    PreviousFocus=FSlateApplication::Get().GetKeyboardFocusedWidget();Closed=MoveTemp(OnClose);TSharedPtr<SDragonSettings> Controls;
    Widget=SNew(SOverlay)+SOverlay::Slot()[SNew(SBackgroundBlur).BlurStrength(6).Visibility(EVisibility::HitTestInvisible)]
        +SOverlay::Slot()[SAssignNew(Controls,SDragonSettings).Owner(this)];
    GEngine->GameViewport->AddViewportWidgetContent(Widget.ToSharedRef(),90);FSlateApplication::Get().SetKeyboardFocus(Controls);PlayCue(TEXT("panel_open"));
}
void UDragonSettings::Close()
{
    if(!Widget||bClosing)return;
    PlayCue(TEXT("panel_close"));
    bClosing=true;CloseStarted=FPlatformTime::Seconds();
    const TWeakObjectPtr<UDragonSettings> Weak(this);
    CloseTicker=FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([Weak](float)
    {
        auto* Self=Weak.Get();if(!Self||!Self->Widget)return false;
        const float T=FMath::Clamp(float((FPlatformTime::Seconds()-Self->CloseStarted)/.5),0.f,1.f);
        Self->Widget->SetRenderOpacity(1-T*T*(3-2*T));
        if(T>=1){Self->FinishClose();return false;}
        return true;
    }));
}
void UDragonSettings::FinishClose()
{
    if(!Widget)return;
    GEngine->GameViewport->RemoveViewportWidgetContent(Widget.ToSharedRef());Widget.Reset();
    bClosing=false;CloseTicker.Reset();
    Cast<UDragonGameInstance>(GetGameInstance())->SetRulesPaused(bPreviouslyPaused);
    if(auto Focus=PreviousFocus.Pin())FSlateApplication::Get().SetKeyboardFocus(Focus);
    auto Callback=MoveTemp(Closed);if(Callback)Callback();
}
void UDragonSettings::Deinitialize(){FTSTicker::GetCoreTicker().RemoveTicker(CloseTicker);CloseTicker.Reset();Widget.Reset();Closed=nullptr;Cues.Empty();Super::Deinitialize();}
float UDragonSettings::MusicGain()const{return FMath::Square(Values.FindRef(TEXT("master"))/100.f)*FMath::Square(Values.FindRef(TEXT("music"))/100.f);}
float UDragonSettings::SfxGain()const{return FMath::Square(Values.FindRef(TEXT("master"))/100.f)*FMath::Square(Values.FindRef(TEXT("sfx"))/100.f);}
float UDragonSettings::TextSpeed()const{return Values.FindRef(TEXT("text_speed"))==0?.6f:Values.FindRef(TEXT("text_speed"))==2?1.8f:1.f;}
void UDragonSettings::PlayCue(const FString& Name,float PreviewGain)
{
    GetGameInstance()->GetSubsystem<UDragonSfx>()->PlayUI(Name,PreviewGain);
}
TSharedRef<FJsonObject> UDragonSettings::Diagnostics()const
{
    auto O=MakeShared<FJsonObject>();
    for(const auto& Pair:Values)O->SetNumberField(Pair.Key,double(Pair.Value));
    return O;
}
void UDragonSettings::Apply(const TMap<FString,int32>& NewValues,bool Video,bool Persist)
{
    Values=NewValues;
    auto* GI=Cast<UDragonGameInstance>(GetGameInstance());
    GI->SubmitCommandJson(FString::Printf(TEXT("{\"action\":\"settings\",\"unit_info\":%s,\"animation\":%s}"),Values[TEXT("terrain_info")]?TEXT("true"):TEXT("false"),Values[TEXT("quick_battle")]?TEXT("false"):TEXT("true")));
    FDragonMetalFX::ApplySettings(Values.FindRef(TEXT("metalfx_temporal"))!=0,Values.FindRef(TEXT("metalfx_frame_gen"))!=0);
    if(Video)
    {
        auto* GS=UGameUserSettings::GetGameUserSettings();const int32 Q=Values[TEXT("quality")];GS->SetOverallScalabilityLevel(Q<2?Q:3);
        if(Values.FindRef(TEXT("metalfx_temporal"))!=0&&Q==0)GS->SetAntiAliasingQuality(1);
        GS->SetGlobalIlluminationQuality(Q);GS->SetReflectionQuality(Q);
        const FIntPoint Res[]={FIntPoint(1920,1080),FIntPoint(2560,1440),FIntPoint(3840,2160)};
#if PLATFORM_MAC
        EWindowMode::Type TargetWindowMode=EWindowMode::Type(Values[TEXT("window_mode")]);
        if(TargetWindowMode==EWindowMode::Fullscreen)TargetWindowMode=EWindowMode::WindowedFullscreen;
#else
        const EWindowMode::Type TargetWindowMode=EWindowMode::Type(Values[TEXT("window_mode")]);
#endif
        const FIntPoint TargetRes=Res[Values[TEXT("resolution")]];
        GS->SetScreenResolution(TargetRes);GS->SetFullscreenMode(TargetWindowMode);
        GS->SetVSyncEnabled(Values[TEXT("vsync")]!=0);const float Cap[]={30,60,120,0};GS->SetFrameRateLimit(Cap[Values[TEXT("max_fps")]]);
        GS->ApplySettings(false);
        auto CVar=[](const TCHAR* N,float V){if(auto* C=IConsoleManager::Get().FindConsoleVariable(N))C->Set(V,ECVF_SetByGameSetting);};
        const float Percent[]={50,67,75,100};CVar(TEXT("r.ScreenPercentage"),Percent[Values[TEXT("screen_percentage")]]);
        float SecondarySP=100.f;
#if PLATFORM_MAC
        if(TargetWindowMode!=EWindowMode::Windowed && !FParse::Param(FCommandLine::Get(),TEXT("RenderOffscreen")))
        {
            FDisplayMetrics Metrics;
            FDisplayMetrics::RebuildDisplayMetrics(Metrics);
            if(Metrics.PrimaryDisplayHeight>0 && TargetRes.Y<Metrics.PrimaryDisplayHeight)
            {
                SecondarySP=FMath::Clamp(100.f*float(TargetRes.Y)/float(Metrics.PrimaryDisplayHeight),50.f,100.f);
            }
        }
#endif
        CVar(TEXT("r.SecondaryScreenPercentage.GameViewport"),SecondarySP);
        CVar(TEXT("r.TSR.History.ScreenPercentage"),100);CVar(TEXT("r.Nanite.ShadeBinningMode"),1);
    }
    if(Persist){for(const auto& Pair:Values)GConfig->SetInt(TEXT("DragonSettings"),*Pair.Key,Pair.Value,GGameUserSettingsIni);GConfig->Flush(false,GGameUserSettingsIni);}
}
