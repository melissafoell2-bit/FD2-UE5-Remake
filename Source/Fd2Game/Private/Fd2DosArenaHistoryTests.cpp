#if WITH_DEV_AUTOMATION_TESTS
#include "Fd2DosSourceStartup.h"
#include "Fd2DosAssets.h"
#include "Fd2DosDatabase.h"
#include "Fd2DosStory.h"
#include "Fd2DosTitle.h"
#include "Fd2DosTitleCaller.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Misc/SecureHash.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
namespace {
bool ArenaJson(const FString& Path,TSharedPtr<FJsonObject>& Out)
{FString Text;return FFileHelper::LoadFileToString(Text,*Path)&&FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text),Out)&&Out;}
FString ArenaHash(const std::vector<uint8>& Bytes)
{FSHAHash Hash;FSHA1::HashBuffer(Bytes.data(),Bytes.size(),Hash.Hash);return Hash.ToString().ToLower();}
std::vector<fd2::SourceHeapRegion> ArenaRegions(const fd2::ScriptVm& Vm)
{std::vector<fd2::SourceHeapRegion> Out;for(const auto& R:Vm.State().memory)if(R.address!=fd2::SourceHeapVm::RegistryAddress)Out.push_back({R.address,R.bytes,R.initialized});return Out;}
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFd2OriginalSourceArenaHistoriesTest,"Fd2.Dos.OriginalSourceArenaHistories",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FFd2OriginalSourceArenaHistoriesTest::RunTest(const FString&)
{
    TSharedPtr<FJsonObject> Profile,Fixture;FString Error;
    if(!ArenaJson(FPaths::ProjectContentDir()/TEXT("Dos/source_startup/profile.json"),Profile)||
       !ArenaJson(FPaths::ProjectDir()/TEXT("Tests/Core/Fixtures/source-startup/arena-histories-source.json"),Fixture))
    {AddError(TEXT("Original arena history inputs are absent"));return false;}
    fd2::SourceStartupInput Input;if(!FFd2DosSourceStartup::Read(Profile,Input,Error)){AddError(Error);return false;}
    int32 Compared=0,Restores=0;
    for(const auto& Value:Fixture->GetArrayField(TEXT("histories")))
    {
        const auto Case=Value->AsObject();fd2::ScriptVm Vm;
        const auto Program=std::vector<fd2::ScriptProgram>{{"original-arena-component",1,{{1,1,"ret",""}}}};
        if(!Vm.LoadPrograms(Program,"explicit-source-input").ok||!fd2::SourceHeapVm::Install(Vm,Input.afterAudio).ok)
        {AddError(TEXT("Actual233AB VM input failed"));return false;}
        for(const auto& RowValue:Case->GetArrayField(TEXT("returns")))
        {
            const auto Expected=RowValue->AsObject();const auto Before=Vm.Serialize();fd2::SourceHeapRegion Returned;
            auto Read=FFd2DosSourceStartup::ArenaProvider(Vm)(static_cast<uint32>(Expected->GetNumberField(TEXT("requested_bytes"))),ArenaRegions(Vm),Returned);
            if(!TestTrue(UTF8_TO_TCHAR(Read.message.c_str()),Read.ok))return false;
            TestTrue(TEXT("Provider is read-only until original AdmitArena"),Vm.Serialize()==Before);
            TestEqual(TEXT("Actual OS return address"),Returned.address,static_cast<uint32>(Expected->GetNumberField(TEXT("address"))));
            TestEqual(TEXT("Actual OS return extent"),static_cast<int32>(Returned.bytes.size()),Expected->GetIntegerField(TEXT("length")));
            TestEqual(TEXT("Actual raw OS bytes before3B02F"),ArenaHash(Returned.bytes),Expected->GetStringField(TEXT("before_sha1")));
            TestTrue(TEXT("Whole observed return is known"),Returned.known==std::vector<uint8>(Returned.bytes.size(),1));
            const uint32 Address=Returned.address;
            if(!fd2::SourceHeapVm::AdmitArena(Vm,std::move(Returned)).ok){AddError(TEXT("Original arena admission failed"));return false;}
            const std::vector<uint8> Opaque{0xea},Unknown{0};
            if(!Vm.WriteMemoryKnown(Address+128,Opaque,Unknown).ok){AddError(TEXT("Controlled unknown payload write failed"));return false;}
            const auto Saved=Vm.Serialize();fd2::ScriptVm Restored;
            if(!Restored.LoadPrograms(Program,"explicit-source-input").ok||!Restored.Deserialize(Saved).ok)
            {AddError(TEXT("Existing VM save format did not restore source history"));return false;}
            TestTrue(TEXT("Restore preserves all live bytes, known mask, control and origin"),Restored.Serialize()==Saved);
            Vm=std::move(Restored);++Compared;++Restores;
        }
        // Continued gameplay is allowed to request memory absent from a title
        // capture. Verify three window-sized OS blocks and a restored provider.
        uint32 Existing=0;for(int32 I=0;I<256;++I)
            if(!fd2::SourceHeapVm::Allocate(Vm,64000,Existing).ok)break;
        for(int32 Window=0;Window<3;++Window){
            fd2::SourceHeapRegion Fresh;const auto Before=Vm.Serialize();
            const auto Growth=FFd2DosSourceStartup::ArenaProvider(Vm)(64000,ArenaRegions(Vm),Fresh);
            if(!TestTrue(TEXT("Uncaptured gameplay request obtains host memory"),Growth.ok))return false;
            TestTrue(TEXT("Host allocation is separate and page aligned"),Fresh.address>=0x10000000 && Fresh.address%4096==0 && Fresh.bytes.size()==65536);
            TestTrue(TEXT("Fresh payload is unknown, not invented DOS zero bytes"),Fresh.known==std::vector<uint8>(65536,0));
            TestTrue(TEXT("Provider leaves the source heap untouched"),Vm.Serialize()==Before);
            if(!TestTrue(TEXT("Original allocator admits the new OS block"),fd2::SourceHeapVm::AdmitArena(Vm,std::move(Fresh)).ok))return false;
            uint32 Pointer=0,ReadValue=0;
            if(!TestTrue(TEXT("Original malloc consumes host arena"),fd2::SourceHeapVm::Allocate(Vm,64000,Pointer).ok))return false;
            TestFalse(TEXT("Original payload read is rejected before a caller write"),Vm.ReadMemory(Pointer+128,4,ReadValue));
            TestTrue(TEXT("Original caller can initialize and read its payload"),Vm.WriteMemory(Pointer+128,4,0x12345678) && Vm.ReadMemory(Pointer+128,4,ReadValue) && ReadValue==0x12345678);
            const auto Saved=Vm.Serialize();fd2::ScriptVm Restored;
            if(!Restored.LoadPrograms(Program,"explicit-source-input").ok||!Restored.Deserialize(Saved).ok)return false;
            TestTrue(TEXT("New arena bytes and unknown masks survive an existing-format save"),Restored.Serialize()==Saved && fd2::SourceHeapVm::Validate(Restored).ok);
            Vm=std::move(Restored);
        }
        fd2::SourceHeapRegion None;const auto Before=Vm.Serialize();
        TestFalse(TEXT("Overflowing OS request remains rejected"),FFd2DosSourceStartup::ArenaProvider(Vm)(0xffffffffu,ArenaRegions(Vm),None).ok);
        TestTrue(TEXT("Rejected OS request preserves heap"),Vm.Serialize()==Before && None.bytes.empty());
    }
    TestEqual(TEXT("Full13, earliest skip16 and after-still12 continuation returns"),Compared,41);
    TestEqual(TEXT("One actual VM checkpoint roundtrip per admitted return"),Restores,41);
    AddInfo(TEXT("Provider accepts complete original request/extent histories. This isolated admission test does not replay intervening game allocations or claim final heap equality."));
    return !HasAnyErrors();
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFd2OriginalSkipStartupTest,"Fd2.Dos.OriginalSkipStartup",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FFd2OriginalSkipStartupTest::RunTest(const FString&)
{
    FFd2DosAssets Assets;fd2::Database Data;FString Error;TSharedPtr<FJsonObject> TitleFixture,HistoryFixture;
    if(!Assets.Load(FPaths::ProjectContentDir()/TEXT("Dos"),Error)||!FFd2DosDatabase::Build(Assets.Data(),Data,Error)||
       !ArenaJson(FPaths::ProjectDir()/TEXT("Tests/Core/Fixtures/title-source.json"),TitleFixture)||
       !ArenaJson(FPaths::ProjectDir()/TEXT("Tests/Core/Fixtures/source-startup/arena-histories-source.json"),HistoryFixture))
    {AddError(Error.IsEmpty()?TEXT("Original skip startup inputs absent"):Error);return false;}
    fd2::Game Game;FFd2DosStory Story;FFd2DosTitle Title;FFd2DosTitleCaller Caller;FFd2IndexedCanvas Canvas;
    Story.SetSourceAudioHost(true,true);
    if(!Game.LoadDatabase(std::move(Data))||!Game.NewGame(0x1234,fd2::ChapterId(1))||!Story.Initialize(Assets.Data(),Game,Error)||
       !Story.RequestSourceMusic(18,0,Error,0.)){AddError(Error);return false;}
    // Exact original permitted skip times from the existing i386 title oracle.
    // START is one private-style source key; the available-count input is1.
    const auto Case=TitleFixture->GetArrayField(TEXT("cases"))[1]->AsObject();const auto& Times=Case->GetArrayField(TEXT("input_skip_seconds"));
    if(!Title.Begin(Story,Assets,Canvas,Case->GetNumberField(TEXT("start")),[](){return 1;},Error)){AddError(Error);return false;}
    int32 Skip=0;bool Start=false;
    for(int32 I=0;I<1000&&Title.Active();++I)
    {
        double End=Title.SourceSeconds()+.25;
        if(Times.IsValidIndex(Skip))End=FMath::Min(End,Times[Skip]->AsNumber()-1.e-8);
        if(!Start)End=FMath::Min(End,Case->GetNumberField(TEXT("menu_seconds")));
        if(!Title.Advance(FMath::Max(0.,End-Title.SourceSeconds()),Error)){AddError(Error);return false;}
        if(Times.IsValidIndex(Skip)&&FMath::Abs(Title.SourceSeconds()-(Times[Skip]->AsNumber()-1.e-8))<1.e-9)
        {if(!Title.HandleSourceKey(32,57,Title.SourceSeconds(),Error)){AddError(Error);return false;}++Skip;}
        if(!Start&&Title.AwaitingKey())
        {if(!Title.HandleSourceKey(13,28,Title.SourceSeconds(),Error)){AddError(Error);return false;}Start=true;}
        Title.DrainSounds();
    }
    if(!TestTrue(TEXT("Original three skips and START return"),Skip==3&&Title.Finished()&&Title.Choice()==0))return false;
    Title.Render(Canvas);
    if(!Caller.Begin(Story,Assets,Canvas,0,Title.SourceSeconds(),{},Error)){AddError(Error);return false;}
    for(int32 I=0;I<10&&!Caller.WaitingForNewGame();++I)if(!Caller.Advance(.25,Error)){AddError(Error);return false;}
    if(!TestTrue(TEXT("Original23658 reaches B0 handoff"),Caller.WaitingForNewGame()))return false;
    if(!Story.FlushSourceMemory(Error)){AddError(Error);return false;}Title.HandoffSourceAllocation();
    if(!Game.NewGame(0x1234,fd2::ChapterId(1))){AddError(TEXT("Host new game reset failed"));return false;}Story.Reset();
    if(!Story.BeginIntro(1,Error,Caller.SourceSeconds())){AddError(Error);return false;}
    TestEqual(TEXT("Actual B0 first source scene"),Story.Context.State().field.value,32);
    TestTrue(TEXT("Scene created actual actors"),!Story.Presentation().Actors.IsEmpty());
    const auto& Original=HistoryFixture->GetArrayField(TEXT("histories"))[1]->AsObject()->GetArrayField(TEXT("returns"));
    const auto Profile=Assets.Data()->GetObjectField(TEXT("source_startup"));const int32 Initial=Profile->GetArrayField(TEXT("initial_regions")).Num();
    std::vector<fd2::SourceHeapRegion> Heap;
    for(const auto& R:Story.Vm.State().memory)
        if(R.address==0x1ee7a8||fd2::SourceHeapVm::OwnsAddress(Story.Vm,R.address,static_cast<uint32>(R.bytes.size())))Heap.push_back({R.address,R.bytes,R.initialized});
    const int32 Returns=static_cast<int32>(Heap.size())-Initial;
    if(!TestTrue(TEXT("No unobserved arena on initial B0 scene"),Returns>=10&&Returns<=Original.Num()))return false;
    for(int32 I=0;I<Returns;++I){const auto Expected=Original[I]->AsObject();const auto& Actual=Heap[Initial+I];
        TestEqual(TEXT("Actual shared heap follows skip address history"),Actual.address,static_cast<uint32>(Expected->GetNumberField(TEXT("address"))));
        TestEqual(TEXT("Actual shared heap follows skip extent history"),static_cast<int32>(Actual.bytes.size()),Expected->GetIntegerField(TEXT("length")));}
    // The original full-only arena at2C2000 is never admitted speculatively.
    for(const auto& R:Heap)if(R.address==0x2c2000)TestEqual(TEXT("Forked arena is32768, not full-title65536"),static_cast<int32>(R.bytes.size()),32768);
    AddInfo(FString::Printf(TEXT("Real shared Title three-skip→START→B0 first scene, %d continuation returns. FullB0/F204/RHI and driver-timed whole-heap equality are separate acceptance."),Returns));
    return !HasAnyErrors();
}
#endif
