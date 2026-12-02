#if WITH_DEV_AUTOMATION_TESTS
#include "Fd2DosStory.h"
#include "Fd2DosAssets.h"
#include "Fd2DosDatabase.h"
#include "Fd2SourceMusicService.h"
#include "Misc/AutomationTest.h"
#include "Misc/Paths.h"
#include "Misc/SecureHash.h"
#include <algorithm>

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFd2OriginalMusicIrqOwnerTest,"Fd2.Dos.OriginalMusicIrqOwner",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FFd2OriginalMusicIrqOwnerTest::RunTest(const FString&)
{
    FFd2DosAssets Assets;fd2::Database Data;FString Error;
    if(!Assets.Load(FPaths::ProjectContentDir()/TEXT("Dos"),Error)||!FFd2DosDatabase::Build(Assets.Data(),Data,Error))
    {AddError(Error);return false;}
    fd2::Game Game;FFd2DosStory Story;Story.SetSourceAudioHost(true,true);
    if(!Game.LoadDatabase(std::move(Data))||!Game.NewGame(0x1234,fd2::ChapterId(1))||!Story.Initialize(Assets.Data(),Game,Error))
    {AddError(Error.IsEmpty()?TEXT("Original IRQ natural startup failed"):Error);return false;}
    constexpr uint32 Stack=0x1eebfcu,Length=0xa00u;
    const auto Region=[&](uint32 Address)->const fd2::VmMemoryRegion*
    {for(const auto& R:Story.Vm.State().memory)if(R.address==Address)return &R;return nullptr;};
    const auto Digest=[](const std::vector<uint8>& Bytes)
    {FSHAHash Hash;FSHA1::HashBuffer(Bytes.data(),Bytes.size(),Hash.Hash);return Hash.ToString().ToLower();};
    const auto* Initial=Region(Stack);
    if(!TestTrue(TEXT("Natural233AB startup owns its complete physical2BFC/A00 stack"),Initial&&Initial->writable&&Initial->bytes.size()==Length&&
       std::all_of(Initial->initialized.begin(),Initial->initialized.end(),[](uint8 B){return B==1;})))return false;
    if(!TestEqual(TEXT("Private stack equals both actual233AB captures and original LE bytes"),Digest(Initial->bytes),FString(TEXT("4358194749214d739152fa635bff9e886e4d692b"))))return false;
    // Independent original registration arguments are120Hz/200Hz. These
    // fields are present in the actual233AB input, not inferred from render time.
    const std::pair<uint32,uint32> Expected[]={
        {0x2a54,0x19e8b8u+0x409b8u},{0x2a58,0x19e8b8u+0x3dc08u},
        {0x2a94,2},{0x2a98,2},{0x2ad0,2},{0x2b14,8333},{0x2b18,5000},
        {0x2b50,54925},{0x2b94,0x1f6148},{0x2b98,0x1f631c},{0x2bde,5966},
        {0x2be2,5000},{0x2be6,0},{0x2bea,0},{0x2b54,1},{0x2bf4,0},{0x2bf8,0}};
    for(const auto& [Address,ExpectedValue]:Expected){uint32 Value=0;
        if(!TestTrue(FString::Printf(TEXT("Actual registered IRQ global%04x has one current Context owner"),Address),
            Story.Context.ReadGlobal(Address,4,Value).ok&&Value==ExpectedValue))return false;}
    uint32 Value=0;
    if(!TestTrue(TEXT("IRQ private bytes are not duplicated as Context globals"),!Story.Context.ReadGlobal(0x2bfc,1,Value).ok&&
        !Story.Context.ReadGlobal(0x35fb,1,Value).ok))return false;
    if(!TestTrue(TEXT("Actual233AB selectors remain original inputs"),Story.Context.ReadGlobal(0x2bee,2,Value).ok&&Value==0x178&&
        Story.Context.ReadGlobal(0x35fc,2,Value).ok&&Value==0xc8))return false;
    const auto GameBefore=Game.Serialize();
    // Actual first title caller234FD invokes230BF(18,0), then the same music
    // API is used by chapter requests. Both consume the retained Context/MDI.
    if(!Story.RequestSourceMusic(18,0,Error,0.)){AddError(TEXT("Natural title music: ")+Error);return false;}
    // Model an already-owned opaque stack byte to exercise preservation. This
    // is a test canary, not an original IRQ event or a production initializer.
    const uint8 Opaque=0xa5,Unknown=0;
    if(!Story.Vm.WriteMemoryKnown(Stack+0x20,std::span<const uint8>(&Opaque,1),std::span<const uint8>(&Unknown,1)).ok)return false;
    const auto StackBytes=Region(Stack)->bytes,StackKnown=Region(Stack)->initialized;
    if(!Story.RequestSourceMusic(1,0,Error,1.)){AddError(TEXT("Natural chapter music: ")+Error);return false;}
    if(!TestTrue(TEXT("Music switches do not initialize or erase the current IRQ stack"),Region(Stack)->bytes==StackBytes&&Region(Stack)->initialized==StackKnown))return false;
    if(!TestTrue(TEXT("No pending callback is consumed without a real IRQ caller"),Story.Context.ReadGlobal(0x2b54,4,Value).ok&&Value==1))return false;
    if(!TestTrue(TEXT("Synchronous library releases the same current IRQ lock"),Story.Context.ReadGlobal(0x2bea,4,Value).ok&&Value==0))return false;
    if(!TestTrue(TEXT("IRQ owner/music switches leave gameplay and RNG untouched"),Game.Serialize()==GameBefore))return false;
    const auto ContextSave=Story.Context.Serialize(),VmSave=Story.Vm.Serialize();auto ContextCopy=Story.Context;auto VmCopy=Story.Vm;
    auto Saved=ContextCopy.Deserialize(ContextSave);if(Saved.ok)Saved=VmCopy.Deserialize(VmSave);
    if(!Saved.ok){AddError(FString::Printf(TEXT("IRQ owner persistence: %s"),UTF8_TO_TCHAR(Saved.message.c_str())));return false;}
    if(!TestTrue(TEXT("Registered controls and every physical byte/known mask survive ordinary serialization"),
        ContextCopy.Serialize()==ContextSave&&VmCopy.Serialize()==VmSave))return false;
    Story.Context=std::move(ContextCopy);Story.Vm=std::move(VmCopy);
    // This invokes the actual production domain-change path, with no fake
    // EndingDomainMounted flag and no captured after-state installation.
    if(!Story.MountEndingDomain(Error)){AddError(TEXT("IRQ owner ending mount: ")+Error);return false;}
    Story.Reset();if(Story.View.Faulted){AddError(Story.View.Error);return false;}
    const auto* Restored=Region(Stack);
    if(!TestTrue(TEXT("Ending-to-ordinary Reset preserves the current IRQ stack including opaque bytes"),Restored&&
        Restored->bytes==StackBytes&&Restored->initialized==StackKnown))return false;
    if(!Story.RequestSourceMusic(3,0,Error,2.)){AddError(TEXT("Music after code-domain Reset: ")+Error);return false;}
    // Missing old history stays absent; a switch cannot borrow233AB bytes.
    if(!Story.Vm.UnmapMemory(Stack).ok)return false;
    if(!Story.RequestSourceMusic(4,0,Error,3.)){AddError(Error);return false;}
    if(!TestTrue(TEXT("A music switch never hydrates absent old IRQ history"),Region(Stack)==nullptr))return false;
    AddInfo(TEXT("Natural233AB startup now owns the original IRQ stack and registered timer controls; actual title/chapter music and ending Reset retain these owners. PIT initial phase, outer IRQ scheduling, DIG callback history and DPMI kernel remain unbound."));
    return !HasAnyErrors();
}
#endif
