#include "STownHud.h"
#include "TownGameMode.h"
#include "TownDeployment.h"
#include "TownPromotion.h"
#include "DragonGameInstance.h"
#include "DragonCanvas.h"
#include "DragonRenderReadiness.h"
#include "Engine/Texture2D.h"
#include "Serialization/JsonSerializer.h"

namespace {
double Ease(double T){T=FMath::Clamp(T,0.,1.);return T*T*(3-2*T);}
bool BlinkPhase(double T,double Phase)
{
    static const double D[]={1.428,.110,.989,.110,2.417,.110,1.099,.110,3.515,.110};
    double V=FMath::Fmod(T+Phase,9.998);for(int32 I=0;I<10;++I){if(V<D[I])return I%2!=0;V-=D[I];}return false;
}
bool Blink(double T,int32 Identity){return BlinkPhase(T,Identity*.7);}
FGeometry ViewGeometry(const FGeometry& G)
{
    const FVector2D Size=G.GetLocalSize();const float S=FMath::Min(Size.X/1920.f,Size.Y/1200.f);
    const FVector2D View=FVector2D(1920,1200)*S;
    return G.MakeChild(View,FSlateLayoutTransform((Size-View)*.5));
}
void Art(FDragonCanvas& C,const FSlateBrush* B,float X,float Y,float W=-1,float H=-1,int32 Layer=3)
{if(B)FSlateDrawElement::MakeBox(C.Out,C.L+Layer,C.Geo(X,Y,W<0?B->ImageSize.X:W,H<0?B->ImageSize.Y:H),B,ESlateDrawEffect::None,FLinearColor(1,1,1,C.Opacity));}
FString ChapterName(int32 N)
{
    const FString Digits=TEXT("一二三四五六七八九");FString S;
    if(N<10&&N>0)S=Digits.Mid(N-1,1);else if(N<20)S=TEXT("十")+(N%10?Digits.Mid(N%10-1,1):TEXT(""));
    else S=Digits.Mid(N/10-1,1)+TEXT("十")+(N%10?Digits.Mid(N%10-1,1):TEXT(""));
    return TEXT("第")+S+TEXT("章");
}
void BlurTown(const FGeometry& View,FSlateWindowElementList& Out,int32 Layer,float Radius)
{
    if(FPlatformMisc::SupportsBackbufferSampling())
        {
            const FSlateRect Bounds=View.GetRenderBoundingRect();const float Strength=Radius*Bounds.GetSize().X/1920.f;
            int32 Kernel=FMath::RoundToInt(Strength*3),Downsample=0;
            if(Kernel>9){Downsample=Kernel>=64?(Kernel>=96?4:3):2;Kernel/=Downsample;}
            if(Kernel%2==0)++Kernel;Kernel=FMath::Clamp(Kernel,3,255);
            const int32 Width=FMath::DivideAndRoundUp(FMath::RoundToInt(Bounds.GetSize().X),FMath::Max(1,Downsample));
            const int32 Height=FMath::DivideAndRoundUp(FMath::RoundToInt(Bounds.GetSize().Y),FMath::Max(1,Downsample));
            const FPaintGeometry Paint(Bounds.GetTopLeft(),Bounds.GetSize(),View.GetAccumulatedLayoutTransform().GetScale());
            Out.PushClip(FSlateClippingZone(View));
            FSlateDrawElement::MakePostProcessBlur(Out,Layer,Paint,FVector4f(Kernel,FMath::Max(.5f,Strength)/FMath::Max(1,Downsample),Width,Height),Downsample,FVector4f(0));
            Out.PopClip();
        }
}
void Information(FDragonCanvas& C,const TSharedPtr<FJsonObject>& P,bool Spells,double T)
{
    const auto White=C.RGB(244,248,255),Label=C.RGB(150,200,255);const float Y0=60;
    auto A=[&](FString Key,float X,float Y,float W=-1,float H=-1){Art(C,C.UI->ThemeBrush(Key),X,Y+Y0,W,H);};
    auto Text=[&](float X,float Y,const FString& S,int32 Size,FLinearColor Color,bool Bold=false,bool Number=false,float Anchor=0){C.Text(X,Y+Y0,S,Size,Color,Bold,Number,Anchor);};
    Art(C,C.UI->ThemeBrush(TEXT("info_panel")),1,1+Y0,-1,-1,1);
    Art(C,C.UI->InformationPortrait(Blink(T,P->GetIntegerField(TEXT("identity")))),40,40+Y0,560,1000,2);
    A(TEXT("camp_friend"),644,72);const auto* Emblem=C.UI->ThemeBrush(TEXT("camp_friend"));const float NX=644+(Emblem?Emblem->ImageSize.X:84)+26;
    const FString Name=C.UI->String(P->GetIntegerField(TEXT("name_sid"))),Race=C.UI->String(P->GetIntegerField(TEXT("race_sid")));
    Text(NX,70,Name,56,White,true);const float RX=NX+C.Measure(Name,56,true)+34;Text(RX,90,Race,34,Label);
    Text(RX+C.Measure(Race,34)+26,90,C.UI->String(P->GetIntegerField(TEXT("job_sid"))),34,Label);A(TEXT("info_divider"),605,145);
    const auto Exact=P->GetObjectField(TEXT("exact_numbers"));const auto& Status=P->GetArrayField(TEXT("status"));
    auto Number=[&](float X,float Y,const FString& S,float W,int32 Size,FLinearColor Col)
    {const float Width=C.Measure(S,Size,false,true);Text(X,Y,S,FMath::Max(16,FMath::RoundToInt(Size*FMath::Min(1.f,W/FMath::Max(1.f,Width)))),Col,false,true,1);};
    auto Stat=[&](float X,float Y,const TCHAR* Lab,const TCHAR* Key,int32 Buff=-1)
    {Text(X,Y+8,Lab,30,Label,false,true);Number(X+150,Y-2,Exact->GetStringField(Key),86,46,Buff>=0&&Status[Buff]->AsNumber()>0?C.RGB(255,214,110):White);};
    Stat(644,214,TEXT("LV"),TEXT("level"));Stat(644,276,TEXT("EX"),TEXT("experience"));Stat(644,338,TEXT("MV"),TEXT("move"));
    Stat(844,214,TEXT("AP"),TEXT("attack"),0);Stat(844,276,TEXT("DP"),TEXT("defense"),1);Stat(1044,214,TEXT("DX"),TEXT("dexterity"));
    Stat(1044,276,TEXT("HIT"),TEXT("hit"),2);Stat(1044,338,TEXT("EV"),TEXT("evade"),2);
    for(int32 I=0;I<3;++I)
    {
        const float Y=214+I*62;
        if(I<2)
        {
            const TCHAR* K=I?TEXT("mp"):TEXT("hp"),*MK=I?TEXT("max_mp"):TEXT("max_hp");
            const double V=P->GetNumberField(K),Max=P->GetNumberField(MK);const FString Prefix=I?TEXT("mp"):TEXT("hp");
            Text(1264,Y+8,I?TEXT("MP"):TEXT("HP"),30,Label,false,true);A(Prefix+TEXT("_empty"),1334,Y+24,248,12);
            C.Out.PushClip(FSlateClippingZone(C.Geo(1334,Y+Y0+24,Max>0?248*FMath::Clamp(V/Max,0.,1.):0,12)));A(Prefix+TEXT("_full"),1334,Y+24,248,12);C.Out.PopClip();
            const FString M=TEXT("/ ")+Exact->GetStringField(MK);const float MW=FMath::Min(118.f,C.Measure(M,30,false,true));
            Number(1836,Y+8,M,118,30,C.RGB(190,205,230));Number(1826-MW,Y-2,Exact->GetStringField(K),230-MW,46,V==Max?White:C.RGB(134,238,158));
        }
        else
        {
            const double ExpV=P->GetNumberField(TEXT("experience"));
            Text(1264,Y+8,TEXT("EX"),30,Label,false,true);A(TEXT("exp_empty"),1334,Y+24,248,12);
            C.Out.PushClip(FSlateClippingZone(C.Geo(1334,Y+Y0+24,248*FMath::Clamp(ExpV/100.,0.,1.),12)));A(TEXT("exp_full"),1334,Y+24,248,12);C.Out.PopClip();
            const FString M=TEXT("/ 100");const float MW=FMath::Min(118.f,C.Measure(M,30,false,true));
            Number(1836,Y+8,M,118,30,C.RGB(190,205,230));Number(1826-MW,Y-2,Exact->GetStringField(TEXT("experience")),230-MW,46,C.RGB(162,218,255));
        }
    }
    const TCHAR* StatusNames[]={TEXT("poison"),TEXT("paralyze"),TEXT("forbid")};
    for(int32 I=0;I<3;++I)if(Status[I+3]->AsNumber()>0)A(FString(TEXT("tile_"))+StatusNames[I],844+62*I,336,52,52);
    A(TEXT("info_divider"),605,393);Text(644,456,Spells?TEXT("法術"):TEXT("道具"),42,White,true);
    const auto& Rows=P->GetArrayField(Spells?TEXT("spells"):TEXT("inventory"));
    for(int32 I=0;I<Rows.Num();++I)
    {
        const auto R=Rows[I]->AsObject();const float X=664+(I/4)*(Spells?400:600),Y=530+(I%4)*108;const int32 Id=R->GetIntegerField(TEXT("id"));
        if(Spells){Text(X,Y+14,C.UI->SpellName(Id),40,C.RGB(214,226,246));Text(X+200,Y+22,TEXT("−MP"),30,Label,false,true);Text(X+350,Y+8,FString::FromInt(R->GetIntegerField(TEXT("mp_cost"))),46,White,false,true,1);}
        else
        {
            A(TEXT("tile_")+R->GetStringField(TEXT("kind"))+(R->GetBoolField(TEXT("equipped"))?TEXT("_equipped"):TEXT("")),X,Y+6);
            Text(X+92,Y+14,C.UI->Tokens(R->GetArrayField(TEXT("name_tokens"))),40,C.RGB(214,226,246));
            const FString StatLabel=R->GetStringField(TEXT("stat"));if(!StatLabel.IsEmpty()){Text(X+360,Y+22,StatLabel,30,Label,false,true);Text(X+540,Y+8,FString::FromInt(R->GetIntegerField(TEXT("amount"))),46,White,false,true,1);}
        }
    }
}
}
void SDragonTownHud::Tick(const FGeometry& G,double Now,float Dt)
{
    SLeafWidget::Tick(G,Now,Dt);if(!bFocused&&Town.IsValid()&&Town->bReady){bFocused=true;FSlateApplication::Get().SetKeyboardFocus(SharedThis(this));}
}
FReply SDragonTownHud::OnKeyDown(const FGeometry&,const FKeyEvent& E)
{if(Town.IsValid())Town->Input(E.GetKey(),E.IsShiftDown(),E.IsControlDown(),E.IsAltDown());return FReply::Handled();}
FReply SDragonTownHud::Mouse(const FGeometry& G,const FPointerEvent& E,bool Click)
{
    if(!Town.IsValid()||!Town->bReady)return FReply::Handled();const auto V=ViewGeometry(G);const FVector2D P=V.AbsoluteToLocal(E.GetScreenSpacePosition())/V.GetLocalSize()*FVector2D(1920,1200);
    if(!Click&&P.Equals(LastMouse,.5))return FReply::Handled();LastMouse=P;
    if(Click&&E.GetEffectingButton()==EKeys::RightMouseButton){Town->Input(EKeys::Escape);return FReply::Handled();}
    for(const auto& H:Hits)if(H.Rect.ContainsPoint(P)){Town->Pointer(H.Original,Click);return FReply::Handled();}
    const int32 Page=Town->State->GetIntegerField(TEXT("page"));if(Click&&(Page==12||Page==14||Page==15||Page==18||Page==19))Town->Input(EKeys::Enter);
    return FReply::Handled();
}
FReply SDragonTownHud::OnMouseMove(const FGeometry& G,const FPointerEvent& E){return Mouse(G,E,false);}
FReply SDragonTownHud::OnMouseButtonDown(const FGeometry& G,const FPointerEvent& E){return Mouse(G,E,true);}
FReply SDragonTownHud::OnMouseWheel(const FGeometry&,const FPointerEvent& E)
{if(Town.IsValid())Town->Input(E.GetWheelDelta()>0?EKeys::Up:EKeys::Down);return FReply::Handled();}
int32 SDragonTownHud::OnPaint(const FPaintArgs&,const FGeometry& G,const FSlateRect&,FSlateWindowElementList& Out,int32 L,const FWidgetStyle&,bool)const
{
    if(!Town.IsValid()||!Town->State)return L;Hits.Empty();const auto S=Town->State;auto* GI=Town->GetGameInstance<UDragonGameInstance>();auto* UI=GI->GetSubsystem<UDragonUiResources>();
    FDragonCanvas Full(G,Out,L,UI,1200);
    const auto View=ViewGeometry(G);FDragonCanvas C(View,Out,L,UI,1200);const auto White=C.RGB(244,248,255),Label=C.RGB(150,200,255),Gold=C.RGB(255,214,110),Red=C.RGB(236,120,104);
    const int32 Page=S->GetIntegerField(TEXT("page")),Selection=S->GetIntegerField(TEXT("selection")),First=S->GetIntegerField(TEXT("first_visible"));const double T=Town->Clock;
    const FString Shop=S->GetStringField(TEXT("interior"));const auto& Party=S->GetArrayField(TEXT("party"));
    auto A=[&](FString Key,float X,float Y,float W=-1,float H=-1){Art(C,UI->TownBrush(Key),X,Y,W,H);};
    auto AF=[&](FString Key,float X,float Y,float W=-1,float H=-1){Art(Full,UI->TownBrush(Key),X,Y,W,H);};
    auto Hit=[&](float X,float Y,float W,float H,float OX,float OY){Hits.Add({FSlateRect(X,Y,X+W,Y+H),FVector2D(OX,OY)});};
    auto Dialogue=[&](FString Text,float X=72,bool FullyPrinted=false)
    {
        C.ShadowOffset=3;C.ShadowAlpha=180.f/255;float CX=X,Y=714;int32 N=FullyPrinted?MAX_int32:FMath::FloorToInt(FMath::Max(0.,T-Town->MessageAt)*45),Count=0;
        for(TCHAR Ch:Text){if(Ch=='\n'){CX=X;Y+=114;continue;}if(Count++>=N)break;const FString One=FString::Chr(Ch);C.Text(CX,Y,One,64,C.RGB(238,243,251));CX+=C.Measure(One,64)+6;}
        C.ShadowOffset=2;C.ShadowAlpha=.67;
    };
    auto Button=[&](FString Name,float X,float Y,bool Selected,bool Caption)
    {
        const int32 Frame=1+int32(FMath::Max(0.,T-Town->SelectionAt)/(2*65536./1193182))%4;
        A(TEXT("button/")+Name+TEXT("/")+(Selected?FString::Printf(TEXT("selected_%d"),Frame):TEXT("normal")),X-43,Y-43);
        if(Caption)
        {
            const TMap<FString,FString> Labels={{TEXT("info"),TEXT("情報")},{TEXT("save"),TEXT("記錄")},{TEXT("load"),TEXT("讀取")},{TEXT("exit"),TEXT("離開")},{TEXT("buy"),TEXT("買")},{TEXT("sell"),TEXT("賣")},{TEXT("equip"),TEXT("裝備")},{TEXT("give"),TEXT("交給")},{TEXT("revive"),TEXT("復活")},{TEXT("promote"),TEXT("轉職")}};
            if(const auto* CaptionText=Labels.Find(Name))C.Text(X+72,Y+124,*CaptionText,28,Selected?White:Label,Selected,false,.5);
        }
    };
    if(Town->bPromotionPresenting&&Town->PromotionVisual>=ATownGameMode::PromotionNunDuration)
    {DragonPromotion::Draw(Full,*Town.Get());return L+60;}
    // Touch the canonical UI shader while the existing load/fade gate covers
    // the church. Its cooked shaders and first Slate draw precede interaction.
    if(!Town->bReady&&Shop==TEXT("church"))Art(Full,UI->PromotionBand(),0,300,Full.W,600);
    if(S->GetBoolField(TEXT("skip_town")))Full.Rect(0,0,Full.W,1200,FLinearColor::Black,0);
    if(Shop.IsEmpty()&&!S->GetBoolField(TEXT("skip_town")))
    {
        const int32 Option=S->GetIntegerField(TEXT("town_option"));const auto& Markers=S->GetArrayField(TEXT("marker_positions"));
        const float Zoom=Town->CameraZoom;
        auto MapX=[Zoom](double MX){return float((MX-960.)*Zoom+960.);};
        auto MapY=[Zoom](double MY){return float((MY-600.)*Zoom+600.);};
        if(Markers.IsValidIndex(Option))
        {
            const auto& M=Markers[Option]->AsArray();
            A(TEXT("outer/cursor"),MapX((M[0]->AsNumber()+12)*6)-60,MapY(M[1]->AsNumber()*6)-26+7*FMath::Sin(2*PI*T/.9)-60);
        }
        for(int32 I=0;I<FMath::Min(5,Markers.Num());++I)
        {const auto& M=Markers[I]->AsArray();Hit(MapX(M[0]->AsNumber()*6),MapY(M[1]->AsNumber()*6),144,144,M[0]->AsNumber()+12,M[1]->AsNumber()+12);}
        if(Page==0)
        {
            const FString LKey=FString::Printf(TEXT("outer/label/%d"),Option);
            const auto* LB=UI->TownBrush(LKey);
            const float LW=LB?LB->ImageSize.X:450.f;
            AF(LKey,Full.W-LW-24.f,961.f);
        }
    }
    if(!Shop.IsEmpty())
    {
        AF(Shop+TEXT("/title"),34,40);
        if(Shop!=TEXT("tavern")&&Page!=14&&Page!=15&&Page!=19)
        {
            AF(TEXT("money/panel"),-14,526);AF(TEXT("coin/24"),44,585);Full.Text(390,598,TEXT("元"),30,Label,false,false,1);
            const FString Current=S->GetStringField(TEXT("gold_exact"));const int64 New=FCString::Atoi64(*Current),Old=FCString::Atoi64(*Town->GoldBefore);const double El=T-Town->GoldAt;
            if(Current.Len()>8||Town->GoldBefore.Len()>8)Full.Text(352,580,Current,FMath::Max(18,FMath::RoundToInt(52*FMath::Min(1.f,250.f/Full.Measure(Current,52,false,true)))),White,false,true,1);
            else
            {
                const FString NS=FString::Printf(TEXT("%08lld"),New),OS=FString::Printf(TEXT("%08lld"),Old);float Advance=0;
                for(int32 I=0;I<10;++I)Advance=FMath::Max(Advance,Full.Measure(FString::FromInt(I),52,false,true));Advance+=1;
                for(int32 I=0;I<8;++I)
                {
                    const int32 Pos=8-I,OD=OS[I]-'0',ND=NS[I]-'0',Steps=New>Old?(ND-OD+10)%10:(OD-ND+10)%10;
                    const double U=FMath::Min(double(Steps),FMath::Max(0.,El)/.11),Value=El>=1?ND:OD+(New>Old?U:-U),Fraction=Value-FMath::FloorToDouble(Value);
                    if(Pos>FMath::Max(Current.Len(),Town->GoldBefore.Len()))continue;
                    const float Op=Full.Opacity;double Progress=Steps?U/Steps:1;
                    if(Pos>Current.Len())Full.Opacity*=1-Progress;else if(Pos>Town->GoldBefore.Len())Full.Opacity*=Progress;
                    const float X=352-Pos*Advance;Out.PushClip(FSlateClippingZone(Full.Geo(X-4,590,Advance+8,48)));
                    for(int32 J=0;J<2;++J){if(J==1&&Fraction<.001)continue;const int32 Digit=(int32(FMath::FloorToDouble(Value))+J+20)%10;Full.Text(X+Advance/2,580+(J-Fraction)*48,FString::FromInt(Digit),52,White,false,true,.5);}
                    Out.PopClip();Full.Opacity=Op;
                }
            }
            if(El>=0&&El<1&&New!=Old)
            {const float Op=Full.Opacity;Full.Opacity*=(1-Ease((El-.45)/.55))*(1-FMath::Pow(1-FMath::Clamp(El/.15,0.,1.),3));Full.Text(352,548-46*(1-FMath::Pow(1-El,3)),FString(New>Old?TEXT("+"):TEXT("−"))+FString::Printf(TEXT("%lld"),FMath::Abs(New-Old)),44,New>Old?C.RGB(170,240,160):C.RGB(255,196,120),false,true,1);Full.Opacity=Op;}
        }
        if(Page!=14&&Page!=15&&Page!=19)
        {
            const float Alpha=Full.Opacity;
            if(Town->bRevivalPresenting)Full.Opacity*=1-Ease(Town->RevivalVisual/.3);
            else if(Town->bPromotionPresenting)Full.Opacity*=1-Ease(Town->PromotionVisual/.3);
            else Full.Opacity*=Ease((T-FMath::Max(Town->RevivalReturnAt,Town->PromotionReturnAt))/.4);
            AF(Shop+TEXT("/dialog"),-14,628,Full.W+28.f,604.f);Full.Opacity=Alpha;
        }
    }
    const bool Deploy=Page==10||((Page==11||Page==12)&&S->GetIntegerField(TEXT("return_page"))==10&&!S->GetBoolField(TEXT("deployment_order_committed")));
    if(Deploy)
    {
        BlurTown(G,Out,L+8,3);
        const float Open=Ease((T-Town->DeploymentAt)/.4);
        Full.L=L+9;Full.Rect(0,0,Full.W,1200,FLinearColor(0,0,0,.58*FMath::Min(1.f,Open*1.4f)),0);Full.L=L;
        FDragonCanvas Deployment(View,Out,L+9,UI,1200);DragonDrawDeployment(Deployment,*Town.Get(),Hit);
        C.L=L+20;Full.L=L+20;
    }
    if(Page!=9)CachedSaveSlotsPage=Page;
    if(Page==1)
    {
        Dialogue(UI->Tokens(S->GetArrayField(TEXT("message_tokens"))));const auto& Buttons=S->GetArrayField(TEXT("buttons"));
        for(int32 I=0;I<Buttons.Num();++I){Button(Buttons[I]->AsString(),1206+156*I,1014,I==S->GetIntegerField(TEXT("menu_index")),true);Hit(1206+156*I,1014,144,154,213+26*I,179);}
    }
    else if(Page==2||Page==3||Page==4||Page==5||Page==6||Page==7||Page==8)
    {
        const auto& Rows=S->GetArrayField(TEXT("rows"));const bool Items=Page==2||Page==4||Page==6,Single=Page==7||Page==8;const int32 Cols=Single?1:2;
        const float X0=Items?60:84,Y0=Items?714:702,CW=Items?888:792;
        const double FirstAnimated=FMath::Lerp(double(Town->PreviousFirst),double(First),Ease((T-Town->ScrollAt)/.16));
        Out.PushClip(FSlateClippingZone(C.Geo(30,682,1836,480)));
        const auto Position=[&](int32 I){return FVector2D(X0+(I%Cols)*CW,Y0+(I/Cols-FirstAnimated/Cols)*156);};
        const auto Current=Position(Selection),Old=Position(Town->PreviousSelection);const auto SP=FMath::Lerp(Old,Current,Ease((T-Town->SelectionAt)/.12));
        A(TEXT("selection/")+FString(Items?TEXT("stock"):Single?TEXT("church"):TEXT("party")),SP.X-2-39,SP.Y+(Items?-6:2)-39);
        for(int32 I=0;I<Rows.Num();++I)
        {
            const auto P=Position(I);if(P.Y<520||P.Y>1190)continue;const auto R=Rows[I]->AsObject();const bool Selected=I==Selection;
            const float Alpha=C.Opacity;C.Opacity*=FMath::Clamp(FMath::Min((P.Y+134-682)/22,(1162-P.Y)/22),0.,1.);const auto NameColor=Selected?White:C.RGB(214,226,246);
            if(Items)
            {
                const auto* Kind=UI->TownBrush(TEXT("kind/")+R->GetStringField(TEXT("kind")));const float KW=Kind?Kind->ImageSize.X:100;
                A(TEXT("kind/")+R->GetStringField(TEXT("kind")),P.X+40+(100-KW)/2,P.Y+62-(Kind?Kind->ImageSize.Y:100)/2);
                const bool Eq=R->GetBoolField(TEXT("equipped"));C.Text(P.X+160,P.Y+(Eq?18:34),UI->Tokens(R->GetArrayField(TEXT("name_tokens"))),50,NameColor,Selected);
                if(Eq)C.Text(P.X+160,P.Y+84,TEXT("裝備中"),26,Gold);
                const FString Stat=R->GetStringField(TEXT("stat"));if(!Stat.IsEmpty()){C.Text(P.X+566,P.Y+24,Stat,28,Label,false,true);C.Text(P.X+790,P.Y+10,FString::FromInt(R->GetIntegerField(TEXT("amount"))),44,NameColor,false,true,1);}
                A(TEXT("coin/14"),P.X+558,P.Y+76);C.Text(P.X+750,P.Y+74,R->GetStringField(TEXT("price_exact")),44,Page==2&&R->GetNumberField(TEXT("price"))>FCString::Atoi64(*S->GetStringField(TEXT("gold_exact")))?Red:Gold,false,true,1);C.Text(P.X+790,P.Y+86,TEXT("元"),26,Label,false,false,1);
            }
            else
            {
                const int32 Index=R->GetIntegerField(TEXT("party_index"));if(!Party.IsValidIndex(Index)){C.Opacity=Alpha;continue;}const auto U=Party[Index]->AsObject();const int32 Form=U->GetIntegerField(TEXT("form"));
                const float X=P.X-16,Y=P.Y-10,HX=X+52;A(FString::Printf(TEXT("head/%d/%d"),Form,int32(Blink(T,U->GetIntegerField(TEXT("identity"))))),HX,Y+10);
                A(Selected?TEXT("head/border_selected"):TEXT("head/border_normal"),HX-39,Y+10-39);
                C.Text(X+204,Y+(Single?42:22),UI->String(U->GetIntegerField(TEXT("name_sid"))),50,NameColor,Selected);
                if(!Single)C.Text(X+206,Y+86,UI->String(U->GetIntegerField(TEXT("job_sid"))),30,Label);
                else
                {
                    C.Text(X+712,Y+50,UI->String(U->GetIntegerField(TEXT("race_sid"))),40,Label);C.Text(X+982,Y+50,UI->String(U->GetIntegerField(TEXT("job_sid"))),40,NameColor);
                    int32 Cost;if(R->TryGetNumberField(TEXT("revival_cost"),Cost)){A(TEXT("coin/16"),X+1240,Y+52);C.Text(X+1530,Y+44,FString::FromInt(Cost),48,Cost>FCString::Atoi64(*S->GetStringField(TEXT("gold_exact")))?Red:Gold,false,true,1);C.Text(X+1572,Y+58,TEXT("元"),28,Label,false,false,1);}
                }
            }
            C.Opacity=Alpha;if(I>=First&&I<First+3*Cols)Hit(P.X,P.Y,Single?1640:Items?860:740,134,10+(Single?0:I%2*150),120+(I-First)/Cols*26);
        }
        Out.PopClip();const int32 Frame=int32(T/.88*16)%16;
        if(First>0)A(FString::Printf(TEXT("arrow/up/%d"),Frame),1768,684);
        if(First+3*Cols<Rows.Num())A(FString::Printf(TEXT("arrow/down/%d"),Frame),1768,1050);
    }
    else if(S->GetBoolField(TEXT("promotion_text_active")))
    {
        const auto Text=S->GetObjectField(TEXT("promotion_text"));const int32 Portrait=Text->GetIntegerField(TEXT("portrait"));
        const bool Character=Portrait>=0&&Portrait<128;const auto& Lines=Text->GetArrayField(TEXT("lines"));
        if(Character)
        {
            const int32 Mouth=Text->GetBoolField(TEXT("printing"))?TArray<int32>{0,1,2,1}[int32(T/.08)%4]:BlinkPhase(T,Portrait*.3)?3:0;
            if(auto* Texture=UI->DialoguePortrait(Mouth)){FSlateBrush B;B.SetResourceObject(Texture);B.ImageSize=FVector2D(430,430);Art(C,&B,54,718);}
        }
        C.ShadowOffset=3;C.ShadowAlpha=180.f/255;
        for(int32 I=0;I<Lines.Num();++I)
        {
            float X=Character?560:72,Y=714+I*114;
            for(TCHAR Ch:UI->Tokens(Lines[I]->AsArray()))
            {if(Ch=='\n'){X=Character?560:72;Y+=114;continue;}const FString One=FString::Chr(Ch);C.Text(X,Y,One,64,C.RGB(238,243,251));X+=C.Measure(One,64)+6;}
        }
        C.ShadowOffset=2;C.ShadowAlpha=.67;
        if(Page==11)for(int32 I=0;I<2;++I)
        {Button(I?TEXT("no"):TEXT("yes"),1392+192*I,1008,I==S->GetIntegerField(TEXT("confirmation_index")),false);Hit(1392+192*I,1008,144,120,244+32*I,176);}
        else if(Text->GetBoolField(TEXT("waiting")))A(FString::Printf(TEXT("wait/%d"),int32(T/.66*16)%16),830,1060);
    }
    else if(Page==18&&Town->bPromotionPresenting)
    {
        const float Alpha=C.Opacity;C.Opacity*=1-Ease(Town->PromotionVisual/.3);
        Dialogue(Town->PromotionPrompt,72,true);C.Opacity=Alpha;
    }
    else if(Page==16||Page==17)
    {
        const float Alpha=C.Opacity;C.Opacity*=1-Ease(Town->RevivalVisual/.3);
        Dialogue(UI->Tokens(S->GetArrayField(TEXT("message_tokens"))),72,true);C.Opacity=Alpha;
    }
    else if(Page==9)
    {
        const bool Saving=S->GetBoolField(TEXT("saving"));
        C.Text(60,668,Saving?TEXT("酒館記錄"):TEXT("酒館讀取"),42,White,true);C.Line(60,722,236,722,2,White);
        C.Text(264,678,Saving?TEXT("選擇要記錄的酒館槽位（獨立 8 槽位）"):TEXT("選擇要讀取的酒館記錄（獨立 8 槽位）"),26,Label);
        // Batch 205: event-driven save slot cache keyed on SaveSlotsRevision + page entry (0 stat() syscalls per frame in OnPaint)
        const uint64 SaveRev=GI->GetSaveSlotsRevision();
        if(CachedSaveSlotsPage!=9 || CachedSaveSlotsRevision!=SaveRev || !CachedSaveSlots.IsValid())
        {
            CachedSaveSlots.Reset();
            FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(GI->GetSaveSlotsJson()),CachedSaveSlots);
            CachedSaveSlotsRevision=SaveRev;
            CachedSaveSlotsPage=9;
        }
        const TSharedPtr<FJsonObject>& Slots=CachedSaveSlots;
        if(Slots)for(const auto& V:Slots->GetArrayField(TEXT("rows")))
        {
            const auto R=V->AsObject();const int32 I=R->GetIntegerField(TEXT("index"));if(I<0||I>=8)continue;
            const bool Occupied=R->GetBoolField(TEXT("occupied")),Selected=I==Selection;
            const int32 Col=I/4,RIdx=I%4;
            const float CX=48.f+Col*924.f,CY=738.f+RIdx*108.f,CW=896.f,CH=96.f;
            const float Op=C.Opacity;if(!Saving&&!Occupied)C.Opacity*=.46f;
            if(Selected)A(TEXT("selection/save"),CX-24.f,CY-20.f,CW+48.f,CH+40.f);
            else C.Rect(CX,CY,CW,CH,C.RGB(8,18,42,.36f));
            C.Text(CX+34.f,CY+18.f,FString::FromInt(I+1),46,Selected?Gold:Label,false,true,.5);
            const float TX=CX+70.f,TY=CY+12.f,TW=128.f,TH=72.f;
            if(Occupied)
            {
                const int32 Chapter=R->GetIntegerField(TEXT("chapter"));
                Art(C,UI->ThemeBrush(FString::Printf(TEXT("chapter_thumb_%d"),Chapter)),TX,TY,TW,TH);
                C.Text(CX+216.f,CY+10.f,ChapterName(Chapter),26,Label);
                const FString Diff=R->GetStringField(TEXT("difficulty")),ModeLabel=R->GetStringField(TEXT("mode"));
                C.Text(CX+CW-20.f,CY+10.f,ModeLabel,24,Diff==TEXT("easy")?Gold:Diff==TEXT("beginner")?C.RGB(150,236,170):Label,true,false,1);
                C.Text(CX+216.f,CY+44.f,UI->String(549+Chapter),38,Selected?White:C.RGB(220,230,246),true);
                C.Text(CX+CW-20.f,CY+52.f,R->GetStringField(TEXT("modified")),26,C.RGB(170,186,214),false,true,1);
            }
            else
            {
                C.Rect(TX,TY,TW,TH,C.RGB(6,14,34,.78));
                C.Text(CX+216.f,CY+26.f,UI->String(514).Replace(TEXT("<"),TEXT("")).Replace(TEXT(">"),TEXT("")),34,C.RGB(130,146,176));
            }
            C.Line(TX,TY,TX+TW,TY,1.1f,Label*.5f);C.Line(TX+TW,TY,TX+TW,TY+TH,1.1f,Label*.5f);
            C.Line(TX+TW,TY+TH,TX,TY+TH,1.1f,Label*.5f);C.Line(TX,TY+TH,TX,TY,1.1f,Label*.5f);
            C.Opacity=Op;Hit(CX,CY,CW,CH,Col?200.f:40.f,119.f+RIdx*19.f);
        }
    }
    else if(Page==11||Page==12)
    {
        if(Shop.IsEmpty())
        {
            AF(TEXT("tavern/dialog"),-14,628,Full.W+28.f,604.f);const bool Typing=(T-Town->MessageAt)*45<UI->Tokens(S->GetArrayField(TEXT("message_tokens"))).Len();
            const int32 Mouth=Typing?TArray<int32>{0,1,2,1}[int32(T/.08)%4]:Blink(T,0)?3:0;
            if(auto* Texture=UI->SystemPortrait(Mouth)){FSlateBrush B;B.SetResourceObject(Texture);B.ImageSize=FVector2D(430,430);Art(C,&B,54,718);}
        }
        FString Text=UI->Tokens(S->GetArrayField(TEXT("exit_prompt_tokens")));if(!Text.IsEmpty())Text+=TEXT("\n");Text+=UI->Tokens(S->GetArrayField(TEXT("message_tokens")));Dialogue(Text,Shop.IsEmpty()?560:72);
        if(Page==11)for(int32 I=0;I<2;++I){Button(I?TEXT("no"):TEXT("yes"),1392+192*I,1008,I==S->GetIntegerField(TEXT("confirmation_index")),false);Hit(1392+192*I,1008,144,120,244+32*I,176);}
        else if(S->GetBoolField(TEXT("wait_arrow"))&&(T-Town->MessageAt)*45>=Text.Len())A(FString::Printf(TEXT("wait/%d"),int32(T/.66*16)%16),830,1060);
    }
    else if(Page==14||Page==15||Page==19)
    {
        // CC shop_flow.info_frame: blur the shop (including its title) by six
        // reference pixels, then dim to 42%, before drawing the 1080p panel.
        // Parameters follow the installed Slate SBackgroundBlur implementation.
        BlurTown(G,Out,L+8,6);
        Full.L=L+9;Full.Rect(0,0,Full.W,1200,FLinearColor(0,0,0,.58),0);Full.L=L;
        FDragonCanvas Info(View,Out,L+9,UI,1200);
        const int32 I=S->GetIntegerField(TEXT("party_index"));if(Party.IsValidIndex(I))Information(Info,Party[I]->AsObject(),Page==15,T);
    }
    if(Town->bRevivalPresenting)
    {
        const double El=Town->RevivalVisual,Peak=118./39.;
        const double FlashAlpha=El<Peak?Ease((El-Peak+.22)/.22):El<Peak+.25?1:1-Ease((El-Peak-.25)/.5);
        Full.Rect(0,0,Full.W,1200,C.RGB(255,246,222,.82*FlashAlpha),18);
    }
    if(Town->bPromotionPresenting)
    {const double Peak=108./39.;Full.Rect(0,0,Full.W,1200,C.RGB(200,225,255,.85*Ease((Town->PromotionVisual-Peak+.25)/.3)),18);}
    else if(T-Town->PromotionReturnAt<.4)Full.Rect(0,0,Full.W,1200,FLinearColor(0,0,0,1-Ease((T-Town->PromotionReturnAt)/.4)),18);
    Full.Rect(0,0,Full.W,1200,FLinearColor(0,0,0,Town->Fade),20);
    if(!Town->bReady||!Town->Error.IsEmpty())
    {FDragonCanvas Loading(G,Out,L+21,UI,1200);Loading.Text(Loading.W*.5f,550,Town->Error.IsEmpty()?GI->GetSubsystem<UDragonRenderReadiness>()->StatusText(TEXT("Place")):Town->Error,32,White,true,false,.5);}
    return L+60;
}
