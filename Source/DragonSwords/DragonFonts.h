#pragma once
#include "CoreMinimal.h"
#include "Fonts/SlateFontInfo.h"

namespace DragonFonts
{
    TSharedPtr<const FCompositeFont> Composite(int32 SubFace=0);
    FSlateFontInfo Text(int32 Size,int32 SubFace=0);
    FSlateFontInfo Numeral(int32 Size);
}
