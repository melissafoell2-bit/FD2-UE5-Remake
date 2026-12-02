#if WITH_DEV_AUTOMATION_TESTS
#include "Fd2DosAssets.h"
#include "Fd2DosSourceRaster.h"
#include "Fd2DosStory.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFd2OriginalSourceFieldSurfaceTest,"Fd2.Dos.OriginalSourceFieldSurface",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FFd2OriginalSourceFieldSurfaceTest::RunTest(const FString&)
{
    FFd2DosAssets Assets;FString Error;
    if(!Assets.Load(FPaths::ProjectContentDir()/TEXT("Dos"),Error)){AddError(Error);return false;}
    const FString Root=FPaths::ProjectDir()/TEXT("Tests/Core/Fixtures/source-startup/surface");
    TArray<uint8> Before;
    if(!FFileHelper::LoadFileToArray(Before,*(Root/TEXT("before.bin")))){AddError(TEXT("Original beam source fixture is absent"));return false;}
    for(const int32 Lut:{9,1})
    {
        TArray<uint8> Expected;
        if(!FFileHelper::LoadFileToArray(Expected,*(Root/FString::Printf(TEXT("after-lut%d.bin"),Lut))))return false;
        fd2::ScriptVm Vm;std::vector<uint8> Known(Before.Num(),1);Known[0]=0; // explicit opaque byte outside source reads
        const auto Mapped=Vm.MapMemoryKnown(FFd2DosSourceRaster::FieldBackingBase,
            std::vector<uint8>(Before.GetData(),Before.GetData()+Before.Num()),Known,true);
        if(!TestTrue(TEXT("Declared complete physical input"),Mapped.ok))return false;
        FFd2IndexedCanvas Canvas;Canvas.Clear(42);
        if(!FFd2DosSourceRaster::ImportFieldSurface(Vm,Canvas,0,Error)){AddError(Error);return false;}
        FFd2DosStory Story;Story.Beam.HoldFrame=true;Story.Beam.Center={156,96};Story.Beam.Radius=30;Story.Beam.Frame=9-Lut;
        Story.DrawSourceUnderlay(Assets,Canvas);
        // Exactly the declared FEF1 fixture in the original CFG execution.
        for(int32 Y=20;Y<180;Y+=7)for(int32 X=11;X<305;X+=5)Canvas.Pixel(X+4,Y+4,0xc8);
        Story.DrawSourceOverlay(Assets,Canvas);
        if(!TestFalse(TEXT("Original LUT has known input bytes"),Story.Presentation().Faulted))return false;
        TestEqual(TEXT("Field consumer retains physical extent"),Canvas.Pixels().Num(),153216);
        TestTrue(TEXT("Full original1F78E output, including bytes outside VGA"),Canvas.Pixels()==Expected);
        TestEqual(TEXT("Opaque outside byte is not promoted by cache restore"),Canvas.SourceKnownMask()[0],uint8(0));
        if(Lut==1)
        {
            Canvas.Pixel(160,100,0x7b);Canvas.FlashPaletteEntry(0,FColor(4,8,12));
            Story.DrawSourceUnderlay(Assets,Canvas);Story.DrawSourceOverlay(Assets,Canvas);
            TestTrue(TEXT("Held last beam restores its full physical frame"),Canvas.Pixels()==Expected);
            TestEqual(TEXT("Raw restore keeps live DAC"),Canvas.PaletteColors()[0],FColor(4,8,12));
            TestEqual(TEXT("Held last frame retains unknown bytes"),Canvas.SourceKnownMask()[0],uint8(0));
        }
        if(!FFd2DosSourceRaster::ExportFieldSurface(Vm,Canvas,Error)){AddError(Error);return false;}
        Canvas.EndSourceSurface();
        TestEqual(TEXT("Ending scope restores display buffer"),Canvas.Pixels().Num(),64000);
        TestEqual(TEXT("Host border never becomes physical field input"),Canvas.Pixels()[0],uint8(42));
        if(!FFd2DosSourceRaster::ReadFieldViewport(Vm,Canvas,0,192,true,Error)){AddError(Error);return false;}
        bool ViewMatches=true;
        for(int32 Y=0;Y<192;++Y)for(int32 X=0;X<312;++X)
            ViewMatches&=Canvas.Pixels()[(Y+4)*320+X+4]==Expected[0x8088+Y*456+X];
        TestTrue(TEXT("F5F8 is the final312x192 read"),ViewMatches);
        if(!FFd2DosSourceRaster::ImportFieldSurface(Vm,Canvas,0,Error))return false;
        Canvas.Pixel(316,4,0xa7); // original extra14th tile column preparation
        Canvas.SourcePixel(4,196,0x9e,false); // actual193rd-row opaque copy
        if(!FFd2DosSourceRaster::ExportFieldSurface(Vm,Canvas,Error))return false;
        Canvas.EndSourceSurface();
        fd2::VmMemoryRegion Full;
        if(!FFd2DosSourceRaster::CaptureFieldBacking(Vm,Full,Error))return false;
        TestEqual(TEXT("Offscreen source column is written"),Full.bytes[0x8088+312],uint8(0xa7));
        TestEqual(TEXT("193rd-row opaque payload survives"),Full.bytes[0x8088+192*456],uint8(0x9e));
        TestEqual(TEXT("193rd-row copy keeps mask0"),Full.initialized[0x8088+192*456],uint8(0));
        TestFalse(TEXT("193-row VGA copy rejects its actual unknown input"),FFd2DosSourceRaster::ReadFieldViewport(Vm,Canvas,0,193,true,Error));
        Error.Reset();
    }
    AddInfo(TEXT("Original1F78E/1F0F5 CFG outputs with an explicit foreground fixture; verifies full physical scope/LUT/cache/known transfer, not real scene timing or all heap callers."));
    return !HasAnyErrors();
}
#endif
