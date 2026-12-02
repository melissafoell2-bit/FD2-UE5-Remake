#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "Misc/Paths.h"
#include "Misc/FileHelper.h"
#include "Misc/Base64.h"
#include "Serialization/JsonSerializer.h"
#include "Fd2DosTown.h"
#include "Fd2DosDatabase.h"
#include "Fd2DosStory.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFd2OriginalTownFrameHandoffTest,"Fd2.Dos.OriginalTownFrameHandoff",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FFd2OriginalTownFrameHandoffTest::RunTest(const FString&)
{
    // Existing halted interchapter component plus explicit completed-overlay
    // facts. The live A21 -> original Save? -> slot4 route is checked separately.
    FFd2DosAssets Assets;fd2::Database Data;FString Text,Error;TSharedPtr<FJsonObject> Save;TArray<uint8> Core;
    const FString Input=FPaths::ProjectDir()/TEXT("Tests/Core/Fixtures/source-continuation52b/chapter27-town-source-component51c.fd2");
    if(!Assets.Load(FPaths::ProjectContentDir()/TEXT("Dos"),Error) || !FFd2DosDatabase::Build(Assets.Data(),Data,Error) ||
       !FFileHelper::LoadFileToString(Text,*Input) || !FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text),Save) ||
       !FBase64::Decode(Save->GetStringField(TEXT("core")),Core))
    {AddError(Error.IsEmpty()?TEXT("Town handoff component input absent"):Error);return false;}
    for(const int32 ChapterIndex:{9,22})
    {
        fd2::Game Game;FFd2DosStory Story;FFd2DosTown Town;
        if(!Game.LoadDatabase(Data) || !Game.Deserialize(std::string_view(reinterpret_cast<const char*>(Core.GetData()),Core.Num())) ||
           !Story.Initialize(Assets.Data(),Game,Error) ||
           !Story.RestoreRuntimeState(Save->GetStringField(TEXT("source_context")),Save->GetStringField(TEXT("source_vm")),Error) ||
           !Story.Context.BindGlobal(0x3c03,4,ChapterIndex))
        {AddError(Error);return false;}
        Story.Beam.HoldFrame=Story.Beam.MemoryBacked=true;
        Story.Movie.HoldFrame=Story.Shake.HoldFrame=Story.DirectVgaActive=true;
        FString ContextBytes,VmBytes;
        if(!TestFalse(TEXT("Held field effects remain unsaveable before the Town handoff"),Story.SaveRuntimeState(ContextBytes,VmBytes,Error)))return false;
        const auto BeforeCore=Game.Serialize(),BeforeVm=Story.Vm.Serialize();
        FFd2IndexedCanvas Screen;Screen.Clear(42);TArray<FColor> Base;
        if(!Story.SourceBasePalette(Base,Error)){AddError(Error);return false;}
        Screen.SetPalette(Base);
        FFd2TownCallbacks Callbacks;
        Callbacks.SourceSeconds=[](){return 100.;};
        Callbacks.DrawTokens=[](FFd2IndexedCanvas&,const TArray<int32>&,int32,int32,int32,uint8,int32,bool){};
        Callbacks.ReadSourcePaletteBase=[&](TArray<FColor>& Out,FString& Why){return Story.SourceBasePalette(Out,Why);};
        Callbacks.WriteSourcePalette=[&](const TArray<FColor>& Colors){Screen.SetPalette(Colors);};
        Callbacks.RequestMusic=[](int32,int32,double,FString&){return true;};
        if(!Town.Initialize(Assets,Game,Story,MoveTemp(Callbacks),Error) || !Town.Begin(Screen,Error))
        {AddError(Error);return false;}
        if(!TestFalse(TEXT("Town retires completed field overlay ownership"),Story.Beam.HoldFrame || Story.Movie.HoldFrame || Story.Shake.HoldFrame || Story.DirectVgaActive) ||
           !TestTrue(TEXT("Presentation handoff preserves all game and VM memory bytes"),BeforeCore==Game.Serialize() && BeforeVm==Story.Vm.Serialize()))return false;
        if(!Story.SaveRuntimeState(ContextBytes,VmBytes,Error)){AddError(Error);return false;}
        if(!TestFalse(TEXT("Native Town snapshot contains its actual source context"),ContextBytes.IsEmpty()) ||
           !TestFalse(TEXT("Native Town snapshot contains its actual source VM"),VmBytes.IsEmpty()))return false;
        Story.Beam.Active=Story.Beam.HoldFrame=true;
        if(!TestFalse(TEXT("An active effect cannot be dropped to permit a save"),Story.EnterInterchapterSurface(Error)) ||
           !TestTrue(TEXT("Rejected handoff retains the active effect"),Story.Beam.Active && Story.Beam.HoldFrame))return false;
    }
    return true;
}
#endif
