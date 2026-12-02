#include "Fd2DosStory.h"
#include "Fd2DosAssets.h"
#include "Fd2DosSourceRaster.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include <algorithm>
#include <array>

namespace {
fd2::VmCallResult DialogDone(){fd2::VmCallResult R;R.disposition=fd2::VmCallDisposition::Completed;return R;}
fd2::VmCallResult DialogFault(const FString& Error){auto R=DialogDone();R.disposition=fd2::VmCallDisposition::Fault;R.message=TCHAR_TO_UTF8(*Error);return R;}
}

// Only CPU registers and a private stack live here. Every source global,
// allocation and VGA byte is the existing Story VM/Context's single storage.
// The ordinary script program/save digest is never extended by this presenter.
class FFd2DosDialogueRunner final : private fd2::VmHost
{
public:
    explicit FFd2DosDialogueRunner(FFd2DosStory& In):Owner(In){}
    bool Closing=false,Running=false; uint64 Instructions=0;
    bool Start(uint32 Entry,const std::vector<uint32>& Args,FString& Error)
    {
        if(Running){Error=TEXT("Original dialogue helper is already running");return false;}
        if(!Ready)
        {
            std::vector<fd2::ScriptProgram> Programs;
            if(!Owner.CompileEndingPrograms(Programs,Error))return false;
            constexpr std::array<uint32,13> Entries={0x13cf4,0x1428b,0x13ffe,0x13fa4,0x135e6,0x135b9,
                0x4c407,0x4c438,0x4c3c4,0x4c3ec,0x4c47c,0x4c497,0x1456c};
            std::erase_if(Programs,[&](const auto& P){return std::find(Entries.begin(),Entries.end(),P.entry)==Entries.end();});
            if(Programs.size()!=Entries.size()){Error=TEXT("Original dialogue callee closure is incomplete");return false;}
            auto Loaded=Cpu.LoadPrograms(std::move(Programs),"original-dialogue13CF4/1428B");
            if(!Loaded.ok){Error=UTF8_TO_TCHAR(Loaded.message.c_str());return false;}
            // These operands are LE Object3 raster scratch, not DS27xx. Only
            // the actual initialized source span is mounted, once per owner.
            bool Present=false;for(const auto& Region:Owner.Vm.State().memory)
                if(Region.address==FFd2DosSourceRaster::Object3Base+FFd2DosSourceRaster::ScratchOffset &&
                   Region.bytes.size()==FFd2DosSourceRaster::ScratchLength)Present=true;
            if(!Present)
            {
                TArray<uint8> Raw;
                if(!FFileHelper::LoadFileToArray(Raw,*(FPaths::ProjectContentDir()/TEXT("Dos/source_chunks/exe_object3.bin"))) || Raw.Num()!=0x34d2)
                {Error=TEXT("Original dialogue Object3 scratch source is absent");return false;}
                auto Mapped=Owner.Vm.MapMemory(FFd2DosSourceRaster::Object3Base+FFd2DosSourceRaster::ScratchOffset,
                    std::vector<uint8>(Raw.GetData()+FFd2DosSourceRaster::ScratchOffset,
                        Raw.GetData()+FFd2DosSourceRaster::ScratchOffset+FFd2DosSourceRaster::ScratchLength),true);
                if(!Mapped.ok){Error=UTF8_TO_TCHAR(Mapped.message.c_str());return false;}
            }
            Ready=true;
        }
        fd2::VmInitialRegisters Registers;
        const auto Started=Cpu.Start(Entry,Registers,Args,Stack,65536);
        if(!Started.ok){Error=UTF8_TO_TCHAR(Started.message.c_str());return false;}
        Running=true;return Run(Error);
    }
    bool Run(FString& Error)
    {
        Owner.Actions.Reset();Owner.ActionCursor=0;Owner.ActionElapsed=0.;Owner.ActionStarted=false;
        if(Cpu.State().yielded)
        {
            const auto R=Cpu.ResumeHostCall(DialogDone());if(!R.ok){Error=UTF8_TO_TCHAR(R.message.c_str());return false;}
        }
        const auto R=Cpu.Run(*this,1000000);Instructions+=R.instructions;
        if(R.state==fd2::VmRunState::Fault || R.state==fd2::VmRunState::BudgetExhausted)
        {Error=FString::Printf(TEXT("Original dialogue helper0x%x: %s"),R.pc,UTF8_TO_TCHAR(R.message.c_str()));return false;}
        Running=R.state!=fd2::VmRunState::Halted;return true;
    }
    uint32 ReturnValue() const{return Cpu.Register(fd2::VmRegister::Eax);}
private:
    static constexpr uint32 Stack=0x70680000u;
    FFd2DosStory& Owner;fd2::ScriptVm Cpu;bool Ready=false;
    fd2::VmMemoryResult ReadMemory(uint32 Address,unsigned Width,uint32& Value) override
    {
        if(Address>=Stack && uint64(Address)+Width<=uint64(Stack)+65536)return fd2::VmMemoryResult::Unmapped;
        // No unit records are consumed by these raster helpers. DS globals
        // belong to Context; picture/capture/VGA bytes belong directly to Vm.
        if(Address<0x56b0 && Owner.Context.ReadGlobal(Address,Width,Value).ok)return fd2::VmMemoryResult::Handled;
        return Owner.Vm.ReadMemory(Address,Width,Value)?fd2::VmMemoryResult::Handled:fd2::VmMemoryResult::Fault;
    }
    fd2::VmMemoryResult WriteMemory(uint32 Address,unsigned Width,uint32 Value) override
    {
        if(Address>=Stack && uint64(Address)+Width<=uint64(Stack)+65536)return fd2::VmMemoryResult::Unmapped;
        if(Address<0x56b0)return Owner.Context.BindGlobal(Address,Width,Value).ok?fd2::VmMemoryResult::Handled:fd2::VmMemoryResult::Fault;
        return Owner.Vm.WriteMemory(Address,Width,Value)?fd2::VmMemoryResult::Handled:fd2::VmMemoryResult::Fault;
    }
    bool OwnsCall(uint32 Address) const override
    {return Address==0x34777 || Address==0x347b6 || Address==0x34eb6 || Address==0x10432 || Address==0x35052 ||
        Address==0x4bac9 || Address==0x4c453 || Address==0x34e64 || Address==0x35058;}
    fd2::VmCallResult Call(fd2::ScriptVm& Machine,const fd2::VmCall& Call) override
    {
        uint32 A[3]={};FString Error;auto Args=[&](int32 Count){for(int32 I=0;I<Count;++I)if(!Machine.ReadArgument(I,A[I]))return false;return true;};
        auto R=DialogDone();
        switch(Call.address)
        {
            case 0x34777:R.calleeStackCleanup=4;return R;
            case 0x347b6:
                if(!Args(1) || !Owner.FlushSourceMemory(Error) || !FFd2DosSourceRaster::Allocate(Owner.Vm,A[0],R.eax,Error))break;
                R.writesEax=true;return R;
            case 0x34eb6:
                if(!Args(1) || !FFd2DosSourceRaster::Release(Owner.Vm,A[0],Error))break;return R;
            case 0x10432:
            {
                TGuardValue<bool> FocusScope(Owner.ExternalFocusActive,true);
                if(!Args(2) || !Owner.QueueFocus({static_cast<int32>(A[0]),static_cast<int32>(A[1])},Error) ||
                   !Owner.CopyDialogueFieldToVga(Error))break;
                //13CF4 explicitly sets mode0: original focus is synchronous.
                if(!Owner.Actions.IsEmpty()){Error=TEXT("Original dialogue mode0 focus unexpectedly queued a wait");break;}return R;
            }
            case 0x35052:
                if(!Args(1) || A[0]!=10 || !Owner.PresentSourceDialogue(Error))break;
                {FFd2DosStory::FTimedAction Wait;Wait.Duration=.01;Owner.Actions.Add(Wait);}
                R.disposition=fd2::VmCallDisposition::Yielded;return R;
            case 0x4bac9:Owner.TextSkipKeyPending=Owner.EndingKeyPending=false;return R;
            case 0x4c453:
                if(!Args(3) || !FFd2DosSourceRaster::Raw(Owner.Vm,A[1],A[0],static_cast<int32>(A[2]),Error))break;return R;
            case 0x34e64:case 0x35058:
            {
                if(!Args(3))break;
                if(A[0]<0xa0000 || uint64(A[0])+A[2]>0xafa00 || (Call.address==0x34e64 && (A[1]<0xa0000 || uint64(A[1])+A[2]>0xafa00)))
                {Error=TEXT("Original1456C span leaves VGA");break;}
                std::vector<uint8> Bytes(A[2]);
                for(uint32 I=0;I<A[2];++I){uint32 Value=A[1];if(Call.address==0x34e64 && !Owner.Vm.ReadMemory(A[1]+I,1,Value))
                    {return DialogFault(TEXT("Original1456C source pixel is unknown"));}Bytes[I]=Value;}
                const auto Written=Owner.Vm.WriteMemoryKnown(A[0],Bytes);if(!Written.ok){Error=UTF8_TO_TCHAR(Written.message.c_str());break;}
                if(Call.address==0x34e64){R.writesEax=true;R.eax=A[0];}return R;
            }
            default:Error=FString::Printf(TEXT("Original dialogue leaf0x%x is unbound"),Call.address);break;
        }
        return DialogFault(Error.IsEmpty()?TEXT("Original dialogue leaf arguments are invalid"):Error);
    }
};

