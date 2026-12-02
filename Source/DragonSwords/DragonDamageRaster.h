#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <string>
#include <vector>

// Display-only rasterizer of CC battle_video.damage_pop. The bank contains
// Optima face 1 coverage, never a rule value or a rendered damage string.
namespace DragonDamageRaster
{
struct Glyph {int Offset=0,Width=0,Height=0,X=0,Y=0;};
struct Face {int Advance=0,Baseline=0;std::array<Glyph,10> Glyphs;};
struct Image {int Width=0,Height=0;std::vector<uint8_t> RGBA;};
inline int Div255(int N){return ((N+128)+((N+128)>>8))>>8;}

// Match the CC Pillow GaussianBlur(10): three extended-box passes per axis,
// including its 24-bit weights and byte rounding at each pass. Algorithm:
// https://github.com/python-pillow/Pillow/blob/11.3.0/src/libImaging/BoxBlur.c
inline void Blur(std::vector<uint8_t>& Mask,int Width,int Height)
{
    const float Variance=100.f/3.f;
    const float Length=std::sqrt(12.0*Variance+1.0);
    const float Whole=std::floor((Length-1.0)/2.0);
    const float Fraction=(2*Whole+1)*(Whole*(Whole+1)-3*Variance)/(6*(Variance-(Whole+1)*(Whole+1)));
    const float Radius=Whole+Fraction;
    const int R=int(Radius);const uint32_t Weight=uint32_t(float(1<<24)/(2*Radius+1));
    const uint32_t Edge=((1<<24)-(2*R+1)*Weight)/2;
    std::vector<uint8_t> Scratch(Mask.size());
    for(int Axis=0;Axis<2;++Axis)
    {
        const int Lines=Axis?Width:Height,Count=Axis?Height:Width,Step=Axis?Width:1;
        for(int Pass=0;Pass<3;++Pass)
        {
            for(int Line=0;Line<Lines;++Line)
            {
                const int Base=Axis?Line:Line*Width;
                auto At=[&](int X){return int(Mask[Base+std::clamp(X,0,Count-1)*Step]);};
                int Sum=0;for(int X=-R;X<=R;++X)Sum+=At(X);
                for(int X=0;X<Count;++X)
                {
                    const uint32_t Value=Sum*Weight+(At(X-R-1)+At(X+R+1))*Edge;
                    Scratch[Base+X*Step]=uint8_t((Value+(1<<23))>>24);
                    Sum+=At(X+R+1)-At(X-R);
                }
            }
            Mask.swap(Scratch);
        }
    }
}
inline Image Render(const uint8_t* Bank,const Face& Font,const std::string& Text,bool Healing=false)
{
    Image Out;const int Advance=Font.Advance*int(Text.size());
    Out.Width=(Advance+81)&~1;Out.Height=200;
    const int Pixels=Out.Width*Out.Height;
    std::vector<uint8_t> Fill(Pixels),Stroke(Pixels);
    const int X0=int(std::floor(Out.Width*.5-Advance*.5)),Baseline=100+Font.Baseline;
    for(int I=0;I<int(Text.size());++I)
    {
        const auto& G=Font.Glyphs[Text[I]-'0'];
        for(int Y=0;Y<G.Height;++Y)for(int X=0;X<G.Width;++X)
        {
            const int To=(Baseline+G.Y+Y)*Out.Width+X0+I*Font.Advance+G.X+X;
            const uint8_t* P=Bank+G.Offset+2*(Y*G.Width+X);
            Fill[To]=P[0]+Div255(Fill[To]*(255-P[0]));
            Stroke[To]=P[1]+Div255(Stroke[To]*(255-P[1]));
        }
    }
    std::vector<uint8_t> Alpha(Pixels),Glow;
    for(int I=0;I<Pixels;++I)Alpha[I]=Fill[I]+Div255(Stroke[I]*(255-Fill[I]));
    Glow=Alpha;Blur(Glow,Out.Width,Out.Height);Out.RGBA.resize(Pixels*4);
    // Healing shares CC's Optima masks, six-pixel outline and Gaussian glow.
    // Its green colors come from CC battle_video.hp_bar's existing palette.
    const int FillColor[]={255,250,240};
    const int DamageStroke[]={150,24,18},DamageGlow[]={255,120,60};
    const int HealStroke[]={60,176,96},HealGlow[]={170,246,180};
    const int* StrokeColor=Healing?HealStroke:DamageStroke;
    const int* GlowColor=Healing?HealGlow:DamageGlow;
    for(int I=0;I<Pixels;++I)
    {
        const int FA=Fill[I],SA=Stroke[I],A=Alpha[I];
        const int GA=int((float(Glow[I])/255.f*.6f)*255.f);
        const int Blend=GA*(255-A),Combined=A*255+Blend;
        for(int C=0;C<3;++C)
        {
            const int Front=A?int(std::lround(double(FillColor[C]*FA*255+StrokeColor[C]*SA*(255-FA))/(A*255))):0;
            Out.RGBA[I*4+C]=Combined?uint8_t(std::lround(double(Front*A*255+GlowColor[C]*Blend)/Combined)):0;
        }
        Out.RGBA[I*4+3]=Div255(Combined);
    }
    return Out;
}
}
