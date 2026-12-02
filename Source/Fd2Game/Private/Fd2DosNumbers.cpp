#include "Fd2DosNumbers.h"

namespace Fd2DosNumbers
{
namespace
{
void Image(FFd2IndexedCanvas& C,FFd2DosAssets& A,int32 Id,int32 X,int32 Y)
{if(const auto* I=A.Image(FString::Printf(TEXT("ui/005/%03d"),Id)))C.Blit(*I,X,Y);}
void Crop(FFd2IndexedCanvas& C,const FFd2IndexedImage& I,int32 SX,int32 SY,int32 W,int32 H,int32 X,int32 Y)
{for(int32 J=0;J<H;++J)for(int32 K=0;K<W;++K){const int32 At=(SY+J)*I.Width+SX+K;if(I.Indices.IsValidIndex(At)&&I.Coverage.IsValidIndex(At)&&I.Coverage[At])C.Pixel(X+K,Y+J,I.Indices[At]);}}
void Text(FFd2IndexedCanvas& C,FFd2DosAssets& A,const FString& S,int32 X,int32 Y,int32 Bank)
{
    for(TCHAR Ch:S){if(Ch>=TEXT('0')&&Ch<=TEXT('9'))Image(C,A,Bank+Ch-TEXT('0'),X,Y);
        // Scientific notation uses the original EX label's E, never an OS font.
        else if(Ch==TEXT('E')){if(const auto* I=A.Image(TEXT("ui/005/020")))Crop(C,*I,47,37,6,8,X,Y);}
        X+=6;}
}
uint8 Blue(FFd2DosAssets& A)
{const auto* I=A.Image(TEXT("ui/005/020"));return I?I->Indices[5*I->Width+5]:0;}
}
FString Decimal(fd2::Number Value,int32 MinimumDigits)
{
    FString S=FString::Printf(TEXT("%lld"),static_cast<long long>(fd2::Max(0,Value)));
    while(S.Len()<MinimumDigits)S=TEXT("0")+S;return S;
}
FString Fit(fd2::Number Value,int32 MinimumDigits,int32 Width)
{
    const FString S=Decimal(Value,MinimumDigits);const int32 Capacity=FMath::Max(3,Width/6);
    if(S.Len()<=Capacity)return S;
    // Bounded summary only. Tab / automatic information detail displays every
    // decimal digit. Choose mantissa length against the actual exponent length.
    const FString Raw=Decimal(Value);
    for(int32 M=FMath::Min(Capacity-2,Raw.Len()-1);M>=1;--M){const FString Out=Raw.Left(M)+TEXT("E")+FString::FromInt(Raw.Len()-M);if(Out.Len()<=Capacity)return Out;}
    return Raw.Left(1)+TEXT("E")+FString::FromInt(Raw.Len()-1);
}
void Draw(FFd2IndexedCanvas& C,FFd2DosAssets& A,fd2::Number V,int32 X,int32 Y,int32 Bank,int32 Digits,bool Easy,int32 Width)
{
    V=fd2::Max(0,V);
    if(!Easy&&((Digits==2&&V>99)||(Digits==3&&V>999)))
    {Image(C,A,Digits==2?93:Bank+10,X,Y);return;}
    Text(C,A,Easy&&Width>0?Fit(V,Digits,Width):Decimal(V,Digits),X,Y,Bank);
}
void RunningItem(FFd2IndexedCanvas& C,FFd2DosAssets& A,int32 X,int32 Y)
{
    if(const auto* I=A.Image(TEXT("ui/005/020")))Crop(C,*I,47,48,12,8,X,Y);
    // Original + from the HP consumable label, followed by full movement gain.
    if(const auto* I=A.Image(TEXT("ui/005/066")))Crop(C,*I,0,0,6,8,X+14,Y);
    Draw(C,A,fd2::EasyRunningPillAmount,X+21,Y,42,0,true);
}
void ExperienceItem(FFd2IndexedCanvas& C,FFd2DosAssets& A,int32 X,int32 Y)
{
    if(const auto* I=A.Image(TEXT("ui/005/020")))Crop(C,*I,47,37,12,8,X,Y);
    Draw(C,A,fd2::EasyExperiencePillAmount,X+14,Y,42,0,true);
}
int32 BarPixels(fd2::Number V,fd2::Number Maximum)
{
    if(Maximum<=0||V<=0)return 0;
    return static_cast<int32>((static_cast<__int128>(fd2::Min(V,Maximum))*101)/Maximum)+1;
}
bool NeedsDetail(const fd2::Unit& U)
{
    return U.level>99999||U.experience>99999||U.move>99999||U.attack>9999||U.defense>9999||
        U.baseDexterity>9999||U.hit>9999||U.evade>9999||U.hp>999999999||U.maxHp>999999999||U.mp>999999999||U.maxMp>999999999;
}
void PartyHeader(FFd2IndexedCanvas& C,FFd2DosAssets& A,const fd2::Unit& U)
{
    const auto* Panel=A.Image(TEXT("ui/005/020"));if(!Panel)return;
    const uint8 Bg=Blue(A);C.Rect(98,28,214,61,Bg,true);
    // Keep the source labels, but give four-digit values their own columns.
    // The original HP/MP labels occupied the space after two-digit LV/MV.
    const auto Label=[&](int SX,int SY,int W,int X,int Y){Crop(C,*Panel,SX,SY,W,8,X,Y);};
    Label(46,26,18,144,33);Label(46,37,18,144,44);Label(46,48,18,144,55);
    Label(46,60,18,144,67);Label(46,72,18,144,79);
    Label(7,48,17,99,55);Label(3,60,21,95,67);Label(7,72,17,99,79);
    Label(84,25,19,198,32);Label(84,44,19,198,51);
    const auto N=[&](fd2::Number V,int32 X,int32 Y,int32 Digits,int32 Width,int32 Bank=42){Draw(C,A,V,X,Y,Bank,Digits,true,Width);};
    N(U.level,165,33,2,30);N(U.experience,165,44,2,30);N(U.move,165,55,2,30);
    N(U.baseDexterity,117,55,3,24);N(U.hit,117,67,3,24,U.status[2]?119:42);N(U.evade,117,79,3,24,U.status[2]?119:42);
    N(U.attack,165,67,3,24,U.status[0]?119:42);N(U.defense,165,79,3,24,U.status[1]?119:42);
    const auto Bar=[&](fd2::Number V,fd2::Number Max,int Y,int Bank){
        // Reuse the original empty-track colors and cap/center glyphs at84px.
        for(int X=0;X<85;++X)Crop(C,*Panel,110,25,1,8,222+X,Y);
        const int Count=BarPixels(V,Max)*84/102;if(Count<=0)return;
        Image(C,A,Bank,222,Y);for(int I=1;I<Count;++I)Image(C,A,Bank+1,222+I,Y);Image(C,A,Bank+2,222+Count,Y);
    };
    Bar(U.hp,U.maxHp,33,23);Bar(U.mp,U.maxMp,52,26);
    const auto Pair=[&](fd2::Number V,fd2::Number Max,int32 Y){
        C.Rect(198,Y,114,8,Bg,true);const FString L=Fit(V,3,54),R=Fit(Max,3,54);
        const int32 X=312-(L.Len()+1+R.Len())*6;
        Text(C,A,L,X,Y,V==Max?31:42);
        if(const auto* I=A.Image(TEXT("ui/005/020")))Crop(C,*I,195,34,6,8,X+L.Len()*6,Y);
        Text(C,A,R,X+(L.Len()+1)*6,Y,31);
    };
    Pair(U.hp,U.maxHp,41);Pair(U.mp,U.maxMp,59);
}
void Details(FFd2IndexedCanvas& C,FFd2DosAssets& A,const fd2::Unit& U)
{
    Image(C,A,21,5,94);
    const auto* Panel=A.Image(TEXT("ui/005/020"));if(!Panel)return;
    // Two 150px columns: source label + up to19 decimal digits (int64 max).
    // HP/MP rows preserve the original current / maximum relationship.
    struct Entry{fd2::Number V;int32 SX,SY,W,Bank;};
    const Entry E[12]={
        {U.level,46,26,18,42},{U.experience,46,37,18,42},
        {U.hp,84,25,19,U.hp==U.maxHp?31:42},{U.maxHp,195,34,6,31},
        {U.mp,84,44,19,U.mp==U.maxMp?31:42},{U.maxMp,195,34,6,31},
        {U.attack,46,60,18,U.status[0]?119:42},{U.defense,46,72,18,U.status[1]?119:42},
        {U.hit,3,60,21,U.status[2]?119:42},{U.evade,7,72,17,U.status[2]?119:42},
        {U.baseDexterity,7,48,17,42},{U.move,46,48,18,42}};
    for(int32 I=0;I<12;++I){const int32 X=12+(I%2)*152,Y=101+(I/2)*14;
        Crop(C,*Panel,E[I].SX,E[I].SY,E[I].W,8,X,Y);Draw(C,A,E[I].V,X+26,Y,E[I].Bank,0,true);}
}
void FieldHp(FFd2IndexedCanvas& C,FFd2DosAssets& A,fd2::Number Hp,fd2::Number Max,FIntPoint Origin)
{
    const FString S=Decimal(Hp,3);const int32 Bank=Hp==Max?31:42;
    if(S.Len()<=5){Text(C,A,S,Origin.X+FMath::Max(3,18-S.Len()*3),Origin.Y+21,Bank);return;}
    // A long value gets its own blue strip above the field panel, inside the
    // viewport on either side. The terrain labels and portrait keep their space.
    const int32 W=S.Len()*6+8,X=FMath::Clamp(Origin.X,4,316-W),Y=Origin.Y-13;
    const auto* I=A.Image(TEXT("ui/005/130"));
    const uint8 Light=I?I->Indices[1*I->Width+4]:205,Dark=I?I->Indices[3*I->Width+4]:76;
    C.Rect(X,Y,W,12,Light,true);C.Rect(X+1,Y+1,W-2,10,Dark,true);C.Rect(X+2,Y+2,W-4,8,Blue(A),true);
    Text(C,A,S,X+4,Y+2,Bank);
}
}
