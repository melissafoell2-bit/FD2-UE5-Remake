#pragma once
#include "CoreMinimal.h"
#include "Fd2Core.h"

// Easy-only text extensions; original DOS archives and glyph IDs stay intact.
namespace Fd2DosEasyItems
{
inline constexpr int32 PillNameSid=181+fd2::EasyExperiencePillId; // unused source string396
inline constexpr int32 RunningNameSid=181+fd2::EasyRunningPillId; // unused source string397
inline constexpr int32 PillSuffixGlyph=1824;
inline constexpr int32 RunningGlyph=1825,StepGlyph=1826;
// Separate16px bitmap extensions; no original glyph/atlas entry is replaced.
inline constexpr uint16 RunningRows[16]={
    0x7c80,0x4480,0x44fe,0x7d02,0x11fa,0x114a,0x5d4a,0x51fa,
    0x5102,0x5186,0x5180,0x59fc,0x6182,0xc182,0x00fe,0};
inline constexpr uint16 StepRows[16]={
    0x0200,0x2200,0x23f8,0x2200,0x2200,0x7ffe,0x0200,0x1280,
    0x2240,0x4224,0x8228,0x0250,0x00a0,0x0300,0x3c00,0};
// New16x16 丸, using the source 九486 stroke grid plus the interior dot.
inline constexpr uint16 PillSuffixRows[16]={
    0x0800,0x0800,0x0840,0xffe0,0x0840,0x2840,0x1840,0x0c40,
    0x0a40,0x0940,0x1040,0x1042,0x2042,0xc03e,0,0};
inline TArray<int32> PillName(){return {450,451,PillSuffixGlyph};} // source 經450 / 驗451
inline TArray<int32> RunningName(){return {RunningGlyph,StepGlyph,PillSuffixGlyph};}
inline TArray<int32> Name(int32 Id){return Id==fd2::EasyRunningPillId?RunningName():PillName();}
inline const uint16* GlyphRows(int32 Id){return Id==PillSuffixGlyph?PillSuffixRows:Id==RunningGlyph?RunningRows:Id==StepGlyph?StepRows:nullptr;}
}