bool FFd2DosStory::SourceDialogueEnabled() const
{return fd2::SourceHeapVm::Present(Vm) && !EndingRasterActive && !ExternalUiTextActive;}
bool FFd2DosStory::SourceDialogueRunning() const
{return DialogueRunner && DialogueRunner->Running;}

bool FFd2DosStory::StartSourceDialogueProgram(uint32 Entry,const std::vector<uint32>& Args,FString& Error)
{
    if(!DialogueRunner)DialogueRunner=MakeShared<FFd2DosDialogueRunner>(*this);
    return DialogueRunner->Start(Entry,Args,Error);
}
bool FFd2DosStory::ResumeSourceDialogueProgram(FString& Error)
{return DialogueRunner && DialogueRunner->Run(Error);}

bool FFd2DosStory::CopyDialogueFieldToVga(FString& Error)
{
    if(!SourceFieldRead){Error=TEXT("Original dialogue needs the completed10432 field copy");return false;}
    FFd2IndexedCanvas Frame;SourceFieldRead(Frame);
    if(Frame.SourceSurfaceActive() || Frame.Pixels().Num()!=64000 || Frame.SourceKnownMask().Num()!=64000)
    {Error=TEXT("Original10432 output has no VGA byte provenance");return false;}
    //10432's F5F8 writes312x192 at4,4. The old VGA border remains intact;
    //the host Clear/Clip border is not a source write, including box rows196/197.
    for(int32 Y=4;Y<196;++Y){const int32 At=Y*320+4;
        const auto Written=Vm.WriteMemoryKnown(0xa0000+At,
            std::span<const uint8>(Frame.Pixels().GetData()+At,312),
            std::span<const uint8>(Frame.SourceKnownMask().GetData()+At,312));
        if(!Written.ok){Error=UTF8_TO_TCHAR(Written.message.c_str());return false;}}
    return true;
}

