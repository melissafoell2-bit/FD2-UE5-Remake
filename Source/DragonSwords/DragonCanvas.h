#pragma once
#include "CoreMinimal.h"
#include "DragonFonts.h"
#include "DragonUiResources.h"
#include "Rendering/DrawElements.h"
#include "Fonts/FontMeasure.h"
#include "Framework/Application/SlateApplication.h"
#include "Rendering/SlateRenderer.h"
#include "Styling/CoreStyle.h"

// CC hud_video text uses PIL's la anchor and pixel sizes, including its shadow.
struct FDragonCanvas
{
    const FGeometry& G;FSlateWindowElementList& Out;int32 L;UDragonUiResources* UI;
    float S,W;float Opacity=1.f;float ShadowOffset=2.f,ShadowAlpha=.67f;
    FDragonCanvas(const FGeometry& Geometry,FSlateWindowElementList& Elements,int32 Layer,UDragonUiResources* Resources,float ReferenceHeight=1080.f)
        :G(Geometry),Out(Elements),L(Layer),UI(Resources),S(G.GetLocalSize().Y/ReferenceHeight),W(G.GetLocalSize().X/S){}
    static FLinearColor RGB(int32 R,int32 G,int32 B,float A=1)
    {auto C=FLinearColor::FromSRGBColor(FColor(R,G,B));C.A=A;return C;}
    FPaintGeometry Geo(float X,float Y,float Width,float Height)const
    {return G.ToPaintGeometry(FVector2D(Width*S,Height*S),FSlateLayoutTransform(FVector2D(X*S,Y*S)));}
    FSlateFontInfo Font(int32 Size,bool Bold=false,bool Number=false)const
    {return Number?DragonFonts::Numeral(FMath::RoundToInt(Size*S*.75f)):DragonFonts::Text(FMath::RoundToInt(Size*S*.75f),Bold?2:0);}
    float Measure(const FString& T,int32 Size,bool Bold=false,bool Number=false)const
    {return FSlateApplication::Get().GetRenderer()->GetFontMeasureService()->Measure(T,Font(Size,Bold,Number)).X/S;}
    void Text(float X,float Y,const FString& T,int32 Size,FLinearColor C,bool Bold=false,bool Number=false,float Anchor=0)const
    {
        C.A*=Opacity;const auto F=Font(Size,Bold,Number);const auto M=FSlateApplication::Get().GetRenderer()->GetFontMeasureService();
        X-=Measure(T,Size,Bold,Number)*Anchor;
        Y+=(FMath::CeilToFloat(F.Size*(4.f/3.f)*(Number?.921f:.88f))-M->GetMaxCharacterHeight(F)-M->GetBaseline(F))/S;
        FSlateDrawElement::MakeText(Out,L+5,Geo(X+ShadowOffset,Y+ShadowOffset,W,100),T,F,ESlateDrawEffect::None,FLinearColor(0,0,0,ShadowAlpha*C.A));
        FSlateDrawElement::MakeText(Out,L+6,Geo(X,Y,W,100),T,F,ESlateDrawEffect::None,C);
    }
    void Rect(float X,float Y,float Width,float Height,FLinearColor C,int32 Layer=4)const
    {C.A*=Opacity;FSlateDrawElement::MakeBox(Out,L+Layer,Geo(X,Y,Width,Height),FCoreStyle::Get().GetBrush("WhiteBrush"),ESlateDrawEffect::None,C);}
    void Image(const FString& Name,float X,float Y,float Alpha=1)const
    {if(const auto* B=UI->ThemeBrush(Name))FSlateDrawElement::MakeBox(Out,L+3,Geo(X,Y,B->ImageSize.X,B->ImageSize.Y),B,ESlateDrawEffect::None,FLinearColor(1,1,1,Alpha*Opacity));}
    void Panel(const FString& Name,float X,float Y,float Alpha=1)const{Image(Name,X-39,Y-39,Alpha);}
    void Line(float X,float Y,float X2,float Y2,float Width,FLinearColor C)const
    {C.A*=Opacity;TArray<FVector2D> P={{X*S,Y*S},{X2*S,Y2*S}};FSlateDrawElement::MakeLines(Out,L+4,G.ToPaintGeometry(),P,ESlateDrawEffect::None,C,true,Width*S);}
    void Divider(float X,float Y,float Width,float K=.55f)const
    {
        Line(X,Y,X+Width,Y,11,RGB(70,145,255,.08f*K));Line(X,Y,X+Width,Y,5,RGB(100,175,255,.2f*K));Line(X,Y,X+Width,Y,1.4f,RGB(190,225,255,K));
        for(float E:{X,X+Width}){Line(E-6,Y,E,Y-6,1,RGB(190,225,255,.86));Line(E,Y-6,E+6,Y,1,RGB(190,225,255,.86));Line(E+6,Y,E,Y+6,1,RGB(190,225,255,.86));Line(E,Y+6,E-6,Y,1,RGB(190,225,255,.86));}
    }
};
