#pragma once
#include "DragonCanvas.h"
#include "TownGameMode.h"

// CC deploy_video.py geometry. This draws the source party and selection only;
// FFd2DosTown owns goal, mandatory members, reordering and confirmation.
inline void DragonDrawDeployment(FDragonCanvas& C, const ATownGameMode& Town,
    TFunctionRef<void(float,float,float,float,float,float)> Hit)
{
    const auto State=Town.State;
    const auto& Party=State->GetArrayField(TEXT("party"));
    if(Party.Num()<2)return;
    const int32 Selection=State->GetIntegerField(TEXT("selection"));
    const int32 Goal=State->GetIntegerField(TEXT("deployment_goal"));
    const int32 Member=FMath::Clamp(Selection+1,1,Party.Num()-1);
    const auto Unit=Party[Member]->AsObject();
    const auto Exact=Unit->GetObjectField(TEXT("exact_numbers"));
    const double T=Town.Clock;
    auto Ease=[](double V){V=FMath::Clamp(V,0.,1.);return V*V*(3-2*V);};
    const float Open=Ease((T-Town.DeploymentAt)/.4);
    const float Y0=60+FMath::RoundToFloat(36*(1-Open));
    const auto White=C.RGB(244,248,255),Label=C.RGB(150,200,255),Gold=C.RGB(255,214,110);
    C.Opacity=Open;
    auto Art=[&](const FString& Key,float X,float Y,float W=-1,float H=-1,int32 Layer=3)
    {
        if(const auto* B=C.UI->TownBrush(Key))
            FSlateDrawElement::MakeBox(C.Out,C.L+Layer,C.Geo(X,Y+Y0,W<0?B->ImageSize.X:W,H<0?B->ImageSize.Y:H),B,ESlateDrawEffect::None,FLinearColor(1,1,1,C.Opacity));
    };
    auto Text=[&](float X,float Y,const FString& S,int32 Size,FLinearColor Color,bool Bold=false,bool Number=false,float Anchor=0)
    {C.Text(X,Y+Y0,S,Size,Color,Bold,Number,Anchor);};
    auto Num=[&](float X,float Y,const FString& Value,float Width,int32 Size,FLinearColor Color)
    {
        const float Measured=C.Measure(Value,Size,false,true);
        Text(X,Y,Value,FMath::Max(16,FMath::RoundToInt(Size*FMath::Min(1.f,Width/FMath::Max(1.f,Measured)))),Color,false,true,1);
    };
    Art(TEXT("deploy/panel"),1,1,-1,-1,1);
    const int32 Form=Unit->GetIntegerField(TEXT("form"));
    static const double BlinkDurations[]={1.428,.110,.989,.110,2.417,.110,1.099,.110,3.515,.110};
    double Phase=FMath::Fmod(T+Unit->GetIntegerField(TEXT("identity"))*.7,10.098);bool Closed=false;
    for(int32 I=0;I<10;++I){if(Phase<BlinkDurations[I]){Closed=I%2!=0;break;}Phase-=BlinkDurations[I];}
    Art(FString::Printf(TEXT("deploy/bust/%d/%d"),Form,int32(Closed)),40,40);
    const float X0=514;
    const FString Name=C.UI->String(Unit->GetIntegerField(TEXT("name_sid")));
    const FString Race=C.UI->String(Unit->GetIntegerField(TEXT("race_sid")));
    Text(X0,70,Name,56,White,true);
    const float RX=X0+C.Measure(Name,56,true)+34;
    Text(RX,90,Race,34,Label);
    Text(RX+C.Measure(Race,34)+26,90,C.UI->String(Unit->GetIntegerField(TEXT("job_sid"))),34,Label);
    const TCHAR* Keys[]={TEXT("level"),TEXT("move"),TEXT("attack"),TEXT("defense"),TEXT("hit"),TEXT("evade")};
    const TCHAR* Labels[]={TEXT("LV"),TEXT("MV"),TEXT("AP"),TEXT("DP"),TEXT("HIT"),TEXT("EV")};
    for(int32 I=0;I<6;++I)
    {
        const float X=X0+(I/2)*235,Y=176+(I%2)*62;
        Text(X,Y+8,Labels[I],30,Label,false,true);
        Num(X+175,Y-2,Exact->GetStringField(Keys[I]),115,46,White);
    }
    for(int32 I=0;I<2;++I)
    {
        const float Y=318+I*62;const FString Key=I?TEXT("mp"):TEXT("hp"),MaxKey=I?TEXT("max_mp"):TEXT("max_hp");
        const double Value=Unit->GetNumberField(Key),Max=Unit->GetNumberField(MaxKey);
        Text(X0,Y+8,I?TEXT("MP"):TEXT("HP"),30,Label,false,true);
        const float BX=X0+70,BW=1440-230-BX;
        auto Bar=[&](const FString& S)
        {if(const auto* B=C.UI->ThemeBrush(S))FSlateDrawElement::MakeBox(C.Out,C.L+3,C.Geo(BX,Y+Y0+24,BW,11),B,ESlateDrawEffect::None,FLinearColor(1,1,1,C.Opacity));};
        Bar(Key+TEXT("_empty"));
        C.Out.PushClip(FSlateClippingZone(C.Geo(BX,Y+Y0+24,Max>0?BW*FMath::Clamp(Value/Max,0.,1.):0,11)));
        Bar(Key+TEXT("_full"));C.Out.PopClip();
        const FString Maximum=TEXT("/ ")+Exact->GetStringField(MaxKey);const float MW=FMath::Min(138.f,C.Measure(Maximum,30,false,true));
        Num(1440,Y+8,Maximum,138,30,C.RGB(190,205,230));
        Num(1430-MW,Y-2,Exact->GetStringField(Key),220-MW,46,White);
    }
    C.Line(470,70+Y0,470,440+Y0,1.3,C.RGB(170,205,250,.55));
    C.Line(1466,76+Y0,1466,430+Y0,1.3,C.RGB(170,205,250,.5));
    int32 Chosen=0;for(int32 I=1;I<Party.Num();++I)Chosen+=Party[I]->AsObject()->GetBoolField(TEXT("deployed"))?1:0;
    Text(1490,74,TEXT("出戰人數"),32,Label);
    const FString GoalText=TEXT("/ ")+FString::FromInt(Goal);Text(1800,140,GoalText,38,C.RGB(190,205,230),false,true,1);
    Text(1786-C.Measure(GoalText,38,false,true),106,FString::FromInt(Chosen),96,Chosen>=Goal?Gold:White,false,true,1);
    Text(1490,238,TEXT("剩餘人數"),32,Label);
    Text(1800,270,FString::FromInt(Goal-Chosen),96,Chosen<Goal?C.RGB(134,238,158):Gold,false,true,1);
    Art(FString::Printf(TEXT("deploy/face/%d"),Party[0]->AsObject()->GetIntegerField(TEXT("form"))),1490,384,44,44);
    Text(1546,390,FString::Printf(TEXT("索爾 必定出戰 · 合計 %d 人"),Goal+1),24,C.RGB(190,205,230));
    C.Divider(84,462+Y0,1752);
    // CC's demonstration contains two rows; a real late-game roster may have
    // more. Keep the same tiles/columns, exposing the source-selected row.
    const int32 FirstRow=FMath::Max(0,Selection/10-1);
    const auto Position=[FirstRow](int32 I){return FVector2D(113+(I%10)*172,498+(I/10-FirstRow)*236);};
    float CursorLift=0;
    for(int32 I=1;I<Party.Num();++I)
    {
        if((I-1)/10<FirstRow||(I-1)/10>=FirstRow+2)continue;
        const auto P=Party[I]->AsObject();const int32 Identity=P->GetIntegerField(TEXT("identity"));
        const bool Selected=P->GetBoolField(TEXT("deployed"));
        const auto* At=Town.DeploymentToggles.Find(Identity);
        const double Since=At?T-*At:1;
        const float K=Selected?Ease(Since/.25):1-Ease(Since/.25);
        const double U=FMath::Clamp(Since/.3,0.,1.)-1;
        const float Lift=16*(Selected&&At?1+3.2*U*U*U+2.2*U*U:K);
        if(I==Member)CursorLift=Lift;
        const auto Pos=Position(I-1);const float X=Pos.X,Y=Pos.Y-FMath::RoundToFloat(Lift);
        const float Alpha=C.Opacity;const int32 Shape=P->GetIntegerField(TEXT("form"));
        C.Opacity=Alpha*K;Art(TEXT("deploy/selected_glow"),X-39,Y-39);C.Opacity=Alpha;
        Art(FString::Printf(TEXT("deploy/stone/%d"),Shape),X,Y);
        C.Opacity=Alpha*K;Art(FString::Printf(TEXT("deploy/face/%d"),Shape),X,Y);C.Opacity=Alpha;
        Art(K>.5?TEXT("deploy/rim/1"):TEXT("deploy/rim/0"),X-39,Y-39);
        C.Opacity=Alpha*K;const float CheckScale=.6+.4*K;
        Art(TEXT("deploy/check"),X+140-32*CheckScale,Y+6-32*CheckScale,64*CheckScale,64*CheckScale);C.Opacity=Alpha;
        if(P->GetBoolField(TEXT("deployment_required")))Art(TEXT("deploy/required"),X-14,Y-14);
        Text(X+73,Y+160,C.UI->String(P->GetIntegerField(TEXT("name_sid"))),26,K>.5?White:C.RGB(150,162,186),K>.5,false,.5);
        if(State->GetIntegerField(TEXT("page"))==10)Hit(X,Y+Y0,146,190,23+((I-1)%10)*28+14,100+((I-1)/10)*30+15);
    }
    const auto CP=Position(Member-1);const float Pad=6+3*FMath::Sin(2*PI*T*1.1),X=CP.X-Pad,Y=CP.Y-CursorLift-Pad;
    Art(TEXT("deploy/corner/0"),X-39,Y-39);
    Art(TEXT("deploy/corner/1"),X+146+2*Pad-69,Y-39);
    Art(TEXT("deploy/corner/2"),X+146+2*Pad-69,Y+146+2*Pad-69);
    Art(TEXT("deploy/corner/3"),X-39,Y+146+2*Pad-69);
    const int32 ArrowFrame=int32(T/.88*16)%16;
    if(FirstRow>0)Art(FString::Printf(TEXT("arrow/up/%d"),ArrowFrame),1790,450);
    if(Party.Num()-1>(FirstRow+2)*10)Art(FString::Printf(TEXT("arrow/down/%d"),ArrowFrame),1790,920);
    Art(TEXT("deploy/required"),107,984,32,32);
    Text(150,986,FString::Printf(TEXT("本章必須出場　　　確定：選上 / 取消　　選滿 %d 人出發"),Goal),24,C.RGB(170,186,214));
    C.Opacity=1;
}
