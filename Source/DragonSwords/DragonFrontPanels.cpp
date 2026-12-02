#include "DragonFrontPanels.h"
#include "DragonGameInstance.h"
#include "DragonSettings.h"
#include "DragonCanvas.h"
#include "Widgets/SLeafWidget.h"
#include "Widgets/SOverlay.h"
#include "Widgets/Layout/SBackgroundBlur.h"
#include "Serialization/JsonSerializer.h"

namespace {
class SDragonFrontPanel : public SLeafWidget
{
public:
    SLATE_BEGIN_ARGS(SDragonFrontPanel){} SLATE_ARGUMENT(UDragonGameInstance*,Game) SLATE_ARGUMENT(EDragonFrontPanelMode,Mode) SLATE_END_ARGS()
    TFunction<void()> Close,Accepted;
    void Construct(const FArguments& A)
    {
        Game=A._Game;Mode=A._Mode;
        FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Game->GetSaveSlotsJson()),Saves);
        if(Saves && Mode!=EDragonFrontPanelMode::NewGame)
        {
            const auto& Arr=SlotRows();
            double Latest=-1.;int32 Best=0;
            for(int32 I=0;I<SlotCount()&&I<Arr.Num();++I)
            {
                const auto R=Arr[RowOffset()+I]->AsObject();
                if(R->GetBoolField(TEXT("occupied")) && R->GetNumberField(TEXT("timestamp"))>Latest)
                {Latest=R->GetNumberField(TEXT("timestamp"));Best=I;}
            }
            Row=Best;
        }
    }
    virtual FVector2D ComputeDesiredSize(float)const override{return {1920,1080};}
    virtual bool SupportsKeyboardFocus()const override{return true;}
    virtual void Tick(const FGeometry& G,double T,float Dt)override
    {SLeafWidget::Tick(G,T,Dt);if(!bFocused){bFocused=true;FSlateApplication::Get().SetKeyboardFocus(SharedThis(this));}}

    UDragonSettings* Settings()const{return Game->GetSubsystem<UDragonSettings>();}
    int32 SlotCount()const{return Mode==EDragonFrontPanelMode::LoadTavern?8:Mode==EDragonFrontPanelMode::ContinueField?4:3;}
    int32 RowOffset()const{return Mode==EDragonFrontPanelMode::LoadTavern?1:0;}
    const TArray<TSharedPtr<FJsonValue>>& SlotRows()const
    {return Saves->GetArrayField(Mode==EDragonFrontPanelMode::ContinueField?TEXT("field_rows"):TEXT("rows"));}

    void Move(int32 Delta){const int32 N=SlotCount();Row=(Row+Delta%N+N)%N;Settings()->PlayCue(TEXT("cursor"));}
    void Confirm()
    {
        if(Mode!=EDragonFrontPanelMode::NewGame)
        {
            const bool bField=Mode==EDragonFrontPanelMode::ContinueField;
            const auto& Arr=SlotRows();
            const int32 Idx=RowOffset()+Row;
            if(!Arr.IsValidIndex(Idx)||!Arr[Idx]->AsObject()->GetBoolField(TEXT("occupied")))
            {
                Settings()->PlayCue(TEXT("error"));return;
            }
            TSharedPtr<FJsonObject> R;FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Game->LoadCampaign(Row,bField)),R);
            if(!R||!R->GetBoolField(TEXT("ok"))){Error=TEXT("記錄無法讀取");Settings()->PlayCue(TEXT("error"));return;}
            auto Callback=Accepted;if(Callback)Callback();Game->EnterTacticalMap();
        }
        else
        {
            Error=Game->BeginCampaign(Settings()->Schema->GetArrayField(TEXT("difficulties"))[Row]->AsObject()->GetStringField(TEXT("id")));
            if(Error.IsEmpty()){Settings()->PlayCue(TEXT("title_start"));auto Callback=Accepted;if(Callback)Callback();}
            else Settings()->PlayCue(TEXT("error"));
        }
    }
    virtual FReply OnKeyDown(const FGeometry&,const FKeyEvent& E)override
    {
        if(E.GetKey()==EKeys::Up||E.GetKey()==EKeys::Down)Move(E.GetKey()==EKeys::Up?-1:1);
        else if(Mode==EDragonFrontPanelMode::LoadTavern && E.GetKey()==EKeys::Left){if(Row>=4)Move(-4);}
        else if(Mode==EDragonFrontPanelMode::LoadTavern && E.GetKey()==EKeys::Right){if(Row+4<8)Move(4);}
        else if(E.GetKey()==EKeys::Enter||E.GetKey()==EKeys::SpaceBar)Confirm();
        else if(E.GetKey()==EKeys::Escape){Settings()->PlayCue(TEXT("cancel"));auto Callback=Close;if(Callback)Callback();}
        return FReply::Handled();
    }
    virtual FReply OnMouseMove(const FGeometry& G,const FPointerEvent& E)override
    {
        const auto P=G.AbsoluteToLocal(E.GetScreenSpacePosition())/(G.GetLocalSize().Y/1080.f);
        for(int32 I=0;I<Hits.Num();++I)if(Hits[I].ContainsPoint(P)&&I!=Row){Move(I-Row);break;}return FReply::Handled();
    }
    virtual FReply OnMouseButtonDown(const FGeometry& G,const FPointerEvent& E)override
    {
        if(E.GetEffectingButton()==EKeys::RightMouseButton){Settings()->PlayCue(TEXT("cancel"));auto Callback=Close;if(Callback)Callback();return FReply::Handled();}
        if(E.GetEffectingButton()!=EKeys::LeftMouseButton)return FReply::Unhandled();
        const auto P=G.AbsoluteToLocal(E.GetScreenSpacePosition())/(G.GetLocalSize().Y/1080.f);
        for(int32 I=0;I<Hits.Num();++I)if(Hits[I].ContainsPoint(P)){if(Row!=I)Move(I-Row);Confirm();break;}return FReply::Handled();
    }
    virtual int32 OnPaint(const FPaintArgs&,const FGeometry& G,const FSlateRect&,FSlateWindowElementList& Out,int32 L,const FWidgetStyle&,bool)const override
    {
        FDragonCanvas C(G,Out,L,Game->GetSubsystem<UDragonUiResources>());Hits.Reset();
        const auto White=C.RGB(244,248,255),Label=C.RGB(150,200,255),Gold=C.RGB(255,214,110),Muted=C.RGB(140,158,190);
        C.Rect(0,0,C.W,1080,FLinearColor(0,0,0,.64),0);
        auto ModeText=[](const FString& M){return M==TEXT("easy")?TEXT("簡單模式"):M==TEXT("beginner")?TEXT("入門模式"):TEXT("普通模式");};
        auto ModeShort=[](const FString& M){return M==TEXT("easy")?TEXT("簡單"):M==TEXT("beginner")?TEXT("入門"):TEXT("普通");};
        auto DrawScaledTheme=[&](const FString& Name,float BX,float BY,float BW,float BH,float Alpha=1.f)
        {
            if(const auto* B=C.UI->ThemeBrush(Name))
                FSlateDrawElement::MakeBox(Out,L+3,C.Geo(BX,BY,BW,BH),B,ESlateDrawEffect::None,FLinearColor(1,1,1,Alpha*C.Opacity));
        };
        if(Mode==EDragonFrontPanelMode::NewGame)
        {
            const float X=(C.W-1160)*.5f,Y=254;C.Panel(TEXT("difficulty_panel"),X,Y);
            C.Text(X+52,Y+30,TEXT("開始新遊戲 · 選擇難度"),40,White,true);C.Text(X+1108,Y+40,TEXT("NEW GAME DIFFICULTY"),22,Label,false,true,1);
            C.Divider(X+44,Y+92,1072,.75);
            const auto& D=Settings()->Schema->GetArrayField(TEXT("difficulties"));
            for(int32 I=0;I<3;++I)
            {
                const auto R=D[I]->AsObject();const float RY=Y+118+124*I;const bool Selected=Row==I;
                if(Selected)C.Panel(TEXT("selection_difficulty"),X+52,RY);else C.Rect(X+52,RY,1056,110,C.RGB(8,18,42,110/255.f));
                C.Text(X+82,RY+16,R->GetStringField(TEXT("title")),34,Selected?Gold:White,true);
                C.Text(X+1078,RY+22,R->GetStringField(TEXT("tag")),24,Selected?Gold:Label,false,false,1);
                C.Text(X+82,RY+64,R->GetStringField(TEXT("desc")),24,Selected?C.RGB(215,228,248):Muted);
                Hits.Add(FSlateRect(X+52,RY,X+1108,RY+110));
            }
            const float FY=Y+516;C.Divider(X+44,FY,1072,.45);
            C.Text(X+52,FY+20,D[Row]->AsObject()->GetStringField(TEXT("note")),25,Gold);
            C.Text(X+52,FY+58,TEXT("↑↓ 選擇難度　　確定 開始新遊戲　　取消 返回標題"),22,Muted);
        }
        else if(Mode==EDragonFrontPanelMode::ContinueField)
        {
            const float X=(C.W-1480)*.5f,Y=216;C.Panel(TEXT("title_load_panel"),X,Y);
            C.Text(X+52,Y+28,TEXT("戰場繼續"),42,White,true);C.Text(X+245,Y+38,TEXT("選擇要繼續的戰場記錄（獨立 4 槽位）"),26,Muted);
            C.Text(X+1428,Y+38,TEXT("CONTINUE TACTICAL SAVE"),22,Label,false,true,1);C.Divider(X+44,Y+90,1392,.75);
            const auto& Arr=SlotRows();
            for(int32 I=0;I<4;++I)
            {
                const auto R=Arr[I]->AsObject();const float RY=Y+112+114*I;const bool Occupied=R->GetBoolField(TEXT("occupied"));
                if(Row==I)DrawScaledTheme(TEXT("selection_title_load"),X+32.f,RY-22.f,1416.f,144.f,1.f);
                C.Text(X+86,RY+18,FString::FromInt(I+1),52,Row==I?Gold:Label,false,true,.5);
                if(Occupied)
                {
                    const int32 Ch=R->GetIntegerField(TEXT("chapter")),Turn=R->GetIntegerField(TEXT("turn"));
                    C.Image(FString::Printf(TEXT("chapter_thumb_%d"),Ch),X+136,RY+8);
                    const FString ChText=(Ch>1?C.UI->String(513+Ch).Replace(TEXT("　"),TEXT("")):TEXT("第一章"))+(Turn>0?FString::Printf(TEXT(" · 第 %d 回合"),Turn):FString());
                    C.Text(X+324,RY+8,ChText,28,Label);
                    C.Text(X+324,RY+42,C.UI->String(549+Ch),42,Row==I?White:C.RGB(220,230,246),true);
                    const FString Diff=R->GetStringField(TEXT("difficulty"));
                    C.Text(X+1190,RY+32,ModeText(Diff),28,Diff==TEXT("easy")?Gold:Diff==TEXT("beginner")?C.RGB(150,236,170):Label,true,false,1);
                    C.Text(X+1412,RY+34,R->GetStringField(TEXT("modified")),30,C.RGB(170,186,214),false,true,1);
                }
                else{C.Rect(X+136,RY+8,150,84,C.RGB(6,14,34,.4));C.Text(X+324,RY+26,TEXT("無戰場記錄"),36,C.RGB(120,136,166,.6));}
                const float TX=X+136,TY=RY+8;C.Line(TX,TY,TX+150,TY,1.2,Label*.5);C.Line(TX+150,TY,TX+150,TY+84,1.2,Label*.5);C.Line(TX+150,TY+84,TX,TY+84,1.2,Label*.5);C.Line(TX,TY+84,TX,TY,1.2,Label*.5);
                Hits.Add(FSlateRect(X+52,RY,X+1428,RY+100));
            }
            const float FY=Y+588;C.Divider(X+44,FY,1392,.45);
            const auto R=Arr[Row]->AsObject();const int32 Ch=R->GetIntegerField(TEXT("chapter")),Turn=R->GetIntegerField(TEXT("turn"));
            const FString Detail=R->GetBoolField(TEXT("occupied"))?FString::Printf(TEXT("%s · 第 %d 回合（%s）"),*C.UI->String(549+Ch),FMath::Max(1,Turn),ModeText(R->GetStringField(TEXT("difficulty")))):TEXT("空槽位");
            C.Text(X+52,FY+18,FString::Printf(TEXT("戰場槽位 %d："),Row+1)+Detail,24,R->GetBoolField(TEXT("occupied"))?Gold:Muted);
            C.Text(X+52,FY+52,TEXT("↑↓ 選擇槽位　　確定 繼續戰場　　取消 返回標題"),22,Muted);
        }
        else
        {
            const float X=(C.W-1480)*.5f,Y=216;C.Panel(TEXT("title_load_panel"),X,Y);
            C.Text(X+52,Y+28,TEXT("讀取進度"),42,White,true);C.Text(X+245,Y+38,TEXT("選擇要讀取的酒館記錄（獨立 8 槽位）"),26,Muted);
            C.Text(X+1428,Y+38,TEXT("LOAD TAVERN SAVE"),22,Label,false,true,1);C.Divider(X+44,Y+90,1392,.75);
            const auto& Arr=SlotRows();
            for(int32 I=0;I<8;++I)
            {
                const auto R=Arr[I+1]->AsObject();
                const int32 Col=I/4,RIdx=I%4;
                const float CX=X+52+Col*698.f,CY=Y+110+RIdx*114.f,CW=678.f,CH=100.f;
                const bool Occupied=R->GetBoolField(TEXT("occupied")),Selected=Row==I;
                if(Selected)DrawScaledTheme(TEXT("selection_title_load"),CX-20.f,CY-22.f,CW+40.f,CH+44.f,1.f);
                else C.Rect(CX,CY,CW,CH,C.RGB(8,18,42,.38f));
                C.Text(CX+28,CY+22,FString::FromInt(I+1),42,Selected?Gold:Label,false,true,.5);
                const float TX=CX+58,TY=CY+14,TW=128.f,TH=72.f;
                if(Occupied)
                {
                    const int32 Ch=R->GetIntegerField(TEXT("chapter"));
                    DrawScaledTheme(FString::Printf(TEXT("chapter_thumb_%d"),Ch),TX,TY,TW,TH,1.f);
                    C.Text(CX+202,CY+10,Ch>1?C.UI->String(513+Ch).Replace(TEXT("　"),TEXT("")):TEXT("第一章"),23,Label);
                    const FString Diff=R->GetStringField(TEXT("difficulty"));
                    C.Text(CX+CW-16,CY+10,ModeShort(Diff),22,Diff==TEXT("easy")?Gold:Diff==TEXT("beginner")?C.RGB(150,236,170):Label,true,false,1);
                    C.Text(CX+202,CY+44,C.UI->String(549+Ch),33,Selected?White:C.RGB(220,230,246),true);
                    C.Text(CX+CW-16,CY+52,R->GetStringField(TEXT("modified")),23,C.RGB(170,186,214),false,true,1);
                }
                else{C.Rect(TX,TY,TW,TH,C.RGB(6,14,34,.4));C.Text(CX+202,CY+30,TEXT("無儲存記錄"),30,C.RGB(120,136,166,.6));}
                C.Line(TX,TY,TX+TW,TY,1.1,Label*.5);C.Line(TX+TW,TY,TX+TW,TY+TH,1.1,Label*.5);C.Line(TX+TW,TY+TH,TX,TY+TH,1.1,Label*.5);C.Line(TX,TY+TH,TX,TY,1.1,Label*.5);
                Hits.Add(FSlateRect(CX,CY,CX+CW,CY+CH));
            }
            const float FY=Y+588;C.Divider(X+44,FY,1392,.45);
            const auto R=Arr[Row+1]->AsObject();const int32 Ch=R->GetIntegerField(TEXT("chapter"));
            const FString Detail=R->GetBoolField(TEXT("occupied"))?C.UI->String(549+Ch)+TEXT("（")+ModeText(R->GetStringField(TEXT("difficulty")))+TEXT("）"):TEXT("空槽位");
            C.Text(X+52,FY+18,FString::Printf(TEXT("酒館槽位 %d："),Row+1)+Detail,24,R->GetBoolField(TEXT("occupied"))?Gold:Muted);
            C.Text(X+52,FY+52,TEXT("↑↓←→ 選擇槽位　　確定 讀取進度　　取消 返回標題"),22,Muted);
        }
        if(!Error.IsEmpty())C.Text(C.W*.5f,100,Error,30,C.RGB(255,160,150),false,false,.5);
        return L+10;
    }
    UDragonGameInstance* Game=nullptr;TSharedPtr<FJsonObject> Saves;EDragonFrontPanelMode Mode=EDragonFrontPanelMode::NewGame;bool bFocused=false;int32 Row=0;FString Error;mutable TArray<FSlateRect> Hits;
};
}
TSharedRef<SWidget> DragonFrontPanels::Create(UDragonGameInstance* Game,EDragonFrontPanelMode Mode,TFunction<void()> Close,TFunction<void()> Accepted)
{
    TSharedPtr<SDragonFrontPanel> Controls;
    auto Overlay=SNew(SOverlay)+SOverlay::Slot()[SNew(SBackgroundBlur).BlurStrength(6).Visibility(EVisibility::HitTestInvisible)]
        +SOverlay::Slot()[SAssignNew(Controls,SDragonFrontPanel).Game(Game).Mode(Mode)];
    Controls->Close=MoveTemp(Close);Controls->Accepted=MoveTemp(Accepted);
    return Overlay;
}
