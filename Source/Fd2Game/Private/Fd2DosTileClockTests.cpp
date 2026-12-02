#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "Misc/Paths.h"
#include "Misc/FileHelper.h"
#include "Misc/Base64.h"
#include "Serialization/JsonSerializer.h"
#include "Fd2DosAssets.h"
#include "Fd2DosDatabase.h"
#include "Fd2DosStory.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFd2OriginalTileClockInitializationTest,"Fd2.Dos.OriginalTileClockInitialization",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FFd2OriginalTileClockInitializationTest::RunTest(const FString&)
{
    FFd2DosAssets Assets;fd2::Database Data;fd2::SourceRuntimeData SourceData;
    FString Text,Error;TSharedPtr<FJsonObject> Input;TArray<uint8> CoreBytes,SourceBytes;
    const FString Path=FPaths::ProjectDir()/TEXT("Tests/Core/Fixtures/source-chapter5-exit45/natural-T10.fd2");
    const auto Ok=[&](const fd2::CommandResult& R){if(!R.ok)AddError(UTF8_TO_TCHAR(R.message.c_str()));return R.ok;};
    if(!FFileHelper::LoadFileToString(Text,*Path)||!FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text),Input)||
       !Assets.Load(FPaths::ProjectContentDir()/TEXT("Dos"),Error)||!FFd2DosDatabase::Build(Assets.Data(),Data,Error)||
       !FFd2DosDatabase::BuildSourceRuntimeData(Assets.Data(),Data,SourceData,Error)||
       !FBase64::Decode(Input->GetStringField(TEXT("core")),CoreBytes)||!FBase64::Decode(Input->GetStringField(TEXT("source_context")),SourceBytes))
    {AddError(Error.IsEmpty()?TEXT("Original tile-clock input unavailable"):Error);return false;}
    for(int32 Toggle=0;Toggle<2;++Toggle)
    {
        fd2::Game Game;fd2::SourceRuntimeContext Before;FFd2DosStory Story;
        if(!Ok(Game.LoadDatabase(Data))||!Ok(Game.Deserialize(std::string_view(reinterpret_cast<const char*>(CoreBytes.GetData()),CoreBytes.Num())))||
           !Ok(Before.Configure(Game,SourceData))||!Ok(Before.Deserialize(std::string_view(reinterpret_cast<const char*>(SourceBytes.GetData()),SourceBytes.Num()))))return false;
        uint32 Low=0,Whole=0;
        if(!Ok(Before.ReadGlobal(0x3a40,1,Low))||
           !TestFalse(TEXT("actual T10 reproduces missing upper tile-clock bytes"),Before.ReadGlobal(0x3a40,4,Whole).ok))return false;
        // Second component applies the original F657 xor-byte operation;
        // it proves restoration cannot reset an existing nonzero phase.
        if(Toggle){Low^=1;if(!Ok(Before.BindGlobal(0x3a40,1,Low)))return false;}
        const auto Serialized=Before.Serialize();const auto Rng=Game.State().rng;
        if(!Story.Initialize(Assets.Data(),Game,Error)||!Story.RestoreRuntimeState(
            FBase64::Encode(reinterpret_cast<const uint8*>(Serialized.data()),Serialized.size()),Input->GetStringField(TEXT("source_vm")),Error))
        {AddError(Error);return false;}
        auto* Source=Story.SourceRuntime();
        if(!Source||!Ok(Source->ReadGlobal(0x3a40,4,Whole))||
           !TestEqual(TEXT("original initialized DWORD retains saved low phase"),Whole,Low)||
           !TestEqual(TEXT("initialization does not consume battle RNG"),Game.State().rng,Rng))return false;
        FString Saved,Machine;
        if(!Story.SaveRuntimeState(Saved,Machine,Error)||!Story.RestoreRuntimeState(Saved,Machine,Error))
        {AddError(Error);return false;}
        if(!Ok(Story.SourceRuntime()->ReadGlobal(0x3a40,4,Whole))||
           !TestEqual(TEXT("complete tile-clock span survives strict save and restore"),Whole,Low))return false;
    }
    return true;
}
#endif
