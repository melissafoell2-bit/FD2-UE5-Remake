#if WITH_DEV_AUTOMATION_TESTS
#include "Fd2DosStory.h"
#include "Fd2DosAssets.h"
#include "Fd2DosDatabase.h"
#include "Fd2SourceHeapVm.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Misc/SecureHash.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include <algorithm>

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFd2OriginalMusicDriverContinuousTest,"Fd2.Dos.OriginalMusicDriverContinuous",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FFd2OriginalMusicDriverContinuousTest::RunTest(const FString&)
{
    FFd2DosAssets Assets;fd2::Database Database;FString Error,Json;TSharedPtr<FJsonObject> Oracle;
    if(!Assets.Load(FPaths::ProjectContentDir()/TEXT("Dos"),Error)||!FFd2DosDatabase::Build(Assets.Data(),Database,Error)||
       !FFileHelper::LoadFileToString(Json,*(FPaths::ProjectDir()/TEXT("Tests/Core/Fixtures/source-music-driver-continuous.json")))||
       !FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Json),Oracle)||!Oracle)
    {AddError(Error.IsEmpty()?TEXT("Continuous source music fixture is absent"):Error);return false;}
    fd2::Game Game;FFd2DosStory Story;Story.SetSourceAudioHost(true,true);
    if(!Game.LoadDatabase(Database)||!Game.NewGame(0x1234,fd2::ChapterId(1))||!Story.Initialize(Assets.Data(),Game,Error))
    {AddError(Error.IsEmpty()?TEXT("Continuous music source startup failed"):Error);return false;}
    const auto GameBefore=Game.Serialize();int32 Index=0;
    for(const auto& Value:Oracle->GetArrayField(TEXT("cases")))
    {
        const auto Row=Value->AsObject();const int32 Track=Row->GetIntegerField(TEXT("track"));
        const int32 Loops=(Track==16 || Track==17)?1:0;
        const FString Label=FString::Printf(TEXT("switch%d/track%d"),Index,Track);
        if(!Story.RequestSourceMusic(Track,Loops,Error,100.+Index))
        {AddError(Label+TEXT(": ")+Error);return false;}
        const fd2::VmMemoryRegion* Driver=nullptr;
        for(const auto& Region:Story.Vm.State().memory)if(Region.address==0xf710u)Driver=&Region;
        if(!TestTrue(Label+TEXT(" retains the whole initialized physical MDI allocation"),Driver && Driver->bytes.size()==16541u &&
            Driver->initialized.size()==16541u && std::all_of(Driver->initialized.begin(),Driver->initialized.end(),[](uint8 B){return B==1;})))return false;
        FSHAHash Hash;FSHA1::HashBuffer(Driver->bytes.data(),Driver->bytes.size(),Hash.Hash);
        if(!TestEqual(Label+TEXT(" complete16541-byte MDI equals original16-bit execution"),Hash.ToString().ToLower(),Row->GetStringField(TEXT("driver_sha1"))))return false;
        const auto& Words=Row->GetArrayField(TEXT("output_words"));
        for(int32 Word=0;Word<6;++Word){uint32 Actual=0;
            if(!TestTrue(Label+FString::Printf(TEXT(" original503 reply word%d"),Word),Story.Vm.ReadMemory(0xf710u+0x126u+Word*2,2,Actual) &&
                Actual==static_cast<uint32>(Words[Word]->AsNumber())))return false;}
        uint32 Resource=0,Sequence=0,Status=0,ActualLoops=0,Depth=0,Nesting=0;
        if(!Story.Context.ReadGlobal(0x3ee0,4,Resource).ok || !Story.Context.ReadGlobal(0x3ed0,4,Sequence).ok)
        {AddError(Label+TEXT(" live music globals are unbound"));return false;}
        fd2::SourceHeapAllocation Allocation;
        if(!TestTrue(Label+TEXT(" E902 owns the current original music resource"),fd2::SourceHeapVm::Allocation(Story.Vm,Resource,Allocation).ok &&
            Allocation.archive=='M' && Allocation.chunk==Track))return false;
        if(!TestTrue(Label+TEXT(" original start/loop and both nesting counters returned"),Story.Vm.ReadMemory(Sequence+4,4,Status) && Status==4 &&
            Story.Vm.ReadMemory(Sequence+0x28,4,ActualLoops) && ActualLoops==static_cast<uint32>(Loops) &&
            Story.Context.ReadGlobal(0x4178,4,Nesting).ok && Nesting==0 && Story.Context.ReadGlobal(0x2bea,4,Depth).ok && Depth==0))return false;
        if(Index==5)
        {
            // Save precisely this VM lifetime after six actual music requests.
            // Continuing from it must retain all previously installed patches.
            const auto Saved=Story.Vm.Serialize();fd2::ScriptVm Restored=Story.Vm;
            const auto Read=Restored.Deserialize(Saved);
            if(!TestTrue(TEXT("Current MDI cache survives VM serialization"),Read.ok && Restored.Serialize()==Saved))return false;
            Story.Vm=std::move(Restored);
        }
        ++Index;
    }
    TestEqual(TEXT("19 continuous requests cover15 actual FORM resources"),Index,19);
    TestTrue(TEXT("Music driver leaves gameplay and RNG unchanged"),GameBefore==Game.Serialize());
    // An old checkpoint without this history cannot borrow the startup input.
    Story.Vm.UnmapMemory(0xf710u);Error.Reset();
    TestFalse(TEXT("Missing saved MDI history cannot be reinitialized during a switch"),Story.RequestSourceMusic(1,0,Error,200.));
    TestTrue(TEXT("Missing MDI reports its physical owner"),Error.Contains(TEXT("current initialized SBPRO2.MDI allocation")));
    AddInfo(TEXT("Actual E902/allocator plus21 original library CFGs and real503 TIMB/SAMPLE.OPL path; complete low-memory state checked after every request. IRQ/DMA, active-voice eviction and245 asynchronous title bytes remain outside this acceptance."));
    return !HasAnyErrors();
}
#endif
