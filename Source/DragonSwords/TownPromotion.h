#pragma once
#include "DragonCanvas.h"
#include "TownGameMode.h"
#include <cmath>

// CC town_ui.promo_band. Geometry, timing and random constants are visual only.
namespace DragonPromotion
{
inline double Ease(double X){X=FMath::Clamp(X,0.,1.);return X*X*(3-2*X);}
inline double Out(double X){return 1-FMath::Pow(1-FMath::Clamp(X,0.,1.),3);}
inline bool Blink(double T,int Form)
{
    double U=FMath::Fmod(T+Form*.4,9.998);const double Durations[]={1.428,.110,.989,.110,2.417,.110,1.099,.110,3.515,.110};
    for(int I=0;I<10;++I){if(U<Durations[I])return I%2==1;U-=Durations[I];}return false;
}
inline void Art(FDragonCanvas& C,const FSlateBrush* B,float X,float Y,float W=-1,float H=-1,int Layer=3)
{if(B)FSlateDrawElement::MakeBox(C.Out,C.L+Layer,C.Geo(X,Y,W<0?B->ImageSize.X:W,H<0?B->ImageSize.Y:H),B,ESlateDrawEffect::None,FLinearColor(1,1,1,C.Opacity));}

// A narrow Gaussian edge uses shared textures without generating per-frame
// portrait masks. Only the two 60px edge strips need extra Slate clips.
template<class Draw> void SoftBand(FDragonCanvas& C,double Open,const Draw& Paint)
{
    const double Top=600-300*Open,Bottom=600+300*Open;const float Alpha=C.Opacity;
    const auto Slice=[&](double A,double B)
    {
        if(B<=A)return;const double Mid=(A+B)*.5;
        C.Opacity=Alpha*.5*(1+std::erf((Mid-Top)/14.1421356237))*.5*(1+std::erf((Bottom-Mid)/14.1421356237));
        C.Out.PushClip(FSlateClippingZone(C.Geo(0,A,C.W,B-A)));Paint();C.Out.PopClip();
    };
    if(Bottom-Top<=60)for(double Y=Top-30;Y<Bottom+30;Y+=3)Slice(Y,FMath::Min(Y+3,Bottom+30));
    else
    {
        for(double Y=Top-30;Y<Top+30;Y+=3)Slice(Y,Y+3);
        Slice(Top+30,Bottom-30);
        for(double Y=Bottom-30;Y<Bottom+30;Y+=3)Slice(Y,Y+3);
    }
    C.Opacity=Alpha;
}
inline void Draw(FDragonCanvas& C,const ATownGameMode& Town)
{
    const double U=Town.PromotionVisual-ATownGameMode::PromotionNunDuration,T=Town.Clock;
    const double Open=U<3.5?Ease(U/.35):1-Ease((U-3.5)/.35);
    const float XOff=(C.W-1920.f)*.5f;
    C.Rect(0,0,C.W,1200,FLinearColor::Black,0);
    Art(C,C.UI->PromotionBand(),0,300,C.W,600,1);
    if(Open>.01)for(double Y:{600-300*Open,600+300*Open})Art(C,C.UI->TownBrush(TEXT("promotion/blue_line")),0,Y-64,C.W,128,2);
    const bool New=U>=1.865;const int32 Form=New?Town.PromotionNewForm:Town.PromotionOldForm;
    const auto* Bust=C.UI->TownBrush(FString::Printf(TEXT("promotion/bust/%d/%d"),Form,int32(Blink(T,Form))));
    const float OriginalAlpha=C.Opacity;
    SoftBand(C,Open,[&]()
    {
        const float ClipAlpha=C.Opacity;const double Slide=New||U>=.8?1:Out((U-.35)/.45);
        const double Close=U>3.5?1-Ease((U-3.5)/.35):1;
        C.Opacity*=Slide*Close;
        Art(C,Bust,XOff+820-(Bust?Bust->ImageSize.X:0)*.5+520*(1-Slide),260);
        C.Opacity=ClipAlpha;
        if(U>=.65&&U<3.85)
        {
            C.Opacity*=Close*(New?1:FMath::Min(1.,(U-.65)/.3));
            const FString OldJob=C.UI->String(150+Town.PromotionOldJob);
            if(!New)C.Text(XOff+1290,560,OldJob,64,C.RGB(214,226,246));
            else
            {
                C.Text(XOff+1290,470,OldJob+TEXT("　→"),40,C.RGB(150,200,255));
                Art(C,C.UI->TownBrush(FString::Printf(TEXT("promotion/job/%d"),Town.PromotionNewJob)),XOff+1226,488);
                Art(C,C.UI->TownBrush(TEXT("promotion/gold_line")),XOff+1290,598,420*Out((U-2.)/.5),128);
            }
            C.Opacity=ClipAlpha;
        }
        if(New&&U<3.85)
        {
            const double K=FMath::Clamp((U-2.)/.3,0.,1.)*Close;
            for(const auto& V:C.UI->PromotionStars())
            {
                const auto& Star=V->AsArray();const double Phase=FMath::Fmod(T*.45+Star[2]->AsNumber(),1.);
                const double A=K*FMath::Sin(PI*Phase);if(A<8./255)continue;
                const double Radius=Star[3]->AsNumber()*(.6+.4*FMath::Sin(PI*Phase));
                C.Opacity=ClipAlpha*A;
                Art(C,C.UI->TownBrush(TEXT("promotion/sparkle")),XOff+820+Star[0]->AsNumber()-Radius,900-Phase*Star[1]->AsNumber()*3.2-Radius,2*Radius,2*Radius);
            }
        }
        C.Opacity=ClipAlpha;
    });
    C.Opacity=OriginalAlpha;
    if(U>=1.7&&U<2.35)C.Rect(0,0,C.W,1200,C.RGB(235,244,255,.92*(U<2?Ease((U-1.7)/.3):1-Ease((U-2)/.35))),10);
    if(U<.2)C.Rect(0,0,C.W,1200,C.RGB(200,225,255,.85*(1-U/.2)),11);
}
}
