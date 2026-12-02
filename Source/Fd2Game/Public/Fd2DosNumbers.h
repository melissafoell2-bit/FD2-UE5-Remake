#pragma once
#include "Fd2DosAssets.h"
#include "Fd2Core.h"

// Indexed DOS glyphs only. Easy keeps the int64 owner through presentation.
namespace Fd2DosNumbers
{
FString Decimal(fd2::Number Value,int32 MinimumDigits=0);
FString Fit(fd2::Number Value,int32 MinimumDigits,int32 Width);
void Draw(FFd2IndexedCanvas& C,FFd2DosAssets& Assets,fd2::Number Value,int32 X,int32 Y,int32 Bank,int32 Digits,bool Easy,int32 Width=0);
void RunningItem(FFd2IndexedCanvas& C,FFd2DosAssets& Assets,int32 X,int32 Y);
void ExperienceItem(FFd2IndexedCanvas& C,FFd2DosAssets& Assets,int32 X,int32 Y);
void PartyHeader(FFd2IndexedCanvas& C,FFd2DosAssets& Assets,const fd2::Unit& Unit);
bool NeedsDetail(const fd2::Unit& Unit);
void Details(FFd2IndexedCanvas& C,FFd2DosAssets& Assets,const fd2::Unit& Unit);
void FieldHp(FFd2IndexedCanvas& C,FFd2DosAssets& Assets,fd2::Number Hp,fd2::Number Maximum,FIntPoint Origin);
int32 BarPixels(fd2::Number Value,fd2::Number Maximum);
}