void FFd2DosStory::DrawSourceDialogueVga(FFd2IndexedCanvas& Canvas)
{
    if(Canvas.SourceSurfaceActive() || Canvas.Pixels().Num()!=64000){Fail(TEXT("Original dialogue replay requires the VGA display domain"));return;}
    for(const auto& Region:Vm.State().memory)if(Region.address==0xa0000 && Region.bytes.size()==64000 && Region.initialized.size()==64000)
    {for(int32 I=0;I<64000;++I)Canvas.SourcePixel(I%320,I/320,Region.bytes[I],Region.initialized[I]!=0);return;}
    Fail(TEXT("Original dialogue VGA allocation is absent"));
}

bool FFd2DosStory::PresentSourceDialogue(FString& Error)
{
    if(!SourceFieldRead || !SourceFieldCopy){Error=TEXT("Original dialogue VGA observers are unbound");return false;}
    FFd2IndexedCanvas Frame;SourceFieldRead(Frame);DrawSourceDialogueVga(Frame);
    if(View.Faulted){Error=View.Error;return false;}
    SourceFieldCopy(Frame,0x13cf4);++View.Revision;return true;
}

bool FFd2DosStory::BeginSourceDialogue(FString& Error)
{
    if(!SourceDialogueEnabled() || SourceDialogueRunning()){Error=TEXT("Original dialogue has no idle shared owner");return false;}
    const FFd2DosStoryActor* Match=nullptr;int32 Party=-1;
    if(View.SpeakerUsesRuntimeSlot)Match=Actor(View.SpeakerIdentity);
    else{
        for(const auto& A:View.Actors)if(A.SourceIdentityByte8==View.SpeakerIdentity){Match=&A;if(!A.Dead)break;}
        if(!Match)for(int32 I=0;I<static_cast<int32>(Core->State().party.size());++I)
            if(Core->State().party[I].sourceIdentityByte8==View.SpeakerIdentity)Party=I;
    }
    const bool UnspawnedSpeaker=!View.SpeakerUsesRuntimeSlot && View.SpeakerPortrait>=0;
    uint32 Base=0,Pointer=0,X=0,Y=0;
    if(Match){if(!ReadGlobal(0x3a45,Base))return false;Pointer=Base+Match->RuntimeSlot*80;}
    else if(Party>=0){if(!ReadGlobal(0x3bf7,Base))return false;Pointer=Base+Party*80;}
    else if(!UnspawnedSpeaker){Error=TEXT("Original103A8 did not resolve the dialogue record");return false;}
    if((Match || Party>=0) && (!ReadSourceMemory(Pointer,1,X,Error) || !ReadSourceMemory(Pointer+1,1,Y,Error)))return false;
    if(!View.SpeakerUsesRuntimeSlot)SetGlobal(0x3c1b,Pointer);
    DialogueSide=(View.SpeakerUsesRuntimeSlot?(Match!=nullptr):(Match && !Match->Dead))?(View.DialogTop?2:112):0;
    uint32 Previous=0,Portrait=0;
    if(!ReadGlobal(0x3a85,Previous)){Error=TEXT("Original DATO previous portrait handle is unbound");return false;}
    if(!CopyDialogueFieldToVga(Error) || !LoadHeapArchive('D',View.SpeakerPortrait,Previous,Portrait,Error))return false;
    SetGlobal(0x3a85,Portrait);DialogueOwnsVga=true;DialogueFramePending=false;DirectVgaActive=false;
    if(!DialogueRunner)DialogueRunner=MakeShared<FFd2DosDialogueRunner>(*this);
    DialogueRunner->Closing=false;
    return StartSourceDialogueProgram(0x13cf4,{X,Y,static_cast<uint32>(DialogueSide)},Error);
}

