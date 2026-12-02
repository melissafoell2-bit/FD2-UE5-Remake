#if WITH_DEV_AUTOMATION_TESTS
#include "Fd2DosStory.h"
#include "Fd2DosAssets.h"
#include "Fd2DosDatabase.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include <map>

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFd2OriginalSourceMusicMenuSettingTest,"Fd2.Dos.OriginalSourceMusicMenuSetting",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FFd2OriginalSourceMusicMenuSettingTest::RunTest(const FString&)
{
    FFd2DosAssets Assets;fd2::Database Database;FString Error,Json;TSharedPtr<FJsonObject> Oracle;
    if(!Assets.Load(FPaths::ProjectContentDir()/TEXT("Dos"),Error)||!FFd2DosDatabase::Build(Assets.Data(),Database,Error)||
       !FFileHelper::LoadFileToString(Json,*(FPaths::ProjectDir()/TEXT("Tests/Core/Fixtures/source-music-menu-setting.json")))||
       !FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Json),Oracle)||!Oracle)
    {AddError(Error.IsEmpty()?TEXT("Original music menu fixture is absent"):Error);return false;}
    fd2::Game Game;FFd2DosStory Story;Story.SetSourceAudioHost(true,true);
    if(!Game.LoadDatabase(Database)||!Game.NewGame(0x1234,fd2::ChapterId(1))||!Story.Initialize(Assets.Data(),Game,Error))
    {AddError(Error.IsEmpty()?TEXT("Original music menu startup failed"):Error);return false;}
    const auto StartupMemory=Story.Vm.Serialize();
    if(!Story.SetSourceMusicEnabled(false,Error)||!Story.SetSourceMusicEnabled(true,Error))
    {AddError(Error);return false;}
    if(!TestTrue(TEXT("Initial configuration never executes a menu fade"),StartupMemory==Story.Vm.Serialize()))return false;
    if(!Story.RequestSourceMusic(18,0,Error,100.)){AddError(Error);return false;}
    uint32 Sequence=0;if(!Story.Context.ReadGlobal(0x3ed0,4,Sequence).ok)return false;
    if(!TestEqual(TEXT("Real source sequence identity"),Sequence,static_cast<uint32>(Oracle->GetIntegerField(TEXT("sequence")))))return false;
    const auto GameBefore=Game.Serialize();const uint64 MusicRevision=Story.View.MusicRevision;
    int32 Cases=0,ComparedChanges=0;
    for(const auto& Value:Oracle->GetArrayField(TEXT("cases")))
    {
        const auto Row=Value->AsObject();const bool Enabled=Row->GetIntegerField(TEXT("enabled"))!=0;
        const FString Label=Row->GetStringField(TEXT("name"));
        const auto Before=Story.Vm.State().memory;
        std::map<uint32,std::pair<uint8,uint8>> Expected;
        for(const auto& Change:Row->GetArrayField(TEXT("final_heap_changes")))
        {const auto Entry=Change->AsObject();Expected.emplace(Entry->GetIntegerField(TEXT("address")),
            std::make_pair(static_cast<uint8>(Entry->GetIntegerField(TEXT("before"))),static_cast<uint8>(Entry->GetIntegerField(TEXT("after")))));}
        if(!Story.ApplySourceMusicMenuSetting(Enabled,Error)){AddError(Label+TEXT(": ")+Error);return false;}
        const auto& After=Story.Vm.State().memory;
        if(!TestEqual(Label+TEXT(" retains all physical allocations"),After.size(),Before.size()))return false;
        int32 Changes=0;
        for(size_t Region=0;Region<Before.size();++Region)
        {
            const auto& A=Before[Region];const auto& B=After[Region];
            if(!TestTrue(Label+TEXT(" retains memory extents and initialized masks"),A.address==B.address && A.bytes.size()==B.bytes.size() && A.initialized==B.initialized))return false;
            for(size_t I=0;I<A.bytes.size();++I)if(A.bytes[I]!=B.bytes[I])
            {
                const uint32 Address=A.address+static_cast<uint32>(I);const auto Found=Expected.find(Address);
                if(!TestTrue(Label+FString::Printf(TEXT(" original byte write0x%x"),Address),Found!=Expected.end() &&
                    Found->second.first==A.bytes[I] && Found->second.second==B.bytes[I]))return false;
                ++Changes;
            }
        }
        if(!TestEqual(Label+TEXT(" complete physical byte delta equals original149D4"),Changes,static_cast<int32>(Expected.size())))return false;
        uint32 Flag=0,Depth=1;
        if(!TestTrue(Label+TEXT(" commits original1E61 and releases music nesting"),Story.Context.ReadGlobal(0x1e61,1,Flag).ok && Flag==uint32(Enabled) &&
            Story.Context.ReadGlobal(0x4178,4,Depth).ok && Depth==0))return false;
        TestTrue(Label+TEXT(" does not reload a track or alter gameplay"),GameBefore==Game.Serialize() && Story.View.MusicRevision==MusicRevision);
        ++Cases;ComparedChanges+=Changes;
    }
    TestEqual(TEXT("Both original music toggle arms executed"),Cases,2);
    AddInfo(FString::Printf(TEXT("Original14AAC→14ACE/3886C→14A0C off/on; %d physical byte changes match original machine execution. Initial setting is a separate caller. No IRQ elapsed-time or actual audio-output claim."),ComparedChanges));
    return !HasAnyErrors();
}
#endif
