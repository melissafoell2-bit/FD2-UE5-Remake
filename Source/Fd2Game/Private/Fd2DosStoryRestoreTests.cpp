#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "Misc/Paths.h"
#include "Misc/Base64.h"
#include "Fd2DosAssets.h"
#include "Fd2DosDatabase.h"
#include "Fd2DosStory.h"
#include "Fd2DosSourceRaster.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFd2StoryProgramRestoreTest,"Fd2.Dos.StoryProgramDomainRestore",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FFd2StoryProgramRestoreTest::RunTest(const FString&)
{
    FFd2DosAssets Assets;FString Error;fd2::Database Data;fd2::Game Game;FFd2DosStory Story;
    if(!Assets.Load(FPaths::ProjectContentDir()/TEXT("Dos"),Error) || !FFd2DosDatabase::Build(Assets.Data(),Data,Error))
    {AddError(Error);return false;}
    // Program-domain admission is a legacy B0 component, without Title's
    // physical allocator/palette history. Keep that input domain explicit;
    // the original byte-exact and rejected-restore assertions stay below.
    const auto FixtureData=MakeShared<FJsonObject>(*Assets.Data());
    FixtureData->RemoveField(TEXT("source_startup"));
    if(!Game.LoadDatabase(Data) || !Game.NewGame(0x1234,fd2::ChapterId(1)) ||
       !Story.Initialize(FixtureData,Game,Error) || !Story.BeginIntro(1,Error))
    {AddError(Error.IsEmpty()?TEXT("Cannot prepare original B0 restore fixture"):Error);return false;}
    for(int32 Step=0;Step<30000 && Story.Presentation().Active;++Step)
    {
        Story.Advance(.0625,(Step+1)*.0625);
        if(Story.Presentation().AwaitingConfirmation)Story.Confirm();
        if(Story.Presentation().Faulted){AddError(Story.Presentation().Error);return false;}
    }
    if(!TestTrue(TEXT("Actual B0 reaches a halted ordinary caller"),Story.Presentation().Completed && Story.Vm.State().halted))return false;
    FString OrdinaryContext,OrdinaryVm;
    if(!Story.SaveRuntimeState(OrdinaryContext,OrdinaryVm,Error)){AddError(Error);return false;}
    const auto OrdinaryGame=Game.Serialize();
    const auto OrdinaryMachine=Story.Vm.Serialize();
    const auto OrdinarySource=Story.Context.Serialize();
    auto Encoded=[](const fd2::ScriptVm& Machine)
    {
        const auto Bytes=Machine.Serialize();
        return FBase64::Encode(reinterpret_cast<const uint8*>(Bytes.data()),Bytes.size());
    };
    auto AtomicValidation=[&](const FString& Snapshot,bool Expected,const TCHAR* Label)
    {
        const auto BeforeGame=Game.Serialize(),BeforeSource=Story.Context.Serialize(),BeforeVm=Story.Vm.Serialize();
        const bool BeforeDomain=Story.EndingDomainMounted;
        const bool Valid=Story.ValidateRuntimeState(Game,OrdinaryContext,Snapshot,Error);
        bool Ok=TestEqual(Label,Valid,Expected);
        Ok&=TestTrue(TEXT("Validation preserves live rules, context and VM bytes"),
            BeforeGame==Game.Serialize() && BeforeSource==Story.Context.Serialize() && BeforeVm==Story.Vm.Serialize());
        Ok&=TestEqual(TEXT("Validation preserves live optional domain flag"),Story.EndingDomainMounted,BeforeDomain);
        return Ok;
    };

    // Controlled mount fixture: production A26 mounts this domain before its
    // branch test and may return normally. We exercise that exact compiler /
    // allocation transition without claiming a natural chapter27 playthrough.
    if(!Story.MountEndingDomain(Error)){AddError(Error);return false;}
    if(!AtomicValidation(OrdinaryVm,true,TEXT("Ordinary save validates while ending code is mounted")))return false;
    if(!Story.RestoreRuntimeState(OrdinaryContext,OrdinaryVm,Error)){AddError(Error);return false;}
    TestFalse(TEXT("Ordinary restore selects ordinary code after Reset"),Story.EndingDomainMounted);
    TestTrue(TEXT("Ordinary restore reproduces its VM bytes without ending allocations"),Story.Vm.Serialize()==OrdinaryMachine);
    TestTrue(TEXT("Ordinary restore preserves complete source and game state"),Story.Context.Serialize()==OrdinarySource && Game.Serialize()==OrdinaryGame);

    if(!Story.MountEndingDomain(Error)){AddError(Error);return false;}
    // Explicit memory input facts: mutable initialized Object2/BSS and proven
    // Object3 scratch. Restore must retain writes, never replay startup bytes.
    constexpr uint32 MutableBss=0x4400;
    constexpr uint32 Scratch=FFd2DosSourceRaster::Object3Base+FFd2DosSourceRaster::ScratchOffset;
    if(!Story.Vm.WriteMemory(MutableBss,4,0x12345678) || !Story.Vm.WriteMemory(Scratch,2,0x2468))
    {AddError(TEXT("Mounted ending allocation is not writable"));return false;}
    FString EndingContext,EndingVm;
    if(!Story.SaveRuntimeState(EndingContext,EndingVm,Error)){AddError(Error);return false;}
    const auto EndingMachine=Story.Vm.Serialize();
    if(!AtomicValidation(EndingVm,true,TEXT("Halted mounted-domain save validates with mutable Object2")))return false;
    if(!Story.RestoreRuntimeState(OrdinaryContext,OrdinaryVm,Error)){AddError(Error);return false;}
    if(!AtomicValidation(EndingVm,true,TEXT("Ending-domain save validates from an ordinary live VM")))return false;
    if(!Story.RestoreRuntimeState(EndingContext,EndingVm,Error)){AddError(Error);return false;}
    TestTrue(TEXT("Mounted-domain flag survives candidate commit and Reset"),Story.EndingDomainMounted);
    TestTrue(TEXT("Mounted-domain VM bytes round-trip exactly"),Story.Vm.Serialize()==EndingMachine);
    uint32 Value=0;
    TestTrue(TEXT("Saved Object2/BSS write survives"),Story.Vm.ReadMemory(MutableBss,4,Value) && Value==0x12345678);
    TestTrue(TEXT("Saved Object3 scratch write survives"),Story.Vm.ReadMemory(Scratch,2,Value) && Value==0x2468);

    TArray<uint8> Corrupt;
    if(!FBase64::Decode(EndingVm,Corrupt) || Corrupt.IsEmpty())return false;
    Corrupt.Last()^=1;
    const FString CorruptVm=FBase64::Encode(Corrupt);
    if(!AtomicValidation(CorruptVm,false,TEXT("Checksum corruption is not a program-domain upgrade")))return false;
    const auto BeforeRejectedRestore=Story.Vm.Serialize(),BeforeRejectedRules=Game.Serialize(),BeforeRejectedSource=Story.Context.Serialize();
    TestFalse(TEXT("Corrupt restore fails"),Story.RestoreRuntimeState(EndingContext,CorruptVm,Error));
    TestTrue(TEXT("Rejected restore is atomic"),Story.Vm.Serialize()==BeforeRejectedRestore &&
        Game.Serialize()==BeforeRejectedRules && Story.Context.Serialize()==BeforeRejectedSource && Story.EndingDomainMounted);

    // These snapshots have valid checksums but violate the known mounted
    // allocation contract. No missing immutable data is silently hydrated.
    auto MissingScratch=Story.Vm;
    if(!MissingScratch.UnmapMemory(Scratch))return false;
    if(!AtomicValidation(Encoded(MissingScratch),false,TEXT("Missing Object3 scratch is rejected")))return false;
    auto MissingText=Story.Vm;
    if(!MissingText.UnmapMemory(0x50000000))return false;
    if(!AtomicValidation(Encoded(MissingText),false,TEXT("Missing original FDTXT allocation is rejected")))return false;
    auto WrongText=Story.Vm;
    const auto TextRegion=std::find_if(WrongText.State().memory.begin(),WrongText.State().memory.end(),
        [](const fd2::VmMemoryRegion& Region){return Region.address==0x50000000;});
    if(TextRegion==WrongText.State().memory.end() || TextRegion->bytes.empty())return false;
    auto ChangedText=TextRegion->bytes;ChangedText[0]^=1;
    if(!WrongText.UnmapMemory(0x50000000) || !WrongText.MapMemory(0x50000000,std::move(ChangedText),false))return false;
    if(!AtomicValidation(Encoded(WrongText),false,TEXT("Changed immutable FDTXT allocation is rejected")))return false;

    auto RawRaster=Story.Vm;
    if(!RawRaster.MapUninitialized(0xa0000,64000,true))return false;
    if(!AtomicValidation(Encoded(RawRaster),false,TEXT("Raw ending raster snapshot is not an idle field checkpoint")))return false;
    std::vector<fd2::ScriptProgram> Programs;
    if(!Story.CompileEndingPrograms(Programs,Error)){AddError(Error);return false;}
    fd2::ScriptVm WrongVariant;
    if(!WrongVariant.LoadPrograms(Programs,Data.sourceVariant+"/foreign"))return false;
    if(!AtomicValidation(Encoded(WrongVariant),false,TEXT("A different source variant never matches")))return false;
    const auto Program=std::find_if(Programs.begin(),Programs.end(),[](const fd2::ScriptProgram& P){return !P.instructions.empty();});
    if(Program==Programs.end())return false;
    // Mutate one real instruction's metadata in the candidate domain. A valid
    // checksum still cannot authorize a different source program digest.
    const uint32 ChangedPc=Program->instructions.front().pc;
    for(auto& P:Programs)for(auto& I:P.instructions)if(I.pc==ChangedPc)I.operands+=" ";
    fd2::ScriptVm WrongPrograms;
    const auto WrongLoaded=WrongPrograms.LoadPrograms(std::move(Programs),Data.sourceVariant);
    if(!WrongLoaded.ok){AddError(UTF8_TO_TCHAR(WrongLoaded.message.c_str()));return false;}
    if(!AtomicValidation(Encoded(WrongPrograms),false,TEXT("Changed instruction domain is rejected")))return false;

    // Actual terminal PC is a self-loop and intentionally never RETs. This is
    // an entry-state fixture, not an assertion that its ending movie ran here.
    auto Running=Story.Vm;
    if(!Running.Start(0x22baa,{}))return false;
    if(!AtomicValidation(Encoded(Running),false,TEXT("A non-returned original terminal caller is rejected")))return false;
    Story.EndingRasterActive=true;
    FString NoContext,NoVm;
    TestFalse(TEXT("Saving raw ending presentation is explicitly rejected"),Story.SaveRuntimeState(NoContext,NoVm,Error));
    Story.EndingRasterActive=false;
    Story.Vm=std::move(Running);
    TestFalse(TEXT("Saving an active/non-returned VM is explicitly rejected"),Story.SaveRuntimeState(NoContext,NoVm,Error));
    if(!Story.RestoreRuntimeState(OrdinaryContext,OrdinaryVm,Error)){AddError(Error);return false;}
    TestFalse(TEXT("An active ending VM can still be replaced by a validated ordinary checkpoint"),Story.EndingDomainMounted);
    return !HasAnyErrors();
}
#endif
