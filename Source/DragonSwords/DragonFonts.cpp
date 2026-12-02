#include "DragonFonts.h"
#include "Fonts/CompositeFont.h"
#include "Misc/Paths.h"

TSharedPtr<const FCompositeFont> DragonFonts::Composite(int32 SubFace)
{
    static TMap<int32,TSharedPtr<const FCompositeFont>> Fonts;
    if(const auto* Existing=Fonts.Find(SubFace))return *Existing;
    auto Font=MakeShared<FCompositeFont>();
    auto& E=Font->DefaultTypeface.Fonts.AddDefaulted_GetRef();
    E.Name=TEXT("Regular");
    E.Font=FFontData(TEXT("/System/Library/Fonts/Hiragino Sans GB.ttc"),EFontHinting::Default,EFontLoadingPolicy::LazyLoad,SubFace);
    // Same font/face as CC hud_video.py, info_video.py and town_ui.py.
    // Original DOS glyph IDs are decoded to Unicode before reaching Slate.
    // Never install a pixel-font/PUA fallback in the new game.
    Fonts.Add(SubFace,Font);return Font;
}
FSlateFontInfo DragonFonts::Text(int32 Size,int32 SubFace)
{return FSlateFontInfo(Composite(SubFace),Size);}
FSlateFontInfo DragonFonts::Numeral(int32 Size)
{
    static TSharedPtr<const FCompositeFont> Font;
    if(!Font)
    {
        auto F=MakeShared<FCompositeFont>();auto& E=F->DefaultTypeface.Fonts.AddDefaulted_GetRef();
        E.Name=TEXT("Regular");E.Font=FFontData(TEXT("/System/Library/Fonts/Optima.ttc"),EFontHinting::Default,EFontLoadingPolicy::LazyLoad,1);Font=F;
    }
    return FSlateFontInfo(Font,Size);
}
