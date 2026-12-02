#if WITH_DEV_AUTOMATION_TESTS
#include "Fd2DosStory.h"
#include "Fd2DosAssets.h"
#include "Fd2DosDatabase.h"
#include "Fd2SourceHeapVm.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFd2OriginalSourceMusicResourcesTest,"Fd2.Dos.OriginalSourceMusicResources",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FFd2OriginalSourceMusicResourcesTest::RunTest(const FString&)
{
    FFd2DosAssets Assets;fd2::Database Database;FString Error,Json;TSharedPtr<FJsonObject> Oracle;
    if(!Assets.Load(FPaths::ProjectContentDir()/TEXT("Dos"),Error)||!FFd2DosDatabase::Build(Assets.Data(),Database,Error)||
       !FFileHelper::LoadFileToString(Json,*(FPaths::ProjectDir()/TEXT("Tests/Core/Fixtures/source-music-caller.json")))||
       !FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Json),Oracle)||!Oracle)
    {AddError(Error.IsEmpty()?TEXT("Source music fixture is absent"):Error);return false;}
    if(!TestTrue(TEXT("Uses actual startup profile and whole FDMUS file"),Assets.Data()->HasField(TEXT("source_startup"))&&
        Assets.Data()->GetObjectField(TEXT("source_archives"))->HasField(TEXT("fdmus"))))return false;
    int32 Index=0;
    for(const auto& Value:Oracle->GetArrayField(TEXT("cases")))
    {
        const auto Row=Value->AsObject();const FString Label=Row->GetStringField(TEXT("name"));
        fd2::Game Game;FFd2DosStory Story;Story.SetSourceAudioHost(true,true);
        if(!Game.LoadDatabase(Database)||!Game.NewGame(0x1234,fd2::ChapterId(1))||!Story.Initialize(Assets.Data(),Game,Error))
        {AddError(Error);return false;}
        const int32 Track=Row->GetIntegerField(TEXT("track")),Loops=Row->GetIntegerField(TEXT("loop_count"));
        uint32 OldResource=0;
        if(Row->GetNumberField(TEXT("resource"))!=0)
        {
            if(!Story.RequestSourceMusic(18,0,Error,1.)){AddError(Error);return false;}
            Story.Context.ReadGlobal(0x3ee0,4,OldResource);
        }
        Story.Context.BindGlobal(0x1a11,1,Row->GetIntegerField(TEXT("previous")));
        Story.Context.BindGlobal(0x3ef0,1,Row->GetIntegerField(TEXT("driver")));
        Story.Context.BindGlobal(0x1e61,1,Row->GetIntegerField(TEXT("enabled")));
        const auto HeapBefore=Story.Vm.Serialize();const auto GameBefore=Game.Serialize();
        const uint64 Revision=Story.Presentation().MusicRevision;const double Time=50.125+Index++;
        if(!Story.RequestSourceMusic(Track,Loops,Error,Time)){AddError(Label+TEXT(": ")+Error);return false;}
        const auto& Events=Row->GetArrayField(TEXT("events"));bool Loaded=false;int32 Ramp=-1,Volume=-1;
        for(const auto& Event:Events)
        {
            const auto E=Event->AsObject();const int32 Pc=E->GetIntegerField(TEXT("pc"));
            if(Pc==0xe902)Loaded=true;
            if(Pc==0x3886c){const auto& Args=E->GetArrayField(TEXT("args"));Volume=static_cast<int32>(Args[1]->AsNumber());Ramp=static_cast<int32>(Args[2]->AsNumber());}
        }
        TestEqual(Label+TEXT(" revision follows actual library dispatch"),Story.Presentation().MusicRevision,Revision+(Events.IsEmpty()?0:1));
        uint32 Actual=0;
        TestTrue(Label+TEXT(" original230DF byte write"),Story.Context.ReadGlobal(0x1a11,1,Actual).ok&&Actual==static_cast<uint32>(Row->GetIntegerField(TEXT("result_track"))));
        TestTrue(Label+TEXT(" no gameplay/RNG side effects"),GameBefore==Game.Serialize());
        if(!Events.IsEmpty())
        {
            TestEqual(Label+TEXT(" track"),Story.Presentation().MusicSpan,Track);
            TestEqual(Label+TEXT(" literal loops"),Story.Presentation().MusicLoopCount,Loops);
            TestEqual(Label+TEXT(" source ramp"),Story.Presentation().MusicFadeMilliseconds,Ramp);
            TestEqual(Label+TEXT(" source target volume"),Story.Presentation().MusicTargetVolume,Volume);
            TestEqual(Label+TEXT(" caller source time"),Story.Presentation().MusicSourceSeconds,Time);
        }
        if(!Loaded)
        {
            if(Events.IsEmpty())TestTrue(Label+TEXT(" gated path preserves every heap byte and control"),HeapBefore==Story.Vm.Serialize());
            else {uint32 Sequence=0,Target=0;
                TestTrue(Label+TEXT(" original3886C writes the live sequence target"),Story.Context.ReadGlobal(0x3ed0,4,Sequence).ok &&
                    Story.Vm.ReadMemory(Sequence+0x38,4,Target) && Target==static_cast<uint32>(Volume));}

            TestTrue(Label+TEXT(" fade does not release3EE0"),Story.Context.ReadGlobal(0x3ee0,4,Actual).ok&&Actual==OldResource);
            continue;
        }
        uint32 Resource=0,Length=0;
        if(!Story.Context.ReadGlobal(0x3ee0,4,Resource).ok||!Story.Context.ReadGlobal(0x3bff,4,Length).ok)
        {AddError(Label+TEXT(" missing source E902 return globals"));return false;}
        TArray<uint8> File;if(!Story.ReadSourceArchive('M',File,Error)){AddError(Error);return false;}
        const auto Word=[&](int32 At){return uint32(File[At])|(uint32(File[At+1])<<8)|(uint32(File[At+2])<<16)|(uint32(File[At+3])<<24);};
        const uint32 Start=Word(6+4*Track),End=Word(10+4*Track);
        TestEqual(Label+TEXT(" true original chunk length"),Length,End-Start);
        fd2::SourceHeapAllocation Identity;fd2::SourceHeapRegion Payload;
        const bool Live=fd2::SourceHeapVm::Allocation(Story.Vm,Resource,Identity).ok&&
            fd2::SourceHeapVm::Snapshot(Story.Vm,Resource,Length,Payload).ok;
        TestTrue(Label+TEXT(" one shared physical resource owner"),Live&&Identity.archive=='M'&&Identity.chunk==Track);
        if(!Live)return false;
        TestTrue(Label+TEXT(" current payload equals actual FDMUS chunk"),
            Payload.bytes==std::vector<uint8>(File.GetData()+Start,File.GetData()+End)&&
            Payload.known==std::vector<uint8>(Length,1));
        uint32 Sequence=0,Status=0,Target=0,Current=0,ActualLoops=0;
        const bool HasSequence=Story.Context.ReadGlobal(0x3ed0,4,Sequence).ok &&
            Story.Vm.ReadMemory(Sequence+4,4,Status) && Story.Vm.ReadMemory(Sequence+0x34,4,Current) &&
            Story.Vm.ReadMemory(Sequence+0x38,4,Target) && Story.Vm.ReadMemory(Sequence+0x28,4,ActualLoops);
        TestTrue(Label+TEXT(" original start/volume/loop writes share3ED0"),HasSequence && Status==4 &&
            Target==static_cast<uint32>(Volume) && Current==static_cast<uint32>(Ramp?0:Volume) && ActualLoops==static_cast<uint32>(Loops));
        if(Label==TEXT("startup18"))
        {
            TestEqual(TEXT("Actual234FD first music allocation address"),Resource,0x236df4u);
            TestEqual(TEXT("Actual234FD first music allocation length"),Length,9884u);
        }
        if(OldResource && OldResource!=Resource)
        {fd2::SourceHeapAllocation Freed;TestFalse(Label+TEXT(" previous resource freed through original allocator"),fd2::SourceHeapVm::Allocation(Story.Vm,OldResource,Freed).ok);}
    }
    AddInfo(TEXT("11 pinned230BF callers execute original synchronous init/start/stop/volume/loop and SBPRO2.MDI503 against one VM; TIMB lookups read the original SAMPLE.OPL file. IRQ/DMA and the prior245-byte timing discrepancy remain outside this acceptance."));
    return !HasAnyErrors();
}
#endif
