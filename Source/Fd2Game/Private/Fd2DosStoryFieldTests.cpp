#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "Misc/Paths.h"
#include "Fd2DosStory.h"
#include "Fd2DosFieldEffects.h"
#include "Fd2DosSourceRaster.h"
#include "Fd2DosDatabase.h"
#include "Fd2DosField.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFd2OriginalStoryFieldTest,"Fd2.Dos.OriginalStoryField",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FFd2OriginalStoryFieldTest::RunTest(const FString&)
{
    FFd2DosAssets Assets;fd2::Database Data;fd2::Game Game;FFd2DosStory Story;FString Error;
    if(!Assets.Load(FPaths::ProjectContentDir()/TEXT("Dos"),Error))
    {AddError(Error);return false;}
    // This existing component fixture begins directly at B0. Its deterministic
    // field callback checks primitive ordering, not Title/A00 heap history.
    // Omit only that profile in a local copy; the production catalog and all
    // original programs, assets and gameplay data remain the actual inputs.
    const auto FixtureData=MakeShared<FJsonObject>(*Assets.Data());
    FixtureData->RemoveField(TEXT("source_startup"));
    if(!FFd2DosDatabase::Build(Assets.Data(),Data,Error) ||
       !Game.LoadDatabase(Data) || !Game.NewGame(0x1234,fd2::ChapterId(1)) ||
       !Story.Initialize(FixtureData,Game,Error) || !Story.BeginIntro(1,Error))
    {AddError(Error.IsEmpty()?TEXT("Cannot prepare originalB0 field-caller input"):Error);return false;}
    double Time=0.;
    for(int32 Step=0;Step<30000 && Story.Presentation().Active;++Step)
    {
        Time+=.0625;Story.Advance(.0625,Time);
        if(Story.Presentation().AwaitingConfirmation)Story.Confirm();
        if(Story.Presentation().Faulted){AddError(Story.Presentation().Error);return false;}
    }
    if(!TestTrue(TEXT("B0 reaches its real idle boundary"),Story.Presentation().Completed))return false;
    auto* Context=Story.SourceRuntime();if(!Context)return false;
    // This host display clear supplies no source-known bytes. The surface
    // import carries its real mask, and only the callback's Pixel writes below
    // initialize the declared 312xRows region; untouched padding stays unknown.
    FFd2IndexedCanvas Presented;Presented.Clear(0x53);
    struct Observation{EFd2FieldEffectDrawPart Part;int32 Rows;bool Palette;uint32 Phase;FIntPoint Camera,Cursor;};
    TArray<Observation> Calls;int32 Copies=0;
    Story.SetSourceFieldSurface(Assets,[&](FFd2IndexedCanvas& Frame){Frame=Presented;},
        [&](FFd2IndexedCanvas& Frame,EFd2FieldEffectDrawPart Part,double,int32 Rows,bool Palette,FString&)
        {
            uint32 Phase=0;Context->ReadGlobal(0x3c0b,4,Phase);
            const auto& View=Story.Presentation();Calls.Add({Part,Rows,Palette,Phase,View.CameraCell,View.CursorCell});
            // An explicit deterministic surface, not an original tile oracle.
            // It isolates the real Story primitive's ordering/ownership from
            // the separately validated SourceRaster/Field pixel algorithms.
            for(int32 Y=0;Y<Rows;++Y)for(int32 X=0;X<312;++X)Frame.Pixel(4+X,4+Y,static_cast<uint8>(Phase+20));
            return true;
        },[&](const FFd2IndexedCanvas& Frame,int32){Presented=Frame;FFd2DosField::ClipViewport(Presented);++Copies;});
    const auto Invoke=[&](uint32 Primitive,int32 Value)
    {
        fd2::ScriptVm Arguments;std::vector<uint8> Bytes(8,0);
        for(int32 I=0;I<4;++I)Bytes[4+I]=(static_cast<uint32>(Value)>>(I*8))&255;
        if(!Arguments.MapMemory(0x60000000,std::move(Bytes)).ok)return false;
        Arguments.SetRegister(fd2::VmRegister::Esp,0x60000000);
        const auto Result=Story.Call(Arguments,{Primitive,0,0});
        if(Result.disposition==fd2::VmCallDisposition::Fault){AddError(UTF8_TO_TCHAR(Result.message.c_str()));return false;}
        return true;
    };
    const auto GameBefore=Game.Serialize();const auto Instructions=Story.Vm.State().executed;
    // A9 writes these globals beforeF3F4(1) in one VM.Run. There is no Pump
    // boundary at which an old cached View may be used for its visible copy.
    Story.SetGlobal(0x3aa9,9);Story.SetGlobal(0x3aad,34);Story.SetGlobal(0x3ab1,10);Story.SetGlobal(0x3ab5,35);
    const auto OldCamera=Story.View.CameraCell;
    TestTrue(TEXT("test actually starts with a stale presentation camera"),OldCamera!=FIntPoint(9,34));
    Story.Beam.HoldFrame=true;Story.Shake.HoldFrame=true;Story.DirectVgaActive=true;
    Story.Movie.HoldFrame=true;Story.View.MoviePaletteActive=true;
    if(!Invoke(0xf3f4,1))return false;
    if(!TestEqual(TEXT("F3F4 produces one actual surface callback"),Calls.Num(),1))return false;
    TestEqual(TEXT("same-call camera observes live original globals"),Calls[0].Camera,FIntPoint(9,34));
    TestEqual(TEXT("same-call cursor observes live original globals"),Calls[0].Cursor,FIntPoint(10,35));
    TestFalse(TEXT("F3F4 arg1 skips4BA64"),Calls[0].Palette);
    TestEqual(TEXT("ordinaryF3F4 redraw height"),Calls[0].Rows,192);
    TestTrue(TEXT("actual redraw replaces beam/shake/movie/directVGA holds"),!Story.Beam.HoldFrame && !Story.Shake.HoldFrame && !Story.Movie.HoldFrame && !Story.DirectVgaActive && !Story.View.MoviePaletteActive);
    if(!Invoke(0xf3f4,0))return false;
    TestTrue(TEXT("F3F4 arg0 invokes4BA64"),Calls.Last().Palette);
    // Original222C5 precedes100C5. Force an actual slow-clock transition to
    // distinguish the old193rd row from the new192-row F3F4 snapshot.
    Story.SetGlobal(0x3c07,2);Story.SetGlobal(0x3c0b,1);Story.SetGlobal(0x3c0f,0);
    Story.SourceExecutionSeconds=100.*65536./1193182.;Calls.Reset();const int32 PreviousCopies=Copies;
    if(!Invoke(0x22295,1))return false;
    if(!TestEqual(TEXT("22295 has terrain then full callback"),Calls.Num(),2))return false;
    TestTrue(TEXT("13x9 terrain is drawn first with no palette cycle"),Calls[0].Part==EFd2FieldEffectDrawPart::TerrainOnly && Calls[0].Rows==193 && !Calls[0].Palette);
    TestEqual(TEXT("extra row uses pre100C5 slow phase"),Calls[0].Phase,1u);
    TestTrue(TEXT("F3F4 is exactly192 rows and cycles palette"),Calls[1].Part==EFd2FieldEffectDrawPart::Full && Calls[1].Rows==192 && Calls[1].Palette);
    TestEqual(TEXT("visible redraw uses post100C5 slow phase"),Calls[1].Phase,2u);
    TestEqual(TEXT("entry copies F3F4 once"),Copies-PreviousCopies,1);
    if(!TestEqual(TEXT("retained shake includes193 source rows"),Story.Shake.SourcePixels.Num(),312*193))return false;
    TestEqual(TEXT("viewport uses updated phase"),static_cast<int32>(Story.Shake.SourcePixels[0]),22);
    TestEqual(TEXT("extra row survives viewport clipping and has old phase"),static_cast<int32>(Story.Shake.SourcePixels[312*192]),21);
    uint32 Fast=0;Context->ReadGlobal(0x3c07,4,Fast);TestEqual(TEXT("shake entry invokes100C5 once"),Fast,3u);
    TestTrue(TEXT("field redraw does not mutate gameplay or RNG"),GameBefore==Game.Serialize());
    TestEqual(TEXT("direct surface primitive adds no VM continuation instructions"),Story.Vm.State().executed,Instructions);
    AddInfo(TEXT("Declared legacy Story field component fixture: real B0 and F3F4/22295 control flow; deterministic bounded raster callback; no Title/startup heap or original-map pixel claim"));
    return !HasAnyErrors();
}
#endif
