#if WITH_DEV_AUTOMATION_TESTS
#include "Fd2DosDatabase.h"
#include "Fd2SourceRuntime.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
namespace {
bool StartupJson(const FString& Path,TSharedPtr<FJsonObject>& Json)
{FString Text;return FFileHelper::LoadFileToString(Text,*Path)&&FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text),Json);}
std::vector<uint8> StartupHex(const FString& Text)
{std::vector<uint8> Bytes;for(int32 I=0;I+1<Text.Len();I+=2)Bytes.push_back(FCString::Strtoi(*Text.Mid(I,2),nullptr,16));return Bytes;}
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFd2OriginalStartupSceneTest,"Fd2.Dos.OriginalStartupScene",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FFd2OriginalStartupSceneTest::RunTest(const FString&)
{
    TSharedPtr<FJsonObject> Json,Fixture;
    if(!TestTrue(TEXT("Compiled database input"),StartupJson(FPaths::ProjectContentDir()/TEXT("Dos/db.json"),Json)) ||
       !TestTrue(TEXT("Independent original E398 fixture"),StartupJson(FPaths::ProjectDir()/TEXT("Tests/Core/Fixtures/source-startup/scene-constructor-source.json"),Fixture)))return false;
    FString Error;fd2::Database Data;
    if(!TestTrue(*Error,FFd2DosDatabase::Build(Json,Data,Error)))return false;
    fd2::SourceRuntimeData Runtime;
    if(!TestTrue(*Error,FFd2DosDatabase::BuildSourceRuntimeData(Json,Data,Runtime,Error)))return false;
    fd2::Game Game;fd2::SourceRuntimeContext Context;
    if(!TestTrue(TEXT("Database"),Game.LoadDatabase(std::move(Data)).ok)||!TestTrue(TEXT("Explicit idle test state"),Game.NewGame(1,fd2::ChapterId(1)).ok)||
       !TestTrue(TEXT("Configured source consumer"),Context.Configure(Game,std::move(Runtime)).ok))return false;
    const auto SavedGame=Game.Serialize(),SavedContext=Context.Serialize();int32 Cases=0;
    for(const auto& Value:Fixture->GetArrayField(TEXT("cases"))){const auto Row=Value->AsObject();
        const auto Raw=StartupHex(Row->GetStringField(TEXT("row_hex"))),Before=StartupHex(Row->GetStringField(TEXT("initial80"))),Expected=StartupHex(Row->GetStringField(TEXT("result80")));
        fd2::Unit Prototype;
        if(!TestTrue(*Error,FFd2DosDatabase::BuildSourceRosterPrototype(Json,Game.Data(),Raw,{2,3},Prototype,Error)))return false;
        Prototype.sourceRecord=fd2::RosterRecordIndex(Row->GetIntegerField(TEXT("record")));
        const std::vector<uint8> Known(80,1);std::vector<uint8> Bytes,Mask;
        const auto Built=Context.ConstructSourceRosterRecord(Prototype,Raw,3,Before,Known,Bytes,Mask);
        if(!TestTrue(UTF8_TO_TCHAR(Built.message.c_str()),Built.ok))return false;
        TestTrue(*FString::Printf(TEXT("Map%d row%d complete80 bytes"),Row->GetIntegerField(TEXT("map")),Row->GetIntegerField(TEXT("record"))),Bytes==Expected);
        TestTrue(TEXT("Declared known allocation remains known"),Mask==Known);
        const std::vector<uint8> Opaque(80,0),Unknown(80,0);std::vector<uint8> SparseBytes,SparseMask;
        const auto Sparse=Context.ConstructSourceRosterRecord(Prototype,Raw,3,Opaque,Unknown,SparseBytes,SparseMask);
        if(!TestTrue(TEXT("Legacy scene executes original writes without heap hydration"),Sparse.ok))return false;
        for(int32 I=0;I<80;++I)
        {
            const bool Untouched=(I>=0x28&&I<=0x30)||(I==0x0d&&Raw[5]==255);
            TestEqual(*FString::Printf(TEXT("E398 sparse known mask byte%02x"),I),SparseMask[I],uint8(Untouched?0:1));
            if(!Untouched)TestEqual(*FString::Printf(TEXT("E398 known value byte%02x"),I),SparseBytes[I],Expected[I]);
        }
        TestTrue(TEXT("Scene construction keeps live Game/Context unchanged"),Game.Serialize()==SavedGame&&Context.Serialize()==SavedContext);++Cases;
    }
    TestEqual(TEXT("Original scene cases"),Cases,6);return !HasAnyErrors();
}
#endif
