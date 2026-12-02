#if WITH_DEV_AUTOMATION_TESTS
#include "Fd2DosAssets.h"
#include "Fd2DosDatabase.h"
#include "Fd2DosStory.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFd2OriginalBackgroundClockStartupTest,"Fd2.Dos.OriginalBackgroundClockStartup",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FFd2OriginalBackgroundClockStartupTest::RunTest(const FString&)
{
    FFd2DosAssets Assets;fd2::Database Data;fd2::Game Game;FFd2DosStory Story;FString Error;
    TArray<uint8> Exe;
    if(!FFileHelper::LoadFileToArray(Exe,*(FPaths::ProjectDir()/TEXT("Reference/Original/FD2.EXE"))) ||
       !Assets.Load(FPaths::ProjectContentDir()/TEXT("Dos"),Error) || !FFd2DosDatabase::Build(Assets.Data(),Data,Error) ||
       !Game.LoadDatabase(Data) || !Game.NewGame(0x1234,fd2::ChapterId(1)) || !Story.Initialize(Assets.Data(),Game,Error))
    {AddError(Error.IsEmpty()?TEXT("Background startup source input absent"):Error);return false;}
    for(uint32 Address=0x39f8;Address<0x3a00;++Address)
    {
        uint32 Value=255;
        if(!TestTrue(TEXT("Clock has a real initialized Object2 byte"),Exe.IsValidIndex(0x75014+Address)) ||
           !TestEqual(TEXT("Original LE background clock byte"),Exe[0x75014+Address],uint8(0)) ||
           !TestTrue(TEXT("Production Initialize binds every background byte without a raster fixture"),Story.Context.ReadGlobal(Address,1,Value).ok) ||
           !TestEqual(TEXT("Fresh source background byte"),Value,0u))return false;
    }
    // Earlier saves lack both clocks. Recreate that absence in an isolated
    // context, and exercise the same restore admission used by the live game.
    fd2::SourceRuntimeContext Legacy;
    if(!Legacy.Configure(Game,Story.RuntimeData)){AddError(TEXT("Cannot configure isolated legacy context"));return false;}
    Legacy.BindGlobal(0x39f8,1,0x34); // a saved low byte must survive partial admission
    bool Hydrated=false;
    if(!Story.BindSourceBackgroundClock(Legacy,Hydrated,Error) || !TestTrue(TEXT("Missing bytes were admitted"),Hydrated))return false;
    uint32 Value=0;
    if(!Legacy.ReadGlobal(0x39f8,4,Value) || !TestEqual(TEXT("Existing saved tick byte retained"),Value,0x34u))return false;
    Legacy.BindGlobal(0x39f8,4,0xffff8002u);Legacy.BindGlobal(0x39fc,4,13);
    if(!Story.BindSourceBackgroundClock(Legacy,Hydrated,Error) || !TestFalse(TEXT("Complete saved clocks need no reset"),Hydrated) ||
       !Legacy.ReadGlobal(0x39f8,4,Value) || !TestEqual(TEXT("Saved signed tick preserved"),Value,0xffff8002u) ||
       !Legacy.ReadGlobal(0x39fc,4,Value) || !TestEqual(TEXT("Saved wave phase preserved"),Value,13u))return false;
    fd2::SourceRuntimeContext Active;fd2::SourceDispatch Dispatch;
    if(!Active.Configure(Game,Story.RuntimeData) || !Active.BeginDispatch({fd2::SourceDispatchKind::Intro,fd2::ChapterId(10)},Dispatch))return false;
    if(!TestFalse(TEXT("No missing-state repair inside an active source program"),Story.BindSourceBackgroundClock(Active,Hydrated,Error)))return false;
    return true;
}
#endif