bool FFd2DosStory::CloseSourceDialogue(FString& Error)
{
    if(!DialogueRunner || !DialogueBoxTable || SourceDialogueRunning())
    {Error=TEXT("Original1428B has no completed13CF4 buffer table");return false;}
    DialogueRunner->Closing=true;
    return StartSourceDialogueProgram(0x1428b,{DialogueBoxTable,static_cast<uint32>(DialogueSide)},Error);
}

bool FFd2DosStory::ContinueSourceDialogue(FString& Error)
{
    if(!ResumeSourceDialogueProgram(Error))return false;
    if(DialogueRunner->Running)return true;
    if(!DialogueRunner->Closing)
    {
        DialogueBoxTable=DialogueRunner->ReturnValue();
        if(DialogueBoxTable!=0x3a18){Error=TEXT("Original13CF4 did not return its source buffer table");return false;}
        if(!PaintSourceDialoguePortrait(0,true,Error))return false;
        return NextTextPage(Error);
    }
    DialogueBoxTable=0;TextResetOnResume=false;TextOwnsBox=false;View.DialogVisible=false;
    View.CurrentTextTokens.Reset();View.SpeakerPortrait=-1;SetGlobal(0x3c67,0);
    DialogueOwnsVga=false;DialogueFramePending=true;
    if(!PresentSourceDialogue(Error))return false;
    if(!TextEnded)return NextTextPage(Error);
    TextActive=false;return CompleteTextConsumer();
}

bool FFd2DosStory::PaintSourceDialoguePortrait(int32 Pose,bool Initial,FString& Error)
{
    uint32 Handle=0,Position=0,Offset=0;
    if(Pose<0 || Pose>3 || !ReadGlobal(0x3a85,Handle) || !ReadGlobal(0x3c67,Position) ||
       !Vm.ReadMemory(Handle+Pose*4,Initial?1:4,Offset) ||
       !FFd2DosSourceRaster::Pcx(Vm,Handle+Offset,0xa0000+Position,320,Position==0x9017,Error))
    {if(Error.IsEmpty())Error=TEXT("Original dialogue DATO pose is unbound");return false;}
    return PresentSourceDialogue(Error);
}

bool FFd2DosStory::PaintSourceDialogueGlyph(int32 Token,uint32 Destination,FString& Error)
{
    uint32 Font=0;if(!ReadGlobal(0x3a75,Font) || !FFd2DosSourceRaster::Glyph(Vm,Font,Token,Destination,320,
        View.TextForeground,View.TextShadow,View.TextBackground,Error))return false;
    return PresentSourceDialogue(Error);
}

bool FFd2DosStory::PaintSourceDialogueArrow(bool Clear,FString& Error)
{
    if(!View.WaitArrow)return true;
    uint32 Handle=0,Offset=0;const int32 Image=Clear?13:18+View.WaitArrowFrame;
    if(!ReadGlobal(0x3a81,Handle) || !Vm.ReadMemory(Handle+6+Image*4,4,Offset))
    {Error=TEXT("Original1439F arrow image is unbound");return false;}
    const FIntPoint Position=View.WaitArrowPosition+(Clear?FIntPoint(0,-5):FIntPoint::ZeroValue);
    if(!FFd2DosSourceRaster::Raw(Vm,Handle+Offset,0xa0000+Position.Y*320+Position.X,320,Error))return false;
    return PresentSourceDialogue(Error);
}

bool FFd2DosStory::ScrollSourceDialogue(FString& Error)
{
    if(!StartSourceDialogueProgram(0x1456c,{},Error))return false;
    if(DialogueRunner->Running){Error=TEXT("Original1456C unexpectedly yielded");return false;}
    return PresentSourceDialogue(Error);
}
