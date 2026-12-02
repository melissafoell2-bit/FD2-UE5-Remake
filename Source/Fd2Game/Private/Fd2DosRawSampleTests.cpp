#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "Misc/Paths.h"
#include "Misc/FileHelper.h"
#include "Misc/SecureHash.h"
#include "Serialization/JsonSerializer.h"
#include "Fd2DosAssets.h"
#include "Fd2DosDatabase.h"
#include "Fd2DosStory.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFd2OriginalRawSampleMemoryTest,"Fd2.Dos.OriginalRawSampleMemory",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FFd2OriginalRawSampleMemoryTest::RunTest(const FString&)
{
    FString Error,Text;TSharedPtr<FJsonObject> Fixture;FFd2DosAssets Assets;fd2::Database Data;
    const FString Base=FPaths::ProjectDir()/TEXT("Tests/Core/Fixtures/source-heap-audio");
    if(!Assets.Load(FPaths::ProjectContentDir()/TEXT("Dos"),Error)||!FFd2DosDatabase::Build(Assets.Data(),Data,Error)||
       !FFileHelper::LoadFileToString(Text,*(Base/TEXT("sample-fixture.json")))||
       !FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text),Fixture)||!Fixture)
    {AddError(Error.IsEmpty()?TEXT("Missing original DOS sample-memory fixture"):Error);return false;}
    if(!TestEqual(TEXT("Fixed source executable"),Fixture->GetStringField(TEXT("source_sha256")),
        FString(TEXT("8f4fdf4a86826b9e6a45a9464d30f313c2506febc67162d4a349094d566cb96b"))))return false;
    auto Digest=[](const TArray<uint8>& Bytes)
    {
        uint8 Hash[20];FSHA1::HashBuffer(Bytes.GetData(),Bytes.Num(),Hash);
        return BytesToHex(Hash,20).ToLower();
    };
    TArray<uint8> Freed,Reused;
    if(!FFileHelper::LoadFileToArray(Freed,*(Base/TEXT("after-free-bank.bin")))||
       !FFileHelper::LoadFileToArray(Reused,*(Base/TEXT("after-reuse-and-free-bank.bin"))))
    {AddError(TEXT("Missing actual retained/reused DOS bank bytes"));return false;}
    if(!TestEqual(TEXT("Actual DOS freed bytes"),Digest(Freed),Fixture->GetStringField(TEXT("freed_sha1")))||
       !TestEqual(TEXT("Actual DOS reused bytes"),Digest(Reused),Fixture->GetStringField(TEXT("reused_sha1"))))return false;
    auto Arguments=[](std::initializer_list<uint32> Values)
    {
        fd2::ScriptVm Machine;std::vector<uint8> Bytes(4,0);
        for(uint32 Value:Values)for(unsigned I=0;I<4;++I)Bytes.push_back(static_cast<uint8>(Value>>(8*I)));
        Machine.MapMemory(0x7d000000u,std::move(Bytes));Machine.SetRegister(fd2::VmRegister::Esp,0x7d000000u);return Machine;
    };
    auto Completed=[&](const FString& Label,const fd2::VmCallResult& Result)
    {
        if(Result.disposition==fd2::VmCallDisposition::Completed)return true;
        AddError(Label+TEXT(": ")+UTF8_TO_TCHAR(Result.message.c_str()));return false;
    };
    fd2::Game Game;FFd2DosStory Story;
    Story.SetSourceAudioHost(true,true); // explicit test-device fact; no silent always-muted success
    if(!Game.LoadDatabase(Data)||!Game.NewGame(0x1234,fd2::ChapterId(1))||!Story.Initialize(Assets.Data(),Game,Error)||
       !Story.BeginIntro(1,Error)){AddError(Error);return false;}
    double Time=0.;
    for(int32 Step=0;Step<30000 && Story.Presentation().Active;++Step)
    {
        Time+=.0625;Story.Advance(.0625,Time);
        if(Story.Presentation().AwaitingConfirmation)Story.Confirm();
        if(Story.Presentation().Faulted){AddError(Story.Presentation().Error);return false;}
    }
    if(!TestTrue(TEXT("Actual B0 returns with enabled source audio"),Story.Presentation().Completed))return false;
    Story.Context.BindGlobal(0x4133,4,0);
    const uint16 Rng=Game.State().rng;
    auto Call=[&](uint32 Entry,uint32 Bank,uint32 Sub,uint32 Loops)
    {auto Machine=Arguments({Bank,Sub,Loops});return Story.Call(Machine,{Entry,0,0});};
    constexpr uint32 FreedAddress=0x78010000u,ReusedAddress=0x78040000u;
    if(!Story.Vm.MapMemory(FreedAddress,std::vector<uint8>(Freed.GetData(),Freed.GetData()+Freed.Num()),true)||
       !Story.Vm.MapMemory(ReusedAddress,std::vector<uint8>(Reused.GetData(),Reused.GetData()+Reused.Num())))
    {AddError(TEXT("Cannot bind declared captured-memory test regions"));return false;}
    // These are explicit source-memory imports, not a simulated production
    // free or a claim that an arbitrary existing campaign owns this DOS heap.
    TestEqual(TEXT("Freed imported bytes have no archive identity"),Story.ResourceChunk(FreedAddress),-1);
    if(!Completed(TEXT("231DE reads actual freed payload"),Call(0x231de,FreedAddress,1,3)))return false;
    TArray<uint8> Expected;Expected.Append(Freed.GetData()+6635,4452);
    TestTrue(TEXT("Freed sub1 returns actual4452 bytes"),Story.View.SoundRaw && !Story.View.SoundStop && Story.View.SoundRawPcm==Expected);
    TestEqual(TEXT("First original channel"),Story.View.SoundChannel,0);
    TestEqual(TEXT("Original loop count retained"),Story.View.SoundLoopCount,3);
    // A real source write must change the next sound, even if the address once
    // belonged to a named asset. Catalog PCM cannot satisfy this assertion.
    const uint8 Changed=static_cast<uint8>(Freed[6635]^0xff);
    if(!TestTrue(TEXT("Declared captured heap region accepts source writes"),Story.Vm.WriteMemory(FreedAddress+6635,1,Changed)))return false;
    uint32 Written=0;
    if(!TestTrue(TEXT("Changed source byte remains readable"),Story.Vm.ReadMemory(FreedAddress+6635,1,Written)) ||
       !TestEqual(TEXT("Actual VM byte changed before sample request"),Written,uint32(Changed)))return false;
    if(!Completed(TEXT("2328D reads changed physical bytes"),Call(0x2328d,FreedAddress,1,0)))return false;
    TestEqual(TEXT("Second original channel"),Story.View.SoundChannel,1);
    TestTrue(TEXT("Changed byte is not replaced by archive content"),Story.View.SoundRawPcm.Num()==4452 && Story.View.SoundRawPcm[0]==static_cast<uint8>(Freed[6635]^0xff));
    TestEqual(TEXT("Original infinite loop argument preserved"),Story.View.SoundLoopCount,0);
    for(const uint32 Entry:{0x231deu,0x2328du})
    {
        const uint64 Revision=Story.View.SoundRevision;
        if(!Completed(TEXT("Original0/0 offset returns normally"),Call(Entry,ReusedAddress,1,1)))return false;
        TestTrue(TEXT("Zero length stops/resets without a start"),Story.View.SoundRaw && Story.View.SoundStop && Story.View.SoundRawPcm.IsEmpty());
        TestEqual(TEXT("Exactly one selected-channel event"),Story.View.SoundRevision-Revision,uint64(1));
        TestEqual(TEXT("Zero never changes the other channel"),Story.View.SoundChannel,Entry==0x231de?0:1);
    }
    constexpr uint32 TableOnly=0x78070000u;
    if(!Story.Vm.MapMemory(TableOnly+10,std::vector<uint8>(8,0)))return false;
    TestEqual(TEXT("No readable bank body exists for the zero pair"),Story.ResourceChunk(TableOnly),-1);
    if(!Completed(TEXT("Zero reads only the two known offsets"),Call(0x231de,TableOnly,1,1)))return false;
    if(!Completed(TEXT("Minus1 stops channel1 before bank reads"),Call(0x2328d,0xdead0000u,0xffffffffu,1)))return false;
    TestTrue(TEXT("Minus1 remains a channel1 stop"),Story.View.SoundStop && Story.View.SoundChannel==1 && Story.View.SoundRawPcm.IsEmpty());
    Story.SetSourceAudioHost(true,false);const uint64 MutedRevision=Story.View.SoundRevision;fd2::ScriptVm NoArguments;
    if(!Completed(TEXT("Closed gate returns before an absent stack"),Story.Call(NoArguments,{0x2328d,0,0})))return false;
    TestEqual(TEXT("Closed gate emits neither stop nor start"),Story.View.SoundRevision,MutedRevision);
    Story.SetSourceAudioHost(true,true);
    constexpr uint32 Unknown=0x78080000u;
    if(!Story.Vm.MapUninitialized(Unknown,24))return false;
    Story.Vm.WriteMemory(Unknown+10,4,20);Story.Vm.WriteMemory(Unknown+14,4,24);
    Story.Vm.WriteMemory(Unknown+20,1,1);Story.Vm.WriteMemory(Unknown+21,1,2);Story.Vm.WriteMemory(Unknown+23,1,4);
    const uint64 BeforeUnknown=Story.View.SoundRevision;
    const auto Missing=Call(0x2328d,Unknown,1,1);
    TestTrue(TEXT("Unknown sample byte is an actual error"),Missing.disposition==fd2::VmCallDisposition::Fault);
    TestTrue(TEXT("Unknown PCM cannot become silent zero"),FString(UTF8_TO_TCHAR(Missing.message.c_str())).Contains(TEXT("78080016")));
    TestTrue(TEXT("Original stop precedes the unknown read"),Story.View.SoundRevision==BeforeUnknown+1 && Story.View.SoundStop && Story.View.SoundChannel==1 && Story.View.SoundRawPcm.IsEmpty());
    Story.Vm.WriteMemory(Unknown+22,1,3);
    if(!Completed(TEXT("Actual write makes all four bytes known"),Call(0x231de,Unknown,1,1)))return false;
    TestTrue(TEXT("No unknown-byte substitution in positive control"),Story.View.SoundRawPcm==TArray<uint8>({1,2,3,4}));

    //19A22 must keep all visual phases when the current source offsets are0/0.
    const auto* Hero=Game.FindUnit(fd2::RuntimeSlot(0));if(!Hero)return false;
    Story.View.CameraCell={Hero->cell.x,Hero->cell.y};Story.PushSourcePresentation();
    Story.Context.BindGlobal(0x3b13,4,ReusedAddress);
    if(!Story.Vm.MapMemory(0x78090000u,{0}))return false;
    auto FlashArgs=Arguments({0,19,1,0x78090000u});
    const auto Flash=Story.Call(FlashArgs,{0x19a22,0x22b47,0});
    TestTrue(TEXT("19A22 zero sample still yields its visual sequence"),Flash.disposition==fd2::VmCallDisposition::Yielded);
    TestTrue(TEXT("Original unit flash queue and sprite remain"),Story.Actions.Num()==1 && Story.UnitFlash.Sprites.Num()==1 && Story.UnitFlash.Active);
    if(Story.Actions.Num()==1)TestTrue(TEXT("No added wait or skipped phase"),FMath::Abs(Story.Actions[0].Duration-10.*65536./1193182.)<1e-12);
    TestTrue(TEXT("19A22 zero PCM only stops channel0"),Story.View.SoundRaw && Story.View.SoundStop && Story.View.SoundChannel==0);
    Story.Actions.Reset();Story.UnitFlash={};

    // Existing permanent startup31 placeholders remain readable. Retired bank80
    // receives no analogous reconstruction or catalog fallback.
    Story.Context.BindGlobal(0x3eec,4,0x5100001fu);
    if(!Completed(TEXT("Unchanged legacy startup31 contract"),Call(0x231de,0x5100001fu,2,1)))return false;
    TestTrue(TEXT("Legacy31 remains a real nonempty raw sample"),Story.View.SoundRaw && !Story.View.SoundStop && !Story.View.SoundRawPcm.IsEmpty());
    Story.RequestSourceSound(31,5);
    TestTrue(TEXT("Catalog UI request cannot replay stale raw bytes"),!Story.View.SoundRaw && Story.View.SoundChannel==0 && Story.View.SoundRawPcm.IsEmpty() && Story.View.SoundEffect==31);
    TestEqual(TEXT("Sample resolution and flash queue consume no RNG"),Game.State().rng,Rng);
    AddInfo(TEXT("Declared DOS freed/reused memory inputs; both original sample callers, zero/no-body case, current-byte writes and unknown mask checked. Shared allocator startup and audible-device output are separate acceptance boundaries."));
    return true;
}
#endif
