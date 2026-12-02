#include "Fd2DosStory.h"
#include "Misc/ScopeExit.h"
#include "Fd2DosDatabase.h"
#include "Fd2DosAssets.h"
#include "Fd2DosMenus.h"
#include "Fd2DosEasyItems.h"
#include "InputCoreTypes.h"
#include "Fd2DosSourceRaster.h"
#include "Fd2SourceHeap.h"
#include "Fd2SourceHeapVm.h"
#include "Fd2DosSourceStartup.h"
#include "Misc/SecureHash.h"
#include "Misc/Base64.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include <map>
#include <span>

namespace
{
using FObject = TSharedPtr<FJsonObject>;
using FArray = TArray<TSharedPtr<FJsonValue>>;
constexpr double BiosTick = 65536. / 1193182.;
constexpr uint32 TextHandleBase = 0x50000000u;
// Host allocation regions carry an eight-byte archive identity header; source
// handles address the exact original payload. These are not DOS heap addresses.
constexpr uint32 ResourceBase=0x52000000u, ResourceEnd=0x70000000u;
constexpr uint32 ResourceStride=0x100000u, ResourceCount=103;
// E761 reserves0x780 bytes for40 *12 *4 frame offsets. The fixed source
// roster/party bounds need at most32 appearances; do not let malformed state
// alias this table to adjacent source globals.
constexpr uint32 SourceIconCacheCapacity=0x780/(12*4), SourceIconAppearances=140;
int32 ResolveSourceIconSlot(const fd2::SourceRuntimeContext& Source,uint32 Slot)
{
    uint32 Count=0,Resource=0;
    if(!Source.ReadGlobal(0x3bdf,4,Count).ok || Count>SourceIconCacheCapacity || Slot>=Count ||
       !Source.ReadGlobal(0x3b17+Slot*4,4,Resource).ok || Resource>=SourceIconAppearances)return -1;
    return static_cast<int32>(Resource);
}
bool RegisterSourceIcon(fd2::SourceRuntimeContext& Source,int32 Resource,int32& Slot,FString& Error)
{
    uint32 Count=0;
    if(Resource<0 || Resource>=static_cast<int32>(SourceIconAppearances) ||
       !Source.ReadGlobal(0x3bdf,4,Count).ok || Count>SourceIconCacheCapacity)
    {Error=TEXT("Source E761 cache count or original FDICON appearance is invalid");return false;}
    for(uint32 Index=0;Index<Count;++Index)
    {
        const int32 Existing=ResolveSourceIconSlot(Source,Index);
        if(Existing<0){Error=TEXT("Source E761 cache has an unbound appearance");return false;}
        if(Existing==Resource){Slot=Index;return true;}
    }
    if(Count==SourceIconCacheCapacity)
    {Error=TEXT("Source E761 frame-offset table capacity exceeded");return false;}
    Source.BindGlobal(0x3b17+Count*4,4,Resource);Source.BindGlobal(0x3bdf,4,Count+1);
    Slot=static_cast<int32>(Count);return true;
}

const FArray EmptyArray;
const FArray& Array(const FObject& O, const TCHAR* Key)
{
    const FArray* A = nullptr;
    return O && O->TryGetArrayField(Key, A) ? *A : EmptyArray;
}
FObject Object(const FObject& O, const TCHAR* Key)
{
    const FObject* V = nullptr;
    return O && O->TryGetObjectField(Key, V) ? *V : nullptr;
}
int32 Number(const FObject& O, const TCHAR* Key, int32 Default = -1)
{
    double V = Default;
    return O && O->TryGetNumberField(Key, V) ? static_cast<int32>(V) : Default;
}
uint32 Hex(const FString& S) { return FCString::Strtoui64(*S, nullptr, 0); }
FString String(const FObject& O, const TCHAR* Key)
{
    FString S;
    if (O) O->TryGetStringField(Key, S);
    return S;
}
FIntPoint Direction(int32 Value)
{
    switch (Value) { case 0: return {0,1}; case 1: return {-1,0}; case 2: return {0,-1}; case 3: return {1,0}; default: return {}; }
}
fd2::VmCallResult Done()
{
    fd2::VmCallResult R; R.disposition = fd2::VmCallDisposition::Completed; return R;
}
fd2::VmCallResult Yield()
{
    fd2::VmCallResult R; R.disposition = fd2::VmCallDisposition::Yielded; return R;
}
fd2::VmCallResult Fault(const FString& Error)
{
    fd2::VmCallResult R; R.disposition = fd2::VmCallDisposition::Fault; R.message = TCHAR_TO_UTF8(*Error); return R;
}
void NonzeroBlit(FFd2IndexedCanvas& Canvas,const FFd2IndexedImage& Image,int32 X,int32 Y)
{
    // Original 4C2F3 tests the decoded palette index itself before writing.
    for(int32 Row=0;Row<Image.Height;++Row) for(int32 Column=0;Column<Image.Width;++Column)
    {
        const int32 At=Row*Image.Width+Column;
        if(Image.Indices[At] && (Image.Coverage.IsEmpty() || Image.Coverage[At]))
            Canvas.Pixel(X+Column,Y+Row,Image.Indices[At]);
    }
}
bool RemapRow(FFd2IndexedCanvas& Canvas,const FFd2IndexedImage& Lut,int32 Left,int32 Right,int32 Y)
{
    if(Y<0 || Y>=192)return true;
    for(int32 X=FMath::Max(0,Left);X<FMath::Min(312,Right);++X)
    {
        uint8 Old=0;bool Known=false;
        if(!Canvas.ReadPixel(X+4,Y+4,Old,Known)||!Known)return false;
        Canvas.Pixel(X+4,Y+4,Lut.Indices[Old]);
    }
    return true;
}
bool RemapSourceEllipse(FFd2IndexedCanvas& Canvas,const FFd2IndexedImage& Lut,FIntPoint Center,int32 Radius,int32 Aspect,int32 Start,int32 End)
{
    // Original1F0F5 excludes the two radius endpoints and truncates toward zero.
    for(int32 Y=FMath::Max(0,Start);Y<FMath::Min(192,End);++Y)
    {
        const int32 Dy=Center.Y-Y;
        if(FMath::Abs(Dy)>=Radius)continue;
        const int32 Half=static_cast<int32>(FMath::Sqrt(static_cast<double>(Radius*Radius-Dy*Dy))*Aspect/10.);
        if(!RemapRow(Canvas,Lut,Center.X-Half,Center.X+Half,Y))return false;
    }
    return true;
}
bool RemapEllipse(FFd2IndexedCanvas& Canvas,const FFd2IndexedImage& Lut,FIntPoint Center,int32 Start,int32 End)
{ return RemapSourceEllipse(Canvas,Lut,Center,11,16,Start,End); }
bool RestoreSourceFrame(FFd2IndexedCanvas& Canvas,const TSharedPtr<FFd2IndexedCanvas>& Frame)
{
    if(!Frame || Frame->SourceSurfaceActive()!=Canvas.SourceSurfaceActive() || Frame->Pixels().Num()!=Canvas.Pixels().Num())return false;
    // Capture includes the source origin and complete bytes+known plane.
    // The original raw copy does not replace the current DAC.
    const auto Palette=Canvas.PaletteColors();Canvas=*Frame;Canvas.SetPalette(Palette);return true;
}
}

FFd2DosStory::FFd2DosStory() = default;
FFd2DosStory::~FFd2DosStory() = default;

bool FFd2DosStory::Initialize(const FObject& Json, fd2::Game& Game, FString& Error)
{
    Error.Reset();
    EndingDomainMounted=EndingRasterActive=EndingKeyPending=false;
    Reset();
    Database = Json; Core = &Game;
    const FObject Programs = Object(Object(Json, TEXT("events")), TEXT("programs"));
    if (!Programs) { Error = TEXT("DOS CFG programs are missing"); return false; }
    std::vector<fd2::ScriptProgram> Compiled;
    for (const TCHAR* Family : {TEXT("A_outro"), TEXT("B_intro"), TEXT("D_events")})
    {
        for (const auto& Value : Array(Programs, Family))
        {
            if (!Value || Value->Type != EJson::Object) { Error = TEXT("Invalid source program object"); return false; }
            const auto Row = Value->AsObject();
            fd2::ScriptProgram Program;
            Program.id = TCHAR_TO_UTF8(*FString::Printf(TEXT("%s/%d"), Family, Number(Row, TEXT("index"))));
            Program.entry = Hex(String(Row, TEXT("entry")));
            for (const auto& BlockValue : Array(Object(Row, TEXT("cfg")), TEXT("blocks")))
            {
                const auto Block = BlockValue->AsObject();
                for (const auto& InstructionValue : Array(Block, TEXT("instructions")))
                {
                    const auto Source = InstructionValue->AsObject();
                    fd2::ScriptInstruction I;
                    I.pc = Hex(String(Source, TEXT("pc")));
                    I.size = Number(Source, TEXT("size"), 0);
                    I.mnemonic = TCHAR_TO_UTF8(*String(Source, TEXT("mnemonic")));
                    I.operands = TCHAR_TO_UTF8(*String(Source, TEXT("op_str")));
                    if (!I.pc || !I.size || I.mnemonic.empty()) { Error = TEXT("Malformed source CFG instruction"); return false; }
                    Program.instructions.push_back(std::move(I));
                }
            }
            if (!Program.entry || Program.instructions.empty()) { Error = TEXT("Empty source CFG"); return false; }
            Compiled.push_back(std::move(Program));
        }
    }
    const auto Events=Object(Json,TEXT("events"));
    TSet<uint32> FxProgramEntries;
    for(const auto& Value:Array(Object(Json,TEXT("spell_fx")),TEXT("handler_table")))
        FxProgramEntries.Add(Hex(String(Value->AsObject(),TEXT("pc"))));
    FxProgramEntries.Add(0x296cb); // dependent spell-FX helper, owned by the FX VM
    for(const auto& Value:Array(Events,TEXT("helper_programs")))
    {
        const auto Row=Value->AsObject(); fd2::ScriptProgram Program;
        Program.entry=Hex(String(Row,TEXT("entry")));
        if(FxProgramEntries.Contains(Program.entry))continue;
        Program.id=TCHAR_TO_UTF8(*FString::Printf(TEXT("source_helper/%x"),Program.entry));
        for(const auto& B:Array(Object(Row,TEXT("cfg")),TEXT("blocks")))
            for(const auto& V:Array(B->AsObject(),TEXT("instructions")))
            {
                const auto I=V->AsObject(); fd2::ScriptInstruction Instruction;
                Instruction.pc=Hex(String(I,TEXT("pc"))); Instruction.size=Number(I,TEXT("size"),0);
                Instruction.mnemonic=TCHAR_TO_UTF8(*String(I,TEXT("mnemonic")));
                Instruction.operands=TCHAR_TO_UTF8(*String(I,TEXT("op_str")));
                Program.instructions.push_back(std::move(Instruction));
            }
        if(!Program.entry||Program.instructions.empty()) { Error=TEXT("Empty supplemental source helper CFG"); return false; }
        Compiled.push_back(std::move(Program));
    }
    // The selected event/helper instructions address object 2. Identical raw
    // offsets in LE object 3 must never alias these DS globals/static arrays.
    if(const auto Relocations=Object(Events,TEXT("instruction_relocations")))
        for(const auto& Pair:Relocations->Values) for(const auto& Ref:Pair.Value->AsArray())
            if(Number(Ref->AsObject(),TEXT("target_object"))!=2)
            { Error=TEXT("An event instruction requires an unbound LE data object relocation"); return false; }
    const auto Gates = Object(Object(Json,TEXT("events")),TEXT("c_gate_programs"));
    if (!Gates) { Error = TEXT("Source C gate CFG is missing"); return false; }
    for (const TCHAR* Family : {TEXT("programs"),TEXT("helpers")})
        for (const auto& Value : Array(Gates,Family))
        {
            const auto Row = Value->AsObject(); fd2::ScriptProgram Program;
            Program.id = TCHAR_TO_UTF8(*String(Row,TEXT("id")));
            Program.entry = Hex(String(Row,TEXT("entry")));
            for (const auto& B : Array(Object(Row,TEXT("raw_cfg")),TEXT("blocks")))
                for (const auto& I : Array(B->AsObject(),TEXT("instructions")))
                {
                    const auto Source = I->AsObject(); fd2::ScriptInstruction Instruction;
                    Instruction.pc = Hex(String(Source,TEXT("address")));
                    Instruction.size = String(Source,TEXT("bytes")).Len()/2;
                    Instruction.mnemonic = TCHAR_TO_UTF8(*String(Source,TEXT("mnemonic")));
                    Instruction.operands = TCHAR_TO_UTF8(*String(Source,TEXT("op_str")));
                    if (!Instruction.pc || !Instruction.size || Instruction.mnemonic.empty())
                    { Error = TEXT("Malformed source gate CFG"); return false; }
                    Program.instructions.push_back(std::move(Instruction));
                }
            if (!Program.entry || Program.instructions.empty()) { Error = TEXT("Empty source gate CFG"); return false; }
            Compiled.push_back(std::move(Program));
        }
    VmPrograms=Compiled;
    auto Result = Vm.LoadPrograms(std::move(Compiled), Game.Data().sourceVariant);
    if (!Result.ok) { Error = UTF8_TO_TCHAR(Result.message.c_str()); return false; }
    TSet<uint32> StoryInstructionPcs;
    for(const auto& Program:VmPrograms)for(const auto& Instruction:Program.instructions)StoryInstructionPcs.Add(Instruction.pc);
    std::map<uint32,uint8> StaticBytes;
    for(const auto& Value:Array(Events,TEXT("static_copy_spans")))
    {
        const auto Span=Value->AsObject();
        if(!StoryInstructionPcs.Contains(Hex(String(Span,TEXT("instruction_pc")))))continue;
        const FString Bytes=String(Span,TEXT("raw_hex"));
        if(String(Span,TEXT("target_storage"))!=TEXT("initialized"))
        {Error=TEXT("Source static-copy span is not backed by initialized LE data");return false;}
        const int32 Count=Number(Span,TEXT("byte_length")); const int32 Address=Number(Span,TEXT("target_object_offset"));
        if(Number(Span,TEXT("target_object"))!=2 || Count<=0 || Address<0 || Bytes.Len()!=Count*2)
        { Error=TEXT("Invalid source static-copy span identity or byte length"); return false; }
        for(int32 I=0;I<Count;++I)
        {
            const FString Pair=Bytes.Mid(I*2,2); TCHAR* End=nullptr;
            const uint32 Byte=FCString::Strtoui64(*Pair,&End,16);
            if(!End||*End||Byte>255) { Error=TEXT("Malformed source static-copy byte"); return false; }
            const auto Existing=StaticBytes.find(Address+I);
            if(Existing!=StaticBytes.end()&&Existing->second!=Byte) { Error=TEXT("Conflicting source static-copy spans"); return false; }
            StaticBytes[Address+I]=static_cast<uint8>(Byte);
        }
    }
    for(auto It=StaticBytes.begin();It!=StaticBytes.end();)
    {
        const uint32 Address=It->first; std::vector<uint8> Bytes;
        do { Bytes.push_back(It->second); ++It; } while(It!=StaticBytes.end()&&It->first==Address+Bytes.size());
        Result=Vm.MapMemory(Address,std::move(Bytes),false);
        if(!Result.ok) { Error=UTF8_TO_TCHAR(Result.message.c_str()); return false; }
    }
    VmStaticData=Vm.State().memory;
    if (!FFd2DosDatabase::BuildSourceRuntimeData(Json,Game.Data(),RuntimeData,Error)) return false;
    Result = Context.Configure(Game,RuntimeData);
    if (!Result.ok) Error = UTF8_TO_TCHAR(Result.message.c_str());
    else
    {
        BindSourceAudioState(false);
        if(!InitializeSourceHeap(Error))return false;
        bool BackgroundHydrated=false;
        if(!BindSourceBackgroundClock(Context,BackgroundHydrated,Error))return false;
    }
    return Result.ok;
}

void FFd2DosStory::BindSourceAudioState(bool RestoreEffects)
{
    // Initialized Object2 has3EF1=0,1E62=1 and3B13=0.23383 replaces only
    //the driver byte after actual device startup; saved1E62 is user state.
    uint32 Enabled=0;
    if(RestoreEffects && Context.ReadGlobal(0x1e62,1,Enabled).ok)
        AudioHostEffectsEnabled=Enabled!=0;
    else Context.BindGlobal(0x1e62,1,AudioHostEffectsEnabled?1:0);
    Context.BindGlobal(0x3ef1,1,AudioHostDeviceReady?1:0);
    uint32 Handle=0;if(!Context.ReadGlobal(0x3b13,4,Handle).ok)Context.BindGlobal(0x3b13,4,0);
}

void FFd2DosStory::SetSourceAudioHost(bool DeviceReady,bool EffectsEnabled)
{
    AudioHostDeviceReady=DeviceReady;AudioHostEffectsEnabled=EffectsEnabled;
    BindSourceAudioState(false);
}

bool FFd2DosStory::SourceEffectsEnabled() const
{
    uint32 Enabled=0;
    return Context.ReadGlobal(0x1e62,1,Enabled).ok?Enabled!=0:AudioHostEffectsEnabled;
}

void FFd2DosStory::Reset()
{
    if (Core)
    { Core->SetSourceOutcomeManaged(false); Core->SetSourcePartyManaged(false); Core->SetSourcePhaseManaged(false); Core->SetSourceFieldView(nullptr); }
    if(EndingDomainMounted)
    {
        const fd2::ScriptVm Previous=Vm;
        // Closing the ending returns to the ordinary code domain; a field save
        // never silently inherits optional ending/credits helper instructions.
        Vm.LoadPrograms(VmPrograms,Core?Core->Data().sourceVariant:std::string{});
        for(const auto& Region:VmStaticData)Vm.MapMemory(Region.address,Region.bytes,Region.writable);
        if(fd2::SourceHeapVm::Present(Previous)){
            const auto Copied=fd2::SourceHeapVm::CopyMemory(Previous,Vm);
            if(!Copied.ok){Fail(UTF8_TO_TCHAR(Copied.message.c_str()));return;}
            FString MusicError;if(!PreserveSourceMusicBuffer(Previous,MusicError)){Fail(MusicError);return;}
            for(const auto& Region:Previous.State().memory)
                if(Region.address==0xa0000u || Region.address==0x50600000u || Region.address==FFd2DosSourceRaster::Object3Base+FFd2DosSourceRaster::ScratchOffset){
                    const auto Kept=Vm.MapMemoryKnown(Region.address,Region.bytes,Region.initialized,true);
                    if(!Kept.ok){Fail(UTF8_TO_TCHAR(Kept.message.c_str()));return;}}
        }
    }
    EndingDomainMounted=EndingRasterActive=EndingKeyPending=false;
    SourceStoryWalker.Reset();StoryWalkPalette.Reset();StoryWalkTerrainCamera=FIntPoint::ZeroValue;
    SourceDrama.Reset();DramaFieldBase=0;
    CommandRing={};CommandRingPixels.Reset();CommandRingKnown.Reset();CommandRingPalette.Reset();CommandRingPc=0;CommandRingWrites=0;
    PhaseRaster={};PhaseRasterActive=PhaseResourcesHydrated=PhaseRasterFramePending=false;
    PhaseReturnSeconds=-1.;PhaseReturnUnusedSeconds=0.;PhaseContinuationTracking=PhaseContinuationReady=false;
    PhaseLastEvent.Reset();PhaseLastEventValue=0;PhaseLastEventSeconds=PhaseStartedSeconds=0.;
    Vm.UnmapMemory(FFd2DosSourceRaster::FieldBackingBase);SourceFieldCopies=0;
    View = {}; ProgramUpgradedOnRestore=LegacyPresentationInitialized=ShapeImagesHydratedOnRestore=false; SceneBytes.Reset(); ActivatedRecords.Reset(); CampaignBound = false; PhaseEventQueue = false;
    PhysicalCleanupActive=PhysicalRewardsRunning=false;CurrentCleanupCaller=EActionCleanupCaller::Physical;
    ExternalFocusActive=false;SourceChoice=ESourceChoice::None;ChoiceMenus.Reset();ChoiceMenuReady=ChoiceButtonsVisible=false;UiClockHydratedOnRestore=false;
    ExternalMovementActive=ExternalMovementPlaying=WalkClockHydratedOnRestore=false;SourceMoveFocusRemaining=0;SourceWalker.Reset();
    SourceMoveAwaitingPlayerMenu=false;SourceMoveMenuReadySeconds=0.;
    SourceMoveFrameSeconds=SourceMoveCompletedSeconds=0.;
    Actions.Reset(); ActionCursor = 0; ActionElapsed = 0.; ActionStarted = false;
    Text.Reset(); TextCursor = 0; TextEnded = false;
    TextLine = TextColumn = TextScrollRows = 0; ChapterId = -1; LastFadeTick = 0;
    ExternalUiTextActive=ExternalUiTextFinished=ExternalUiFrameValid=false;ExternalUiPixels.Reset();ExternalUiPalette.Reset();
    // Host observers outlive source/presentation resets; only their setters replace them.
    ExternalUiConfirmationActive=ExternalUiConfirmationFinished=false;ExternalConfirmationReturn=0;
    ExternalConfirmationEntryCopies=ExternalConfirmationExitCopies=0;ExternalConfirmationReturnSeconds=0.;
    ExternalConfirmationSavedPixels.Reset();
    ExternalUiTextReturnSeconds=0.;ExternalUiFrameWrites=ExternalUiEntranceCopies=0;
    DialogueRunner.Reset();DialogueOwnsVga=DialogueFramePending=false;DialogueBoxTable=0;DialogueSide=0;
    SourceGroupEntry={};SourceGroupEntryHeld=false;SourceGroupEntryCopies=0;
    TextActive=TextOwnsBox=TextTimed=TextResetOnResume=ExternalTextWait=TextSkipKeyPending=false; TextDelayRemaining=0.; TextWritePointer=0;
    LastMotionPhase = FastPhase = SlowPhase = 0; LastSlowTick = 0; SourceClockSeconds = 0.;
    LastArrowTick = 0; ArrowClockObservations = 0;
    WaitBlinkCountdown=WaitRandomDraws=0; WaitPortraitClosed=false;
    ActionStartedAtSourceSeconds=SourceExecutionSeconds=0.;LastPaletteWriteStep=-1;
    Teleport = {}; Death = {}; UnitFlash={}; Movie={}; Beam={}; Shake={}; ScreenBlits.Reset();
    RestWindow={};RestMenuStage=ERestMenuStage::None;RestMenuHeld=RestMenuInternalEntry=RestMenuAccepted=ExternalUiSourceVga=false;
    PlayerPhaseOuterActive=PlayerPhaseFinalFocus=false;PlayerPhaseReturn=-1.;RestMenuClock=RestMenuStarted=RestMenuTextReturn=RestMenuHoldUntil=0.;
    RestMenuPc=0;RestMenuWrites=0;RestMenuPixels.Reset();RestMenuKnown.Reset();RestMenuPalette.Reset();
    RestRaster={};RestRasterActive=RestRasterFramePending=RestIconsHydrated=false;RestIconArchive.Reset();
    RestStartedSeconds=RestLastEventSeconds=0.;RestLastEvent.Reset();RestLastEventValue=0;
    IconCacheHydratedOnRestore=false;
    DirectVgaActive=PaletteHydratedOnRestore=IconClockHydratedOnRestore=false;DirectVgaPalette.Reset();SourcePaletteBase.Reset();SourcePalettePointer=0;DirectVgaPaletteRevision=0;
    // Original VGA is a hardware memory domain. A native shared-game
    // controller reset must retain the actual Title35058/field bytes.
    const bool SharedVga=fd2::SourceHeapVm::Present(Vm);
    TArray<uint32> Released;
    for(const auto& Region:Vm.State().memory)
        if((Region.address>=ResourceBase && Region.address<ResourceEnd) || (Region.address==0xa0000 && !SharedVga))Released.Add(Region.address);
    for(const uint32 Base:Released)Vm.UnmapMemory(Base);
}

bool FFd2DosStory::BeginIntro(int32 Chapter, FString& Error, double SourceStartSeconds)
{
    Error.Reset();
    if(!FMath::IsFinite(SourceStartSeconds) || SourceStartSeconds< -1.)
    {Error=TEXT("Invalid source intro caller time");return false;}
    if (!Database || !Core) { Error = TEXT("Story has not been initialized"); return false; }
    if (CommandRing.Active() || View.Active || ExternalUiTextActive || ExternalUiConfirmationActive) { Error = TEXT("A DOS source program or native text caller is already active"); return false; }
    if (Chapter < 1 || Chapter > 30) { Error = TEXT("Invalid source chapter"); return false; }
    if (Chapter == 1)
    {
        const bool HasHeap=fd2::SourceHeapVm::Present(Vm);
        // A completed host handoff has already flushed before Game.NewGame.
        // Its Reset clearsCampaignBound; the old Context must not project
        // the replacement Game a second time into the preserved physical heap.
        if(HasHeap && CampaignBound && !FlushSourceMemory(Error))return false;
        const auto PreservedGlobals=Context.State().globals;
        Reset(); const auto Result = Context.ResetNewGame();
        if (!Result.ok) { Error = UTF8_TO_TCHAR(Result.message.c_str()); return false; }
        if(HasHeap){
            for(const auto& [Address,Byte]:PreservedGlobals)
                Context.BindGlobal(Address,1,Byte);
            if(!BindCurrentSourcePartyAllocation(Error))return false;
        }
        BindSourceAudioState(false);
        // Startup 233B8 loads FDOTHER31; FDTXT chunk0 is the system string table.
        // The two mouth counters are initialized DWORD0 in LE object2, file78A24/28.
        if(!HasHeap){SetGlobal(0x3a7d,TextHandleBase);SetGlobal(0x3eec,0x5100001fu);
            SetGlobal(0x3a10,0);SetGlobal(0x3a14,0);SetGlobal(0x3c67,0);Context.BindGlobal(0x1a10,1,1);}
        if(!BindSourceFieldBacking(Context,Vm,Error))return false;
        bool PaletteBound=false;
        if(!BindSourceWalkClock(Context,PaletteBound,Error) || !BindSourceUiClock(Context,PaletteBound,Error) || !BindSourceIconClock(Context,PaletteBound,Error) ||
           !BindSourcePalette(Context,Vm,PaletteBound,Error) || !CaptureSourcePalette(Error))return false;
        CampaignBound = true; Core->SetSourceOutcomeManaged(true); Core->SetSourcePartyManaged(true); Core->SetSourcePhaseManaged(true); Core->SetSourceFieldView(&Context);
    }
    else if (!RequireIdleCampaign(Error)) return false;
    //23653 continues at1CFCA's actual return, before the first synchronous
    //source call inPump. The default keeps all existing callers unchanged.
    if(SourceStartSeconds>=0.)SourceClockSeconds=SourceExecutionSeconds=SourceStartSeconds;
    if (!StartDispatch({fd2::SourceDispatchKind::Intro,fd2::ChapterId(Chapter),-1,fd2::RuntimeSlot(0)},Error)) return false;
    Pump();
    if (View.Faulted) Error = View.Error;
    return !View.Faulted;
}

bool FFd2DosStory::RequireIdleCampaign(FString& Error) const
{
    Error.Reset();
    if (!Core || !CampaignBound) Error=TEXT("This state has no original campaign context; start the source intro or restore a complete checkpoint");
    else if (SourceStoryWalker.Active() || SourceDrama.Active() || CommandRing.Active() || View.Active || ExternalUiTextActive || ExternalUiConfirmationActive || Core->HasPendingAction() || Context.NativeContinuationPending()) Error=TEXT("Finish the current source program and action presentation before dispatching");
    else if (View.Faulted) Error=View.Error;
    return Error.IsEmpty();
}

bool FFd2DosStory::StartDispatch(const fd2::SourceDispatchRequest& Request, FString& Error)
{
    if(SourceStoryWalker.Active() || SourceDrama.Active() || CommandRing.Active() || ExternalUiTextActive || ExternalUiConfirmationActive){Error=TEXT("Complete the native UI caller before starting source dispatch");return false;}
    ExternalUiFrameValid=false;PhaseRasterFramePending=false;RestRasterFramePending=false;RestMenuHeld=false;
    if(Request.kind==fd2::SourceDispatchKind::Outro && (Request.chapter.value==27 || Request.chapter.value==30) &&
       !MountEndingDomain(Error))return false;
    if(!fd2::SourceHeapVm::Present(Vm))
    {
        const bool HasVga=std::any_of(Vm.State().memory.begin(),Vm.State().memory.end(),[](const auto& R){return R.address==0xa0000u;});
        if(!HasVga)
        {
            const auto MappedVga=Vm.MapMemory(0xa0000u,std::vector<uint8>(64000,0),true);
            if(!MappedVga.ok){Error=UTF8_TO_TCHAR(MappedVga.message.c_str());return false;}
        }
    }
    fd2::SourceDispatch Dispatch; auto Result=Context.BeginDispatch(Request,Dispatch);
    if (!Result.ok) { Error=UTF8_TO_TCHAR(Result.message.c_str()); return false; }
    ChapterId=Request.chapter.value; View.Active=true; View.Completed=false; View.Faulted=false; View.Error.Reset();
    View.AwaitingConfirmation=false; View.CurrentTextTokens.Reset(); View.SpeakerPortrait=-1;
    View.DialogVisible=View.TextPrinting=false; TextActive=ExternalTextWait=false;
    if (Request.kind==fd2::SourceDispatchKind::Outro)
    {
        Context.BindGlobal(0x1aac,1,0);
        if(!RequestSourceMusic(-1,1,Error))return false; // outer2355E before A[chapter]
    }
    Actions.Reset(); ActionCursor=0; ActionElapsed=0.; ActionStarted=false;
    Result=Vm.Start(Dispatch.entry,Dispatch.registers,Dispatch.arguments);
    if (!Result.ok) { Error=UTF8_TO_TCHAR(Result.message.c_str()); Fail(Error); return false; }
    return true;
}

bool FFd2DosStory::BeginGate(int32 ActorSlot, FString& Error, bool DeferOutcome)
{
    if (!RequireIdleCampaign(Error)) return false;
    RefreshActorsFromCore();
    fd2::SourceDispatchRequest Request{fd2::SourceDispatchKind::Gate,Core->State().chapter,-1,fd2::RuntimeSlot(ActorSlot)};
    Request.deferGateOutcome=DeferOutcome;
    if (!StartDispatch(Request,Error)) return false;
    Pump(); if (View.Faulted) Error=View.Error; return !View.Faulted;
}

bool FFd2DosStory::FinishCallerBoundary(FString& Error)
{
    if (!RequireIdleCampaign(Error)) return false;
    fd2::SourceDispatchCompletion Completion;
    const auto Result=Context.CompleteCallerBoundary(Completion);
    if (!Result.ok) { Error=UTF8_TO_TCHAR(Result.message.c_str()); return false; }
    View.AwaitingCallerCompletion=false;
    if(PlayerPhaseOuterActive && Core->State().outcome!=fd2::BattleOutcome::Ongoing && !FinishPlayerPhaseOuter(false,Error))return false;
    if (Completion.next)
    {
        if(!StartDispatch(*Completion.next,Error))return false;
        Pump(); if(View.Faulted)Error=View.Error;
    }
    else { View.Completed=true; ++View.Revision; }
    return Error.IsEmpty();
}

bool FFd2DosStory::BeginEvent(int32 Event, int32 ActorSlot, FString& Error)
{
    if (!RequireIdleCampaign(Error)) return false;
    RefreshActorsFromCore();
    if (!StartDispatch({fd2::SourceDispatchKind::Event,Core->State().chapter,Event,fd2::RuntimeSlot(ActorSlot)},Error)) return false;
    Pump(); if (View.Faulted) Error=View.Error; return !View.Faulted;
}

bool FFd2DosStory::BeginTreasureDispatch(const fd2::SourceDispatchRequest& Request, FString& Error)
{
    // 167F4 calls D while Wait is suspended at its treasure boundary. The
    // source context validates that this request matches that exact caller;
    // ordinary event/gate dispatch keeps the idle-action requirement.
    if (!CampaignBound || !Core) Error=TEXT("Source campaign is not bound");
    else if (View.Active) Error=TEXT("Finish the active source program before treasure dispatch");
    else if (View.Faulted) Error=View.Error;
    else if (Request.kind!=fd2::SourceDispatchKind::Event || !Request.directTreasure)
        Error=TEXT("Treasure dispatch requires the original direct D request");
    if (!Error.IsEmpty()) return false;
    RefreshActorsFromCore();
    if (!StartDispatch(Request,Error)) return false;
    Pump(); if (View.Faulted) Error=View.Error; return !View.Faulted;
}

bool FFd2DosStory::ResumeSourceBattle(FString& Error)
{
    Error.Reset();
    if(!View.Active || View.Faulted || !View.AwaitingSourceBattle || !Vm.State().yielded ||
       View.Primitive!=0x2b9f8 || !Context.State().sourceBattle)
    {Error=TEXT("No source2B9F8 host call is awaiting the original battle return");return false;}
    const auto Result=Context.CompleteSourceBattle();
    if(!Result){Error=UTF8_TO_TCHAR(Result.message.c_str());return false;}
    View.AwaitingSourceBattle=false;PullSourcePresentation();
    const auto Resume=Vm.ResumeHostCall(Done());
    if(!Resume.ok){Error=UTF8_TO_TCHAR(Resume.message.c_str());Fail(Error);return false;}
    Pump();if(View.Faulted){Error=View.Error;return false;}return true;
}

bool FFd2DosStory::ResumeCinematicBattle(const FFd2IndexedCanvas& FinalFrame,FString& Error)
{
    Error.Reset();
    if(!View.Active || View.Faulted || !View.AwaitingCinematicBattle || !Vm.State().yielded ||
       View.Primitive!=0x2b9f8 || !Context.State().cinematicBattle ||
       Context.State().cinematicBattle->stage!=fd2::SourceCinematicStage::Finished ||
       FinalFrame.Pixels().Num()!=320*200 || FinalFrame.PaletteColors().Num()!=256)
    {Error=TEXT("No completed source cinematic and full indexed frame are ready for handoff");return false;}
    // VGA is a real source memory domain. Later35058/34E64 writes modify this
    // same buffer; freeing the battle's resources cannot erase its last frame.
    auto Candidate=Vm;
    for(const auto& Region:Candidate.State().memory)if(Region.address==0xa0000)
    {const auto Removed=Candidate.UnmapMemory(0xa0000);if(!Removed.ok){Error=UTF8_TO_TCHAR(Removed.message.c_str());return false;}break;}
    std::vector<uint8> Pixels(FinalFrame.Pixels().GetData(),FinalFrame.Pixels().GetData()+FinalFrame.Pixels().Num());
    const auto Mapped=Candidate.MapMemory(0xa0000,std::move(Pixels),true);
    if(!Mapped.ok){Error=UTF8_TO_TCHAR(Mapped.message.c_str());return false;}
    const auto Completed=Context.CompleteCinematicBattle();
    if(!Completed.ok){Error=UTF8_TO_TCHAR(Completed.message.c_str());return false;}
    Vm=std::move(Candidate);DirectVgaActive=true;DirectVgaPalette=FinalFrame.PaletteColors();
    DirectVgaPaletteRevision=View.PaletteWriteRevision;
    ScreenBlits.Reset();Movie={};Beam={};Shake={};Teleport={};Death={};UnitFlash={};
    View.AwaitingCinematicBattle=false;View.FadeToBlack=0.f;View.PaletteAddLevel=0;
    View.MoviePaletteActive=true;PullSourcePresentation();
    const auto Resume=Vm.ResumeHostCall(Done());
    if(!Resume.ok){Error=UTF8_TO_TCHAR(Resume.message.c_str());Fail(Error);return false;}
    Pump();if(View.Faulted){Error=View.Error;return false;}return true;
}

bool FFd2DosStory::BeginPhaseEvents(fd2::Camp Camp, int32 Turn, FString& Error)
{
    if(!RequireIdleCampaign(Error))return false;
    FFd2IndexedCanvas Frame;
    if(Camp!=fd2::Camp::Npc && !BindPhaseRasterMemory(Frame,Error))return false;
    if(!BeginSourcePhaseCaller(Camp,Turn,Error))return false;
    PhaseContinuationTracking=true;PhaseContinuationReady=false;
    if(Camp==fd2::Camp::Npc){const bool Ok=ContinuePhaseEventsAfterPrelude(Error);if(Ok && !View.Active)RecordPhaseContinuation();return Ok;}
    RestRasterFramePending=false; // the new phase raster is the next actual VGA producer
    if(!BeginPhaseRaster(Camp,Frame,Error)){Fail(Error);return false;}
    return true;
}

bool FFd2DosStory::BeginCellEvent(fd2::Cell Cell, int32 Mode, int32 ActorSlot, FString& Error)
{
    if (!RequireIdleCampaign(Error)) return false;
    std::optional<fd2::SourceDispatchRequest> Request;
    const auto Result=Context.CellEvent(Cell,Mode,fd2::RuntimeSlot(ActorSlot),Request);
    if (!Result.ok) { Error=UTF8_TO_TCHAR(Result.message.c_str()); return false; }
    if (Request)
    {
        RefreshActorsFromCore(); if (!StartDispatch(*Request,Error)) return false;
        Pump(); if (View.Faulted) Error=View.Error;
    }
    return Error.IsEmpty();
}

bool FFd2DosStory::RecordCellEvent(fd2::Cell Cell, int32 Mode, int32 ActorSlot, FString& Error)
{
    if (!RequireIdleCampaign(Error)) return false;
    std::optional<fd2::SourceDispatchRequest> Request;
    const auto Result=Context.CellEvent(Cell,Mode,fd2::RuntimeSlot(ActorSlot),Request);
    if (!Result.ok) Error=UTF8_TO_TCHAR(Result.message.c_str());
    return Result.ok; // registers 1A8F only; the actual caller decides when to consume it
}

bool FFd2DosStory::DispatchPendingEvent(int32 ActorSlot, FString& Error)
{
    if (!RequireIdleCampaign(Error)) return false;
    uint32 Event=255;
    if (!ReadGlobal(0x1a8f,Event)) { Error=TEXT("Source pending-event register is unbound"); return false; }
    if (Event==255) return true;
    if (Event>=90) { Error=TEXT("Source pending-event register is outside the D table"); return false; }
    return BeginEvent(static_cast<int32>(Event),ActorSlot,Error);
}

bool FFd2DosStory::ContinueAfterInterchapterMenu(FString& Error)
{
    if (!RequireIdleCampaign(Error)) return false;
    fd2::SourceDispatchRequest Request;
    const auto Result=Context.ResumeInterchapterDispatch(Request);
    if (!Result.ok) { Error=UTF8_TO_TCHAR(Result.message.c_str()); return false; }
    View.AwaitingInterchapterMenu=false;
    if (!StartDispatch(Request,Error)) return false;
    Pump(); if (View.Faulted) Error=View.Error; return !View.Faulted;
}

bool FFd2DosStory::ReadGlobal(uint32 Address,uint32& Value) const
{
    if(Context.ReadGlobal(Address,4,Value).ok)return true;
    if(EndingDomainMounted)
        for(const auto& Region:Vm.State().memory)
        {
            if(Address<Region.address || uint64(Address)+4>uint64(Region.address)+Region.bytes.size())continue;
            const size_t Offset=Address-Region.address;Value=0;
            for(size_t I=0;I<4;++I){if(!Region.initialized[Offset+I])return false;Value|=uint32(Region.bytes[Offset+I])<<(I*8);}
            return true;
        }
    return false;
}
void FFd2DosStory::SetGlobal(uint32 Address, uint32 Value)
{ Context.BindGlobal(Address,4,Value); }

void FFd2DosStory::PushSourcePresentation()
{
    SetGlobal(0x3aa9,View.CameraCell.X); SetGlobal(0x3aad,View.CameraCell.Y);
    SetGlobal(0x3ab1,View.CursorCell.X); SetGlobal(0x3ab5,View.CursorCell.Y);
    SetGlobal(0x3ab9,View.CursorCell.X-View.CameraCell.X);
    SetGlobal(0x3abd,View.CursorCell.Y-View.CameraCell.Y);
}

void FFd2DosStory::SyncFieldPresentation(FIntPoint Camera, FIntPoint Cursor)
{
    if (!CampaignBound || View.Active) return;
    View.CameraCell=Camera; View.CursorCell=Cursor; PushSourcePresentation();
}

void FFd2DosStory::PullSourcePresentation()
{
    uint32 Value=0;
    if (ReadGlobal(0x3aa9,Value)) View.CameraCell.X=static_cast<int32>(Value);
    if (ReadGlobal(0x3aad,Value)) View.CameraCell.Y=static_cast<int32>(Value);
    if (ReadGlobal(0x3ab1,Value)) View.CursorCell.X=static_cast<int32>(Value);
    if (ReadGlobal(0x3ab5,Value)) View.CursorCell.Y=static_cast<int32>(Value);
    if(Context.ReadGlobal(0x1a10,1,Value).ok)View.BackgroundScrollSpeed=Value;
    if(ReadGlobal(0x3c07,Value))FastPhase=static_cast<int32>(Value);
    if(ReadGlobal(0x3c0b,Value))SlowPhase=static_cast<int32>(Value);
    if(ReadGlobal(0x3c0f,Value))LastSlowTick=static_cast<int32>(Value);
    RefreshActorsFromCore();
    for(auto& ActorView:View.Actors)
    {const int32 Phase=ActorView.WalkPhase?FastPhase:SlowPhase;ActorView.IconFrame=Phase==3?1:Phase;}
}

int32 FFd2DosStory::SourceFieldIconResource(int32 RuntimeSlot) const
{
    if(!CampaignBound || RuntimeSlot<0)return -1;
    const uint32 Address=fd2::SourceRuntimeContext::UnitBuffer+static_cast<uint32>(RuntimeSlot)*80+2;
    if(Context.State().usesCoreUnits)
    {
        if(!Core || !Core->FindUnit(fd2::RuntimeSlot(RuntimeSlot)))return -1;
        const auto Found=Context.State().unitExtensions.find(Address);
        return Found==Context.State().unitExtensions.end()?-1:ResolveSourceIconSlot(Context,Found->second);
    }
    const auto* Slot=SceneBytes.Find(Address);
    return Slot?ResolveSourceIconSlot(Context,*Slot):-1;
}

int32 FFd2DosStory::SourceFieldIconFrame(int32 RuntimeSlot,int32 RawFacing,int32 Frame) const
{
    // FF28 computes12*unit[2]+3*unit[3]+phase in the map-local cache.
    // A source pose such as5 crosses to the NEXT CACHE entry, which need
    // not be the next canonical FDICON form. Never clamp this raw byte.
    if(!CampaignBound||RuntimeSlot<0||RawFacing<0||RawFacing>255||Frame<0||Frame>2)return -1;
    const uint32 Address=fd2::SourceRuntimeContext::UnitBuffer+static_cast<uint32>(RuntimeSlot)*80+2;
    uint32 Cache=0;
    if(Context.State().usesCoreUnits)
    {
        if(!Core||!Core->FindUnit(fd2::RuntimeSlot(RuntimeSlot)))return -1;
        const auto Found=Context.State().unitExtensions.find(Address);
        if(Found==Context.State().unitExtensions.end())return -1;Cache=Found->second;
    }
    else{const auto* Found=SceneBytes.Find(Address);if(!Found)return -1;Cache=*Found;}
    const uint32 Offset=static_cast<uint32>(RawFacing)*3+static_cast<uint32>(Frame);
    const int32 Form=ResolveSourceIconSlot(Context,Cache+Offset/12);
    return Form<0?-1:Form*12+static_cast<int32>(Offset%12);
}

bool FFd2DosStory::BindFieldIconsForNewActors(FString& Error)
{
    for(auto& A:View.Actors)
    {
        const uint32 Address=fd2::SourceRuntimeContext::UnitBuffer+A.RuntimeSlot*80+2;
        const bool Constructed=A.SourceRecord>=0 || A.CharacterId>=0;
        const bool HasSlot=Context.State().usesCoreUnits?Context.State().unitExtensions.contains(Address):SceneBytes.Contains(Address);
        if(!HasSlot && Constructed)
        {
            int32 Slot=-1;if(!RegisterSourceIcon(Context,A.Form,Slot,Error))return false;
            if(Context.State().usesCoreUnits)
            {
                const auto Bound=Context.BindFieldIconCacheSlot(fd2::RuntimeSlot(A.RuntimeSlot),static_cast<uint8>(Slot));
                if(!Bound.ok){Error=UTF8_TO_TCHAR(Bound.message.c_str());return false;}
            }
            else SceneBytes.Add(Address,static_cast<uint8>(Slot));
        }
        // E253 vacancies retain their zero raw+2 without allocating an icon.
        A.IconResource=SourceFieldIconResource(A.RuntimeSlot);
        if(Constructed && A.IconResource<0)
        {Error=FString::Printf(TEXT("Source field icon cache is unbound for runtime slot %d"),A.RuntimeSlot);return false;}
    }
    return true;
}

bool FFd2DosStory::RestoreSourceIcons(fd2::SourceRuntimeContext& Source,const fd2::Game& Rules,bool& Hydrated,FString& Error) const
{
    Hydrated=false;
    if(!Source.State().usesCoreUnits || !Source.State().field.Valid())
    {Error=TEXT("Idle source icon restoration requires the saved core field owner");return false;}
    uint32 Count=0;
    const bool HasCount=Source.ReadGlobal(0x3bdf,4,Count).ok;
    if(HasCount && Count>SourceIconCacheCapacity)
    {Error=TEXT("Saved source E761 cache exceeds its original frame table");return false;}
    if(!HasCount || !Count)
    {
        // Before this binding existed, idle snapshots omitted the table and
        // loader-produced+2 bytes. Reconstruct the constructor inputs, not a
        // possibly transformed live unit+7. Explicit script writes to+2 survive.
        std::map<int32,uint8> OriginalSlots;
        for(const auto& Unit:Rules.State().units)
        {
            const auto Address=fd2::SourceRuntimeContext::UnitBuffer+Unit.slot.value*80+2;
            const auto Found=Source.State().unitExtensions.find(Address);
            if(Found!=Source.State().unitExtensions.end())OriginalSlots.emplace(Unit.slot.value,Found->second);
        }
        Source.BindGlobal(0x3bdf,4,0);
        for(const auto& Unit:Rules.State().units)
        {
            const bool Constructed=Unit.sourceRecord.Valid() || Unit.character.Valid();
            if(!Constructed)continue;
            int32 Resource=-1;
            if(Unit.sourceRecord.Valid())
            {
                const size_t Offset=0x83+26*static_cast<size_t>(Unit.sourceRecord.value);
                if(Offset+26>Source.State().control.size())
                {Error=TEXT("Saved icon roster source record is outside its original control bytes");return false;}
                Resource=Source.State().control[Offset+1]; // E398 -> E761(roster portrait)
            }
            else
            {
                for(const auto& Member:Rules.State().party)
                    if(Member.sourceIdentityByte8==Unit.sourceIdentityByte8)
                    {
                        if(Resource>=0 && Resource!=Member.form.value)
                        {Error=TEXT("Saved party identity has ambiguous original icon-constructor inputs");return false;}
                        Resource=Member.form.value;
                    }
                if(Resource<0)
                {Error=TEXT("Saved party checkpoint cannot establish the original field icon input");return false;}
            }
            int32 Slot=-1;if(!RegisterSourceIcon(Source,Resource,Slot,Error))return false;
            const auto Existing=OriginalSlots.find(Unit.slot.value);
            if(Existing!=OriginalSlots.end())Slot=Existing->second;
            const auto Bound=Source.BindFieldIconCacheSlot(Unit.slot,static_cast<uint8>(Slot));
            if(!Bound.ok){Error=UTF8_TO_TCHAR(Bound.message.c_str());return false;}
        }
        Hydrated=true;
        if(!Source.ReadGlobal(0x3bdf,4,Count).ok)return false;
    }
    for(uint32 Slot=0;Slot<Count;++Slot)
        if(ResolveSourceIconSlot(Source,Slot)<0){Error=TEXT("Saved source icon cache contains an invalid table entry");return false;}
    // Town promotion rebuilds E761 for the persistent party (28379); the
    // completed field's retained units still carry its old cache indices.
    // DFD5 reconstructs those units and their cache before the next B field.
    if(Source.State().awaitingInterchapterMenu)return true;
    for(const auto& Unit:Rules.State().units)
    {
        if(!Unit.sourceRecord.Valid() && !Unit.character.Valid())continue;
        const auto Address=fd2::SourceRuntimeContext::UnitBuffer+Unit.slot.value*80+2;
        const auto Found=Source.State().unitExtensions.find(Address);
        if(Found==Source.State().unitExtensions.end() || ResolveSourceIconSlot(Source,Found->second)<0)
        {Error=TEXT("Saved source actor has no valid E761 cache slot");return false;}
    }
    return true;
}

void FFd2DosStory::RefreshActorsFromCore()
{
    if (!Core || !Context.State().usesCoreUnits || !Context.State().field.Valid()) return;
    View.CurrentMap=Context.State().field.value;
    TArray<FFd2DosStoryActor> Actors;
    for (const auto& Unit : Core->State().units)
    {
        FFd2DosStoryActor A; if(const auto* Previous=Actor(Unit.slot.value)) A=*Previous;
        A.RuntimeSlot=Unit.slot.value; A.SourceRecord=Unit.sourceRecord.value; A.Form=Unit.form.value;
        A.CharacterId=Unit.character.value; A.SourceIdentityByte8=Unit.sourceIdentityByte8;
        A.RawCamp=Unit.camp==fd2::Camp::Friend?2:Unit.camp==fd2::Camp::Npc?1:0;
        A.Cell={Unit.cell.x,Unit.cell.y}; A.Facing=Unit.facing; A.Dead=Unit.dead||Unit.retired;
        uint32 Flags=0;
        if(Context.ReadMemory(fd2::SourceRuntimeContext::UnitBuffer+Unit.slot.value*80+5,1,Flags)!=fd2::VmMemoryResult::Handled)
        {Fail(TEXT("Source actor flags are unavailable from their live owner"));return;}
        A.RawFlags=Flags;A.IconResource=SourceFieldIconResource(Unit.slot.value);Actors.Add(A);
    }
    View.Actors=std::move(Actors);
}

bool FFd2DosStory::EnterInterchapterSurface(FString& Error)
{
    // Original2389A has taken over after A returns. In particular239C7..D3
    // clears the VGA before the skip-town save prompt. Completed field
    // overlays no longer own presentation; their source memory is retained.
    if(!CampaignBound || !Context.State().awaitingInterchapterMenu ||
       !RequireIdleCampaign(Error) || !Vm.State().halted || Vm.State().yielded || Vm.State().faulted ||
       Movie.Active || Beam.Active || Shake.Active || EndingRasterActive)
    {Error=TEXT("Town presentation requires a completed original interchapter caller");return false;}
    ScreenBlits.Reset();Movie={};Beam={};Shake={};DirectVgaActive=false;
    View.MoviePaletteActive=false;DialogueFramePending=false;SourceGroupEntryHeld=false;
    PhaseRasterFramePending=false;RestRasterFramePending=false;RestMenuHeld=false;
    return true;
}

bool FFd2DosStory::SaveRuntimeState(FString& ContextBase64, FString& VmBase64, FString& Error) const
{
    Error.Reset(); ContextBase64.Reset(); VmBase64.Reset();
    if (!CampaignBound) return true;
    if (!RequireIdleCampaign(Error)) return false;
    if(SourceStoryWalker.Active() || SourceDrama.Active() || CommandRing.Active() || PlayerPhaseOuterActive || EndingRasterActive || Context.State().campaignEnded || !Vm.State().halted || Vm.State().yielded || Vm.State().faulted)
    {Error=TEXT("Complete the original VM caller before saving; ending raster and terminal states are not field checkpoints");return false;}
    if (Context.State().pendingGateCaller || PhaseEventQueue || !ScreenBlits.IsEmpty() || Movie.HoldFrame || Beam.HoldFrame || Shake.HoldFrame || DirectVgaActive || TextSkipKeyPending || Core->State().sourcePhaseStage!=fd2::SourcePhaseStage::None)
    { Error=TEXT("Finish the source caller and direct framebuffer effects before saving the field checkpoint"); return false; }
    fd2::ScriptVm Snapshot=Vm;if(!FlushSourceMemory(Snapshot,Error))return false;
    const auto Source=Context.Serialize(),Machine=Snapshot.Serialize();
    ContextBase64=FBase64::Encode(reinterpret_cast<const uint8*>(Source.data()),Source.size());
    VmBase64=FBase64::Encode(reinterpret_cast<const uint8*>(Machine.data()),Machine.size());
    return true;
}

bool FFd2DosStory::MergeSourceStaticMemory(fd2::ScriptVm& Restored,FString& Error) const
{
    std::map<uint32,uint8> Missing;
    for(const auto& Source:VmStaticData)for(size_t I=0;I<Source.bytes.size();++I)
    {
        const uint32 Address=Source.address+I;bool Found=false;
        for(const auto& Saved:Restored.State().memory)
        {
            if(Address<Saved.address || static_cast<uint64>(Address)>=static_cast<uint64>(Saved.address)+Saved.bytes.size())continue;
            const size_t At=Address-Saved.address;
            if(Saved.writable || !Saved.initialized[At] || Saved.bytes[At]!=Source.bytes[I])
            {Error=FString::Printf(TEXT("Source readonly data conflicts with saved VM memory at0x%x"),Address);return false;}
            Found=true;break;
        }
        if(!Found)Missing[Address]=Source.bytes[I];
    }
    for(auto It=Missing.begin();It!=Missing.end();)
    {
        const uint32 Address=It->first;std::vector<uint8> Bytes;
        do{Bytes.push_back(It->second);++It;}while(It!=Missing.end()&&It->first==Address+Bytes.size());
        const auto Result=Restored.MapMemory(Address,std::move(Bytes),false);
        if(!Result.ok){Error=UTF8_TO_TCHAR(Result.message.c_str());return false;}
    }
    return true;
}

bool FFd2DosStory::RestoreVmSnapshot(const TArray<uint8>& Bytes,bool AllowOriginalSeven,
                                       fd2::ScriptVm& Restored,bool& Extended,bool& SnapshotEnding,FString& Error) const
{
    Extended=SnapshotEnding=false;
    const std::string_view Snapshot(reinterpret_cast<const char*>(Bytes.GetData()),Bytes.Num());
    // The currently running VM may have the optional ending domain mounted.
    // The saved program identity selects a fresh candidate; live memory and
    // code never become an implicit dependency of a field checkpoint.
    fd2::ScriptVm Normal;
    auto Result=Normal.LoadPrograms(VmPrograms,Core->Data().sourceVariant);
    if(!Result.ok){Error=UTF8_TO_TCHAR(Result.message.c_str());return false;}
    Result=Normal.Deserialize(Snapshot);
    if(Result.ok)
    {
        if(fd2::SourceHeapVm::Present(Normal))
        {const auto Heap=fd2::SourceHeapVm::Validate(Normal);if(!Heap.ok){Error=UTF8_TO_TCHAR(Heap.message.c_str());return false;}}
        if(!MergeSourceStaticMemory(Normal,Error))return false;
        Restored=std::move(Normal);return true;
    }
    const FString OrdinaryError=UTF8_TO_TCHAR(Result.message.c_str());
    if(AllowOriginalSeven)
    {
        // Exact old production program domain, never a digest override. Only
        // the separately validated original Context4 idle migration permits it.
        std::vector<fd2::ScriptProgram> OriginalPrograms;
        for(const auto& Program:VmPrograms)
            if(!(Program.id.rfind("source_helper/",0)==0 &&
                 (Program.entry==0x338f8 || Program.entry==0x33658 || Program.entry==0x18165)))
                OriginalPrograms.push_back(Program);
        fd2::ScriptVm Legacy;
        Result=Legacy.LoadPrograms(std::move(OriginalPrograms),Core->Data().sourceVariant);
        if(Result.ok)Result=Legacy.Deserialize(Snapshot);
        if(Result.ok)
        {
            Result=Legacy.ExtendPrograms(VmPrograms,Core->Data().sourceVariant);
            if(!Result.ok){Error=UTF8_TO_TCHAR(Result.message.c_str());return false;}
            if(fd2::SourceHeapVm::Present(Legacy))
            {const auto Heap=fd2::SourceHeapVm::Validate(Legacy);if(!Heap.ok){Error=UTF8_TO_TCHAR(Heap.message.c_str());return false;}}
            if(!MergeSourceStaticMemory(Legacy,Error))return false;
            Restored=std::move(Legacy);Extended=true;return true;
        }
    }
    // A26 mounts this domain before choosing its normal/alternate branch.
    // A normal return to the interchapter menu therefore has a legitimate
    // ending-domain digest even though no raw ending raster has started.
    std::vector<fd2::ScriptProgram> EndingPrograms;
    if(!CompileEndingPrograms(EndingPrograms,Error))return false;
    fd2::ScriptVm EndingCandidate;
    Result=EndingCandidate.LoadPrograms(std::move(EndingPrograms),Core->Data().sourceVariant);
    if(Result.ok)Result=EndingCandidate.Deserialize(Snapshot);
    if(!Result.ok)
    {
        Error=FString::Printf(TEXT("Source checkpoint matches neither ordinary nor ending program state (%s; %s)"),
            *OrdinaryError,UTF8_TO_TCHAR(Result.message.c_str()));return false;
    }
    if(!ValidateEndingSnapshotMemory(EndingCandidate,Error))return false;
    Restored=std::move(EndingCandidate);SnapshotEnding=true;return true;
}

bool FFd2DosStory::ValidateRuntimeState(const fd2::Game& Candidate, const FString& ContextBase64,
                                      const FString& VmBase64, FString& Error) const
{
    Error.Reset();
    if (ContextBase64.IsEmpty() && VmBase64.IsEmpty()) return true; // explicit construction debug state
    TArray<uint8> Source,Machine;
    if (ContextBase64.IsEmpty() || VmBase64.IsEmpty() || !FBase64::Decode(ContextBase64,Source) || !FBase64::Decode(VmBase64,Machine))
    { Error=TEXT("Incomplete/invalid source checkpoint encoding"); return false; }
    fd2::Game Temporary=Candidate; fd2::SourceRuntimeContext SourceCandidate;
    auto Result=SourceCandidate.Configure(Temporary,RuntimeData);
    if (Result.ok) Result=SourceCandidate.Deserialize(std::string_view(reinterpret_cast<const char*>(Source.GetData()),Source.Num()));
    fd2::ScriptVm MachineCandidate; bool Extended=false,SnapshotEnding=false;
    if (!Result.ok) { Error=UTF8_TO_TCHAR(Result.message.c_str()); return false; }
    const bool Legacy4=Source.Num()>=8 && Source[4]==4 && Source[5]==0 && Source[6]==0 && Source[7]==0;
    if(!RestoreVmSnapshot(Machine,Legacy4,MachineCandidate,Extended,SnapshotEnding,Error))return false;
    if (SourceCandidate.State().active || SourceCandidate.State().campaignEnded || SourceCandidate.State().pendingGateCaller || SourceCandidate.NativeContinuationPending() ||
        Candidate.State().sourcePhaseStage!=fd2::SourcePhaseStage::None ||
        MachineCandidate.State().yielded || MachineCandidate.State().faulted || !MachineCandidate.State().halted)
    { Error=TEXT("Source checkpoint is not at an idle field boundary"); return false; }
    bool Hydrated=false;
    if(!BindShapeImages(SourceCandidate,MachineCandidate,false,Hydrated,Error))return false;
    return BindSourceFieldBacking(SourceCandidate,MachineCandidate,Error) && BindSourceWalkClock(SourceCandidate,Hydrated,Error) && BindSourceUiClock(SourceCandidate,Hydrated,Error) && RestoreSourceIcons(SourceCandidate,Temporary,Hydrated,Error) &&
        BindSourceIconClock(SourceCandidate,Hydrated,Error) && BindSourcePalette(SourceCandidate,MachineCandidate,Hydrated,Error);
}

bool FFd2DosStory::RestoreRuntimeState(const FString& ContextBase64, const FString& VmBase64, FString& Error)
{
    if (!Core || !ValidateRuntimeState(*Core,ContextBase64,VmBase64,Error)) return false;
    if (ContextBase64.IsEmpty()) { Reset(); Core->SetSourceOutcomeManaged(false); return true; }
    TArray<uint8> Source,Machine; FBase64::Decode(ContextBase64,Source); FBase64::Decode(VmBase64,Machine);
    auto SourceCandidate=Context; fd2::ScriptVm MachineCandidate;
    auto Result=SourceCandidate.Deserialize(std::string_view(reinterpret_cast<const char*>(Source.GetData()),Source.Num()));
    if (!Result.ok) { Error=UTF8_TO_TCHAR(Result.message.c_str()); return false; }
    const bool Legacy4=Source.Num()>=8 && Source[4]==4 && Source[5]==0 && Source[6]==0 && Source[7]==0;
    bool Extended=false,SnapshotEnding=false;
    if(!RestoreVmSnapshot(Machine,Legacy4,MachineCandidate,Extended,SnapshotEnding,Error))return false;
    bool PresentationInitialized=false;
    if(Legacy4)
    {
        // These fields were absent from the old presentation model. Their
        // historical mouth phase was never saved; start the newly introduced
        // presentation clock at verified source startup values, at idle only.
        struct FDefault{uint32 Address,Width,Value;};
        const FDefault Defaults[]={{0x1a10,1,1},{0x3a10,4,0},{0x3a14,4,0},
                                    {0x3a7d,4,TextHandleBase},{0x3c67,4,0},{0x3eec,4,0x5100001fu}};
        for(const FDefault Default:Defaults)
        {
            uint32 Value=0;if(SourceCandidate.ReadGlobal(Default.Address,Default.Width,Value).ok)continue;
            SourceCandidate.BindGlobal(Default.Address,Default.Width,Default.Value);PresentationInitialized=true;
        }
    }
    bool Hydrated=false;
    if(!BindShapeImages(SourceCandidate,MachineCandidate,false,Hydrated,Error))return false;
    bool CacheHydrated=false;if(!RestoreSourceIcons(SourceCandidate,*Core,CacheHydrated,Error))return false;
    if(!BindSourceFieldBacking(SourceCandidate,MachineCandidate,Error))return false;
    bool UiHydrated=false;if(!BindSourceUiClock(SourceCandidate,UiHydrated,Error))return false;
    bool WalkHydrated=false;if(!BindSourceWalkClock(SourceCandidate,WalkHydrated,Error))return false;
    bool ClockHydrated=false;
    if(!BindSourceIconClock(SourceCandidate,ClockHydrated,Error))return false;
    bool PaletteHydrated=false;TArray<FColor> PaletteColors;uint32 PalettePointer=0;
    if(!BindSourcePalette(SourceCandidate,MachineCandidate,PaletteHydrated,Error) ||
       !ReadSourcePalette(SourceCandidate,MachineCandidate,PaletteColors,PalettePointer,Error))return false;
    Reset(); Context=std::move(SourceCandidate); Vm=std::move(MachineCandidate);
    BindSourceAudioState(true); // restore source1E62, always rebind actual host device3EF1
    EndingDomainMounted=SnapshotEnding;
    IconCacheHydratedOnRestore=CacheHydrated;UiClockHydratedOnRestore=UiHydrated;
    WalkClockHydratedOnRestore=WalkHydrated;
    PaletteHydratedOnRestore=PaletteHydrated;IconClockHydratedOnRestore=ClockHydrated;SourcePaletteBase=MoveTemp(PaletteColors);SourcePalettePointer=PalettePointer;
    ProgramUpgradedOnRestore=Extended;LegacyPresentationInitialized=PresentationInitialized;ShapeImagesHydratedOnRestore=Hydrated;
    View.BackgroundResourceMap=Context.State().field.value;++View.BackgroundRevision;
    CampaignBound=true; ChapterId=Core->State().chapter.value; View.Completed=true;
    View.AwaitingInterchapterMenu=Context.State().awaitingInterchapterMenu;
    View.AwaitingCallerCompletion=Context.State().pendingGateCaller.has_value();
    View.CampaignEnded=Context.State().campaignEnded;
    Core->SetSourceOutcomeManaged(true); Core->SetSourcePartyManaged(true); Core->SetSourcePhaseManaged(true);
    Core->SetSourceFieldView(&Context);
    PullSourcePresentation(); ++View.Revision; return true;
}

bool FFd2DosStory::ReadProgressionNumber(uint32 Address,unsigned Width,fd2::Number& Value)
{
    return !SourceHeapLoading && Context.ReadProgressionNumber(Address,Width,Value);
}
bool FFd2DosStory::WriteProgressionNumber(uint32 Address,unsigned Width,fd2::Number Value)
{
    return !SourceHeapLoading && Context.WriteProgressionNumber(Address,Width,Value);
}
fd2::VmMemoryResult FFd2DosStory::ReadMemory(uint32 Address, unsigned Width, uint32& Value)
{
    if(SourceHeapLoading && fd2::SourceHeapVm::OwnsAddress(Vm,Address,Width))
        return fd2::VmMemoryResult::Unmapped;
    if(fd2::SourceHeapVm::OwnsAddress(Vm,Address,Width)){uint32 Physical=0;
        if(ReadGlobal(0x3a45,Physical)&&Address>=Physical&&uint64(Address)+Width<=uint64(Physical)+0x1e00){
            fd2::SourceHeapAllocation Live;const auto Found=fd2::SourceHeapVm::Allocation(Vm,Physical,Live);
            if(!Found.ok || Live.kind!=fd2::SourceAllocationKind::Buffer || Live.length!=0x1e00)return fd2::VmMemoryResult::Unmapped;
        }}
    if(!Context.State().usesCoreUnits && fd2::SourceHeapVm::Present(Vm)){uint32 Physical=0;
        if(ReadGlobal(0x3a45,Physical) && Address>=Physical && uint64(Address)+Width<=uint64(Physical)+0x1e00)
            Address=fd2::SourceRuntimeContext::UnitBuffer+(Address-Physical);}
    const auto Result = Context.ReadMemory(Address,Width,Value);
    if (Result != fd2::VmMemoryResult::Unmapped) return Result;
    const uint32 Base = fd2::SourceRuntimeContext::UnitBuffer;
    if (Context.State().usesCoreUnits || Address < Base || Width > 4 || !Width ||
        static_cast<uint64>(Address)+Width > Base+View.Actors.Num()*80ull) return fd2::VmMemoryResult::Unmapped;
    Value = 0;
    for (unsigned I = 0; I < Width; ++I)
    {
        const uint32 At = Address+I; const auto* A = Actor((At-Base)/80);
        const int32 Offset = (At-Base)%80; uint32 Byte = 0;
        if (!A) return fd2::VmMemoryResult::Unmapped;
        if (Offset == 0) Byte=A->Cell.X;
        else if (Offset == 1) Byte=A->Cell.Y;
        else if (Offset == 3) Byte=A->Facing;
        else if (Offset == 4) Byte=A->WalkPhase;
        else if (Offset == 5) Byte=(SceneBytes.FindRef(At)&0xfe)|(A->Dead?1:0);
        else if (Offset == 6) Byte=A->RawCamp;
        else if (Offset == 7) Byte=A->Form;
        else if (Offset == 8) Byte=A->SourceIdentityByte8;
        else if (Offset == 9) Byte=SceneBytes.FindRef(At); // explicit E398 constructor zero
        else if (const uint8* Written=SceneBytes.Find(At)) Byte=*Written;
        else if(fd2::SourceHeapVm::Present(Vm)){
            uint32 Physical=0;if(!ReadGlobal(0x3a45,Physical))return fd2::VmMemoryResult::Unmapped;
            const uint32 SourceAt=Physical+At-Base;bool Known=false;
            for(const auto& Region:Vm.State().memory)if(SourceAt>=Region.address && uint64(SourceAt)<uint64(Region.address)+Region.bytes.size()){
                const size_t OffsetInArena=SourceAt-Region.address;
                if(Region.initialized[OffsetInArena]){Byte=Region.bytes[OffsetInArena];Known=true;}break;}
            if(!Known)return fd2::VmMemoryResult::Unmapped;
        }
        else return fd2::VmMemoryResult::Unmapped;
        Value |= (Byte&255u) << (8*I);
    }
    return fd2::VmMemoryResult::Handled;
}

fd2::VmMemoryResult FFd2DosStory::WriteMemory(uint32 Address, unsigned Width, uint32 Value)
{
    if(EndingRasterActive && Address>=0xa0000 && uint64(Address)+Width<=0xafa00)
    {
        DirectVgaActive=true;
        if(Movie.HoldFrame && !Movie.Active){Movie={};View.MoviePaletteActive=true;}
    }
    if(SourceHeapLoading && fd2::SourceHeapVm::OwnsAddress(Vm,Address,Width))
        return fd2::VmMemoryResult::Unmapped;
    if(fd2::SourceHeapVm::OwnsAddress(Vm,Address,Width)){uint32 Physical=0;
        if(ReadGlobal(0x3a45,Physical)&&Address>=Physical&&uint64(Address)+Width<=uint64(Physical)+0x1e00){
            fd2::SourceHeapAllocation Live;const auto Found=fd2::SourceHeapVm::Allocation(Vm,Physical,Live);
            if(!Found.ok || Live.kind!=fd2::SourceAllocationKind::Buffer || Live.length!=0x1e00)return fd2::VmMemoryResult::Unmapped;
        }}
    if(!Context.State().usesCoreUnits && fd2::SourceHeapVm::Present(Vm)){uint32 Physical=0;
        if(ReadGlobal(0x3a45,Physical) && Address>=Physical && uint64(Address)+Width<=uint64(Physical)+0x1e00)
            Address=fd2::SourceRuntimeContext::UnitBuffer+(Address-Physical);}
    // Original reward kind1 prepares3AE1 once before its visible confirmation.
    if(Core && Core->IsEasy() && Vm.State().pc==0x182f7 && Address==0x3ae1 && Width==4)
        Value=Core->GoldReward(static_cast<int32>(Value));
    const auto Result = Context.WriteMemory(Address,Width,Value);
    // B0's last wallet reset precedes the Easy starting-money grant.
    if(Core && Result==fd2::VmMemoryResult::Handled && Vm.State().pc==0x300b1 && Address==0x3bf3 && Width==4)
        Core->CompleteNewGameInitialization();
    if (Result != fd2::VmMemoryResult::Unmapped) return Result;
    const uint32 Base = fd2::SourceRuntimeContext::UnitBuffer;
    if (Context.State().usesCoreUnits || Address < Base || Width > 4 || !Width ||
        static_cast<uint64>(Address)+Width > Base+View.Actors.Num()*80ull) return fd2::VmMemoryResult::Unmapped;
    for (unsigned I=0;I<Width;++I)
    {
        const uint32 At=Address+I; auto* A=Actor((At-Base)/80); const uint8 Byte=Value>>(I*8);
        if (!A) return fd2::VmMemoryResult::Unmapped;
        switch ((At-Base)%80)
        {
            case 0:A->Cell.X=Byte;break;case 1:A->Cell.Y=Byte;break;
            case 3:A->Facing=Byte;break;case 4:A->WalkPhase=Byte;break;
            case 5:A->Dead=Byte&1;A->RawFlags=Byte;break;case 6:A->RawCamp=Byte;break;
            case 7:A->Form=Byte;break;case 8:A->SourceIdentityByte8=Byte;break;
        }
        SceneBytes.Add(At,Byte);
        if((At-Base)%80==2)A->IconResource=ResolveSourceIconSlot(Context,Byte);
    }
    ++View.Revision; return fd2::VmMemoryResult::Handled;
}

const FObject FFd2DosStory::MapJson() const
{
    for (const auto& Value : Array(Database, TEXT("maps")))
        if (Number(Value->AsObject(), TEXT("id")) == View.CurrentMap) return Value->AsObject();
    return nullptr;
}

FFd2DosStoryActor* FFd2DosStory::Actor(int32 Slot)
{
    for (auto& Value : View.Actors) if (Value.RuntimeSlot == Slot) return &Value;
    return nullptr;
}

bool FFd2DosStory::ReloadField(FString& Error)
{
    uint32 MapId=0;
    if (!ReadGlobal(0x3c03,MapId)) { Error = TEXT("reload_field without source map global"); return false; }
    View.CurrentMap = static_cast<int32>(MapId);
    const auto Map = MapJson();
    if (!Map) { Error = TEXT("reload_field references absent DOS map"); return false; }
    const bool UsesCore=MapId<30;
    const bool Heap=fd2::SourceHeapVm::Present(Vm);std::map<uint32,uint32> Pointers;fd2::SourceHeapRegion Allocation;
    if(Heap&&!PrepareHeapField(MapId,Pointers,Allocation,Error))return false;
    const auto Loaded=Context.ReloadField(fd2::MapId(MapId),UsesCore,
        Heap&&UsesCore?std::span<const uint8>(Allocation.bytes):std::span<const uint8>{},
        Heap&&UsesCore?std::span<const uint8>(Allocation.known):std::span<const uint8>{});
    if (!Loaded.ok) { Error=UTF8_TO_TCHAR(Loaded.message.c_str()); return false; }
    if(Heap){for(const auto& [Global,Pointer]:Pointers)SetGlobal(Global,Pointer);}
    else{bool Hydrated=false;if(!BindShapeImages(Context,Vm,true,Hydrated,Error))return false;}
    SetGlobal(0x3bdf,0); // original DFD5 E159, before party E761 and E296(0)
    View.BackgroundResourceMap=MapId;++View.BackgroundRevision;
    View.Actors.Reset(); ActivatedRecords.Reset(); SceneBytes.Reset(); ScreenBlits.Reset();
    View.CameraCell = View.CursorCell = FIntPoint::ZeroValue;
    View.CameraPixelOffset = FVector2D::ZeroVector;
    View.CurrentTextTokens.Reset(); View.SpeakerPortrait = -1; View.DialogVisible=View.TextPrinting=false;
    const auto& Starts = Array(Map, TEXT("player_starts"));
    const int32 MaxParty = Number(Map, TEXT("max_party"), 0);
    if (Starts.Num() != MaxParty) { Error = TEXT("Source party deployment shape mismatch"); return false; }
    for (int32 I = 0; !UsesCore && I < MaxParty; ++I)
    {
        FFd2DosStoryActor A; A.RuntimeSlot = I; A.RawCamp = 2;
        if (I < static_cast<int32>(Core->State().party.size()))
        {
            const auto& Member=Core->State().party[I];
            A.CharacterId=Member.character.value; A.Form=Member.form.value; A.SourceIdentityByte8=Member.sourceIdentityByte8;
            A.Cell = {Number(Starts[I]->AsObject(), TEXT("x")), Number(Starts[I]->AsObject(), TEXT("y"))};
        }
        else A.Dead = true; // source loader reserves a dead 80-byte slot
        View.Actors.Add(A);
    }
    if(!Heap)SetGlobal(0x3a79, TextHandleBase + (View.CurrentMap + 1) * 0x10000u);
    if (UsesCore) RefreshActorsFromCore();
    for (const auto& A : View.Actors) if (A.SourceRecord>=0) ActivatedRecords.Add(A.SourceRecord);
    if(Heap){if(!FinishHeapPartySlots(MapId,Pointers,Error)||!ActivateHeapGroup(0,Error))return false;}
    else if(!BindFieldIconsForNewActors(Error) || !ActivateGroup(0,Error))return false;
    //1DD9D..1DDB1: the new DFD5 field is copied by F3F4(1) with cursor
    //mode0 before1CC6D fades it in. Rendering the later B text is a different
    //caller and cannot supply this first field/backing/VGA write retroactively.
    SetGlobal(0x1a83,0);
    if(SourceFieldDraw)
    {
        FFd2IndexedCanvas Frame;
        if(!RefreshSourceFieldSurface(192,false,Frame,Error))return false;
        // Shared startup already owns physicalA0000; copy only F5F8's
        //312x192 viewport, retaining its border and byte-known provenance.
        if(Heap&&!CopyDialogueFieldToVga(Error))return false;
    }
    else AdvanceIconClock();
    SetGlobal(0x1a83,1);
    FTimedAction A; A.Kind = EAction::FadeIn; A.Duration = .128; Actions.Add(A);
    return true;
}

bool FFd2DosStory::LoadEndingField(FString& Error)
{
    // DFD5(30) preserves source3C03 (A26:26, A29:30) and the ending caller.
    const bool Heap=fd2::SourceHeapVm::Present(Vm);std::map<uint32,uint32> Pointers;fd2::SourceHeapRegion Allocation;
    if(Heap&&!PrepareHeapField(30,Pointers,Allocation,Error))return false;
    const auto Loaded=Context.LoadEndingField(Heap?std::span<const uint8>(Allocation.bytes):std::span<const uint8>{},
                                             Heap?std::span<const uint8>(Allocation.known):std::span<const uint8>{});
    if(!Loaded.ok){Error=UTF8_TO_TCHAR(Loaded.message.c_str());return false;}
    if(Heap){for(const auto& [Global,Pointer]:Pointers)SetGlobal(Global,Pointer);}
    else{bool Hydrated=false;if(!BindShapeImages(Context,Vm,true,Hydrated,Error))return false;}
    View.Actors.Reset();ActivatedRecords.Reset();SceneBytes.Reset();
    if(!Heap)SetGlobal(0x3a79,TextHandleBase+31*0x10000u);
    View.BackgroundResourceMap=30;++View.BackgroundRevision;RefreshActorsFromCore();
    if(Heap){if(!FinishHeapPartySlots(30,Pointers,Error)||!ActivateHeapGroup(0,Error))return false;}
    else{
        if(!BindFieldIconsForNewActors(Error))return false;
        uint32 PositionMap=0;if(!ReadGlobal(0x3c03,PositionMap))return false;
        TArray<uint8> Positions;if(!ReadSourceChunk('L',PositionMap*3+2,Positions,Error))return false;
        SetGlobal(0x3bff,Positions.Num());
    }
    for(auto& A:View.Actors)A.IconFrame=SlowPhase==3?1:SlowPhase;
    PullSourcePresentation();return true;
}

bool FFd2DosStory::ConstructLegacySceneActor(FFd2DosStoryActor& ActorView,FString& Error)
{
    const auto& Control=Context.State().control;
    const int64 At=0x83+static_cast<int64>(ActorView.SourceRecord)*26;
    if(ActorView.SourceRecord<0||At+26>static_cast<int64>(Control.size()))
    {Error=TEXT("Legacy source scene row leaves its actual control allocation");return false;}
    const std::span<const uint8> Row(Control.data()+At,26);
    fd2::Unit Prototype;
    if(!FFd2DosDatabase::BuildSourceRosterPrototype(Database,Core->Data(),Row,
        {ActorView.Cell.X,ActorView.Cell.Y},Prototype,Error))return false;
    Prototype.slot=fd2::RuntimeSlot(ActorView.RuntimeSlot);Prototype.sourceRecord=fd2::RosterRecordIndex(ActorView.SourceRecord);
    int32 CacheSlot=-1;if(!RegisterSourceIcon(Context,Row[1],CacheSlot,Error))return false;
    // Older checkpoints contain no allocation history. Only E398's actual
    // stores become known; untouched payload is not initialized from a boot.
    const std::vector<uint8> Opaque(80,0),Unknown(80,0);std::vector<uint8> Bytes,Known;
    const auto Built=Context.ConstructSourceRosterRecord(Prototype,Row,CacheSlot,Opaque,Unknown,Bytes,Known);
    if(!Built.ok){Error=UTF8_TO_TCHAR(Built.message.c_str());return false;}
    for(int32 I=0;I<80;++I)if(Known[I])SceneBytes.Add(fd2::SourceRuntimeContext::UnitBuffer+ActorView.RuntimeSlot*80+I,Bytes[I]);
    ActorView.Form=Bytes[7];ActorView.SourceIdentityByte8=Bytes[8];ActorView.CharacterId=Bytes[7]<68?Bytes[7]:-1;
    ActorView.RawCamp=Bytes[6];ActorView.RawFlags=Bytes[5];ActorView.Dead=(Bytes[5]&1)!=0;
    ActorView.Facing=Bytes[3];ActorView.IconResource=Row[1];return true;
}

bool FFd2DosStory::ActivateGroup(int32 Group, FString& Error)
{
    if(fd2::SourceHeapVm::Present(Vm))return ActivateHeapGroup(Group,Error);
    const auto Map = MapJson();
    if (!Map) { Error = TEXT("Source group activation without a map"); return false; }
    const auto& Starts = Array(Map, TEXT("unit_starts"));
    const int32 Regular = Number(Map, TEXT("n_regular"), 0);
    for (const auto& Entry : Array(Map, TEXT("roster")))
    {
        const auto Row = Entry->AsObject();
        if (Number(Row, TEXT("activation_group_raw")) != Group) continue;
        const int32 Record = Number(Row, TEXT("roster_record_index"));
        if (ActivatedRecords.Contains(Record)) continue;
        if (Record < 0 || Record >= Regular || !Starts.IsValidIndex(Record))
        { Error = FString::Printf(TEXT("Source group %d uses an extra roster record %d without bound insertion coordinates"), Group, Record); return false; }
        if (Context.State().usesCoreUnits) continue;
        FFd2DosStoryActor A;
        A.RuntimeSlot = View.Actors.Num(); A.SourceRecord = Record;
        A.Form = Number(Row, TEXT("portrait")); A.SourceIdentityByte8=A.Form; A.CharacterId = A.Form < 68 ? A.Form : -1;
        A.RawCamp = Number(Row, TEXT("camp"));
        A.Cell = {Number(Starts[Record]->AsObject(), TEXT("x")), Number(Starts[Record]->AsObject(), TEXT("y"))};
        if(!ConstructLegacySceneActor(A,Error))return false;
        View.Actors.Add(A); ActivatedRecords.Add(Record);
    }
    if (Context.State().usesCoreUnits)
    {
        const auto R = Context.ActivateSourceGroup(Group);
        if (!R.ok) { Error = UTF8_TO_TCHAR(R.message.c_str()); return false; }
        RefreshActorsFromCore();
        for (const auto& Actor : View.Actors) if (Actor.SourceRecord>=0) ActivatedRecords.Add(Actor.SourceRecord);
    }
    if(!BindFieldIconsForNewActors(Error))return false;
    SetGlobal(0x3beb, View.Actors.Num());
    ++View.Revision; return true;
}

bool FFd2DosStory::QueueDrama(int32 Record, FString& Error)
{
    const auto& Records = Array(Object(Database, TEXT("events")), TEXT("drama_records"));
    FObject Drama;
    for (const auto& R : Records) if (Number(R->AsObject(), TEXT("id")) == Record) Drama = R->AsObject();
    if (!Drama) { Error = FString::Printf(TEXT("Unknown source drama record %d"), Record); return false; }
    for (const auto& StepValue : Array(Drama, TEXT("steps")))
    {
        const auto Step = StepValue->AsObject();
        const int32 Flags = Number(Step, TEXT("flags"));
        FTimedAction A;
        for (const auto& Pair : Array(Step, TEXT("pairs")))
        {
            const auto& Values = Pair->AsArray();
            if (Values.Num() != 2) { Error = TEXT("Malformed source drama pair"); return false; }
            const int32 Slot = Values[0]->AsNumber(), Facing = Values[1]->AsNumber();
            if (!Actor(Slot) || Facing < 0 || Facing > ((Flags&0x80)?255:3)) { Error = FString::Printf(TEXT("Drama %d references absent slot %d or invalid facing %d"), Record, Slot, Facing); return false; }
            A.Pairs.Add({Slot, Facing});
        }
        if (!(Flags & 0x80))
        {
            A.Kind = EAction::Move; A.Duration = 6 * BiosTick;
            for (int32 Tile = 0; Tile < Flags; ++Tile) Actions.Add(A);
        }
        else
        {
            A.Kind = EAction::Pose;
            A.Duration = ((Flags & 0x7f) ? (Flags & 0x7f) : 3) * BiosTick;
            A.FirstEntrySlot = Flags == 0x80 ? 1 : -1; // original 12-pixel pose hold
            Actions.Add(A);
        }
    }
    return true;
}

bool FFd2DosStory::ExpandText(const TArray<int32>& Tokens,TArray<int32>& Result,int32 Depth,FString& Error)
{
    if (Depth>8) { Error=TEXT("Source text substitution is recursive"); return false; }
    for (const int32 Token:Tokens)
    {
        if (Token==0xffff) break;
        if (Token==0xfffc || Token==0xfffb)
        {
            uint32 Sid=0;
            if (!ReadGlobal(Token==0xfffc?0x3ad9:0x3add,Sid))
            { Error=TEXT("Source text name substitution is unbound"); return false; }
            if (Core && Core->IsEasy() && fd2::IsEasyPill(static_cast<int32>(Sid)-181))
            {
                Result.Append(Fd2DosEasyItems::Name(static_cast<int32>(Sid)-181));
                continue;
            }
            const auto Nested=FFd2DosDatabase::TextTokens(Database,0,static_cast<int32>(Sid));
            if (Nested.IsEmpty() || Nested.Last()!=0xffff)
            { Error=TEXT("Source text substitution references a missing system string"); return false; }
            if (!ExpandText(Nested,Result,Depth+1,Error)) return false;
        }
        else if (Token==0xfffa)
        {
            uint32 NumberValue=0;
            if (!ReadGlobal(0x3ae1,NumberValue) || static_cast<int32>(NumberValue)<0)
            { Error=TEXT("Source numeric text substitution is unbound or negative"); return false; }
            for (const TCHAR Digit:FString::FromInt(static_cast<int32>(NumberValue))) Result.Add(Digit-TEXT('0'));
        }
        else Result.Add(Token);
    }
    return true;
}

bool FFd2DosStory::OpenText(int32 Chunk,int32 Entry,uint32 Destination,int32 Foreground,
                          int32 Shadow,int32 Background,int32 LineAdvance,bool Timed,FString& Error)
{
    TArray<int32> Tokens;
    if (Chunk==0 && Core && Core->IsEasy() && fd2::IsEasyPill(Entry-181))
    {
        Tokens=Fd2DosEasyItems::Name(Entry-181);
        Tokens.Add(0xffff);
    }
    else Tokens=FFd2DosDatabase::TextTokens(Database,Chunk,Entry);
    if (Tokens.IsEmpty() || Tokens.Last()!=0xffff || Destination<0xa0000 || Destination>=0xafa00 ||
        Foreground<0 || Foreground>255 || Shadow<0 || Shadow>255 || Background<0 || Background>255 || LineAdvance<=0)
    { Error=TEXT("Source text references missing FDTXT, unsupported destination, or invalid glyph colors"); return false; }
    Text.Reset(); if(!ExpandText(Tokens,Text,0,Error))return false; Text.Add(0xffff);
    if(ExternalUiTextActive)for(const int32 Token:Text)if(Token>=0xffec && Token<=0xffef)
    {Error=TEXT("Native Town136CC input requires its explicit16CB3 portrait caller; chapter speaker-box markers are not part of this caller");return false;}
    TextCursor=TextLine=TextColumn=TextScrollRows=0; TextEnded=TextOwnsBox=TextResetOnResume=ExternalTextWait=false;
    TextActive=true; TextTimed=Timed; TextDelayRemaining=0.; TextWritePointer=Destination;
    View.TextChunk=Chunk; View.TextEntry=Entry; View.CurrentTextTokens.Reset(); View.TextPrinting=false;
    View.TextPosition={static_cast<int32>((Destination-0xa0000)%320),static_cast<int32>((Destination-0xa0000)/320)};
    View.TextWidth=320-View.TextPosition.X; View.TextLineAdvance=LineAdvance;
    View.TextForeground=Foreground; View.TextShadow=Shadow; View.TextBackground=Background;
    return NextTextPage(Error);
}

fd2::VmCallResult FFd2DosStory::TextReturn() const
{ auto Result=Done(); Result.writesEax=true; Result.eax=TextWritePointer; return Result; }

bool FFd2DosStory::SetPortraitFrame(int32 Frame,FString& Error)
{
    uint32 Position=0;
    if(Frame<0 || Frame>3 || !ReadGlobal(0x3c67,Position))
    {Error=TEXT("Source portrait frame or destination is unbound");return false;}
    if(EndingRasterActive && Position)
    {
        uint32 Handle=0,Offset=0;
        if(!ReadGlobal(0x3a85,Handle) || !Vm.ReadMemory(Handle+Frame*4,4,Offset) ||
           !FFd2DosSourceRaster::Pcx(Vm,Handle+Offset,0xa0000+Position,320,Position==0x9017,Error))
        {if(Error.IsEmpty())Error=TEXT("Source wait portrait allocation is unbound");return false;}
        DirectVgaActive=true;
    }
    View.PortraitFrame=Frame; View.PortraitMirrored=Position==0x9017;
    View.PortraitPosition={static_cast<int32>(Position%320),static_cast<int32>(Position/320)};
    if(View.PortraitMirrored)View.PortraitPosition.X-=79;
    if(DialogueOwnsVga && !PaintSourceDialoguePortrait(Frame,false,Error))return false;
    if(ExternalUiTextActive && !PaintExternalPortrait(Frame,Error))return false;
    ++View.Revision;return true;
}

bool FFd2DosStory::ReadWaitRandom(FString& Error)
{
    // 143E1 / 144B1 call the same 4C32B used by combat. This is not a
    // presentation-only random stream: the user's wait changes later RNG.
    const auto Result=Context.Call(Vm,{0x4c32b,View.SourcePc,0});
    if(Result.disposition!=fd2::VmCallDisposition::Completed || !Result.writesEax)
    {Error=UTF8_TO_TCHAR(Result.message.c_str());if(Error.IsEmpty())Error=TEXT("Source wait RNG owner failed");return false;}
    WaitBlinkCountdown=static_cast<int32>(Result.eax)%30+2; ++WaitRandomDraws;
    return true;
}

bool FFd2DosStory::BeginTextWait(bool Arrow,FString& Error)
{
    uint32 FieldPointer=0,PortraitPointer=0;
    if(!ReadGlobal(0x3a51,FieldPointer) || !ReadGlobal(0x3c67,PortraitPointer))
    {Error=TEXT("Source wait globals are unbound");return false;}
    WaitRandomDraws=0; if(!ReadWaitRandom(Error))return false;
    View.AwaitingConfirmation=true; View.TextPrinting=false; View.WaitArrow=Arrow;
    const double Started=(ExternalUiTextActive || DialogueOwnsVga)?SourceExecutionSeconds:SourceClockSeconds;
    View.WaitStartedAtSourceSeconds=Started;
    View.WaitArrowFrame=0; ArrowClockObservations=0; WaitPortraitClosed=false;
    LastArrowTick=static_cast<uint16>(FMath::FloorToInt64(Started/BiosTick+1.e-9));
    const bool Top=PortraitPointer==0x728;
    View.WaitArrowPosition={Top?(FieldPointer?111:63):(FieldPointer?191:143),Top?71:181};
    if(DialogueOwnsVga && !PaintSourceDialogueArrow(false,Error))return false;
    if(ExternalUiTextActive && !PaintExternalWaitArrow(false,Error))return false;
    if(ExternalUiTextActive && !TextSkipKeyPending && !EndingKeyPending && !ObserveExternalTextPalette(Started,Error))return false;
    ++View.Revision; return true;
}

bool FFd2DosStory::TextGlyphDelay(FString& Error)
{
    uint32 Half=0,Phase=0;
    if (!ReadGlobal(0x3a14,Half) || !ReadGlobal(0x3a10,Phase) || Half>1 || Phase>3)
    { Error=TEXT("Source mouth counters are unbound or invalid"); return false; }
    if (++Half==2)
    {
        Half=0; Phase=(Phase+1)&3; SetGlobal(0x3a10,Phase); View.PortraitFrame=Phase==3?1:Phase;
        uint32 Position=0; if(!ReadGlobal(0x3c67,Position)){Error=TEXT("Source portrait destination is unbound");return false;}
        View.PortraitMirrored=Position==0x9017;
        View.PortraitPosition={static_cast<int32>(Position%320)-(View.PortraitMirrored?79:0),static_cast<int32>(Position/320)};
        if(DialogueOwnsVga && !PaintSourceDialoguePortrait(View.PortraitFrame,false,Error))return false;
        if(ExternalUiTextActive && !PaintExternalPortrait(View.PortraitFrame,Error))return false;
    }
    SetGlobal(0x3a14,Half);
    RequestSourceSound(31,2);
    TextDelayRemaining=BiosTick;
    if(ExternalUiTextActive || DialogueOwnsVga)
    {
        // Native callers and the raw dialogue continuation supply the exact
        // source return time.
        // Original151F1(1) observes the next BIOS tick, not a full tick
        // measured from an arbitrary fractional host timestamp.
        const uint64 Tick=static_cast<uint64>(FMath::FloorToDouble(SourceExecutionSeconds/BiosTick+1.e-9));
        SetGlobal(0x3a2c,static_cast<uint32>(static_cast<int32>(static_cast<int16>(static_cast<uint16>(Tick)))));
        TextDelayRemaining=(Tick+1)*BiosTick-SourceExecutionSeconds;
    }
    View.TextPrinting=true; return true;
}

bool FFd2DosStory::QueueFocus(FIntPoint Target, FString& Error)
{
    const auto Map=MapJson();uint32 Mode=0;
    int32 Width=Number(Map,TEXT("width")),Height=Number(Map,TEXT("height"));
    const bool StoryFocus=!ExternalMovementActive && !ExternalFocusActive;
    uint32 RelativeX=0,RelativeY=0,SourceWidth=0,SourceHeight=0;
    if(StoryFocus)
    {
        if(!ReadGlobal(0x3ab9,RelativeX)||!ReadGlobal(0x3abd,RelativeY)||
           !ReadGlobal(0x3ac1,SourceWidth)||!ReadGlobal(0x3ac5,SourceHeight))
        {Error=TEXT("Original10432 focus globals are unbound");return false;}
        Width=static_cast<int32>(SourceWidth);Height=static_cast<int32>(SourceHeight);
    }
    if(Target.X<0 || Target.Y<0 || Target.X>=Width || Target.Y>=Height || !ReadGlobal(0x1a83,Mode))
    {Error=TEXT("Source focus target or caller mode is unavailable");return false;}
    //10449 always calls F3F4(0), including an already-at-target focus.
    //The source F2xx helpers use the retained relative-cursor globals.
    AdvanceFocusFrame();
    if(View.Faulted){Error=View.Error;return false;}
    FIntPoint Cursor=View.CursorCell,Camera=View.CameraCell;
    FIntPoint Relative=StoryFocus?FIntPoint(static_cast<int32>(RelativeX),static_cast<int32>(RelativeY)):Cursor-Camera;
    const auto Step=[&](bool CameraChanged)
    {
        if(Mode!=0 && Mode!=6)
        {
            FTimedAction Action;Action.Kind=EAction::CursorStep;Action.Duration=BiosTick;
            Action.CursorTarget=Cursor;Action.CameraTarget=Camera;
            Action.SourceFocusStep=StoryFocus;Action.RelativeCursorTarget=Relative;
            if(StoryFocus && Actions.IsEmpty())
            {
                const uint64 Tick=static_cast<uint64>(FMath::FloorToDouble(SourceExecutionSeconds/BiosTick+1.e-9));
                Action.Duration=(Tick+1)*BiosTick-SourceExecutionSeconds;
            }
            Actions.Add(Action);
        }
        else
        {
            View.CursorCell=Cursor;View.CameraCell=Camera;
            if(StoryFocus)
            {
                SetGlobal(0x3aa9,Camera.X);SetGlobal(0x3aad,Camera.Y);
                SetGlobal(0x3ab1,Cursor.X);SetGlobal(0x3ab5,Cursor.Y);
                SetGlobal(0x3ab9,Relative.X);SetGlobal(0x3abd,Relative.Y);
            }
            //F2xx skips its redraw only for mode0 without a camera scroll.
            if(Mode!=0 || CameraChanged)AdvanceFocusFrame();
            if(View.Faulted){Error=View.Error;return false;}
            if(StoryFocus)TextSkipKeyPending=EndingKeyPending=false; //10483/104BC, even without redraw
        }
        return true;
    };
    while(Cursor.X!=Target.X)
    {
        const FIntPoint Previous=Camera;
        if(Target.X<Cursor.X)
        {if(Relative.X<2 && Camera.X!=0)--Camera.X;else --Relative.X;--Cursor.X;}
        else
        {if(Relative.X>10 && Camera.X!=Width-13)++Camera.X;else ++Relative.X;++Cursor.X;}
        if(!Step(Camera!=Previous))return false;
    }
    while(Cursor.Y!=Target.Y)
    {
        const FIntPoint Previous=Camera;
        if(Target.Y<Cursor.Y)
        {if(Relative.Y<2 && Camera.Y!=0)--Camera.Y;else --Relative.Y;--Cursor.Y;}
        else
        {if(Relative.Y>5 && Camera.Y!=Height-8)++Camera.Y;else ++Relative.Y;++Cursor.Y;}
        if(!Step(Camera!=Previous))return false;
    }
    if(StoryFocus && !Actions.IsEmpty())
    {
        //The first step draws before the first151F1 yield, at the caller's
        //current BIOS time; it does not wait for the next host frame to start.
        ActionStartedAtSourceSeconds=SourceExecutionSeconds;
        BeginAction(Actions[0]);ActionStarted=true;
    }
    if(!StoryFocus)PushSourcePresentation();
    if(View.Faulted){Error=View.Error;return false;}return true;
}

bool FFd2DosStory::QueueTeleport(int32 Slot, FIntPoint Destination, FIntPoint Origin, FString& Error)
{
    const auto Map=MapJson(); const int32 W=Number(Map,TEXT("width")),H=Number(Map,TEXT("height"));
    auto InMap=[&](FIntPoint P){return P.X>=0 && P.Y>=0 && P.X<W && P.Y<H;};
    if (!Actor(Slot) || !InMap(Origin) || (!InMap(Destination) && Destination!=FIntPoint(255,255)))
    { Error=TEXT("Source teleport actor or coordinates are invalid"); return false; }
    Teleport={}; Teleport.Active=true; Teleport.Slot=Slot;
    Teleport.Destination=Destination; Teleport.Origin=Origin;
    Teleport.BeamCenter={(View.CursorCell.X-View.CameraCell.X)*24+12,(View.CursorCell.Y-View.CameraCell.Y)*24+15};
    Teleport.RowCount=Origin.Y==View.CameraCell.Y?18:24;
    FTimedAction Action; Action.Kind=EAction::Teleport;
    Action.Duration=23*BiosTick+.06+Teleport.RowCount*.01;
    Actions.Add(Action); return true;
}

bool FFd2DosStory::ResourceIdentity(const fd2::ScriptVm& Machine,uint32 Handle,uint8& Archive,int32& Chunk,uint32& Base) const
{
    if(fd2::SourceHeapVm::Present(Machine))
    {
        fd2::SourceHeapAllocation Identity;
        if(!fd2::SourceHeapVm::Allocation(Machine,Handle,Identity).ok || Identity.kind!=fd2::SourceAllocationKind::Archive)return false;
        Archive=Identity.archive;Chunk=Identity.chunk;Base=Handle;return true;
    }
    if(Handle<ResourceBase || Handle>=ResourceEnd)return false;
    for(const auto& Region:Machine.State().memory)
    {
        if(Region.address+8==Handle && Region.bytes.size()>=8 && Region.bytes[0]=='F' && Region.bytes[1]=='D' &&
           (Region.bytes[2]=='O' || Region.bytes[2]=='S' || Region.bytes[2]=='A' || Region.bytes[2]=='T' || Region.bytes[2]=='D') && Region.bytes[3]==1)
        {
            Archive=Region.bytes[2];Base=Region.address;
            const uint32 Id=Region.bytes[4]|(uint32(Region.bytes[5])<<8)|(uint32(Region.bytes[6])<<16)|(uint32(Region.bytes[7])<<24);
            const uint32 Count=Archive=='O'?103:Archive=='S'?66:Archive=='A'?408:Archive=='T'?56:136;
            if(Id>=Count)return false;
            Chunk=Id;return true;
        }
        // Read-compatible legacy FDOTHER allocations stored the exact payload at
        // their encoded base. New allocations always carry an explicit header.
        if(Region.address==Handle && (Handle-ResourceBase)%ResourceStride==0)
        {Archive='O';Chunk=((Handle-ResourceBase)/ResourceStride)%ResourceCount;Base=Handle;return true;}
    }
    return false;
}

int32 FFd2DosStory::ResourceChunk(uint32 Handle) const
{
    uint8 Archive=0;int32 Chunk=-1;uint32 Base=0;
    return ResourceIdentity(Vm,Handle,Archive,Chunk,Base) && Archive=='O' ? Chunk : -1;
}

bool FFd2DosStory::ReadSourceChunk(uint8 Archive,int32 Chunk,TArray<uint8>& Bytes,FString& Error) const
{
    const TCHAR* Key=Archive=='O'?TEXT("fdother"):Archive=='S'?TEXT("fdshap"):Archive=='L'?TEXT("fdfield"):
        Archive=='A'?TEXT("figani"):Archive=='T'?TEXT("tai"):Archive=='D'?TEXT("dato"):Archive=='X'?TEXT("fdtxt"):nullptr;
    const int32 Count=Archive=='O'?103:Archive=='S'?66:Archive=='L'?99:Archive=='A'?408:Archive=='T'?56:Archive=='D'?136:34;
    if(!Key){Error=TEXT("Unbound source archive type");return false;}
    const auto& Chunks=Array(Object(Database,TEXT("source_chunks")),Key);
    if(Chunks.Num()!=Count || !Chunks.IsValidIndex(Chunk))
    {Error=TEXT("Source archive chunk index is absent");return false;}
    const auto Entry=Chunks[Chunk]->AsObject();const int32 Length=Number(Entry,TEXT("bytes"));
    const FString Relative=String(Entry,TEXT("path"));
    if(Number(Entry,TEXT("id"))!=Chunk || Relative!=FString::Printf(TEXT("source_chunks/%s/%03d.bin"),Key,Chunk) ||
       Length<=0 || Length>static_cast<int32>(ResourceStride)-8)
    {Error=TEXT("Source allocation has invalid identity, length or unbound zero-size semantics");return false;}
    if(!FFileHelper::LoadFileToArray(Bytes,*(FPaths::ProjectContentDir()/TEXT("Dos")/Relative)) || Bytes.Num()!=Length)
    {Error=TEXT("Source exact payload is absent or has a different byte length");return false;}
    return true;
}

bool FFd2DosStory::ReadSourceArchive(uint8 Archive,TArray<uint8>& Bytes,FString& Error) const
{
    const TCHAR* Key=Archive=='O'?TEXT("fdother"):Archive=='S'?TEXT("fdshap"):Archive=='L'?TEXT("fdfield"):
        Archive=='A'?TEXT("figani"):Archive=='T'?TEXT("tai"):Archive=='D'?TEXT("dato"):Archive=='X'?TEXT("fdtxt"):Archive=='I'?TEXT("fdicon"):Archive=='N'?TEXT("ani"):Archive=='M'?TEXT("fdmus"):nullptr;
    if(!Key){Error=TEXT("Source heap E902 archive identity is unbound");return false;}
    const auto Entry=Object(Object(Database,TEXT("source_archives")),Key);
    const FString Path=String(Entry,TEXT("path"));const int32 Length=Number(Entry,TEXT("bytes"));
    if(Path!=FString::Printf(TEXT("source_archives/%s.bin"),Key) || Length<=0 || Length>16*1024*1024 ||
       String(Entry,TEXT("sha1")).Len()!=40)
    {Error=TEXT("Source heap E902 requires the exact whole archive, including CRT read-ahead bytes");return false;}
    if(!FFileHelper::LoadFileToArray(Bytes,*(FPaths::ProjectContentDir()/TEXT("Dos")/Path)) || Bytes.Num()!=Length)
    {Error=TEXT("Source whole archive is absent or truncated");return false;}
    FSHAHash Hash;FSHA1::HashBuffer(Bytes.GetData(),Bytes.Num(),Hash.Hash);
    if(Hash.ToString().ToLower()!=String(Entry,TEXT("sha1")))
    {Error=TEXT("Source whole archive differs from its compiled pinned input");return false;}
    return true;
}

bool FFd2DosStory::MapSourceAllocation(fd2::ScriptVm& Machine,uint8 Archive,int32 Chunk,const TArray<uint8>& Bytes,uint32& Handle,FString& Error) const
{
    if(fd2::SourceHeapVm::Present(Machine))
    {Error=TEXT("Chunk-only hydration cannot supply a source heap E902 allocation history");return false;}
    if(Archive!='O' && Archive!='S' && Archive!='A' && Archive!='T' && Archive!='D'){Error=TEXT("Only source image/sound payloads use host archive allocations");return false;}
    for(uint64 Candidate=ResourceBase;Candidate+Bytes.Num()+8<=ResourceEnd;Candidate+=ResourceStride)
    {
        bool Used=false;for(const auto& Region:Machine.State().memory)if(Region.address==Candidate){Used=true;break;}
        if(Used)continue;
        std::vector<uint8> Copy={'F','D',Archive,1,static_cast<uint8>(Chunk),static_cast<uint8>(Chunk>>8),static_cast<uint8>(Chunk>>16),static_cast<uint8>(Chunk>>24)};
        Copy.insert(Copy.end(),Bytes.GetData(),Bytes.GetData()+Bytes.Num());
        const auto Result=Machine.MapMemory(static_cast<uint32>(Candidate),std::move(Copy),true);
        if(!Result.ok){Error=UTF8_TO_TCHAR(Result.message.c_str());return false;}
        Handle=static_cast<uint32>(Candidate)+8;return true;
    }
    Error=TEXT("Source resource virtual allocation space is exhausted");return false;
}

bool FFd2DosStory::BindShapeImages(fd2::SourceRuntimeContext& Source,fd2::ScriptVm& Machine,bool ReplaceExisting,bool& Hydrated,FString& Error) const
{
    Hydrated=false;
    if(!Source.State().field.Valid())return true;
    const int32 Map=Source.State().shapeResourceMap.value;
    const auto& Maps=Array(Database,TEXT("maps"));
    if(!Maps.IsValidIndex(Map) || Number(Maps[Map]->AsObject(),TEXT("id"))!=Map)
    {Error=TEXT("Source shape image map identity is absent");return false;}
    const int32 Chunk=Number(Object(Maps[Map]->AsObject(),TEXT("shape_controls_source")),TEXT("chunk"))-1;
    if(Chunk<0 || Chunk>=66 || (Chunk&1)){Error=TEXT("Source shape image pair is invalid");return false;}
    uint32 Previous=0,Base=0;uint8 Archive=0;int32 ExistingChunk=-1;
    const bool HadHandle=Source.ReadGlobal(0x3a5d,4,Previous).ok && Previous!=0;
    if(HadHandle)
    {
        if(!ResourceIdentity(Machine,Previous,Archive,ExistingChunk,Base) || Archive!='S' || (!ReplaceExisting && ExistingChunk!=Chunk))
        {Error=TEXT("Source3A5D does not identify its saved original shape image allocation");return false;}
        if(!ReplaceExisting)return true;
    }
    if(fd2::SourceHeapVm::Present(Machine))
    {Error=TEXT("Abstract DFD5 shape hydration needs its original E902 heap caller before replacement");return false;}
    TArray<uint8> Bytes;if(!ReadSourceChunk('S',Chunk,Bytes,Error))return false;
    if(HadHandle)
    {
        const auto Freed=Machine.UnmapMemory(Base);
        if(!Freed.ok){Error=UTF8_TO_TCHAR(Freed.message.c_str());return false;}
    }
    uint32 Handle=0;if(!MapSourceAllocation(Machine,'S',Chunk,Bytes,Handle,Error))return false;
    Source.BindGlobal(0x3a5d,4,Handle);Hydrated=true;
    // Abstract DFD5 materialization/legacy idle hydration does not claim to
    // execute a new E902 call or overwrite its last-archive-length3BFF global.
    return true;
}

bool FFd2DosStory::ReadSourcePalette(const fd2::SourceRuntimeContext& Source,const fd2::ScriptVm& Machine,
                                      TArray<FColor>& Colors,uint32& Pointer,FString& Error) const
{
    if(!Source.ReadGlobal(0x3a65,4,Pointer).ok || !Pointer)
    {Error=TEXT("Source3A65 palette pointer is unbound");return false;}
    const fd2::VmMemoryRegion* Found=nullptr;
    for(const auto& Region:Machine.State().memory)
        if(Pointer>=Region.address && static_cast<uint64>(Pointer)+768<=static_cast<uint64>(Region.address)+Region.bytes.size())
        {Found=&Region;break;}
    if(!Found){Error=TEXT("Source3A65 palette leaves its live allocation");return false;}
    const size_t Offset=Pointer-Found->address;Colors.Reset();Colors.Reserve(256);
    for(size_t I=0;I<768;++I)
        if(!Found->initialized[Offset+I] || Found->bytes[Offset+I]>63)
        {Error=TEXT("Source palette contains uninitialized or non-DAC6 bytes");return false;}
    for(size_t I=0;I<256;++I)
        Colors.Add(FColor(Found->bytes[Offset+I*3]<<2,Found->bytes[Offset+I*3+1]<<2,Found->bytes[Offset+I*3+2]<<2,255));
    return true;
}

bool FFd2DosStory::BindSourcePalette(fd2::SourceRuntimeContext& Source,fd2::ScriptVm& Machine,
                                    bool& Hydrated,FString& Error) const
{
    Hydrated=false;uint32 Pointer=0;
    if(!Source.ReadGlobal(0x3a65,4,Pointer).ok)
    {
        // Actual new-game caller23628..2363D loads FDOTHER0 before B0. Older
        // idle host snapshots used that same palette but omitted its pointer.
        if(Source.State().active || Machine.State().yielded || Machine.State().faulted)
        {Error=TEXT("Missing source palette can only be bound before startup or at a strict idle restore");return false;}
        TArray<uint8> Bytes;
        if(!ReadSourceChunk('O',0,Bytes,Error) || !MapSourceAllocation(Machine,'O',0,Bytes,Pointer,Error))return false;
        Source.BindGlobal(0x3a65,4,Pointer);Hydrated=true;
    }
    TArray<FColor> Colors;return ReadSourcePalette(Source,Machine,Colors,Pointer,Error);
}

bool FFd2DosStory::CaptureSourcePalette(FString& Error)
{return ReadSourcePalette(Context,Vm,SourcePaletteBase,SourcePalettePointer,Error);}

bool FFd2DosStory::FreeSourceResource(uint32 Handle,FString& Error)
{
    if(!Handle)return true;
    if(fd2::SourceHeapVm::Present(Vm))
    {
        if(!FlushSourceMemory(Error))return false;
        const auto Freed=fd2::SourceHeapVm::Release(Vm,Handle);
        if(!Freed.ok)Error=UTF8_TO_TCHAR(Freed.message.c_str());return Freed.ok;
    }
    if(FFd2DosSourceRaster::IsHeapAllocation(Vm,Handle))return FFd2DosSourceRaster::Release(Vm,Handle,Error);
    uint8 Archive=0;int32 Chunk=-1;uint32 Base=0;
    if(!ResourceIdentity(Vm,Handle,Archive,Chunk,Base))
    {Error=TEXT("Source free does not reference a live exported allocation");return false;}
    const auto Result=Vm.UnmapMemory(Base);
    if(!Result.ok)Error=UTF8_TO_TCHAR(Result.message.c_str());
    return Result.ok;
}

bool FFd2DosStory::LoadSourceResource(uint32 Filename,uint32 Previous,int32 Chunk,uint32& Handle,FString& Error)
{
    // All three literals are proven Object2 LE operands containing these names.
    const uint8 Archive=Filename==0x1a4d?'O':Filename==0x1a65?'S':Filename==0x1a59?'L':
        Filename==0x2495?'A':Filename==0x24a0?'T':Filename==0x1a70?'D':
        fd2::SourceHeapVm::Present(Vm)&&Filename==0x1a43?'X':
        fd2::SourceHeapVm::Present(Vm)&&Filename==0x1a79?'M':0;
    if(fd2::SourceHeapVm::Present(Vm))
    {
        if(!FlushSourceMemory(Error))return false;
        TGuardValue<bool> OwnerScope(SourceHeapLoading,true);
        uint32 OwnedGlobal=0,OldOwner=0;const bool Cells=Archive=='L'&&Chunk%3==0,Shapes=Archive=='S'&&(Chunk&1);
        if(Cells||Shapes){const uint32 G=Cells?0x3a51:0x3a69;
            if(ReadGlobal(G,OldOwner)&&Previous==OldOwner&&Context.State().field.Valid())OwnedGlobal=G;}
        if(!LoadHeapArchive(Archive,Chunk,Previous,Handle,Error))return false;
        if(OwnedGlobal){
            const auto Replaced=Cells?Context.ReplaceFieldCells(fd2::MapId(Chunk/3)):Context.ReplaceShapeControls(fd2::MapId(Chunk/2));
            if(!Replaced.ok){Error=UTF8_TO_TCHAR(Replaced.message.c_str());return false;}
            const auto Bound=Context.BindSourceMemoryPointer(OwnedGlobal,Handle);
            if(!Bound.ok){Error=UTF8_TO_TCHAR(Bound.message.c_str());return false;}
        }
        return true;
    }
    TArray<uint8> Bytes;if(!ReadSourceChunk(Archive,Chunk,Bytes,Error))return false;
    if(Archive=='L' || (Archive=='S' && (Chunk&1)))
    {
        const bool Field=Archive=='L';const int32 Map=Field?Chunk/3:Chunk/2;
        const uint32 Global=Field?0x3a51:0x3a69,Expected=Field?fd2::SourceRuntimeContext::CellBuffer:fd2::SourceRuntimeContext::ShapeBuffer;
        uint32 Existing=0;
        if((Field && Chunk%3!=0) || !ReadGlobal(Global,Existing) || Existing!=Previous || Previous!=Expected)
        {Error=TEXT("Source E902 field/control replacement is not its current owned buffer");return false;}
        const fd2::SourceFieldData* Target=nullptr;
        for(const auto& F:RuntimeData.fields)if(F.map.value==Map){Target=&F;break;}
        if(!Target){Error=TEXT("Source replacement map resource is absent");return false;}
        const auto& ExpectedBytes=Field?Target->cells:Target->shapeControls;
        if(ExpectedBytes.size()!=static_cast<size_t>(Bytes.Num()) || !std::equal(ExpectedBytes.begin(),ExpectedBytes.end(),Bytes.GetData()))
        {Error=TEXT("Source replacement binding differs from the exact archive payload");return false;}
        const auto Result=Field?Context.ReplaceFieldCells(fd2::MapId(Map)):Context.ReplaceShapeControls(fd2::MapId(Map));
        if(!Result.ok){Error=UTF8_TO_TCHAR(Result.message.c_str());return false;}
        Handle=Expected;SetGlobal(0x3bff,Bytes.Num());return true;
    }
    if(Previous && !FreeSourceResource(Previous,Error))return false;
    if(!MapSourceAllocation(Vm,Archive,Chunk,Bytes,Handle,Error))return false;
    SetGlobal(0x3bff,Bytes.Num());return true;
}

bool FFd2DosStory::QueueSourceFrame(uint32 Handle,int32 Frame,uint32 Destination,int32 Stride,int32 Override,FString& Error)
{
    const int32 Chunk=ResourceChunk(Handle);
    if(Chunk<0 || Frame<0 || Stride!=320 || Destination<0xa0000 || Destination>=0xafa00 || Override< -1 || Override>255)
    {Error=TEXT("Unbound source2C2E7 allocation, VGA destination, stride or palette operation");return false;}
    fd2::SourceHeapRegion Payload;
    if(fd2::SourceHeapVm::Present(Vm))
    {
        fd2::SourceHeapAllocation Identity;
        auto Result=fd2::SourceHeapVm::Allocation(Vm,Handle,Identity);
        if(Result.ok)Result=fd2::SourceHeapVm::Snapshot(Vm,Handle,Identity.length,Payload);
        if(!Result.ok){Error=UTF8_TO_TCHAR(Result.message.c_str());return false;}
    }
    else
    {
        const fd2::VmMemoryRegion* Region=nullptr;size_t Header=0;
        for(const auto& Value:Vm.State().memory)
            if(Value.address==Handle || Value.address+8==Handle){Region=&Value;Header=Handle-Value.address;break;}
        if(!Region || Region->bytes.size()<Header+8){Error=TEXT("Source2C2E7 allocation has no frame table");return false;}
        Payload.address=Handle;Payload.bytes.assign(Region->bytes.begin()+Header,Region->bytes.end());
        Payload.known.assign(Region->initialized.begin()+Header,Region->initialized.end());
    }
    const std::span<const uint8> Raw(Payload.bytes);
    bool KnownReads=true;
    auto Byte=[&](size_t At)->uint8
    {if(At>=Raw.size() || !Payload.known[At]){KnownReads=false;return 0;}return Raw[At];};
    auto U16=[&](size_t At)->uint32{return static_cast<uint32>(Byte(At))|(static_cast<uint32>(Byte(At+1))<<8);};
    auto U32=[&](size_t At)->uint32{return U16(At)|(U16(At+2)<<16);};
    if(static_cast<uint32>(Frame)>=U16(0) || 12ull+Frame*4>Raw.size())
    {Error=TEXT("Source2C2E7 frame index leaves its raw offset table");return false;}
    const uint32 Offset=U32(8+Frame*4);
    if(static_cast<uint64>(Offset)+13>Raw.size())
    {Error=TEXT("Source2C2E7 frame header leaves its allocated raw resource");return false;}
    const uint32 X=U16(Offset),Y=U16(Offset+2),Width=U16(Offset+9),Height=U16(Offset+11);
    if(!Width||!Height||Width>4096||Height>4096)
    {Error=TEXT("Source2C2E7 frame has invalid original dimensions");return false;}
    FScreenBlit Blit;Blit.Chunk=Chunk;Blit.Frame=Frame;
    Blit.Position={static_cast<int32>((Destination-0xa0000)%320+X),static_cast<int32>((Destination-0xa0000)/320+Y)};
    Blit.Size={static_cast<int32>(Width),static_cast<int32>(Height)};Blit.Override=Override;
    const int32 Count=Width*Height;Blit.Indices.Reserve(Count);Blit.Coverage.Reserve(Count);
    size_t At=Offset+13;
    while(Blit.Indices.Num()<Count)
    {
        if(At>=Raw.size()){Error=TEXT("Truncated source4C0D5 command stream");return false;}
        const uint8 Op=Byte(At++);const int32 Run=(Op&63)+1,Mode=Op&192,Written=Mode==64?Run*2:Run;
        if(Written>Count-Blit.Indices.Num() || (Mode==128 && At+Run>Raw.size()) || ((Mode==0||Mode==64)&&At>=Raw.size()))
        {Error=TEXT("Source4C0D5 command leaves the original image bounds");return false;}
        const uint8 Color=(Mode==0||Mode==64)?Byte(At++):0;
        for(int32 I=0;I<Run;++I)
        {
            if(Mode==64){Blit.Indices.Add(0);Blit.Coverage.Add(0);}
            Blit.Indices.Add(Mode==128?Byte(At++):Color);
            Blit.Coverage.Add(Mode==192?0:255);
        }
    }
    if(!KnownReads){Error=TEXT("Source frame reads an uninitialized heap byte");return false;}
    if(DirectVgaActive)
    {
        for(int32 Row=0;Row<Blit.Size.Y;++Row)for(int32 Column=0;Column<Blit.Size.X;++Column)
        {
            const int32 PixelAt=Row*Blit.Size.X+Column;
            if(!Blit.Coverage[PixelAt])continue;
            const int64 Address=0xa0000ll+(Blit.Position.Y+Row)*320ll+Blit.Position.X+Column;
            if(Address<0xa0000 || Address>=0xafa00 || !Vm.WriteMemory(static_cast<uint32>(Address),1,Blit.Override<0?Blit.Indices[PixelAt]:Blit.Override))
            {Error=TEXT("Source direct-VGA frame write leaves its live framebuffer");return false;}
        }
    }
    else ScreenBlits.Add(MoveTemp(Blit));
    ++View.Revision;return true;
}

bool FFd2DosStory::QueueDeathSweep(FString& Error)
{
    uint32 Count=0;
    if(!ReadGlobal(0x3beb,Count) || Count>96){Error=TEXT("Source death sweep has no valid unit count");return false;}
    Death={};
    for(uint32 Slot=0;Slot<Count;++Slot)
    {
        uint32 Hp=0,Flags=0,X=0,Y=0; const uint32 Base=fd2::SourceRuntimeContext::UnitBuffer+Slot*80;
        if(ReadMemory(Base+0x40,2,Hp)!=fd2::VmMemoryResult::Handled || ReadMemory(Base+5,1,Flags)!=fd2::VmMemoryResult::Handled ||
           ReadMemory(Base,1,X)!=fd2::VmMemoryResult::Handled || ReadMemory(Base+1,1,Y)!=fd2::VmMemoryResult::Handled)
        {Error=TEXT("Source death sweep reads an unbound unit");return false;}
        fd2::Number FullHp=Hp;ReadProgressionNumber(Base+0x40,2,FullHp);
        if(FullHp)continue;
        Death.ZeroHpSlots.Add(Slot);
        if(Flags&1)continue;
        Death.RotatingSlots.Add(Slot);
        // Original1A87/1A8B initialized13/8. The scan includes the one-cell
        // icon margin around the312x192 field, as inFF28.
        if(static_cast<int32>(X)>=View.CameraCell.X-1 && static_cast<int32>(X)<=View.CameraCell.X+13 &&
           static_cast<int32>(Y)>=View.CameraCell.Y-1 && static_cast<int32>(Y)<=View.CameraCell.Y+9)
            Death.EffectPositions.Add({4+(static_cast<int32>(X)-1-View.CameraCell.X)*24,
                                      4+(static_cast<int32>(Y)-1-View.CameraCell.Y)*24-6});
    }
    if(Death.EffectPositions.IsEmpty())
    {
        for(const int32 Slot:Death.ZeroHpSlots)
            if(WriteMemory(fd2::SourceRuntimeContext::UnitBuffer+Slot*80+5,1,1)!=fd2::VmMemoryResult::Handled)
            {Error=TEXT("Source death sweep cannot set original flags");return false;}
        RefreshActorsFromCore();return true;
    }
    Death.Active=true;
    FTimedAction Action;Action.Kind=EAction::Death;Action.Duration=25*BiosTick;
    Actions.Add(Action);return true;
}

bool FFd2DosStory::AppendAniFrames(int32 Chunk,int32 DelayMilliseconds,FString& Error)
{
    const auto& Entries=Array(Database,TEXT("ani"));
    if(!Entries.IsValidIndex(Chunk) || DelayMilliseconds<0 || Number(Entries[Chunk]->AsObject(),TEXT("id"))!=Chunk)
    {Error=TEXT("Source1DB69 ANI index or millisecond delay is invalid");return false;}
    const auto& Frames=Array(Entries[Chunk]->AsObject(),TEXT("frames"));
    if(Frames.IsEmpty()){Error=TEXT("Source ANI has no decoded original frames");return false;}
    for(int32 Index=0;Index<Frames.Num();++Index)
    {
        const auto Record=Frames[Index]->AsObject();FMovieStep Step;
        Step.Image=String(Record,TEXT("image_key"));Step.AniChunk=Chunk;Step.AniFrame=Index;Step.ReadAniFrame=true;
        Step.Duration=DelayMilliseconds/1000.;Step.PaletteMode=1;Step.PaletteWrite=!Array(Record,TEXT("palette_commands")).IsEmpty();
        if(Step.Image!=FString::Printf(TEXT("ani/%d/%03d"),Chunk,Index) ||
           !Record->TryGetBoolField(TEXT("palette_initialized"),Step.PaletteInitialized) ||
           Number(Record,TEXT("written_pixels"))<0 || Number(Record,TEXT("written_pixels"))>64000)
        {Error=TEXT("Source ANI frame identity or cumulative write metadata is invalid");return false;}
        Movie.Frames.Add(std::move(Step));
    }
    return true;
}

bool FFd2DosStory::QueueAni(int32 Chunk,int32 DelayMilliseconds,bool AllowSkip,FString& Error)
{
    Movie={};Movie.AllowSkip=AllowSkip;
    if(EndingRasterActive)
    {
        bool Captured=false;
        for(const auto& Region:Vm.State().memory)if(Region.address==0xa0000 && Region.bytes.size()==64000)
        {
            if(std::any_of(Region.initialized.begin(),Region.initialized.end(),[](uint8 Value){return Value==0;}))
            {Error=TEXT("ANI reads VGA before the original source has initialized the full frame");return false;}
            Movie.InitialPixels.Append(Region.bytes.data(),Region.bytes.size());Movie.BaselinePixels=Movie.InitialPixels;
            Movie.InitialPalette=DirectVgaPalette.Num()==256?DirectVgaPalette:SourcePaletteBase;Captured=true;break;
        }
        if(!Captured){Error=TEXT("Ending ANI has no live source VGA to preserve");return false;}
    }
    if(!AppendAniFrames(Chunk,DelayMilliseconds,Error))return false;
    if(Chunk==1)
    {
        uint32 Mode=0;
        if(!ReadGlobal(0x4133,Mode) || !LoadSourceResource(0x1a4d,0,78,Movie.SoundHandle,Error))
        {if(Error.IsEmpty())Error=TEXT("Source ANI1 sound mode is unavailable");return false;}
        Movie.SoundAllowed=Mode==0;
    }
    Movie.PrefixBlits=MoveTemp(ScreenBlits);ScreenBlits.Reset();
    View.CurrentTextTokens.Reset();View.DialogVisible=false;
    FTimedAction Action;Action.Kind=EAction::Movie;
    for(const auto& Step:Movie.Frames)Action.Duration+=Step.Duration;
    Actions.Add(Action);return true;
}

bool FFd2DosStory::QueueCastleMovie(FString& Error)
{
    // Original21A7E: camera(14,8), fixed frame0 backdrop, frames1..68,
    // ANI0 at15ms, master+63/100ms/master+0/500ms, frames69..100.
    View.CursorCell+=FIntPoint(14,8)-View.CameraCell;
    AdvanceIconClock(FMath::Abs(14-View.CameraCell.X)+FMath::Abs(8-View.CameraCell.Y));
    View.CameraCell={14,8};SetGlobal(0x1a83,0);PushSourcePresentation();
    Movie={};Movie.RestoreFieldAtEnd=true;
    if(!LoadSourceResource(0x1a4d,0,34,Movie.ResourceHandle,Error))return false;
    const FArray* Frames=nullptr;
    for(const auto& Value:Array(Database,TEXT("ui_animations")))
        if(Number(Value->AsObject(),TEXT("chunk"))==34){Frames=&Array(Value->AsObject(),TEXT("frames"));break;}
    if(!Frames || Frames->Num()!=101){Error=TEXT("Source21A7E requires the exact101 FDOTHER34 frames");return false;}
    Movie.BaselineImage=String((*Frames)[0]->AsObject(),TEXT("image_key"));
    Movie.BaselinePosition={Number((*Frames)[0]->AsObject(),TEXT("x")),Number((*Frames)[0]->AsObject(),TEXT("y"))};
    auto AddFrame=[&](int32 Index,bool Cycle,int32 PaletteMode)
    {
        const auto Record=(*Frames)[Index]->AsObject();FMovieStep Step;
        Step.Image=String(Record,TEXT("image_key"));Step.Position={Number(Record,TEXT("x")),Number(Record,TEXT("y"))};
        Step.RestoreBaseline=true;Step.PaletteCycle=Cycle;Step.PaletteMode=PaletteMode;Step.Duration=3*BiosTick;
        Movie.Frames.Add(std::move(Step));
    };
    for(int32 Frame=1;Frame<69;++Frame)AddFrame(Frame,true,0);
    if(!AppendAniFrames(0,15,Error))return false;
    FMovieStep Hold=Movie.Frames.Last();Hold.ReadAniFrame=false;Hold.Duration=.1;Hold.PaletteMode=2;Hold.PaletteAdd=63;Hold.PaletteWrite=true;Movie.Frames.Add(Hold);
    Hold.Duration=.5;Hold.PaletteAdd=0;Movie.Frames.Add(Hold);
    for(int32 Frame=69;Frame<101;++Frame)AddFrame(Frame,false,2);
    Movie.PrefixBlits=MoveTemp(ScreenBlits);ScreenBlits.Reset();
    View.CurrentTextTokens.Reset();View.DialogVisible=false;
    FTimedAction Action;Action.Kind=EAction::Movie;for(const auto& Step:Movie.Frames)Action.Duration+=Step.Duration;
    Actions.Add(Action);return true;
}

bool FFd2DosStory::FinishMovie(FString& Error)
{
    if(EndingRasterActive)
    {
        if(!RasterAssets){Error=TEXT("Ending ANI requires the live renderer resource provider before returning");return false;}
        FFd2IndexedCanvas Frame;Frame.SetPalette(SourcePaletteBase);
        DrawSourceMovie(*RasterAssets,Frame);
        if(View.Faulted){Error=View.Error;return false;}
        // A slow host frame can reach RET without an intervening paint. Sample
        // the exact final decoded frame now, before the caller reads VGA again.
        for(int32 I=0;I<Frame.Pixels().Num();++I)
            if(!Vm.WriteMemory(0xa0000+I,1,Frame.Pixels()[I]))
            {Error=TEXT("Ending ANI cannot commit its original final VGA frame");return false;}
        DirectVgaPalette=Frame.PaletteColors();DirectVgaPaletteRevision=View.PaletteWriteRevision;DirectVgaActive=true;
    }
    if(!CloseMovieAni(Error))return false;
    Movie.Active=false;
    if(Movie.ResourceHandle)
    {
        if(!FreeSourceResource(Movie.ResourceHandle,Error))return false;
        Movie.ResourceHandle=0;
    }
    if(Movie.RestoreFieldAtEnd)AdvanceIconClock(); // actual shared202FF -> F3F4(0)
    return true;
}

bool FFd2DosStory::QueueScreenShake(int32 Count,FString& Error)
{
    if(View.CameraPixelOffset!=FVector2D::ZeroVector)
    {Error=TEXT("Source22295 requires its original whole-cell camera");return false;}
    FFd2IndexedCanvas SourceFrame;
    if(SourceFieldDraw)
    {if(!PrepareSourceShakeSurface(SourceFrame,Error))return false;}
    else
    {
        AdvanceIconClock(); // non-rendering host retains original clock call
        ++View.PaletteCycleRevision;View.PaletteCycleInterval=0.;View.PaletteCycleLastCallSeconds=SourceExecutionSeconds;
    }
    if(Count<=0)return true; // original signed loop still performed the initial redraw
    Shake={};Shake.Active=Shake.HoldFrame=true;Shake.Count=Count;
    if(SourceFieldDraw)
    {
        Shake.SourcePixels.SetNumUninitialized(312*193);
        for(int32 Y=0;Y<193;++Y)
            FMemory::Memcpy(Shake.SourcePixels.GetData()+Y*312,SourceFrame.Pixels().GetData()+(Y+4)*320+4,312);
    }
    FTimedAction Action;Action.Kind=EAction::ScreenShake;Action.Duration=Count*.02;Actions.Add(Action);return true;
}

bool FFd2DosStory::ValidateShakeExtraRow(FFd2DosAssets& Assets,FString& Error) const
{
    // Original F636 draws13x9 tiles, but its optional background copy remains
    //192px high. Only claim the193rd row where actual tile writes cover it.
    const auto& Source=Context.State();uint32 Width=0;
    const auto Read=Context.ReadGlobal(0x3ac1,4,Width);
    if(!Read.ok || !Width || Source.field.value!=View.CurrentMap)
    {Error=TEXT("Source22295 extra row has no current original field width");return false;}
    const int32 Y=View.CameraCell.Y+8;
    for(int32 X=View.CameraCell.X;X<View.CameraCell.X+13;++X)
    {
        if(X<0 || Y<0 || X>=static_cast<int32>(Width))
        {Error=TEXT("Source22295 extra row leaves the original field");return false;}
        const int64 At=4+(static_cast<int64>(Y)*Width+X)*4;
        if(At+3>=static_cast<int64>(Source.cells.size()))
        {Error=TEXT("Source22295 extra row leaves the current source cell allocation");return false;}
        const int32 Tile=Source.cells[At]|((Source.cells[At+1]&3)<<8);
        if(static_cast<size_t>(Tile*4)>=Source.shapeControls.size())
        {Error=TEXT("Source22295 extra row has no source shape control");return false;}
        const uint8 Flags=Source.shapeControls[Tile*4];
        const int32 Second=(Flags&8)?2:((Flags&(16|4))?1:0);
        for(int32 Candidate:{Tile,Tile+Second})
        {
            const auto* Image=Assets.Image(FString::Printf(TEXT("tiles/%02d/%03d"),Source.shapeResourceMap.value,Candidate));
            if(!Image || Image->Width!=24 || Image->Height<1 || Image->Indices.Num()<24)
            {Error=TEXT("Source22295 extra row lacks an original24px tile");return false;}
            for(int32 Pixel=0;Pixel<24;++Pixel)
                if(Image->Coverage.Num() && (!Image->Coverage.IsValidIndex(Pixel)||!Image->Coverage[Pixel]))
                {Error=TEXT("Source22295 extra row needs unbound retained offscreen background bytes");return false;}
        }
    }
    return true;
}

void FFd2DosStory::DrawScreenShake(FFd2DosAssets& Assets,FFd2IndexedCanvas& Canvas)
{
    if(!Shake.HoldFrame || View.Faulted)return;
    if(Shake.SourcePixels.IsEmpty())
    {
        FString Error;if(!ValidateShakeExtraRow(Assets,Error)){Fail(Error);return;}
        if(Canvas.Pixels().Num()!=320*200){Fail(TEXT("Source22295 needs its original320x200 canvas"));return;}
        Shake.SourcePixels.SetNumUninitialized(312*193);
        for(int32 Y=0;Y<193;++Y)
            FMemory::Memcpy(Shake.SourcePixels.GetData()+Y*312,Canvas.Pixels().GetData()+(Y+4)*320+4,312);
    }
    const int32 Offset=Shake.Frame&1;
    for(int32 Y=0;Y<192;++Y)for(int32 X=0;X<312;++X)
        Canvas.Pixel(X+4,Y+4,Shake.SourcePixels[(Y+Offset)*312+X]);
}

bool FFd2DosStory::QueueBeam(FIntPoint Center,int32 Radius,int32 RadiusStep,FString& Error)
{
    if(Radius<=0 || RadiusStep<0 || static_cast<int64>(Radius)+8ll*RadiusStep>32767)
    {Error=TEXT("Source21D60 beam radius is outside its audited positive integer range");return false;}
    if(!RasterAssets || !SourceFieldRead || !SourceFieldDraw || !SourceFieldCopy)
    {Error=TEXT("Original21D60 requires the bound field drawing consumers");return false;}
    uint32 Handle=0;
    SetGlobal(0x3b13,0);if(!LoadSourceResource(0x1a4d,0,80,Handle,Error))return false;
    SetGlobal(0x3b13,Handle);
    if(!PrepareBeamSurface(Center,Radius,RadiusStep,Error))return false;
    //21DCD follows the temporary's F636 preparation. Resolve the actual live
    //bank through the same231DE gates and raw sample consumer as other calls.
    if(!RequestSourceSample(Handle,11,1,0,Error) || !PresentBeamFrame(0,SourceExecutionSeconds,Error))return false;
    FTimedAction Action;Action.Kind=EAction::Beam;Action.Duration=9*.005+.5+32*.004;Actions.Add(Action);return true;
}

bool FFd2DosStory::QueueUnitFlash(int32 ColorTableIndex,int32 Count,uint32 Slots,FString& Error)
{
    //19A22 reads its source30-byte color table, but4B86F actually selects its
    //stride argument's low byte as the override color:456 -> C8. Retain that
    //observed original parameter offset instead of repairing its apparent intent.
    uint32 Phase=0,SoundHandle=0;
    if(ColorTableIndex<0 || ColorTableIndex>=30 || Count<0 || Count>96 ||
       !ReadGlobal(0x3c0b,Phase) || Phase>3 || !ReadGlobal(0x3b13,SoundHandle))
    {Error=TEXT("Source19A22 color-table, icon phase, or sound globals are unbound");return false;}
    bool SoundAllowed=false;const auto Gate=Context.ReadSourceSampleGate(SoundAllowed);
    if(!Gate.ok){Error=UTF8_TO_TCHAR(Gate.message.c_str());return false;}
    UnitFlash={};UnitFlash.Active=true;
    for(int32 Index=0;Index<Count;++Index)
    {
        uint32 Slot=0;if(!Vm.ReadMemory(Slots+Index,1,Slot)){Error=TEXT("Source19A22 actor list is unbound");return false;}
        const auto* Unit=Actor(Slot);if(!Unit){Error=TEXT("Source19A22 actor is absent");return false;}
        UnitFlash.FlashSlots.AddUnique(static_cast<int32>(Slot));
        const int32 X=Unit->Cell.X-View.CameraCell.X,Y=Unit->Cell.Y-View.CameraCell.Y;
        if(X< -1 || X>13 || Y< -1 || Y>9)continue;
        const int32 Icon=SourceFieldIconResource(Slot);
        if(Icon<0){Error=TEXT("Source19A22 actor references an unbound E761 icon cache slot");return false;}
        FUnitFlashSprite Sprite;Sprite.Image=FString::Printf(TEXT("icons/%04d"),Icon*12+(Phase==3?2:Phase));
        Sprite.Position={4+X*24,4+Y*24-6};UnitFlash.Sprites.Add(std::move(Sprite));
    }
    if(SoundAllowed && !RequestSourceSample(SoundHandle,1,1,0,Error))return false;
    FTimedAction Action;Action.Kind=EAction::UnitFlash;Action.Duration=10*BiosTick;Actions.Add(Action);return true;
}

bool FFd2DosStory::NextTextPage(FString& Error)
{
    View.AwaitingConfirmation=false; View.WaitArrow=false; View.TextPrinting=false;
    auto NewLine=[&]() -> bool
    {
        uint32 PortraitPointer=0; ReadGlobal(0x3c67,PortraitPointer);
        if (TextLine==3 && (PortraitPointer==0x728 || PortraitPointer==0x9017))
        {
            if(DialogueOwnsVga && !ScrollSourceDialogue(Error))return false;
            if(ExternalUiTextActive && !ScrollExternalPixels(Error))return false;
            const int32 End=View.CurrentTextTokens.Find(0xfffe);
            if (End==INDEX_NONE) View.CurrentTextTokens.Reset(); else View.CurrentTextTokens.RemoveAt(0,End+1);
            --TextLine; ++TextScrollRows;
        }
        View.CurrentTextTokens.Add(0xfffe); ++TextLine; TextColumn=0;
        TextWritePointer=0xa0000+View.TextPosition.Y*320+View.TextPosition.X+TextLine*320*View.TextLineAdvance;
        return true;
    };
    while (TextCursor<Text.Num())
    {
        const int32 Token=Text[TextCursor];
        if (Token>=0xffec && Token<=0xffef)
        {
            if (TextOwnsBox)
            { TextResetOnResume=true; return SetPortraitFrame(0,Error) && BeginTextWait(false,Error); }
            if (TextCursor+1>=Text.Num()) { Error=TEXT("Truncated FDTXT speaker marker"); return false; }
            TextCursor+=2; View.SpeakerIdentity=Text[TextCursor-1];
            View.SpeakerUsesRuntimeSlot=Token==0xffec || Token==0xffed;
            View.DialogTop=View.PortraitRight=Token==0xffed || Token==0xffef;
            if (View.SpeakerUsesRuntimeSlot)
            {
                const auto* A=Actor(View.SpeakerIdentity);
                if (!A) { Error=FString::Printf(TEXT("FDTXT runtime speaker %d is absent"),View.SpeakerIdentity); return false; }
                View.SpeakerPortrait=A->Form;
            }
            else
            {
                // Original103A8 searches immutable identity+8, choosing the first
                // living field record, otherwise its last field/party match.
                // If a chapter clears before a scheduled reinforcement spawns
                // (e.g. Ch13 Turn-4 Hawat cid=3 in A_outro[12] FDTXT 13:9),
                // resolve its unspawned chapter prototype or named portrait.
                const FFd2DosStoryActor* Match=nullptr;
                for(const auto& A:View.Actors) if(A.SourceIdentityByte8==View.SpeakerIdentity)
                { Match=&A; if(!A.Dead)break; }
                View.SpeakerPortrait=Match?Match->Form:-1;
                if(!Match)for(const auto& U:Core->State().party)if(U.sourceIdentityByte8==View.SpeakerIdentity)View.SpeakerPortrait=U.form.value;
                if(View.SpeakerPortrait<0)
                {
                    for(const auto& Chapter:Core->Data().chapters)
                        if(Chapter.id==Core->State().chapter)
                        {
                            for(const auto& Spawn:Chapter.spawns)
                                if(Spawn.unit.sourceIdentityByte8==View.SpeakerIdentity)
                                { View.SpeakerPortrait=Spawn.unit.form.value; break; }
                            break;
                        }
                }
                if(Token==0xffef && View.SpeakerIdentity==39)View.SpeakerPortrait=39; // original138EA exception
                if(View.SpeakerPortrait<0 && View.SpeakerIdentity>=0 && View.SpeakerIdentity<32)
                    View.SpeakerPortrait=View.SpeakerIdentity;
                if(View.SpeakerPortrait<0)
                { Error=FString::Printf(TEXT("FDTXT character identity %d has no source record"),View.SpeakerIdentity); return false; }
            }
            View.PortraitFrame=0; View.PortraitMirrored=!View.PortraitRight;
            View.PortraitPosition={View.PortraitRight?232:8,View.DialogTop?5:115};
            View.TextPosition={View.PortraitRight?15:95,View.DialogTop?9:119}; View.TextWidth=208;
            SetGlobal(0x3c67,View.DialogTop?0x728:0x9017);
            TextOwnsBox=true; TextTimed=true; View.DialogVisible=true;
            View.CurrentTextTokens.Reset(); TextLine=TextColumn=TextScrollRows=0;
            TextWritePointer=0xa0000+View.TextPosition.Y*320+View.TextPosition.X;
            if(SourceDialogueEnabled())return BeginSourceDialogue(Error);
            continue;
        }
        ++TextCursor;
        if (Token==0xffff)
        {
            TextEnded=true;
            if(TextOwnsBox)return SetPortraitFrame(0,Error) && BeginTextWait(false,Error);
            TextActive=false; ++View.Revision; return true;
        }
        if(Token==0xfffe || Token==0xfffd)
        {
            if(!NewLine())return false;
            if(Token==0xfffd){TextTimed=true;return SetPortraitFrame(0,Error) && BeginTextWait(true,Error);}
            continue;
        }
        // Original13BA7..13BC7 draws each glyph then adds16 to the pointer;
        // it imposes no13-column box limit. FDTXT10/4 and23/12 contain real
        //14/15-glyph rows. Only the source newline/control advances a row.
        if(Token<0 || (Token>=1824 && !(Core && Core->IsEasy() && Fd2DosEasyItems::GlyphRows(Token))))
        { Error=FString::Printf(TEXT("Unbound FDTXT control: 0x%x"),Token); return false; }
        if(DialogueOwnsVga && !PaintSourceDialogueGlyph(Token,TextWritePointer,Error))return false;
        if(ExternalUiTextActive && !PaintExternalGlyph(Token,TextWritePointer,Error))return false;
        View.CurrentTextTokens.Add(Token); ++TextColumn; TextWritePointer+=16; ++View.Revision;
        if(TextSkipKeyPending)TextTimed=false; // source13BCE DD68 peeks without consuming
        if(TextTimed)return TextGlyphDelay(Error);
    }
    Error=TEXT("FDTXT ended without its source terminator"); return false;
}

bool FFd2DosStory::OwnsCall(uint32 Address) const
{
    if(EndingRasterActive)
    {
        // These original helpers run in the same source stack. Only the leaf
        // memory consumers and real-time waits are replaced by native hosts.
        if(Address==0x136cc || Address==0x13ca1 || Address==0x16cb3 || Address==0x2c2e7)return false;
        if(Address==0x4c0d5 || Address==0x4c347 || Address==0x4c379 || Address==0x4c453 ||
           Address==0x4c4c2 || Address==0x35271 || Address==0x3529d || Address==0xdd68)return true;
    }
    if(EndingDomainMounted && Address==0x347b6)return true;
    switch (Address)
    {
        case 0x34777: case 0xdfd5: case 0x1dd22: case 0x10d25: case 0x10db2:
        case 0x108cd: case 0x136cc: case 0x35052: case 0x230bf:
        case 0x1709b: case 0x16f2d: case 0x1907a:
        case 0x1cc6d: case 0xe296: case 0x300e1: case 0xe9ed:
        case 0x300bd: case 0xf3f4: case 0x10c2c: case 0x104c3:
        case 0x4bac9: case 0x151f1: case 0x1cfca: case 0xf488: case 0xf53a: case 0x10c7e: case 0x10c5a: case 0x10432: case 0x1f99b: case 0xf9ab: case 0x16cb3: case 0x16e13: case 0x13ca1: case 0x1439f: case 0x1b2ad: case 0xe902: case 0x34eb6: case 0x2c2e7: case 0x2246a: case 0x2225c: case 0x22326: case 0x227d1: case 0x2279a: case 0x231de: case 0x2328d: case 0x1ac13: case 0x2b9f8: case 0x4b694: case 0x19a22: case 0x1db69: case 0x21a7e: case 0xdd9a: case 0x21d60: case 0x22295: case 0x1efe2:
            return true;
        default: return Context.OwnsCall(Address);
    }
}

void FFd2DosStory::RequestSourceSound(int32 Bank,int32 Sub,int32 LoopCount,bool Stop)
{
    bool Allowed=false;const auto Gate=Context.ReadSourceSampleGate(Allowed);
    if(!Gate.ok){Fail(UTF8_TO_TCHAR(Gate.message.c_str()));return;}
    if(!Allowed)return;
    View.SoundEffect=Bank;View.SoundSub=Sub;View.SoundLoopCount=LoopCount;View.SoundStop=Stop;
    View.SoundRaw=false;View.SoundChannel=0;View.SoundRawPcm.Reset();++View.SoundRevision;
}

bool FFd2DosStory::RequestSourceSample(uint32 Handle,int32 Sub,int32 LoopCount,int32 Channel,FString& Error)
{
    bool Allowed=false;const auto Gate=Context.ReadSourceSampleGate(Allowed);
    if(!Gate.ok){Error=UTF8_TO_TCHAR(Gate.message.c_str());return false;}
    if(!Allowed)return true;
    TArray<uint8> LegacySystemBytes;
    auto Read=[&](uint32 Address,uint32 Length,std::vector<uint8>& Bytes) -> fd2::SourceHeapResult
    {
        Bytes.clear();const uint64 End=static_cast<uint64>(Address)+Length;
        if(End>0x100000000ull)return {false,"Source sample range crosses the32-bit address boundary"};
        uint64 Position=Address;
        while(Position<End)
        {
            const fd2::VmMemoryRegion* Found=nullptr;
            for(const auto& Region:Vm.State().memory)
                if(Position>=Region.address && Position<static_cast<uint64>(Region.address)+Region.bytes.size())
                {Found=&Region;break;}
            if(!Found)
            {
                // Read-compatible old idle snapshots represented the permanent
                // startup FDOTHER31 handle symbolically. Its actual233AB load
                // is proven and never freed; this is not a retired-bank fallback.
                uint32 SystemHandle=0;
                if(Handle==0x5100001fu && Context.ReadGlobal(0x3eec,4,SystemHandle).ok && SystemHandle==Handle)
                {
                    FString LegacyError;
                    if(LegacySystemBytes.IsEmpty() && !ReadSourceChunk('O',31,LegacySystemBytes,LegacyError))
                        return {false,TCHAR_TO_UTF8(*LegacyError)};
                    if(Position>=Handle && End<=static_cast<uint64>(Handle)+LegacySystemBytes.Num())
                    {
                        const uint8* First=LegacySystemBytes.GetData()+(Position-Handle);
                        Bytes.insert(Bytes.end(),First,First+(End-Position));return {true,{}};
                    }
                }
                return {false,TCHAR_TO_UTF8(*FString::Printf(TEXT("Source sample reads unmapped memory at0x%08llX"),Position))};
            }
            const size_t Offset=static_cast<size_t>(Position-Found->address);
            const size_t Count=static_cast<size_t>(FMath::Min<uint64>(End-Position,Found->bytes.size()-Offset));
            for(size_t I=0;I<Count;++I)
                if(Offset+I>=Found->initialized.size() || !Found->initialized[Offset+I])
                    return {false,TCHAR_TO_UTF8(*FString::Printf(TEXT("Source sample reads unknown byte at0x%08llX"),Position+I))};
            Bytes.insert(Bytes.end(),Found->bytes.begin()+Offset,Found->bytes.begin()+Offset+Count);
            Position+=Count;
        }
        return {true,{}};
    };
    fd2::SourceSampleRead Sample;
    const auto Result=fd2::ResolveSourceSample(Read,true,Handle,Sub,static_cast<uint32>(LoopCount),Channel,Sample);
    // The source stops before inspecting offsets. Even an unknown-byte fault
    // publishes that selected-channel stop; never leave the previous voice on.
    View.SoundEffect=ResourceChunk(Handle);View.SoundSub=Sub;View.SoundLoopCount=LoopCount;
    View.SoundChannel=Channel;View.SoundRaw=true;View.SoundRawPcm.Reset();
    View.SoundStop=Sample.action!=fd2::SourceSampleAction::Start;
    if(Result.ok && Sample.action==fd2::SourceSampleAction::Start)
        View.SoundRawPcm.Append(Sample.pcm.data(),static_cast<int32>(Sample.pcm.size()));
    ++View.SoundRevision;
    if(!Result.ok)Error=UTF8_TO_TCHAR(Result.message.c_str());
    return Result.ok;
}

fd2::VmCallResult FFd2DosStory::Call(fd2::ScriptVm& Machine, const fd2::VmCall& C)
{
    PullSourcePresentation();
    View.SourcePc = C.callSite; View.Primitive = C.address; ++View.Revision;
    Actions.Reset(); ActionCursor = 0; ActionElapsed = 0.; ActionStarted = false;
    FString Error;
    auto Arg = [&](unsigned I, int32& Value) { uint32 V; if (!Machine.ReadArgument(I,V)) return false; Value = static_cast<int32>(V); return true; };
    int32 A = 0, B = 0;
    fd2::VmCallResult RasterResult;
    if(RunEndingRasterCall(Machine,C,RasterResult))return RasterResult;
    switch (C.address)
    {
        case 0x34777: // Watcom stack check: preserves EAX and returns with ret 4.
        { auto R = Done(); R.calleeStackCleanup = 4; return R; }
        case 0xdd9a:
        {
            uint32 Map=0;
            if(!ReadGlobal(0x3c03,Map) || Map>=static_cast<uint32>(Array(Database,TEXT("maps")).Num()))
                return Fault(TEXT("SourceDD9A background map is unavailable"));
            if(fd2::SourceHeapVm::Present(Vm)){
                if(!FlushSourceMemory(Error))return Fault(Error);
                TGuardValue<bool> OwnerScope(SourceHeapLoading,true);
                if(!LoadHeapBackground(Error))return Fault(Error);
                View.BackgroundResourceMap=Map;++View.BackgroundRevision;
                return Done();}
            View.BackgroundResourceMap=Map;++View.BackgroundRevision;
            // The field renderer owns the exact decoded background planes. No
            // tactical/control/actor state or old FDTXT3A79 handle is reloaded.
            return Done();
        }
        case 0x1dd22:
            if (!ReloadField(Error)) return Fault(Error);
            return Yield();
        case 0xdfd5:
            if(!Arg(0,A) || A!=30 || !LoadEndingField(Error))
                return Fault(Error.IsEmpty()?TEXT("Only the original direct ending DFD5(30) is bound"):Error);
            return Done();
        case 0x10d25:
        {
            if (!Arg(0,A) || !Arg(1,B)) return Fault(TEXT("camera arguments unavailable"));
            //10D3A..10DAE: move X to its target, then Y. Every cell invokes
            //F3F4(0) and4BAC9 before the next cell; there is no BIOS wait.
            SetGlobal(0x1a83,0);
            const auto Step=[&](FIntPoint Delta)
            {
                View.CameraCell+=Delta;View.CursorCell+=Delta;
                SetGlobal(0x3aa9,View.CameraCell.X);SetGlobal(0x3aad,View.CameraCell.Y);
                SetGlobal(0x3ab1,View.CursorCell.X);SetGlobal(0x3ab5,View.CursorCell.Y);
                if(SourceFieldDraw)
                {
                    FFd2IndexedCanvas Frame;
                    if(!RefreshSourceFieldSurface(192,true,Frame,Error))return false;
                    if(HasSourceHeap()&&!CopyDialogueFieldToVga(Error))return false;
                }
                else AdvanceIconClock(); // non-rendering source test host
                if(View.Faulted){Error=View.Error;return false;}
                TextSkipKeyPending=EndingKeyPending=false; // actual4BAC9 after the field copy
                return true;
            };
            while(View.CameraCell.X!=A)
                if(!Step({View.CameraCell.X<A?1:-1,0}))return Fault(Error);
            while(View.CameraCell.Y!=B)
                if(!Step({0,View.CameraCell.Y<B?1:-1}))return Fault(Error);
            return Done();
        }
        case 0x10db2:
            if(!Arg(0,A))return Fault(TEXT("drama argument unavailable"));
            if(SourceFieldDraw)
            {if(!BeginSourceDrama(A,Error))return Fault(Error);return SourceDrama.Active()?Yield():Done();}
            // A renderer-free component can inspect its old presentation queue.
            // Every rendered campaign uses the complete original caller above.
            if(!QueueDrama(A,Error))return Fault(Error);
            if(Actions.IsEmpty())AdvanceIconClock();
            return Actions.IsEmpty()?Done():Yield();
        case 0x108cd:
        {
            if (!Arg(0,A) || !Actor(A)) return Fault(TEXT("move-up references absent runtime slot"));
            if(SourceFieldDraw)
            {if(!BeginSourceStoryWalk(A,Error))return Fault(Error);return SourceStoryWalker.Active()?Yield():Done();}
            FTimedAction Action; Action.Kind = EAction::Move; Action.Duration = 6 * BiosTick;
            Action.Pairs.Add({A,2}); Action.FollowCameraUp = Actor(A)->Cell.Y - View.CameraCell.Y < 2 && View.CameraCell.Y != 0;
            Actions.Add(Action); return Yield();
        }
        case 0x136cc:
        {
            int32 Destination=0,Stride=0,Foreground=0,Shadow=0,Background=0,Pitch=0,Timed=0;
            uint32 MapHandle=0,SystemHandle=0; int32 Chunk=-1;
            if(!Arg(0,A)||!Arg(1,B)||!Arg(2,Destination)||!Arg(3,Stride)||!Arg(4,Foreground)||
               !Arg(5,Shadow)||!Arg(6,Background)||!Arg(7,Pitch)||!Arg(8,Timed)||Stride!=320)
                return Fault(TEXT("Unsupported source136CC arguments or framebuffer stride"));
            if(fd2::SourceHeapVm::Present(Vm)){
                fd2::SourceHeapAllocation TextAllocation;
                const auto Found=fd2::SourceHeapVm::Allocation(Vm,static_cast<uint32>(A),TextAllocation);
                if(Found.ok&&TextAllocation.kind==fd2::SourceAllocationKind::Archive&&TextAllocation.archive=='X')Chunk=TextAllocation.chunk;
            }else if(ReadGlobal(0x3a79,MapHandle)&&static_cast<uint32>(A)==MapHandle)Chunk=View.CurrentMap+1;
            else if(ReadGlobal(0x3a7d,SystemHandle)&&static_cast<uint32>(A)==SystemHandle)Chunk=0;
            if(Chunk<0)return Fault(TEXT("Source text handle does not identify a loaded FDTXT chunk"));
            if(!OpenText(Chunk,B,static_cast<uint32>(Destination),Foreground,Shadow,Background,Pitch,Timed!=0,Error))return Fault(Error);
            return View.TextPrinting||View.AwaitingConfirmation||SourceDialogueRunning()?Yield():TextReturn();
        }
        case 0x1709b:
            if(!BeginSourceChoice(1,-1,0,Error))return Fault(Error);
            return Yield();
        case 0x16f2d:
        {
            uint32 FieldPointer=0;if(!ReadGlobal(0x3a51,FieldPointer))return Fault(TEXT("Source confirmation close field pointer is unbound"));
            if(FieldPointer>1)AdvanceIconClock(); // one original16F6C, four copies have no wait
            ChoiceButtonsVisible=false;return Done();
        }
        case 0x1907a:
            if(!Arg(0,A)||!Arg(1,B)||!BeginSourceChoice(2,A,B,Error))return Fault(Error.IsEmpty()?TEXT("Source inventory choice arguments unavailable"):Error);
            return Yield();
        case 0x16cb3:
        {
            if(!Arg(0,A) || A<0 || A>=Array(Database,TEXT("portraits")).Num())return Fault(TEXT("System dialogue portrait is absent"));
            uint32 Position=0x9017;
            switch(A){case 128:Position=0x10bb;break;case 129:Position=0x6ab;break;case 130:Position=0xf63;break;case 131:Position=0x576;break;case 132:Position=0xe3c;break;}
            SetGlobal(0x3c67,Position); View.SpeakerPortrait=A; View.PortraitFrame=0;
            View.DialogVisible=true; View.DialogTop=View.PortraitRight=false; View.PortraitMirrored=true;
            View.PortraitPosition={static_cast<int32>(Position%320),static_cast<int32>(Position/320)};
            // Initial4C379 destination is the rightmost pixel of its first frame.
            View.PortraitPosition.X-=79;
            View.CurrentTextTokens.Reset(); TextOwnsBox=false; return Done();
        }
        case 0x16e13:
            View.DialogVisible=false; View.CurrentTextTokens.Reset(); View.SpeakerPortrait=-1;
            View.AwaitingConfirmation=View.TextPrinting=false; TextActive=false; AdvanceIconClock(); return Done();
        case 0x13ca1:
        {
            if(!Arg(0,A) || !SetPortraitFrame(A,Error))return Fault(Error);
            return Done();
        }
        case 0x1439f:
            if(!Arg(0,A)||(A!=0&&A!=1)||!BeginTextWait(A==1,Error))return Fault(Error.IsEmpty()?TEXT("Invalid source wait mode"):Error);
            ExternalTextWait=true; return Yield();
        case 0x35052:
        {
            if (!Arg(0,A) || A < 0) return Fault(TEXT("invalid source millisecond wait"));
            FTimedAction Action; Action.Duration = A / 1000.; Actions.Add(Action); return A ? Yield() : Done();
        }
        case 0x151f1:
        {
            if (!Arg(0,A) || A < 0) return Fault(TEXT("Invalid source BIOS-tick wait"));
            const uint64 Tick=static_cast<uint64>(FMath::FloorToDouble(SourceExecutionSeconds/BiosTick+1.e-9));
            const uint32 Word=static_cast<uint32>(static_cast<int16>(static_cast<uint16>(Tick)));
            SetGlobal(0x3a2c,Word);Machine.SetRegister(fd2::VmRegister::Edx,static_cast<uint32>(A));
            if(!A){auto R=Done();R.writesEax=true;R.eax=Word;return R;}
            FTimedAction Action;Action.SourceBiosWait=true;Action.Duration=(Tick+static_cast<uint32>(A))*BiosTick-SourceExecutionSeconds;
            Actions.Add(Action);return Yield();
        }
        case 0x4bac9:
            EndingKeyPending=false;
            // Raw routine copies BIOS keyboard ring head (0x41A) to its tail
            // (0x41C). This host consumes one command at a time and retains no
            // pending BIOS key queue across a source call.
            return Done();
        case 0x230bf:
            if (!Arg(0,A) || !Arg(1,B)) return Fault(TEXT("music arguments unavailable"));
            return RequestSourceMusic(A,B,Error)?Done():Fault(Error);
        case 0x1cc6d:
        { FTimedAction Action; Action.Kind = EAction::FadeIn; Action.Duration = .128; Actions.Add(Action); return Yield(); }
        case 0x1cfca:
        { FTimedAction Action; Action.Kind = EAction::FadeOut; Action.Duration = .128; Actions.Add(Action); return Yield(); }
        case 0xf488:
        {
            int32 Level=0;
            if (!Arg(0,A)||!Arg(1,B)||!Arg(2,Level)||A!=0||B!=255||Level<0||Level>255)
                return Fault(TEXT("Only the source full-palette subtract operation is bound"));
            if(!CaptureSourcePalette(Error))return Fault(Error);
            View.FadeToBlack=FMath::Clamp(Level/64.f,0.f,1.f); View.PaletteAddLevel=0; Movie.PaletteMode=2; View.MoviePaletteActive=Movie.HoldFrame || DirectVgaActive; NotePaletteWrite(SourceExecutionSeconds); DeliverSourcePaletteWrite(); return Done();
        }
        case 0xf53a:
        {
            int32 Level=0;
            if(!Arg(0,A)||!Arg(1,B)||!Arg(2,Level)||A!=0||B!=255||Level<0||Level>255)
                return Fault(TEXT("Only the source full-palette addition is bound"));
            if(!CaptureSourcePalette(Error))return Fault(Error);
            View.FadeToBlack=0.f; View.PaletteAddLevel=Level; Movie.PaletteMode=2; View.MoviePaletteActive=Movie.HoldFrame || DirectVgaActive; NotePaletteWrite(SourceExecutionSeconds); DeliverSourcePaletteWrite(); return Done();
        }
        case 0xe296:
            if (!Arg(0,A) || !ActivateGroup(A,Error)) return Fault(Error.IsEmpty() ? TEXT("group argument unavailable") : Error);
            return Done();
        case 0x300e1:
        {
            if(HasSourceHeap())
            {
                if(!Arg(0,A))return Fault(TEXT("Original300E1 group argument is unavailable"));
                if(!BeginSourceGroupEntry(A,Error))return Fault(Error);
                return SourceGroupEntry.Running()?Yield():Done();
            }
            const int32 First = View.Actors.Num();
            if (!Arg(0,A) || !ActivateGroup(A,Error)) return Fault(Error.IsEmpty() ? TEXT("entry group unavailable") : Error);
            FTimedAction Action; Action.Kind = EAction::GroupEntry; Action.Duration = 12 * BiosTick; Action.FirstEntrySlot = First;
            Actions.Add(Action); return Yield();
        }
        case 0xe9ed:
            return Context.Call(Machine,C);
        case 0x300bd:
            if (!Arg(0,A) || !Actor(A)) return Fault(TEXT("source death references absent runtime slot"));
            if(WriteMemory(fd2::SourceRuntimeContext::UnitBuffer+A*80+5,1,1)!=fd2::VmMemoryResult::Handled)
                return Fault(TEXT("Source300BD cannot write its complete original flags byte"));
            Actor(A)->Dead=true;Actor(A)->RawFlags=1;return Done();
        case 0xf3f4:
        {
            if(!Arg(0,A))return Fault(TEXT("OriginalF3F4 arg0 is unavailable"));
            if(SourceFieldDraw)
            {FFd2IndexedCanvas Frame;if(!RefreshSourceFieldSurface(192,A==0,Frame,Error))return Fault(Error);}
            else AdvanceIconClock(); // non-rendering source test host
            return Done();
        }
        case 0x10c2c:
        {
            for (auto& Value : View.Actors) Value.Facing = 0;
            if (Context.State().usesCoreUnits && !SyncActorsToCore(Error)) return Fault(Error);
            FTimedAction Action; Action.Duration=.02; Actions.Add(Action); return Yield();
        }
        case 0x10c7e:
        {
            uint32 Count=0,Flags=0;
            if(!ReadGlobal(0x3beb,Count)||Count>96) return Fault(TEXT("Invalid source flag-clear count"));
            for(uint32 I=0;I<Count;++I)
            {
                const uint32 At=fd2::SourceRuntimeContext::UnitBuffer+I*80+5;
                if(!Machine.ReadMemory(At,1,Flags)||!Machine.WriteMemory(At,1,Flags&0x7f))
                    return Fault(TEXT("Unbound unit during source acted-flag clear"));
            }
            return Done();
        }
        case 0x10c5a:
        {
            uint32 Flags=0;
            if(!Arg(0,A)||A<0||!Machine.ReadMemory(fd2::SourceRuntimeContext::UnitBuffer+A*80+5,1,Flags)||
               !Machine.WriteMemory(fd2::SourceRuntimeContext::UnitBuffer+A*80+5,1,Flags|0x80))
                return Fault(TEXT("Source acted setter references an absent runtime slot"));
            return Done();
        }
        case 0x104c3:
            if (!Arg(0,A) || !Actor(A)) return Fault(TEXT("focus references absent runtime slot"));
            if (!QueueFocus(Actor(A)->Cell,Error)) return Fault(Error);
            return Actions.IsEmpty()?Done():Yield();
        case 0x10432:
            if (!Arg(0,A)||!Arg(1,B)||!QueueFocus({A,B},Error)) return Fault(Error.IsEmpty()?TEXT("Source focus coordinates are absent"):Error);
            return Actions.IsEmpty()?Done():Yield();
        case 0x1f99b:
        {
            int32 Y=0,OldX=0,OldY=0;
            if(!Arg(0,A)||!Arg(1,B)||!Arg(2,Y)||!Arg(3,OldX)||!Arg(4,OldY)||!QueueTeleport(A,{B,Y},{OldX,OldY},Error))
                return Fault(Error.IsEmpty()?TEXT("Source teleport arguments are absent"):Error);
            return Yield();
        }
        case 0x1db69:
        {
            int32 Skip=0;
            if(!Arg(0,A)||!Arg(1,B)||!Arg(2,Skip)||!QueueAni(A,B,Skip!=0,Error))
                return Fault(Error.IsEmpty()?TEXT("Source1DB69 arguments are unavailable"):Error);
            return Yield();
        }
        case 0x21a7e:
            if(!QueueCastleMovie(Error))return Fault(Error);
            return Yield();
        case 0x1efe2:
        {
            int32 Step=0;
            if(!Arg(0,A)||!Arg(1,B)||!Arg(2,Step)||!RunSourceRipple(A,B,Step,Error))
                return Fault(Error.IsEmpty()?TEXT("Source1EFE2 arguments are unavailable"):Error);
            return Done(); // ten copies and finalF3F4, no added wait or sound
        }
        case 0x21d60:
        {
            int32 Radius=0,Step=0;
            if(!Arg(0,A)||!Arg(1,B)||!Arg(2,Radius)||!Arg(3,Step)||
               !QueueBeam({A*24+12,B*24+16},Radius,Step,Error))
                return Fault(Error.IsEmpty()?TEXT("Source21D60 arguments are unbound"):Error);
            return Yield();
        }
        case 0x22295:
            if(!Arg(0,A)||!QueueScreenShake(A,Error))
                return Fault(Error.IsEmpty()?TEXT("Source22295 repeat count is unavailable"):Error);
            return Actions.IsEmpty()?Done():Yield();
        case 0x19a22:
        {
            int32 Count=0,Slots=0;
            if(!Arg(0,A)||!Arg(1,B)||!Arg(2,Count)||!Arg(3,Slots)||!QueueUnitFlash(B,Count,static_cast<uint32>(Slots),Error))
                return Fault(Error.IsEmpty()?TEXT("Source19A22 arguments are unavailable"):Error);
            return Yield();
        }
        case 0x4b694:
        {
            uint32 Width=0,Height=0,High=0,Plane=0;
            if(!Arg(0,A)||!Machine.ReadMemory(static_cast<uint32>(A),1,Width)||
               !Machine.ReadMemory(static_cast<uint32>(A)+2,1,Height)||!Width||!Height)
                return Fault(TEXT("Source field initializer has no nonempty original grid header"));
            for(uint32 Index=0;Index<Width*Height;++Index)
            {
                const uint32 Cell=static_cast<uint32>(A)+4+Index*4;
                if(!Machine.ReadMemory(Cell+1,1,High)||!Machine.ReadMemory(Cell+2,1,Plane)||
                   !Machine.WriteMemory(Cell+3,1,255)||!Machine.WriteMemory(Cell+2,1,Plane&31)||
                   !Machine.WriteMemory(Cell+1,1,High&3))return Fault(TEXT("Source field initializer touches unmapped cell bytes"));
            }
            // Original EAX is the final AH shape-high byte and AL=FF.
            auto R=Done();R.writesEax=true;R.eax=((High&3)<<8)|255;return R;
        }
        case 0x2b9f8:
        {
            uint32 Mode=0;
            if(!Arg(0,A)||!Arg(1,B)||!ReadGlobal(0x4133,Mode))return Fault(TEXT("Source physical battle actor or original4133 mode is unbound"));
            if(Mode)
            {
                const auto Result=Context.BeginCinematicBattle(fd2::RuntimeSlot{A},fd2::RuntimeSlot{B},static_cast<int32>(Mode));
                if(!Result.ok)return Fault(UTF8_TO_TCHAR(Result.message.c_str()));
                View.AwaitingCinematicBattle=true;DirectVgaActive=false;return Yield();
            }
            const auto Result=Context.BeginSourceBattle(fd2::RuntimeSlot{A},fd2::RuntimeSlot{B},static_cast<int32>(Mode));
            if(!Result)return Fault(UTF8_TO_TCHAR(Result.message.c_str()));
            // Keep this exact VM host call yielded until the one live Game
            // pending action has finished. D55 then runs its own1B2AD sweep.
            View.AwaitingSourceBattle=true;return Yield();
        }
        case 0x2225c:
        {
            if(!Arg(0,A))return Fault(TEXT("Source party-bag query argument is absent"));
            //2225C calls28623 over exactly the first16 field slots.28623 scans
            //the inventory count prefix after18FEE counts its nonempty flags.
            for(int32 Slot=0;Slot<16;++Slot)
            {
                uint32 Count=0,Flags=0,Item=0;
                const uint32 Base=fd2::SourceRuntimeContext::UnitBuffer+Slot*80;
                for(int32 Index=0;Index<8;++Index)
                {if(!Machine.ReadMemory(Base+0xa+Index*2,1,Flags))return Fault(TEXT("Source party-bag query reads an absent runtime slot"));Count+=!(Flags&0x80);}
                for(uint32 Index=0;Index<Count;++Index)
                {
                    if(!Machine.ReadMemory(Base+0xb+Index*2,1,Item))return Fault(TEXT("Source party-bag item byte is unbound"));
                    if(Item==static_cast<uint32>(A)){auto R=Done();R.writesEax=true;R.eax=1;return R;}
                }
            }
            auto R=Done();R.writesEax=true;R.eax=0xffffffffu;return R;
        }
        case 0x22326:
        {
            // Source22326 is the same persistent +8 identity predicate as30BE1.
            auto Alias=C;Alias.address=0x30be1;return Context.Call(Machine,Alias);
        }
        case 0x227d1:
        {
            uint32 Count=0,Maximum=0;
            if(!ReadGlobal(0x3bfb,Count)||Count>96)return Fault(TEXT("Source joined-party recovery count is unbound"));
            for(uint32 Slot=0;Slot<Count;++Slot)
            {
                const uint32 Base=fd2::SourceRuntimeContext::PartyBuffer+Slot*80;
                if(!Machine.WriteMemory(Base+5,1,0)||!Machine.ReadMemory(Base+0x42,2,Maximum)||!Machine.WriteMemory(Base+0x40,2,Maximum)||
                   !Machine.ReadMemory(Base+0x46,2,Maximum)||!Machine.WriteMemory(Base+0x44,2,Maximum))
                    return Fault(TEXT("Source joined-party recovery touches unbound record bytes"));
                if(Core && Core->IsEasy()){
                    fd2::Number Full=0;if(Context.ReadProgressionNumber(Base+0x42,2,Full))Context.WriteProgressionNumber(Base+0x40,2,Full);
                    if(Context.ReadProgressionNumber(Base+0x46,2,Full))Context.WriteProgressionNumber(Base+0x44,2,Full);
                }
            }
            return Done();
        }
        case 0x2279a:
        {
            if(!Arg(0,A)||!Arg(1,B)||A>255||B<0)return Fault(TEXT("Invalid source palette countdown arguments"));
            if(A<0)return Done();
            if(!B){View.PaletteAddLevel=0;View.FadeToBlack=0.f;return Done();}
            FTimedAction Action;Action.Kind=EAction::PaletteCountdown;Action.PaletteStart=A;Action.Duration=(A+1)*(B/1000.);
            Actions.Add(Action);return Yield();
        }
        case 0x1ac13:
        {
            SetGlobal(0x3b13,0);uint32 Handle=0;
            if(!LoadSourceResource(0x1a4d,0,80,Handle,Error))return Fault(Error);
            SetGlobal(0x3b13,Handle);return Done();
        }
        case 0x231de: case 0x2328d:
        {
            bool Allowed=false;const auto Gate=Context.ReadSourceSampleGate(Allowed);
            if(!Gate.ok)return Fault(UTF8_TO_TCHAR(Gate.message.c_str()));
            if(!Allowed)return Done(); // the three original gates precede argument or bank reads
            const int32 Channel=C.address==0x2328d?1:0;
            if(!Arg(1,B))
            {RequestSourceSample(0,-1,1,Channel,Error);return Fault(TEXT("Source sound sub-index is unbound after channel stop"));}
            if(B== -1)return RequestSourceSample(0,-1,1,Channel,Error)?Done():Fault(Error);
            int32 Loops=0;
            if(!Arg(0,A)||!Arg(2,Loops))
            {RequestSourceSample(0,-1,1,Channel,Error);return Fault(TEXT("Source sound bank or loop-count is unbound after channel stop"));}
            return RequestSourceSample(static_cast<uint32>(A),B,Loops,Channel,Error)?Done():Fault(Error);
        }
        case 0x2246a:
            if(!Arg(0,A)||A<=0||A>255)return Fault(TEXT("Direct source2246A requires its nonzero speed setter; rotation belongs to F636 rendering"));
            Context.BindGlobal(0x1a10,1,A);View.BackgroundScrollSpeed=A;return Done();
        case 0xe902:
        {
            int32 Chunk=0;uint32 Handle=0;
            if(!Arg(0,A)||!Arg(1,B)||!Arg(2,Chunk)||!LoadSourceResource(static_cast<uint32>(A),static_cast<uint32>(B),Chunk,Handle,Error))
                return Fault(Error.IsEmpty()?TEXT("Source E902 arguments are absent"):Error);
            auto Result=Done();Result.writesEax=true;Result.eax=Handle;return Result;
        }
        case 0x34eb6:
            if(!Arg(0,A)||!FreeSourceResource(static_cast<uint32>(A),Error))return Fault(Error.IsEmpty()?TEXT("Source free argument is absent"):Error);
            return Done();
        case 0x2c2e7:
        {
            int32 Destination=0,Stride=0,Override=0;
            if(!Arg(0,A)||!Arg(1,B)||!Arg(2,Destination)||!Arg(3,Stride)||!Arg(4,Override)||
               !QueueSourceFrame(static_cast<uint32>(A),B,static_cast<uint32>(Destination),Stride,Override,Error))
                return Fault(Error.IsEmpty()?TEXT("Source2C2E7 arguments are absent"):Error);
            return Done();
        }
        case 0x1b2ad:
            if(!QueueDeathSweep(Error))return Fault(Error);
            return Death.Active?Yield():Done();
        case 0xf9ab:
        {
            ScreenBlits.Reset();
            const auto Result=Context.RefreshOpenedTreasureCells();
            if (!Result.ok) return Fault(UTF8_TO_TCHAR(Result.message.c_str()));
            ++View.Revision; return Done();
        }
        default:
            if (Context.OwnsCall(C.address)) return Context.Call(Machine,C);
            return Fault(FString::Printf(TEXT("Unbound DOS primitive 0x%x at source PC 0x%x"), C.address, C.callSite));
    }
}

void FFd2DosStory::BeginAction(const FTimedAction& Action)
{
    if(SourceGroupEntry.Running() && Action.Kind==EAction::Wait)
    {View.Duration=View.Remaining=Action.Duration;return;}
    LastFadeTick = 0;
    LastMotionPhase = 0;LastPaletteWriteStep=-1;
    View.Duration = View.Remaining = Action.Duration;
    if(Action.Kind==EAction::CursorStep)
    {
        View.CursorCell=Action.CursorTarget;View.CameraCell=Action.CameraTarget;
        if(Action.SourceFocusStep)
        {
            SetGlobal(0x3aa9,View.CameraCell.X);SetGlobal(0x3aad,View.CameraCell.Y);
            SetGlobal(0x3ab1,View.CursorCell.X);SetGlobal(0x3ab5,View.CursorCell.Y);
            SetGlobal(0x3ab9,Action.RelativeCursorTarget.X);SetGlobal(0x3abd,Action.RelativeCursorTarget.Y);
        }
        else PushSourcePresentation();
        AdvanceFocusFrame();if(View.Faulted)return;
    }
    for (const auto& Pair : Action.Pairs) if (auto* A = Actor(Pair.X)) A->Facing = Pair.Y;
    if (Action.Kind == EAction::FadeIn) { View.FadeToBlack = 1.f; View.PaletteAddLevel=0; }
    if (Action.Kind == EAction::FadeOut) { View.FadeToBlack = 0.f; View.PaletteAddLevel=0; }
    if(Action.Kind==EAction::PaletteCountdown){View.FadeToBlack=0.f;View.PaletteAddLevel=Action.PaletteStart;}
    if(Action.Kind==EAction::Movie)
    {
        Movie.Active=Movie.HoldFrame=true;Movie.Frame=0;Movie.LastCycleFrame=-1;
    }
    if(Action.Kind==EAction::FadeIn || Action.Kind==EAction::FadeOut || Action.Kind==EAction::PaletteCountdown)
    {FString Error;if(!CaptureSourcePalette(Error)){Fail(Error);return;}Movie.PaletteMode=2;View.MoviePaletteActive=Movie.HoldFrame || DirectVgaActive;}
    UpdateAction(Action, 0.);
}

void FFd2DosStory::NotePaletteWrite(double Seconds)
{++View.PaletteWriteRevision;View.PaletteWriteLastSeconds=Seconds;}

void FFd2DosStory::UpdateAction(const FTimedAction& Action, double Fraction)
{
    if(SourceGroupEntry.Running() && Action.Kind==EAction::Wait)
    {View.Remaining=FMath::Max(0.,Action.Duration*(1.-Fraction));return;}
    View.Remaining = FMath::Max(0., Action.Duration * (1. - Fraction));
    if(Action.Kind==EAction::FadeIn || Action.Kind==EAction::FadeOut || Action.Kind==EAction::PaletteCountdown)
    {
        const int32 Count=Action.Kind==EAction::PaletteCountdown?Action.PaletteStart+1:64;
        const double Interval=Count>0?Action.Duration/Count:0.;
        const int32 Step=Interval>0.?FMath::Min(Count-1,FMath::FloorToInt(ActionElapsed/Interval)):Count-1;
        if(Step>LastPaletteWriteStep)
        {View.PaletteWriteRevision+=Step-LastPaletteWriteStep;View.PaletteWriteLastSeconds=ActionStartedAtSourceSeconds+Step*Interval;LastPaletteWriteStep=Step;}
    }
    if(Action.Kind==EAction::ScreenShake)
        Shake.Frame=FMath::Clamp(FMath::FloorToInt(ActionElapsed/.02),0,Shake.Count-1);
    if (Action.Kind == EAction::Move)
    {
        const int32 Phase = FMath::Clamp(static_cast<int32>(Fraction * 6.) + 1, 1, 6);
        for (const auto& Pair : Action.Pairs) if (auto* A = Actor(Pair.X))
        {
            const FIntPoint D = Direction(Pair.Y);
            A->WalkPhase = Phase; A->PixelOffset = FVector2D(D.X * Phase * 4, D.Y * Phase * 4);
        }
        for(int32 Step=LastMotionPhase+1;Step<=Phase;++Step)AdvanceIconClock(1,ActionStartedAtSourceSeconds+(Step-1)*BiosTick);
        LastMotionPhase = Phase;
        if (Action.FollowCameraUp) View.CameraPixelOffset.Y = -Phase * 4;
        uint32 Fade=0;
        if (ReadGlobal(0x3afb,Fade) && Fade >= 1 && Fade < 64)
        {
            Fade = FMath::Min<uint32>(64, Fade + FMath::Max(0, Phase - LastFadeTick));
            SetGlobal(0x3afb,Fade); View.FadeToBlack = Fade / 64.f;
        }
        LastFadeTick = Phase;
    }
    else if (Action.Kind == EAction::Pose)
    {
        if (Action.FirstEntrySlot == 1)
        {
            // 10DB2/flags80 waits one BIOS tick before the hand-drawn pose,
            // then keeps its 12-pixel lift for two ticks; F636 does not tick icons.
            for (const auto& Pair : Action.Pairs) if (auto* A = Actor(Pair.X))
                A->PixelOffset.Y = Fraction >= (1. / 3.) ? -12 : 0;
        }
        else
        {
            const int32 Ticks = FMath::Max(1, FMath::RoundToInt(Action.Duration / BiosTick));
            const int32 Phase = FMath::Clamp(static_cast<int32>(Fraction * Ticks) + 1, 1, Ticks);
            for(int32 Step=LastMotionPhase+1;Step<=Phase;++Step)AdvanceIconClock(1,ActionStartedAtSourceSeconds+(Step-1)*BiosTick);
            LastMotionPhase = Phase;
        }
    }
    else if(Action.Kind==EAction::PaletteCountdown)
        View.PaletteAddLevel=FMath::Max(0,Action.PaletteStart-static_cast<int32>(Fraction*(Action.PaletteStart+1)));
    else if (Action.Kind == EAction::FadeIn)
        View.FadeToBlack = static_cast<float>(1. - Fraction);
    else if (Action.Kind == EAction::FadeOut)
        View.FadeToBlack = static_cast<float>(Fraction);
    else if (Action.Kind == EAction::GroupEntry)
    {
        const int32 Frame = FMath::Clamp(static_cast<int32>(Fraction * 12.), 0, 11);
        for (auto& A : View.Actors) if (A.RuntimeSlot >= Action.FirstEntrySlot)
        { A.EntryEffectFrame = Frame; A.PixelOffset.Y = Frame == 6 ? -8 : Frame == 7 ? -5 : 0; }
        if (Frame >= 1 && LastFadeTick == 0) { RequestSourceSound(95,0); LastFadeTick = 1; }
    }
    else if(Action.Kind==EAction::Movie)
    {
        double Time=ActionElapsed;int32 Frame=0;
        while(Frame+1<Movie.Frames.Num() && Time>=Movie.Frames[Frame].Duration)
        {Time-=Movie.Frames[Frame].Duration;++Frame;}
        if(Movie.SkipRequested)Frame=FMath::Min(Frame,Movie.SkipFrame);
        Movie.Frame=Frame;Movie.PaletteMode=Movie.Frames[Frame].PaletteMode;
        View.MoviePaletteActive=DirectVgaActive || (Movie.HoldFrame && Movie.PaletteMode!=0);
        double Offset=0.;
        for(int32 I=0;I<=Frame;++I)
        {
            const auto& Step=Movie.Frames[I];
            if(I>Movie.LastCycleFrame)
            {
                FString Error;
                if(Step.ReadAniFrame)
                {
                    if(!ReadMovieAniFrame(Step,Error)){Fail(Error);return;}
                    // Original1DC95 occurs after the first3473C decode.
                    if(Step.AniChunk==1 && Step.AniFrame==0 && Movie.SoundHandle && Movie.SoundAllowed)
                        RequestSourceSound(78,0);
                }
                else if(Movie.AniFile.open && !CloseMovieAni(Error)){Fail(Error);return;}
                if(Step.PaletteWrite)
                {
                    NotePaletteWrite(Movie.StartSourceSeconds+Offset);
                    if(Step.PaletteMode==1){View.FadeToBlack=0.f;View.PaletteAddLevel=0;}
                }
                if(Step.PaletteAdd>=0){View.FadeToBlack=0.f;View.PaletteAddLevel=Step.PaletteAdd;}
                if(Step.PaletteCycle)
                {++View.PaletteCycleRevision;View.PaletteCycleInterval=3*BiosTick;View.PaletteCycleLastCallSeconds=Movie.StartSourceSeconds+Offset;}
            }
            Offset+=Step.Duration;
        }
        Movie.LastCycleFrame=Frame;
    }
    else if(Action.Kind==EAction::Beam)
    {
        FString Error;if(!AdvanceBeamSurface(Error)){Fail(Error);return;}
        if(ActionElapsed>=.545)
        {
            const int32 Step=FMath::Min(31,FMath::FloorToInt((ActionElapsed-.545)/.004));
            View.PaletteAddLevel=Step*2;View.FadeToBlack=0.f;
            if(Step>LastPaletteWriteStep)
            {View.PaletteWriteRevision+=Step-LastPaletteWriteStep;View.PaletteWriteLastSeconds=ActionStartedAtSourceSeconds+.545+Step*.004;LastPaletteWriteStep=Step;}
        }
    }
    else if(Action.Kind==EAction::UnitFlash)UnitFlash.Tick=FMath::Min(9,FMath::FloorToInt(ActionElapsed/BiosTick));
    else if(Action.Kind==EAction::Death)
    {
        Death.Tick=FMath::Min(24,static_cast<int32>(Fraction*25));
        if(Death.Tick<13)
        {
            for(const int32 Slot:Death.RotatingSlots)
            {
                if(WriteMemory(fd2::SourceRuntimeContext::UnitBuffer+Slot*80+3,1,Death.Tick%4)!=fd2::VmMemoryResult::Handled)
                {Fail(TEXT("Source death rotation cannot write facing"));return;}
                if(auto* A=Actor(Slot))A->Facing=Death.Tick%4;
            }
        }
        else if(!Death.Committed)
        {
            // The source always reaches rotation step12 (facing0), including
            // when one host frame advances across multiple original waits.
            for(const int32 Slot:Death.RotatingSlots)
            {
                if(WriteMemory(fd2::SourceRuntimeContext::UnitBuffer+Slot*80+3,1,0)!=fd2::VmMemoryResult::Handled)
                {Fail(TEXT("Source final death rotation cannot write facing"));return;}
                if(auto* A=Actor(Slot))A->Facing=0;
            }
            for(const int32 Slot:Death.ZeroHpSlots)
                if(WriteMemory(fd2::SourceRuntimeContext::UnitBuffer+Slot*80+5,1,1)!=fd2::VmMemoryResult::Handled)
                {Fail(TEXT("Source death animation cannot commit flags"));return;}
            Death.Committed=true;RefreshActorsFromCore();
            RequestSourceSound(31,3);
        }
    }
    else if (Action.Kind==EAction::Teleport)
    {
        double Time=Fraction*Action.Duration;
        if(Time<11*BiosTick)
        { Teleport.Phase=0; Teleport.Frame=FMath::Min(10,static_cast<int32>(Time/BiosTick)); }
        else
        {
            Time-=11*BiosTick;
            if(!Teleport.SoundStarted)
            { Teleport.SoundStarted=true; RequestSourceSound(81,Teleport.Destination==Teleport.Origin?1:0); }
            if(Time<.06) { Teleport.Phase=1; Teleport.Frame=FMath::Clamp(5-static_cast<int32>(Time/.01),0,5); }
            else if(Time<.06+2*BiosTick) { Teleport.Phase=2; Teleport.Frame=0; }
            else
            {
                Time-=.06+2*BiosTick;
                if(!Teleport.Relocated)
                {
                    const uint32 Address=fd2::SourceRuntimeContext::UnitBuffer+Teleport.Slot*80;
                    const uint32 Cell=Teleport.Destination.X|(Teleport.Destination.Y<<8);
                    if(WriteMemory(Address,2,Cell)!=fd2::VmMemoryResult::Handled)
                    { Fail(TEXT("Source teleport cannot write its original two cell bytes")); return; }
                    Actor(Teleport.Slot)->Cell=Teleport.Destination; Teleport.Relocated=true;
                }
                if(Time<Teleport.RowCount*.01)
                { Teleport.Phase=3; Teleport.Frame=0; Teleport.Rows=FMath::Clamp(static_cast<int32>(Time/.01)+1,1,Teleport.RowCount); }
                else
                { Teleport.Phase=4; Teleport.Frame=FMath::Clamp(static_cast<int32>((Time-Teleport.RowCount*.01)/BiosTick),0,9); }
            }
        }
    }
    ++View.Revision;
}

void FFd2DosStory::EndAction(const FTimedAction& Action)
{
    //151F1 only consumes its BIOS wait. The native300E1 CPU retains all
    //actor bytes and offsets; generic timed presentation must not rewrite them.
    if(SourceGroupEntry.Running() && Action.Kind==EAction::Wait){View.Remaining=0.;return;}
    if(Action.SourceBiosWait)
    {
        //1522F writes the return BIOS word. Original151F1 has no actor,
        //camera, key, raster, or shared fast/slow clock side effect.
        const uint64 Tick=static_cast<uint64>(FMath::FloorToDouble(SourceExecutionSeconds/BiosTick+1.e-9));
        SetGlobal(0x3a2c,static_cast<uint32>(static_cast<int16>(static_cast<uint16>(Tick))));
        View.Remaining=0.;++View.Revision;return;
    }
    if(Action.SourceFocusStep)
    {
        //10483/104BC consumes pending BIOS keys after151F1 returned. These
        //steps do not write actor bytes, reset poses, or recompute relative globals.
        TextSkipKeyPending=EndingKeyPending=false;View.Remaining=0.;++View.Revision;return;
    }
    //35052->3B765 only waits through INT21/AH2C; it never writes source
    //camera, relative cursor, actors or icon phases. In D31 these cached
    //relative coordinates deliberately differ from cursor minus camera.
    if(Action.Kind==EAction::Wait && View.Primitive==0x35052)
    {View.Remaining=0.;++View.Revision;return;}
    if (Action.Kind == EAction::Move)
    {
        for (const auto& Pair : Action.Pairs) if (auto* A = Actor(Pair.X)) A->Cell += Direction(Pair.Y);
        if (Action.FollowCameraUp) --View.CameraCell.Y;
        if (View.Primitive == 0x108cd) --View.CursorCell.Y;
    }
    if (Action.Kind == EAction::FadeIn) View.FadeToBlack = 0.f;
    if (Action.Kind == EAction::FadeOut) View.FadeToBlack = 1.f;
    if(Action.Kind==EAction::PaletteCountdown)View.PaletteAddLevel=0;
    if(Action.Kind==EAction::FadeIn || Action.Kind==EAction::FadeOut || Action.Kind==EAction::PaletteCountdown)
        DeliverSourcePaletteWrite(); // final source DAC survives a same-frame child/wait handoff
    if (Action.Kind == EAction::Teleport) { Teleport.Active=false; Teleport.PreviousFrame.Reset(); }
    if (Action.Kind == EAction::UnitFlash) UnitFlash={};
    if (Action.Kind == EAction::ScreenShake) Shake.Active=false; // original RET keeps the last VGA copy
    if(Action.Kind==EAction::Beam)
    {
        if(Beam.Temporary){Fail(TEXT("Original21D60 returned before freeing its temporary at45ms"));return;}
        Beam.Active=false; // final VGA image remains until an actual source redraw
        uint32 Handle=0;FString Error;SetGlobal(0x3b13,0);
        if(!LoadSourceResource(0x1a4d,0,80,Handle,Error)){Fail(Error);return;}
        SetGlobal(0x3b13,Handle);
    }
    if(Action.Kind==EAction::Movie){FString Error;if(!FinishMovie(Error)){Fail(Error);return;}}
    if (Action.Kind == EAction::Death) { Death.Active=false; Death.PreviousPixels.Reset(); AdvanceIconClock(); }
    for (auto& A : View.Actors) { A.PixelOffset = FVector2D::ZeroVector; A.WalkPhase = 0; A.EntryEffectFrame = -1; }
    if (Action.Kind == EAction::Pose && Action.FirstEntrySlot == 1) AdvanceIconClock();
    for (auto& A : View.Actors) A.IconFrame = SlowPhase == 3 ? 1 : SlowPhase;
    View.CameraPixelOffset = FVector2D::ZeroVector; View.Remaining = 0.;
    PushSourcePresentation();
    //10432 cursor steps only mutate camera/cursor globals and redraw. They
    //must not rewrite unit bytes or advance Game.revision during a pending action.
    if (Action.Kind!=EAction::CursorStep && Context.State().usesCoreUnits)
    { FString Error; if (!SyncActorsToCore(Error)) Fail(Error); }
    ++View.Revision;
}

bool FFd2DosStory::BindSourceIconClock(fd2::SourceRuntimeContext& Source,bool& Hydrated,FString& Error) const
{
    Hydrated=false;
    for(const uint32 Address:{0x3c07u,0x3c0bu,0x3c0fu})
    {
        uint32 Value=0;
        if(!Source.ReadGlobal(Address,4,Value).ok)
        {
            if(Source.State().active || Source.State().pendingGateCaller)
            {Error=TEXT("Missing source icon clock can only be hydrated before startup or at an idle checkpoint");return false;}
            // LE object2 offsets3C07/0B/0F are initialized DWORD0 bytes.
            Source.BindGlobal(Address,4,0);Hydrated=true;
        }
        if(Address!=0x3c0f && Value>3)
        {Error=TEXT("Saved source icon phase leaves the original0..3 domain");return false;}
    }
    return true;
}

void FFd2DosStory::AdvanceIconClock(int32 SourceRedrawCalls,double CallSeconds)
{
    if(SourceRedrawCalls<=0)return;
    uint32 SourceFast=0,SourceSlow=0,SourceLast=0;
    if(!ReadGlobal(0x3c07,SourceFast) || !ReadGlobal(0x3c0b,SourceSlow) || !ReadGlobal(0x3c0f,SourceLast) ||
       SourceFast>3 || SourceSlow>3)
    {Fail(TEXT("Original100C5 requires its bound shared phase globals"));return;}
    DialogueFramePending=false;SourceGroupEntryHeld=false;
    ScreenBlits.Reset();Movie.HoldFrame=false;Beam={};Shake={};DirectVgaActive=false;View.MoviePaletteActive=false;PhaseRasterFramePending=false;RestRasterFramePending=false;RestMenuHeld=false;
    // 100D4 movsx WORD[46C], then signed DWORD difference. Preserve the
    // original signed16 BIOS wrap; a slow phase advances at most once per call.
    const double SampleSeconds=CallSeconds>=0.?CallSeconds:SourceExecutionSeconds;
    //151F1 returns on an integral BIOS tick. Host delta subtraction can
    //leave that boundary a few ulps below the integer; use the same tick
    //conversion as the source wait/text consumers, retaining signed16 wrap.
    const int32 Tick=static_cast<int16>(static_cast<uint16>(static_cast<uint64>(FMath::FloorToDouble(SampleSeconds/BiosTick+1.e-9))));
    const int32 Difference=static_cast<int32>(static_cast<uint32>(Tick)-SourceLast);
    if(Difference>4 || Difference<0)
    {SourceSlow=(SourceSlow+1)&3;SourceLast=static_cast<uint32>(Tick);}
    SourceFast=(SourceFast+static_cast<uint32>(SourceRedrawCalls))&3;
    SetGlobal(0x3c07,SourceFast);SetGlobal(0x3c0b,SourceSlow);SetGlobal(0x3c0f,SourceLast);
    FastPhase=static_cast<int32>(SourceFast);SlowPhase=static_cast<int32>(SourceSlow);LastSlowTick=static_cast<int32>(SourceLast);
    for(auto& ActorView:View.Actors)
    {
        const int32 Phase=ActorView.WalkPhase?FastPhase:SlowPhase;
        ActorView.IconFrame=Phase==3?1:Phase;
    }
}

bool FFd2DosStory::SyncActorsToCore(FString& Error)
{
    if(View.CurrentMap!=Context.State().field.value || !Context.State().usesCoreUnits)
    {Error=TEXT("Source scene and active unit owner disagree");return false;}
    for(const auto& A:View.Actors)
    {
        const auto* U=Core->FindUnit(fd2::RuntimeSlot(A.RuntimeSlot));
        if(!U || U->form.value!=A.Form || U->sourceRecord.value!=A.SourceRecord)
        {Error=FString::Printf(TEXT("Source actor identity mismatch at runtime slot %d"),A.RuntimeSlot);return false;}
        if(A.Cell.X<0 || A.Cell.X>255 || A.Cell.Y<0 || A.Cell.Y>255 || A.Facing<0 || A.Facing>255)
        {Error=TEXT("Source actor cell or facing leaves its original byte domain");return false;}
        const uint32 Base=fd2::SourceRuntimeContext::UnitBuffer+A.RuntimeSlot*80;
        if(Context.WriteMemory(Base,2,A.Cell.X|(A.Cell.Y<<8))!=fd2::VmMemoryResult::Handled ||
           Context.WriteMemory(Base+3,1,A.Facing)!=fd2::VmMemoryResult::Handled ||
           Context.WriteMemory(Base+5,1,A.RawFlags)!=fd2::VmMemoryResult::Handled)
        {Error=TEXT("Source actor synchronization touches unbound unit bytes");return false;}
    }
    return true;
}

void FFd2DosStory::Pump(double ExecutionSeconds)
{
    SourceExecutionSeconds=ExecutionSeconds>=0.?ExecutionSeconds:SourceClockSeconds;
    if (!View.Active || View.Faulted || View.AwaitingConfirmation || View.TextPrinting || View.AwaitingSourceBattle || View.AwaitingCinematicBattle || ExternalFocusActive || ExternalMovementActive) return;
    for (int32 DispatchBudget=0;DispatchBudget<64;++DispatchBudget)
    {
        const auto R = Vm.Run(*this,10000);
        View.SourcePc = R.pc; PullSourcePresentation();
        Core->SetStoryCursor(ChapterId - 1, static_cast<int32>(R.pc), {});
        if (R.state == fd2::VmRunState::Fault) { Fail(UTF8_TO_TCHAR(R.message.c_str())); return; }
        if(EndingDomainMounted && R.state==fd2::VmRunState::BudgetExhausted && (R.pc==0x22baa || R.pc==0x230bd))
        {
            fd2::SourceDispatchCompletion Ended;
            const auto Result=Context.CompleteEndingTerminal(Vm.State(),Ended);
            if(!Result.ok){Fail(UTF8_TO_TCHAR(Result.message.c_str()));return;}
            View.CampaignEnded=Ended.campaignEnded;View.Active=false;View.Completed=true;++View.Revision;return;
        }
        if (R.state != fd2::VmRunState::Halted) { ++View.Revision; return; }
        if(PhysicalCleanupActive)
        {
            if(!PhysicalRewardsRunning){Fail(TEXT("Action cleanup reached a VM return before its original reward caller"));return;}
            const auto Finished=CurrentCleanupCaller==EActionCleanupCaller::Item?Context.CompleteItemCleanup():
                CurrentCleanupCaller==EActionCleanupCaller::Spell?Context.CompleteSpellCleanup():Context.CompletePhysicalCleanup();
            if(!Finished.ok){Fail(UTF8_TO_TCHAR(Finished.message.c_str()));return;}
            PhysicalCleanupActive=PhysicalRewardsRunning=false;CurrentCleanupCaller=EActionCleanupCaller::Physical;
            View.Active=false;View.Completed=true;View.Primitive=0;++View.Revision;return;
        }
        fd2::SourceDispatchCompletion Completion;
        auto Result=Context.CompleteDispatch(Vm.State(),Completion);
        if (!Result.ok) { Fail(UTF8_TO_TCHAR(Result.message.c_str())); return; }
        View.AwaitingInterchapterMenu=Completion.requiresInterchapterMenu;
        View.AwaitingCallerCompletion=Context.State().pendingGateCaller.has_value();
        View.CampaignEnded=Completion.campaignEnded;
        if (Completion.battleReady)
        {
            //2366E /23597 read music1 from the actual source chapter after B RET.
            uint32 SourceChapter=0;
            if(!ReadGlobal(0x3c03,SourceChapter)){Fail(TEXT("B return source chapter is unbound"));return;}
            bool FoundMusic=false;
            for (const auto& Value : Array(Database,TEXT("chapters")))
                if (Number(Value->AsObject(),TEXT("id"))==static_cast<int32>(SourceChapter)+1)
                {
                    FoundMusic=true;FString MusicError;
                    if(!RequestSourceMusic(Number(Value->AsObject(),TEXT("music1_span"),-1),0,MusicError))
                    {Fail(MusicError);return;}
                    break;
                }
            if(!FoundMusic){Fail(TEXT("B return original1E63 music row is absent"));return;}
        }
        std::optional<fd2::SourceDispatchRequest> Next=Completion.next;
        if (View.AwaitingInterchapterMenu) Next.reset();
        if (!Next && PhaseEventQueue && !View.AwaitingInterchapterMenu && !View.CampaignEnded)
        {
            Result=Context.NextPhaseEvent(Next);
            if (!Result.ok) { Fail(UTF8_TO_TCHAR(Result.message.c_str())); return; }
            if (!Next) PhaseEventQueue=false;
        }
        if (Next)
        {
            FString Error; if (!StartDispatch(*Next,Error)) { Fail(Error); return; }
            continue;
        }
        if(!fd2::SourceHeapVm::Present(Vm) && !EndingRasterActive)
        {
            for(const auto& Region:Vm.State().memory)if(Region.address==0xa0000u){Vm.UnmapMemory(0xa0000u);break;}
        }
        View.Active=false; View.Completed=true; View.Primitive=0; ++View.Revision;
        RecordPhaseContinuation(); // includes1439F Confirm -> Pump returns outside Advance
        return;
    }
    Fail(TEXT("Source dispatch budget exhausted without a presentation boundary"));
}

void FFd2DosStory::Advance(double Seconds,double FrameEndSeconds)
{
    if (!FMath::IsFinite(Seconds) || Seconds < 0. || !FMath::IsFinite(FrameEndSeconds)) return;
    SourceClockSeconds=FrameEndSeconds>=0.?FrameEndSeconds:SourceClockSeconds+Seconds;
    const bool PhaseWasActive=PhaseContinuationTracking && View.Active;
    ON_SCOPE_EXIT { if(PhaseWasActive && PhaseContinuationTracking && !View.Active && !View.Faulted)RecordPhaseContinuation(); };
    if (!View.Active || View.Faulted || View.AwaitingSourceBattle || View.AwaitingCinematicBattle) return;
    if(SourceStoryWalker.Active())
    {FString Error;if(!AdvanceSourceStoryWalk(Error))Fail(Error);return;}
    if(SourceDrama.Active())
    {FString Error;if(!AdvanceSourceDrama(Error))Fail(Error);return;}
    if(SourceEndPhaseMenuActive())
    {FString Error;if(!AdvanceRestMenu(Error))Fail(Error);return;}
    if(PhaseRasterActive)
    {FString Error;if(!AdvancePhaseRaster(Seconds,Error))Fail(Error);return;}
    if(RestRasterActive)
    {FString Error;if(!AdvanceSourceRest(Error))Fail(Error);return;}
    if(ExternalMovementPlaying)
    {FString Error;if(!AdvanceSourceMovement(Error))Fail(Error);return;}
    if(View.AwaitingSourceChoice){AdvanceSourceChoice(Seconds);return;}
    if(AdvanceTextConsumer(Seconds))return;
    double Remaining = Seconds;
    for (int32 Iteration = 0; Iteration < 1024 && View.Active && !View.Faulted && !View.AwaitingConfirmation && !View.TextPrinting && !View.AwaitingSourceBattle && !View.AwaitingCinematicBattle; ++Iteration)
    {
        if (ActionCursor < Actions.Num())
        {
            const auto& Action = Actions[ActionCursor];
            if (!ActionStarted)
            {
                ActionStartedAtSourceSeconds=SourceExecutionSeconds=SourceClockSeconds-Remaining;
                if(Action.Kind==EAction::Movie)Movie.StartSourceSeconds=ActionStartedAtSourceSeconds;
                BeginAction(Action);ActionStarted=true;
            }
            const double EffectiveDuration=Action.Kind==EAction::Movie && Movie.SkipRequested ? Movie.SkipEndTime : Action.Duration;
            const double Used = FMath::Min(Remaining, FMath::Max(0.,EffectiveDuration - ActionElapsed));
            ActionElapsed += Used; Remaining -= Used;SourceExecutionSeconds=SourceClockSeconds-Remaining;
            UpdateAction(Action, Action.Duration > 0. ? FMath::Clamp(ActionElapsed / Action.Duration,0.,1.) : 1.);
            if (ActionElapsed + 1.e-9 < EffectiveDuration) return;
            // A slow host frame may consume all explicit waits before the first
            // paint. Preserve this caller until its real field source is sampled.
            if(Action.Kind==EAction::ScreenShake && Shake.SourcePixels.IsEmpty())return;
            EndAction(Action); ++ActionCursor; ActionElapsed = 0.; ActionStarted = false;
            if(ActionCursor<Actions.Num())
            {
                if(Remaining<=0.)
                {
                    //A BIOS boundary immediately enters the next F2xx redraw,
                    //before yielding its next wait even when host budget is zero.
                    const auto& NextAction=Actions[ActionCursor];
                    if(NextAction.SourceFocusStep)
                    {ActionStartedAtSourceSeconds=SourceExecutionSeconds;BeginAction(NextAction);ActionStarted=true;}
                    return;
                }
                continue;
            }
            if (View.Primitive == 0x10db2) AdvanceIconClock(); // one common redraw per drama record
        }
        if(SourceGroupEntry.Running())
        {
            FString Error;if(!ContinueSourceGroupEntry(Error)){Fail(Error);return;}
            if(SourceGroupEntry.Running()){if(Remaining<=0.)return;continue;}
        }
        if(SourceDialogueRunning())
        {
            FString Error;if(!ContinueSourceDialogue(Error)){Fail(Error);return;}
            if(SourceDialogueRunning()){if(Remaining<=0.)return;continue;}
            if(View.TextPrinting || View.AwaitingConfirmation)
            {if(Remaining>0.)AdvanceTextConsumer(Remaining);return;}
            // Closing may have completed136CC and pumped its real next caller.
            if(Remaining<=0. || !View.Active)return;
            continue;
        }
        if(ExternalFocusActive)
        {
            if(ExternalMovementActive)
            {
                ExternalFocusActive=false;FString Error;
                if(!ContinueSourceMovement(Error) || (ExternalMovementPlaying && !AdvanceSourceMovement(Error)))
                {Fail(Error);return;}
                if(ExternalFocusActive && Remaining>0.)continue;
                return;
            }
            ExternalFocusActive=false;View.Active=false;View.Completed=true;View.Primitive=0;++View.Revision;
            if(PlayerPhaseFinalFocus){FString Error;if(!CompletePlayerPhaseOuter(Error))Fail(Error);}
            return;
        }
        if(PhysicalCleanupActive && !PhysicalRewardsRunning)
        {
            FString Error;if(!StartPhysicalRewards(Error)){Fail(Error);return;}
        }
        // Pump at this loop's tail may start a child CPU while this frame
        // still has time left. Only that child's real RET may resume its
        // parent's10DB2/108CD; the generic action continuation must not do it.
        if(SourceStoryWalker.Active())
        {FString Error;if(!AdvanceSourceStoryWalk(Error))Fail(Error);return;}
        if(SourceDrama.Active())
        {FString Error;if(!AdvanceSourceDrama(Error))Fail(Error);return;}
        if (Vm.State().yielded)
        {
            auto Return=Done();
            if(Vm.State().pendingCall.address==0x151f1)
            {uint32 Tick=0;if(!ReadGlobal(0x3a2c,Tick)){Fail(TEXT("Original151F1 return word is unbound"));return;}
                Return.writesEax=true;Return.eax=Tick;}
            const auto R = Vm.ResumeHostCall(Return);
            if (!R.ok) { Fail(UTF8_TO_TCHAR(R.message.c_str())); return; }
        }
        Pump(SourceExecutionSeconds);
        if (Remaining <= 0.) return;
    }
}

bool FFd2DosStory::Confirm()
{
    if(SourceEndPhaseMenuActive() && !RestMenuInternalEntry)
        return HandleSourceEndPhaseKey(EKeys::Enter,SourceClockSeconds);
    if((!View.Active && !ExternalUiTextActive) || View.Faulted)return false;
    if(View.AwaitingSourceChoice)return HandleKey(EKeys::Enter);
    if(Movie.Active)
    {
        if(!Movie.AllowSkip)return false; // original4BAC9 discards keys when allowSkip==0
        Movie.SkipRequested=true;Movie.SkipFrame=Movie.Frame;Movie.SkipEndTime=0.;
        for(int32 I=0;I<=Movie.Frame;++I)Movie.SkipEndTime+=Movie.Frames[I].Duration;
        return true; // original DD68 is observed after this frame's millisecond wait
    }
    if(!View.AwaitingConfirmation && !View.TextPrinting)
    {
        if(EndingRasterActive){EndingKeyPending=true;return true;}
        return false;
    }
    FString Error;
    if(View.TextPrinting)
    {
        // Current151F1 finishes its BIOS tick. The next glyph's DD68 only
        // peeks, so the same key is then consumed by the following1439F.
        TextSkipKeyPending=true;return true;
    }
    else if(ExternalTextWait)
    {
        if(ExternalUiTextActive)
        {
            if(!PaintExternalWaitArrow(true,Error)){Fail(Error);return false;}
            return CompleteExternalText();
        }
        ExternalTextWait=false; View.AwaitingConfirmation=View.WaitArrow=false;
        const auto R=Vm.ResumeHostCall(Done()); if(!R.ok){Fail(UTF8_TO_TCHAR(R.message.c_str()));return false;}
        Pump(); return !View.Faulted;
    }
    else
    {
        if(DialogueOwnsVga && !PaintSourceDialogueArrow(true,Error)){Fail(Error);return false;}
        if(ExternalUiTextActive && !PaintExternalWaitArrow(true,Error)){Fail(Error);return false;}
        View.AwaitingConfirmation=View.WaitArrow=false;
        if((TextResetOnResume || TextEnded) && DialogueOwnsVga)
        {if(!CloseSourceDialogue(Error)){Fail(Error);return false;}return true;}
        if(TextResetOnResume || TextEnded)
        {
            TextResetOnResume=false; TextOwnsBox=false; View.DialogVisible=false;
            View.CurrentTextTokens.Reset(); View.SpeakerPortrait=-1; SetGlobal(0x3c67,0);
        }
        if(!TextEnded)
        {
            if(!NextTextPage(Error)){Fail(Error);return false;}
            if(View.AwaitingConfirmation || View.TextPrinting)return true;
        }
    }
    TextActive=false;
    return CompleteTextConsumer();
}

void FFd2DosStory::DrawSourceMovie(FFd2DosAssets& Assets,FFd2IndexedCanvas& Canvas)
{
    if(!Movie.HoldFrame || View.Faulted || !Movie.Frames.IsValidIndex(Movie.Frame))return;
    if(Movie.InitialPixels.IsEmpty())
    {
        for(const auto& Blit:Movie.PrefixBlits)for(int32 Y=0;Y<Blit.Size.Y;++Y)for(int32 X=0;X<Blit.Size.X;++X)
        {
            const int32 At=Y*Blit.Size.X+X;
            if(Blit.Coverage[At])Canvas.Pixel(Blit.Position.X+X,Blit.Position.Y+Y,Blit.Override<0?Blit.Indices[At]:Blit.Override);
        }
        Movie.InitialPixels=Canvas.Pixels();Movie.InitialPalette=Canvas.PaletteColors();
        if(!Movie.BaselineImage.IsEmpty())
        {
            const auto* Base=Assets.Image(Movie.BaselineImage);
            if(!Base){Fail(TEXT("Source movie fixed backdrop frame is absent"));return;}
            Canvas.Blit(*Base,Movie.BaselinePosition.X,Movie.BaselinePosition.Y);
        }
        Movie.BaselinePixels=Canvas.Pixels();
    }
    const auto& Step=Movie.Frames[Movie.Frame];const auto* Image=Assets.Image(Step.Image);
    if(!Image){Fail(TEXT("Source movie frame image is absent"));return;}
    const auto& Pixels=Step.RestoreBaseline?Movie.BaselinePixels:Movie.InitialPixels;
    for(int32 Y=0;Y<200;++Y)for(int32 X=0;X<320;++X)Canvas.Pixel(X,Y,Pixels[Y*320+X]);
    Canvas.Blit(*Image,Step.Position.X,Step.Position.Y);
    if(Movie.PaletteMode==1)
    {
        if(Image->Width!=320 || Image->Height!=200){Fail(TEXT("Source ANI frame dimensions differ from VGA320x200"));return;}
        const auto* Colors=Step.PaletteInitialized?Assets.Palette(Image->Palette):&Movie.InitialPalette;
        if(!Colors || Colors->Num()!=256){Fail(TEXT("Source ANI palette is absent"));return;}
        Canvas.SetPalette(*Colors);
    }
    else if(Movie.PaletteMode==2)
    {
        if(SourcePaletteBase.Num()!=256){Fail(TEXT("Source full-palette write has no captured3A65 bytes"));return;}
        Canvas.SetPalette(SourcePaletteBase);
    }
}

void FFd2DosStory::DrawSourceUnitFlash(FFd2DosAssets& Assets,FFd2IndexedCanvas& Canvas)
{
    if(!UnitFlash.Active || View.Faulted)return;
    if(UnitFlash.PreviousPixels.IsEmpty())UnitFlash.PreviousPixels=Canvas.Pixels();
    for(int32 Y=4;Y<196;++Y)for(int32 X=4;X<316;++X)
        Canvas.Pixel(X,Y,UnitFlash.PreviousPixels[Y*320+X]);
    if(!(UnitFlash.Tick&1))return; // source original-image wait1, tinted-image wait1, repeated5
    for(const auto& Sprite:UnitFlash.Sprites)
    {
        const auto* Image=Assets.Image(Sprite.Image);
        if(!Image || Image->Width!=24 || Image->Height!=24)
        {Fail(TEXT("Source19A22 requires its original24x24 icon stream"));return;}
        for(int32 Y=0;Y<Image->Height;++Y)for(int32 X=0;X<Image->Width;++X)
        {
            const int32 At=Y*Image->Width+X,ToX=Sprite.Position.X+X,ToY=Sprite.Position.Y+Y;
            if(ToX>=4 && ToX<316 && ToY>=4 && ToY<196 && (Image->Coverage.IsEmpty() || Image->Coverage[At]))
                Canvas.Pixel(ToX,ToY,200);
        }
    }
}

void FFd2DosStory::DrawSourceDeath(FFd2DosAssets& Assets,FFd2IndexedCanvas& Canvas)
{
    if(!Death.Active || View.Faulted)return;
    if(Death.Tick<13){Death.PreviousPixels=Canvas.Pixels();return;}
    const int32 Frame=Death.Tick-13;
    if(Frame<6)
    {
        if(Death.PreviousPixels.Num()!=320*200)
        {Fail(TEXT("Source death effect requires its preceding rendered turn frame"));return;}
        for(int32 Y=4;Y<196;++Y)for(int32 X=4;X<316;++X)Canvas.Pixel(X,Y,Death.PreviousPixels[Y*320+X]);
    }
    // Source first six frames accumulate over the final rotating-body image;
    // frames6..11 restore the field without dead units before each PCX draw.
    for(int32 Index=Frame<6?0:Frame;Index<=Frame;++Index)
    {
        const auto* Image=Assets.Image(FString::Printf(TEXT("ui/005/%03d"),68+Index));
        if(!Image){Fail(TEXT("Source death PCX frame is absent"));return;}
        for(const FIntPoint Position:Death.EffectPositions)
            for(int32 Y=0;Y<Image->Height;++Y)for(int32 X=0;X<Image->Width;++X)
            {
                const uint8 Color=Image->Indices[Y*Image->Width+X];const int32 DX=Position.X+X,DY=Position.Y+Y;
                if(Color && DX>=4&&DX<316&&DY>=4&&DY<196)Canvas.Pixel(DX,DY,Color);
            }
    }
}

void FFd2DosStory::DrawSourceDialogue(FFd2DosAssets& Assets,FFd2IndexedCanvas& Canvas)
{
    if(SourceDialogueRasterActive() || SourceDialogueFramePending()){DrawSourceDialogueVga(Canvas);return;}
    RasterAssets=&Assets;
    DrawBeamDisplay(Canvas);
    DrawSourceDeath(Assets,Canvas);DrawSourceUnitFlash(Assets,Canvas);
    if(EndingRasterActive){DrawDirectVga(Canvas);DrawSourceMovie(Assets,Canvas);}
    else {DrawSourceMovie(Assets,Canvas);DrawDirectVga(Canvas);}
    // Replay direct source VGA blits until an actual field-redraw primitive.
    // Transparent commands preserve earlier writes; freeing a source allocation
    // does not erase pixels which it already drew.
    for(const auto& Blit:ScreenBlits)
        for(int32 Y=0;Y<Blit.Size.Y;++Y)for(int32 X=0;X<Blit.Size.X;++X)
        {
            const int32 At=Y*Blit.Size.X+X;
            if(Blit.Coverage[At])Canvas.Pixel(Blit.Position.X+X,Blit.Position.Y+Y,Blit.Override<0?Blit.Indices[At]:Blit.Override);
        }
    if(View.DialogVisible && !EndingRasterActive)
    {
        const auto* Box=Assets.Image(TEXT("dialog/box"));
        if(!Box){Fail(TEXT("Source dialogue box asset is absent"));return;}
        Canvas.Blit(*Box,5,View.DialogTop?2:112);
        if(View.SpeakerPortrait>=0)
        {
            const auto* Portrait=Assets.Image(FString::Printf(TEXT("portraits/%03d/%d"),View.SpeakerPortrait,View.PortraitFrame));
            if(!Portrait){Fail(TEXT("Source portrait mouth frame is absent"));return;}
            Canvas.Blit(*Portrait,View.PortraitPosition.X,View.PortraitPosition.Y,false,View.PortraitMirrored);
        }
    }
    if(!View.CurrentTextTokens.IsEmpty() && !EndingRasterActive)
    {
        const auto* Atlas=Assets.Image(TEXT("glyphs/atlas"));
        if(!Atlas){Fail(TEXT("Source glyph atlas is absent"));return;}
        int32 X=View.TextPosition.X,Y=View.TextPosition.Y;
        const int32 Columns=Atlas->Width/16;
        for(const int32 Token:View.CurrentTextTokens)
        {
            if(Token==0xfffe){X=View.TextPosition.X;Y+=View.TextLineAdvance;continue;}
            const uint16* Extension=Fd2DosEasyItems::GlyphRows(Token);
            const int32 SX=(Token%Columns)*16,SY=(Token/Columns)*16;
            if(Token<0 || (!Extension && SY+16>Atlas->Height)){Fail(TEXT("Source dialogue glyph is outside the atlas"));return;}
            if(View.TextBackground)Canvas.Rect(X,Y,16,16,View.TextBackground,true);
            if(Token==10){X+=16;continue;}
            for(int32 Row=0;Row<16;++Row)for(int32 Col=0;Col<16;++Col)
                if(Extension ? (Extension[Row] & (1u<<(15-Col)))!=0 : Atlas->Indices[(SY+Row)*Atlas->Width+SX+Col]!=0)
                {
                    Canvas.Pixel(X+Col-1,Y+Row+1,View.TextShadow);
                    Canvas.Pixel(X+Col,Y+Row+1,View.TextShadow);
                    Canvas.Pixel(X+Col,Y+Row,View.TextForeground);
                }
            X+=16;
        }
    }
    if(View.AwaitingConfirmation && View.WaitArrow)
    {
        const auto* Arrow=Assets.Image(FString::Printf(TEXT("ui/005/%03d"),18+View.WaitArrowFrame));
        if(!Arrow){Fail(TEXT("Source dialogue wait arrow is absent"));return;}
        Canvas.Blit(*Arrow,View.WaitArrowPosition.X,View.WaitArrowPosition.Y);
    }
    DrawSourceChoice(Assets,Canvas);
}

void FFd2DosStory::DrawBeamUnderlay(FFd2DosAssets& Assets,FFd2IndexedCanvas& Canvas)
{
    if(!Beam.HoldFrame || View.Faulted)return;
    if(!Beam.MemoryBacked)
    {
        // Standalone raster consumers supply their explicitly defined surface.
        // The live21D60 owner already copied its VM temporary into this scope.
        if(Beam.CompletedFrame){if(!RestoreSourceFrame(Canvas,Beam.CompletedFrame))Fail(TEXT("Source beam completed frame changed physical drawing domain"));return;}
        if(!Beam.BaselineFrame)Beam.BaselineFrame=MakeShared<FFd2IndexedCanvas>(Canvas);
        if(!RestoreSourceFrame(Canvas,Beam.BaselineFrame)){Fail(TEXT("Source beam baseline changed physical drawing domain"));return;}
    }
    const auto* Lut=Assets.Image(FString::Printf(TEXT("ui/003/%03d"),9-Beam.Frame));
    if(!Lut || Lut->Indices.Num()!=256){Fail(TEXT("Source21D60 remap lookup is absent"));return;}
    const int32 Radius=Beam.Radius+Beam.Frame*Beam.RadiusStep;
    if(!RemapSourceEllipse(Canvas,*Lut,Beam.Center,Radius,16,0,192))Fail(TEXT("Source beam LUT reads unknown field bytes"));
}

void FFd2DosStory::DrawBeamOverlay(FFd2DosAssets& Assets,FFd2IndexedCanvas& Canvas)
{
    if(!Beam.HoldFrame || View.Faulted)return;
    if(!Beam.MemoryBacked && Beam.CompletedFrame){if(!RestoreSourceFrame(Canvas,Beam.CompletedFrame))Fail(TEXT("Source beam completed frame changed physical drawing domain"));return;}
    const auto* Lut=Assets.Image(FString::Printf(TEXT("ui/003/%03d"),9-Beam.Frame));
    if(!Lut || Lut->Indices.Num()!=256){Fail(TEXT("Source21D60 remap lookup is absent"));return;}
    const int32 Radius=Beam.Radius+Beam.Frame*Beam.RadiusStep;
    // FEF1 has already drawn actors AND10134 foreground at this point.
    if(!RemapSourceEllipse(Canvas,*Lut,Beam.Center,Radius,16,Beam.Center.Y,192))
    {Fail(TEXT("Source beam second LUT reads unknown field bytes"));return;}
    const int32 Half=static_cast<int32>(Radius*1.6);
    for(int32 Y=0;Y<FMath::Min(192,Beam.Center.Y);++Y)
        if(!RemapRow(Canvas,*Lut,Beam.Center.X-Half,Beam.Center.X+Half,Y))
        {Fail(TEXT("Source beam row LUT reads unknown field bytes"));return;}
    if(!Beam.MemoryBacked && Beam.Frame==8)Beam.CompletedFrame=MakeShared<FFd2IndexedCanvas>(Canvas);
}

void FFd2DosStory::DrawDirectVga(FFd2IndexedCanvas& Canvas)
{
    if(!DirectVgaActive || View.Faulted)return;
    for(const auto& Region:Vm.State().memory)if(Region.address==0xa0000 && Region.bytes.size()==320*200)
    {
        for(int32 Y=0;Y<200;++Y)for(int32 X=0;X<320;++X)Canvas.Pixel(X,Y,Region.bytes[Y*320+X]);
        if(DirectVgaPalette.Num()==256 && View.PaletteWriteRevision==DirectVgaPaletteRevision)Canvas.SetPalette(DirectVgaPalette);
        return;
    }
    Fail(TEXT("Held source VGA frame no longer has its mapped pixel bytes"));
}

void FFd2DosStory::DrawSourcePalette(FFd2DosAssets& Assets,FFd2IndexedCanvas& Canvas)
{
    if(View.Faulted || CommandRing.Active() || SourceEndPhaseMenuActive() || RestMenuHeld || PhaseRasterActive || PhaseRasterFramePending || RestRasterActive || RestRasterFramePending)return; // actual phase DAC already belongs to its raster
    // A handoff samples the actual battle DAC. Merely changing3A65 does not
    // write the DAC; only the next source F488/F53A/1CC6D/1CFCA replaces it.
    if(DirectVgaActive && DirectVgaPalette.Num()==256 && View.PaletteWriteRevision==DirectVgaPaletteRevision)return;
    if(Movie.HoldFrame && Movie.PaletteMode==1)return; // latest ANI DAC write owns these colors
    const bool Adjust=View.FadeToBlack>0.f || View.PaletteAddLevel>0;
    const auto* Master=Assets.Palette(TEXT("master"));
    const bool Custom=SourcePaletteBase.Num()==256 && Master && SourcePaletteBase!=*Master;
    if(!Adjust && !Custom && !DirectVgaActive && !(Movie.HoldFrame && Movie.PaletteMode==2))return;
    if(SourcePaletteBase.Num()!=256){Fail(TEXT("Source palette operation has no captured3A65 bytes"));return;}
    TArray<FColor> Colors=SourcePaletteBase;
    const int32 Subtract=FMath::RoundToInt(FMath::Clamp(View.FadeToBlack,0.f,1.f)*64.f);
    for(auto& Color:Colors)
    {
        Color.R=FMath::Clamp((Color.R>>2)-Subtract+View.PaletteAddLevel,0,63)<<2;
        Color.G=FMath::Clamp((Color.G>>2)-Subtract+View.PaletteAddLevel,0,63)<<2;
        Color.B=FMath::Clamp((Color.B>>2)-Subtract+View.PaletteAddLevel,0,63)<<2;
    }
    Canvas.SetPalette(Colors);
}

void FFd2DosStory::DrawSourceUnderlay(FFd2DosAssets& Assets,FFd2IndexedCanvas& Canvas)
{
    DrawBeamUnderlay(Assets,Canvas);
    if(!Teleport.Active || View.Faulted)return;
    const int32 ImageId=Teleport.Phase==0?114+Teleport.Frame:124; //1FA26: (0x1F6-6)/4
    const auto* Circle=Assets.Image(FString::Printf(TEXT("ui/006/%03d"),ImageId));
    if(!Circle) { Fail(TEXT("Original teleport circle image is missing")); return; }
    NonzeroBlit(Canvas,*Circle,4+(Teleport.Origin.X-View.CameraCell.X)*24,5+(Teleport.Origin.Y-View.CameraCell.Y)*24);
    if(Teleport.Phase>0)
    {
        const auto* Lut=Assets.Image(FString::Printf(TEXT("ui/003/%03d"),Teleport.Frame));
        if(!Lut || Lut->Indices.Num()!=256) { Fail(TEXT("Original teleport palette remap is missing")); return; }
        const int32 Top=Teleport.Phase==1?(Teleport.BeamCenter.Y/5)*Teleport.Frame:0;
        if(!RemapEllipse(Canvas,*Lut,Teleport.BeamCenter,Top,192))Fail(TEXT("Source teleport LUT reads unknown field bytes"));
    }
}

void FFd2DosStory::DrawSourceOverlay(FFd2DosAssets& Assets,FFd2IndexedCanvas& Canvas)
{
    if(!Canvas.SourceSurfaceActive())DrawScreenShake(Assets,Canvas);
    DrawBeamOverlay(Assets,Canvas);
    if(!Teleport.Active || Teleport.Phase==0 || View.Faulted)return;
    const auto* Lut=Assets.Image(FString::Printf(TEXT("ui/003/%03d"),Teleport.Frame));
    if(!Lut || Lut->Indices.Num()!=256) { Fail(TEXT("Original teleport palette remap is missing")); return; }
    const int32 Top=Teleport.Phase==1?(Teleport.BeamCenter.Y/5)*Teleport.Frame:0;
    // 1F78E restores units between the first and second ellipse, then remaps
    // the rectangular beam. The 256-byte FDOTHER3 records are lookup tables.
    if(!RemapEllipse(Canvas,*Lut,Teleport.BeamCenter,Teleport.BeamCenter.Y,192))
    {Fail(TEXT("Source teleport second LUT reads unknown field bytes"));return;}
    for(int32 Y=FMath::Max(0,Top);Y<FMath::Min(192,Teleport.BeamCenter.Y);++Y)
        if(!RemapRow(Canvas,*Lut,Teleport.BeamCenter.X-17,Teleport.BeamCenter.X+17,Y))
        {Fail(TEXT("Source teleport row LUT reads unknown field bytes"));return;}
    if(Teleport.Phase==1 || Teleport.Phase==2) Teleport.PreviousFrame=MakeShared<FFd2IndexedCanvas>(Canvas);
    if(Teleport.Phase==3)
    {
        if(!Teleport.PreviousFrame || Teleport.PreviousFrame->SourceSurfaceActive()!=Canvas.SourceSurfaceActive())
        { Fail(TEXT("Teleport row restoration needs its preceding rendered source frame")); return; }
        const int32 Left=4+(Teleport.Origin.X-View.CameraCell.X)*24;
        const int32 StartY=4+(Teleport.Origin.Y-View.CameraCell.Y)*24+(Teleport.RowCount==18?0:-6);
        struct FRowPixel {int32 X,Y;uint8 Index;bool Known;};TArray<FRowPixel> RestoredRows;
        for(int32 Y=StartY;Y<StartY+Teleport.Rows;++Y)for(int32 X=Left;X<Left+24;++X)
        {
            uint8 Index=0;bool Known=false;
            if(Canvas.ReadPixel(X,Y,Index,Known))RestoredRows.Add({X,Y,Index,Known});
        }
        if(!RestoreSourceFrame(Canvas,Teleport.PreviousFrame))
        {Fail(TEXT("Source teleport restoration changed physical drawing domain"));return;}
        for(const auto& Pixel:RestoredRows)Canvas.SourcePixel(Pixel.X,Pixel.Y,Pixel.Index,Pixel.Known);
    }
}

void FFd2DosStory::DrawSourceScreenOverlay(FFd2DosAssets& Assets,FFd2IndexedCanvas& Canvas)
{if(SourceGroupEntry.Running() || SourceGroupEntryHeld){DrawSourceGroupEntry(Canvas);return;}
 if(SourceEndPhaseMenuActive() || RestMenuHeld){DrawSourceEndPhaseMenu(Canvas);return;}
 if(RestRasterActive || RestRasterFramePending){RestRaster.Render(Canvas);return;}
 if(PhaseRasterActive || PhaseRasterFramePending){PhaseRaster.Render(Canvas);return;}DrawScreenShake(Assets,Canvas);}

void FFd2DosStory::Fail(const FString& Error)
{
    View.Faulted = true; View.Error = Error; View.AwaitingConfirmation = false; ++View.Revision;
}

bool FFd2DosStory::IsSourceRewardActive() const
{
    if (!View.Active || View.Faulted)
    {
        return false;
    }
    // Boss/leader death speeches (type 3: bb_0x18373) and D_events (type 2:
    // bb_0x18352, e.g. Ch17 0x32a8e entries 3 & 4) print chapter FDTXT chunks
    // (TextChunk > 0) while PhysicalRewardsRunning is true. Never classify them
    // as system item/gold rewards, or TacticalPresentation hides the dialogue.
    if (View.DialogVisible && View.TextChunk > 0)
    {
        return false;
    }
    if ((View.SourcePc >= 0x18165u && View.SourcePc <= 0x18436u &&
         !(View.SourcePc >= 0x18352u && View.SourcePc <= 0x18398u)) ||
        View.SourcePc == 0x20306u)
    {
        return true;
    }
    if (View.AwaitingSourceChoice && (SourceChoice == ESourceChoice::Confirmation || SourceChoice == ESourceChoice::Inventory))
    {
        return true;
    }
    if (View.DialogVisible && View.TextChunk == 0)
    {
        if (View.TextEntry == 432 || View.TextEntry == 433 || View.TextEntry == 434 || View.TextEntry == 435 || View.TextEntry == 480)
        {
            return true;
        }
        if (View.TextEntry == 422 && View.SourcePc >= 0x32f9cu && View.SourcePc <= 0x330deu)
        {
            return true;
        }
    }
    return false;
}

int32 FFd2DosStory::SourceRewardActorSlot() const
{
    if (!IsSourceRewardActive())
    {
        return -1;
    }
    if (View.AwaitingSourceChoice && SourceChoice == ESourceChoice::Inventory && ChoiceActor >= 0)
    {
        return ChoiceActor;
    }
    if (View.SourcePc >= 0x18176u && View.SourcePc <= 0x18436u)
    {
        return static_cast<int32>(Vm.State().registers[static_cast<size_t>(fd2::VmRegister::Edi)]);
    }
    if (PhysicalCleanupActive && Core && Core->State().pending.cleanup.recipient.Valid())
    {
        return Core->State().pending.cleanup.recipient.value;
    }
    if (Core)
    {
        for (const auto& U : Core->State().units)
        {
            if (U.Alive() && U.camp == fd2::Camp::Friend && U.cell.x == View.CursorCell.X && U.cell.y == View.CursorCell.Y)
            {
                return U.slot.value;
            }
        }
        if (View.SpeakerPortrait >= 0)
        {
            for (const auto& U : Core->State().units)
            {
                if (U.Alive() && U.camp == fd2::Camp::Friend && U.form.value == View.SpeakerPortrait)
                {
                    return U.slot.value;
                }
            }
        }
    }
    return -1;
}

TSharedPtr<FJsonObject> FFd2DosStory::StateJson() const
{
    auto O = MakeShared<FJsonObject>();
    O->SetBoolField(TEXT("active"),View.Active); O->SetBoolField(TEXT("completed"),View.Completed);
    O->SetBoolField(TEXT("campaign_bound"),CampaignBound);
    O->SetBoolField(TEXT("source_command_ring_active"),CommandRing.Active());
    O->SetNumberField(TEXT("source_command_ring_pc"),CommandRingPc);
    O->SetNumberField(TEXT("source_command_ring_copies"),CommandRingWrites);
    O->SetBoolField(TEXT("source_end_phase_menu_active"),SourceEndPhaseMenuActive());
    O->SetBoolField(TEXT("source_end_phase_menu_frame_pending"),RestMenuHeld);
    O->SetBoolField(TEXT("source_player_phase_caller_active"),PlayerPhaseOuterActive);
    O->SetBoolField(TEXT("source_player_phase_final_focus"),PlayerPhaseFinalFocus);
    O->SetNumberField(TEXT("end_phase_menu_stage"),static_cast<int32>(RestMenuStage));
    O->SetBoolField(TEXT("end_phase_choice_active"),RestMenuStage==ERestMenuStage::Choice);
    {uint32 EndPhaseSel=0;FString Unused;if(RestMenuStage==ERestMenuStage::Choice&&const_cast<FFd2DosStory*>(this)->ReadSourceMemory(0x3c57,4,EndPhaseSel,Unused))O->SetNumberField(TEXT("end_phase_choice_selected"),EndPhaseSel);else O->SetNumberField(TEXT("end_phase_choice_selected"),0);}
    O->SetNumberField(TEXT("end_phase_menu_pc"),RestMenuPc);O->SetNumberField(TEXT("end_phase_menu_seconds"),RestMenuClock);
    O->SetNumberField(TEXT("end_phase_menu_text_return"),RestMenuTextReturn);O->SetNumberField(TEXT("end_phase_menu_hold_until"),RestMenuHoldUntil);
    O->SetNumberField(TEXT("end_phase_menu_writes"),RestMenuWrites);O->SetNumberField(TEXT("player_phase_return_seconds"),PlayerPhaseReturn);
    O->SetBoolField(TEXT("source_rest_presentation_active"),RestRasterActive);
    O->SetBoolField(TEXT("source_rest_frame_pending"),RestRasterFramePending);
    O->SetBoolField(TEXT("rest_icons_hydrated"),RestIconsHydrated);
    O->SetNumberField(TEXT("rest_started_seconds"),RestStartedSeconds);
    O->SetStringField(TEXT("rest_last_event"),RestLastEvent);
    O->SetNumberField(TEXT("rest_last_event_seconds"),RestLastEventSeconds);
    O->SetNumberField(TEXT("rest_last_event_value"),RestLastEventValue);
    if(RestRasterActive){O->SetNumberField(TEXT("rest_source_seconds"),RestRaster.SourceSeconds());O->SetNumberField(TEXT("rest_source_pc"),RestRaster.SourcePc());}
    O->SetBoolField(TEXT("source_phase_presentation_active"),PhaseRasterActive);
    O->SetBoolField(TEXT("phase_resources_hydrated"),PhaseResourcesHydrated);
    O->SetBoolField(TEXT("phase_frame_pending"),PhaseRasterFramePending);
    O->SetBoolField(TEXT("phase_continuation_ready"),SourcePhaseContinuationReady());
    O->SetNumberField(TEXT("phase_return_seconds"),PhaseReturnSeconds);O->SetNumberField(TEXT("phase_unused_seconds"),PhaseReturnUnusedSeconds);
    O->SetStringField(TEXT("phase_last_event"),PhaseLastEvent);O->SetNumberField(TEXT("phase_last_event_value"),PhaseLastEventValue);
    O->SetNumberField(TEXT("phase_last_event_seconds"),PhaseLastEventSeconds);O->SetNumberField(TEXT("phase_started_seconds"),PhaseStartedSeconds);
    if(PhaseResourcesHydrated)O->SetStringField(TEXT("phase_resource_domain"),TEXT("Legacy checkpoint immutable FDOTHER5 payload; no original heap allocation history is inferred."));
    if(PhaseRasterActive){O->SetNumberField(TEXT("phase_source_seconds"),PhaseRaster.SourceSeconds());O->SetNumberField(TEXT("phase_source_pc"),PhaseRaster.SourcePc());}
    uint32 SourceIndex=0;
    if(ReadGlobal(0x3c03,SourceIndex))O->SetNumberField(TEXT("source_chapter_index"),SourceIndex);
    if(Context.State().pendingDispatch)O->SetNumberField(TEXT("pending_dispatch_chapter"),Context.State().pendingDispatch->chapter.value);
    O->SetNumberField(TEXT("background_scroll_speed"),View.BackgroundScrollSpeed);
    O->SetNumberField(TEXT("background_resource_map"),View.BackgroundResourceMap);O->SetNumberField(TEXT("background_revision"),View.BackgroundRevision);
    O->SetNumberField(TEXT("cell_resource_map"),Context.State().cellResourceMap.value);O->SetNumberField(TEXT("shape_resource_map"),Context.State().shapeResourceMap.value);
    O->SetBoolField(TEXT("shape_images_hydrated_on_restore"),ShapeImagesHydratedOnRestore);
    if(ShapeImagesHydratedOnRestore)O->SetStringField(TEXT("shape_image_migration"),TEXT("Strict idle snapshot validated before binding its immutable FDSHAP image payload from the saved shape-resource identity; party, RNG, flags and field cells are unchanged."));
    O->SetBoolField(TEXT("source_sound_stop"),View.SoundStop);O->SetNumberField(TEXT("source_sound_loop_count"),View.SoundLoopCount);
    O->SetBoolField(TEXT("program_domain_extended_on_restore"),ProgramUpgradedOnRestore);
    O->SetBoolField(TEXT("legacy_presentation_initialized"),LegacyPresentationInitialized);
    if(ProgramUpgradedOnRestore || LegacyPresentationInitialized)
        O->SetStringField(TEXT("checkpoint_migration"),TEXT("Validated source save4 idle state; exact seven-helper VM checksum/digest verified before an instruction-preserving extension. Missing new presentation globals use source startup values; historical mouth phase was not present in the old format."));
    O->SetBoolField(TEXT("awaiting_interchapter_menu"),View.AwaitingInterchapterMenu);
    O->SetBoolField(TEXT("awaiting_caller_completion"),View.AwaitingCallerCompletion);
    O->SetBoolField(TEXT("awaiting_source_battle"),View.AwaitingSourceBattle);
    O->SetBoolField(TEXT("awaiting_cinematic_battle"),View.AwaitingCinematicBattle);
    O->SetBoolField(TEXT("direct_vga_holds_frame"),DirectVgaActive);
    O->SetBoolField(TEXT("source_dialogue_active"),DialogueOwnsVga);
    O->SetBoolField(TEXT("source_dialogue_frame_pending"),DialogueFramePending);
    O->SetBoolField(TEXT("source_group_entry_active"),SourceGroupEntry.Running());
    O->SetBoolField(TEXT("source_group_entry_frame_pending"),SourceGroupEntryHeld);
    O->SetNumberField(TEXT("source_group_entry_copies"),SourceGroupEntryCopies);
    O->SetNumberField(TEXT("source_group_entry_instructions"),SourceGroupEntry.Instructions());
    O->SetNumberField(TEXT("source_palette_pointer"),SourcePalettePointer);
    O->SetBoolField(TEXT("source_palette_hydrated_on_restore"),PaletteHydratedOnRestore);
    if(PaletteHydratedOnRestore)O->SetStringField(TEXT("source_palette_migration"),TEXT("Strict idle snapshot validated before binding the omitted source23628 FDOTHER0 palette allocation; no party, RNG or field flags changed."));
    if(Context.State().sourceBattle)
    {O->SetNumberField(TEXT("source_battle_actor"),Context.State().sourceBattle->actor.value);O->SetNumberField(TEXT("source_battle_target"),Context.State().sourceBattle->target.value);}
    O->SetBoolField(TEXT("campaign_ended"),View.CampaignEnded);
    O->SetBoolField(TEXT("faulted"),View.Faulted); O->SetStringField(TEXT("error"),View.Error);
    O->SetNumberField(TEXT("map"),View.CurrentMap); O->SetNumberField(TEXT("camera_x"),View.CameraCell.X); O->SetNumberField(TEXT("camera_y"),View.CameraCell.Y);
    O->SetStringField(TEXT("camera_units"),TEXT("top-left source cells, 24 pixels per cell"));
    O->SetNumberField(TEXT("source_pc"),View.SourcePc); O->SetNumberField(TEXT("primitive"),View.Primitive);
    O->SetNumberField(TEXT("executed_instructions"),Vm.State().executed);
    O->SetBoolField(TEXT("vm_yielded"),Vm.State().yielded);O->SetBoolField(TEXT("vm_halted"),Vm.State().halted);
    O->SetBoolField(TEXT("physical_cleanup_active"),PhysicalCleanupActive && CurrentCleanupCaller==EActionCleanupCaller::Physical);
    O->SetBoolField(TEXT("spell_cleanup_active"),PhysicalCleanupActive && CurrentCleanupCaller==EActionCleanupCaller::Spell);
    O->SetBoolField(TEXT("item_cleanup_active"),PhysicalCleanupActive && CurrentCleanupCaller==EActionCleanupCaller::Item);
    O->SetBoolField(TEXT("physical_reward_vm_running"),PhysicalRewardsRunning);
    O->SetBoolField(TEXT("source_reward_active"),IsSourceRewardActive());
    O->SetNumberField(TEXT("source_reward_actor"),SourceRewardActorSlot());
    O->SetBoolField(TEXT("ending_domain_mounted"),EndingDomainMounted);
    O->SetBoolField(TEXT("ending_raster_active"),EndingRasterActive);
    O->SetBoolField(TEXT("ending_key_pending"),EndingKeyPending);
    O->SetBoolField(TEXT("external_confirmation_active"),ExternalUiConfirmationActive);
    O->SetBoolField(TEXT("external_confirmation_finished"),ExternalUiConfirmationFinished);
    O->SetNumberField(TEXT("external_confirmation_entry_copies"),ExternalConfirmationEntryCopies);
    O->SetNumberField(TEXT("external_confirmation_exit_copies"),ExternalConfirmationExitCopies);
    O->SetBoolField(TEXT("external_text_active"),ExternalUiTextActive);
    O->SetBoolField(TEXT("external_text_finished"),ExternalUiTextFinished);
    O->SetNumberField(TEXT("external_text_return_seconds"),ExternalUiTextReturnSeconds);
    O->SetNumberField(TEXT("external_text_frame_writes"),ExternalUiFrameWrites);
    O->SetNumberField(TEXT("external_text_entry_copies"),ExternalUiEntranceCopies);
    O->SetNumberField(TEXT("vm_pending_call"),Vm.State().pendingCall.address);
    O->SetBoolField(TEXT("icon_cache_hydrated_on_restore"),IconCacheHydratedOnRestore);
    uint32 IconCount=0;if(ReadGlobal(0x3bdf,IconCount))O->SetNumberField(TEXT("source_icon_cache_count"),IconCount);
    if(IconCacheHydratedOnRestore)O->SetStringField(TEXT("icon_cache_hydration"),TEXT("Strict idle snapshot omitted E761 cache; rebuilt constructor order from persistent party identity and original roster bytes, retaining explicit raw+2 writes. Historical freed-cache bytes were not saved."));
    O->SetBoolField(TEXT("icon_clock_hydrated_on_restore"),IconClockHydratedOnRestore);
    if(IconClockHydratedOnRestore)O->SetStringField(TEXT("icon_clock_hydration"),TEXT("Legacy idle checkpoint omitted3C07/0B/0F; source initialized zero restored, historical phase unavailable"));
    O->SetNumberField(TEXT("icon_fast_phase"),FastPhase); O->SetNumberField(TEXT("icon_slow_phase"),SlowPhase);
    O->SetNumberField(TEXT("source_field_copies"),SourceFieldCopies);
    O->SetBoolField(TEXT("source_story_focus_active"),SourceStoryFocusActive());
    O->SetNumberField(TEXT("source_cursor_x"),View.CursorCell.X);O->SetNumberField(TEXT("source_cursor_y"),View.CursorCell.Y);
    O->SetNumberField(TEXT("source_execution_seconds"),SourceExecutionSeconds);
    uint32 RelativeX=0,RelativeY=0,IconLastTick=0;
    if(ReadGlobal(0x3ab9,RelativeX))O->SetNumberField(TEXT("source_relative_cursor_x"),static_cast<int32>(RelativeX));
    if(ReadGlobal(0x3abd,RelativeY))O->SetNumberField(TEXT("source_relative_cursor_y"),static_cast<int32>(RelativeY));
    if(ReadGlobal(0x3c0f,IconLastTick))O->SetNumberField(TEXT("icon_last_tick"),static_cast<int32>(IconLastTick));
    O->SetBoolField(TEXT("awaiting_confirmation"),View.AwaitingConfirmation);
    O->SetBoolField(TEXT("awaiting_source_choice"),View.AwaitingSourceChoice);
    O->SetNumberField(TEXT("source_choice_kind"),static_cast<int32>(SourceChoice));
    O->SetNumberField(TEXT("source_choice_selected"),ChoiceSelected);
    O->SetNumberField(TEXT("source_choice_actor"),ChoiceActor);
    O->SetBoolField(TEXT("source_choice_layout_ready"),ChoiceMenuReady);
    O->SetBoolField(TEXT("ui_clock_hydrated_on_restore"),UiClockHydratedOnRestore);
    O->SetBoolField(TEXT("external_source_focus"),ExternalFocusActive);
    O->SetBoolField(TEXT("source_move_awaiting_player_menu"),SourceMoveAwaitingPlayerMenu);
    O->SetNumberField(TEXT("source_move_menu_ready_seconds"),SourceMoveMenuReadySeconds);
    O->SetBoolField(TEXT("source_movement_active"),ExternalMovementActive);
    O->SetBoolField(TEXT("source_walking_active"),ExternalMovementPlaying);
    O->SetNumberField(TEXT("source_move_focus_remaining"),SourceMoveFocusRemaining);
    O->SetBoolField(TEXT("walk_clock_hydrated_on_restore"),WalkClockHydratedOnRestore);
    if(WalkClockHydratedOnRestore)O->SetStringField(TEXT("walk_clock_hydration"),TEXT("Legacy idle checkpoint omitted source viewport dimensions or3A0C/4132; restored verified LE startup values. Historical wait/sound phase was not saved."));
    if(Context.State().pendingSourceMove)
    {
        const auto& Move=*Context.State().pendingSourceMove;
        O->SetNumberField(TEXT("source_move_actor"),Move.actor.value);
        O->SetNumberField(TEXT("source_move_next_cell"),Move.nextCell);
        O->SetNumberField(TEXT("source_move_path_cells"),Move.path.size());
        O->SetNumberField(TEXT("source_move_phase"),SourceWalker.View().Phase);
    }
    O->SetBoolField(TEXT("text_skip_key_pending"),TextSkipKeyPending);
    O->SetBoolField(TEXT("text_printing"),View.TextPrinting); O->SetBoolField(TEXT("dialog_visible"),View.DialogVisible);
    O->SetNumberField(TEXT("portrait_frame"),View.PortraitFrame); O->SetNumberField(TEXT("text_write_pointer"),TextWritePointer);
    O->SetBoolField(TEXT("wait_arrow"),View.WaitArrow);
    O->SetNumberField(TEXT("wait_arrow_frame"),View.WaitArrowFrame);
    O->SetNumberField(TEXT("wait_arrow_x"),View.WaitArrowPosition.X);
    O->SetNumberField(TEXT("wait_arrow_y"),View.WaitArrowPosition.Y);
    O->SetNumberField(TEXT("wait_started_at_source_seconds"),View.WaitStartedAtSourceSeconds);
    O->SetNumberField(TEXT("wait_blink_countdown"),WaitBlinkCountdown);
    O->SetBoolField(TEXT("wait_portrait_closed"),WaitPortraitClosed);
    O->SetNumberField(TEXT("wait_random_draws"),WaitRandomDraws);
    O->SetNumberField(TEXT("palette_add_level"),View.PaletteAddLevel);
    O->SetNumberField(TEXT("fade_to_black"),View.FadeToBlack);
    O->SetNumberField(TEXT("camera_pixel_offset_x"),View.CameraPixelOffset.X);
    O->SetNumberField(TEXT("camera_pixel_offset_y"),View.CameraPixelOffset.Y);
    O->SetBoolField(TEXT("teleport_active"),Teleport.Active);
    O->SetNumberField(TEXT("teleport_slot"),Teleport.Slot);
    O->SetNumberField(TEXT("teleport_origin_x"),Teleport.Origin.X);
    O->SetNumberField(TEXT("teleport_origin_y"),Teleport.Origin.Y);
    O->SetNumberField(TEXT("teleport_dest_x"),Teleport.Destination.X);
    O->SetNumberField(TEXT("teleport_dest_y"),Teleport.Destination.Y);
    O->SetNumberField(TEXT("direct_vga_blits"),ScreenBlits.Num());
    O->SetBoolField(TEXT("source_movie_active"),Movie.Active);O->SetBoolField(TEXT("source_movie_holds_frame"),Movie.HoldFrame);
    O->SetNumberField(TEXT("source_movie_step"),Movie.Frame);O->SetNumberField(TEXT("source_movie_steps"),Movie.Frames.Num());
    O->SetNumberField(TEXT("source_palette_cycle_revision"),View.PaletteCycleRevision);
    O->SetNumberField(TEXT("source_palette_cycle_last_seconds"),View.PaletteCycleLastCallSeconds);
    O->SetNumberField(TEXT("source_palette_write_revision"),View.PaletteWriteRevision);
    O->SetNumberField(TEXT("source_palette_write_last_seconds"),View.PaletteWriteLastSeconds);
    O->SetBoolField(TEXT("source_movie_palette_active"),View.MoviePaletteActive);
    if(Movie.Frames.IsValidIndex(Movie.Frame))
    {const auto& Step=Movie.Frames[Movie.Frame];O->SetStringField(TEXT("source_movie_image"),Step.Image);O->SetNumberField(TEXT("source_movie_ani_chunk"),Step.AniChunk);O->SetNumberField(TEXT("source_movie_ani_frame"),Step.AniFrame);}
    O->SetBoolField(TEXT("source_shake_active"),Shake.Active);O->SetBoolField(TEXT("source_shake_holds_frame"),Shake.HoldFrame);
    O->SetNumberField(TEXT("source_shake_frame"),Shake.Frame);O->SetNumberField(TEXT("source_shake_count"),Shake.Count);
    O->SetNumberField(TEXT("source_shake_sampled_pixels"),Shake.SourcePixels.Num());
    O->SetBoolField(TEXT("source_beam_active"),Beam.Active);O->SetBoolField(TEXT("source_beam_holds_frame"),Beam.HoldFrame);O->SetNumberField(TEXT("source_beam_frame"),Beam.Frame);
    O->SetNumberField(TEXT("beam_center_x"),Beam.Center.X);O->SetNumberField(TEXT("beam_center_y"),Beam.Center.Y);
    O->SetNumberField(TEXT("beam_radius"),Beam.Radius);O->SetNumberField(TEXT("beam_radius_step"),Beam.RadiusStep);
    O->SetBoolField(TEXT("source_beam_memory_backed"),Beam.MemoryBacked);O->SetNumberField(TEXT("source_beam_temporary"),Beam.Temporary);O->SetNumberField(TEXT("source_beam_released_at_seconds"),Beam.ReleasedAtSeconds);
    O->SetBoolField(TEXT("source_unit_flash_active"),UnitFlash.Active);O->SetNumberField(TEXT("source_unit_flash_tick"),UnitFlash.Tick);
    FArray FlashSlots;for(int32 Slot:UnitFlash.FlashSlots)FlashSlots.Add(MakeShared<FJsonValueNumber>(Slot));
    O->SetArrayField(TEXT("unit_flash_slots"),FlashSlots);
    O->SetBoolField(TEXT("death_effect_active"),Death.Active); O->SetNumberField(TEXT("death_effect_tick"),Death.Tick);
    FArray DeathSlots;for(int32 Slot:Death.RotatingSlots)DeathSlots.Add(MakeShared<FJsonValueNumber>(Slot));
    O->SetArrayField(TEXT("death_rotating_slots"),DeathSlots);
    O->SetNumberField(TEXT("teleport_phase"),Teleport.Phase);
    O->SetNumberField(TEXT("teleport_frame"),Teleport.Frame);
    O->SetNumberField(TEXT("teleport_rows"),Teleport.Rows);
    O->SetNumberField(TEXT("text_line"),TextLine); O->SetNumberField(TEXT("text_column"),TextColumn); O->SetNumberField(TEXT("text_scroll_rows"),TextScrollRows);
    O->SetNumberField(TEXT("duration_seconds"),View.Duration); O->SetNumberField(TEXT("remaining_seconds"),View.Remaining);
    O->SetNumberField(TEXT("text_chunk"),View.TextChunk); O->SetNumberField(TEXT("text_entry"),View.TextEntry);
    O->SetNumberField(TEXT("speaker_portrait"),View.SpeakerPortrait); O->SetNumberField(TEXT("speaker_identity"),View.SpeakerIdentity);
    O->SetStringField(TEXT("speaker_domain"),View.SpeakerUsesRuntimeSlot?TEXT("runtime_slot"):TEXT("character_id"));
    O->SetBoolField(TEXT("dialog_top"),View.DialogTop); O->SetNumberField(TEXT("music_span"),View.MusicSpan);
    FArray Actors;
    for (const auto& A : View.Actors)
    {
        auto U = MakeShared<FJsonObject>(); U->SetNumberField(TEXT("runtime_slot"),A.RuntimeSlot); U->SetNumberField(TEXT("source_record"),A.SourceRecord);
        U->SetNumberField(TEXT("character_id"),A.CharacterId); U->SetNumberField(TEXT("form"),A.Form); U->SetNumberField(TEXT("icon_resource"),SourceFieldIconResource(A.RuntimeSlot)); U->SetNumberField(TEXT("x"),A.Cell.X); U->SetNumberField(TEXT("y"),A.Cell.Y);
        U->SetNumberField(TEXT("pixel_offset_x"),A.PixelOffset.X); U->SetNumberField(TEXT("pixel_offset_y"),A.PixelOffset.Y); U->SetNumberField(TEXT("entry_effect_frame"),A.EntryEffectFrame);
        U->SetNumberField(TEXT("raw_camp"),A.RawCamp); U->SetNumberField(TEXT("raw_flags"),A.RawFlags);
        U->SetNumberField(TEXT("facing"),A.Facing); U->SetNumberField(TEXT("walk_phase"),A.WalkPhase); U->SetNumberField(TEXT("icon_frame"),A.IconFrame); U->SetBoolField(TEXT("dead"),A.Dead);
        Actors.Add(MakeShared<FJsonValueObject>(U));
    }
    O->SetArrayField(TEXT("actors"),Actors);
    FArray Tokens; for (int32 Token : View.CurrentTextTokens) Tokens.Add(MakeShared<FJsonValueNumber>(Token));
    O->SetArrayField(TEXT("text_tokens"),Tokens);
    O->SetStringField(TEXT("scope"),TEXT("Original A/B/C/D CFG and source caller context; unbound primitives and source bytes stop explicitly"));
    return O;
}

bool FFd2DosStory::BeginPhysicalCleanup(FString& Error)
{return BeginActionCleanup(EActionCleanupCaller::Physical,Error);}

bool FFd2DosStory::BeginSpellCleanup(FString& Error)
{return BeginActionCleanup(EActionCleanupCaller::Spell,Error);}

bool FFd2DosStory::BeginItemCleanup(FString& Error)
{return BeginActionCleanup(EActionCleanupCaller::Item,Error);}

bool FFd2DosStory::BeginActionCleanup(EActionCleanupCaller Caller,FString& Error)
{
    Error.Reset();
    if(!CampaignBound || !Core || View.Active || View.Faulted || PhysicalCleanupActive || !Vm.State().halted || Vm.State().yielded)
    {Error=TEXT("Action cleanup requires its suspended source caller and an idle source VM");return false;}
    const auto Started=Caller==EActionCleanupCaller::Item?Context.BeginItemCleanup():
        Caller==EActionCleanupCaller::Spell?Context.BeginSpellCleanup():Context.BeginPhysicalCleanup();
    if(!Started.ok){Error=UTF8_TO_TCHAR(Started.message.c_str());return false;}
    SourceExecutionSeconds=SourceClockSeconds;PullSourcePresentation();RefreshActorsFromCore();ChapterId=Core->State().chapter.value;
    View.Active=true;View.Completed=false;View.Faulted=false;View.Error.Reset();View.Primitive=0x1b2ad;
    View.AwaitingConfirmation=View.TextPrinting=false;TextActive=ExternalTextWait=false;
    Actions.Reset();ActionCursor=0;ActionElapsed=0.;ActionStarted=false;
    PhysicalCleanupActive=true;PhysicalRewardsRunning=false;CurrentCleanupCaller=Caller;
    if(!QueueDeathSweep(Error)){Fail(Error);return false;}
    if(!Death.Active)
    {
        if(!StartPhysicalRewards(Error)){Fail(Error);return false;}
        Pump();
    }
    if(View.Faulted)Error=View.Error;
    return Error.IsEmpty();
}

bool FFd2DosStory::StartPhysicalRewards(FString& Error)
{
    if(!PhysicalCleanupActive || PhysicalRewardsRunning || Death.Active || !Vm.State().halted)
    {Error=TEXT("Original18165 cannot start before the action death sweep completes");return false;}
    const auto Swept=CurrentCleanupCaller==EActionCleanupCaller::Item?Context.CompleteItemDeathSweep():
        CurrentCleanupCaller==EActionCleanupCaller::Spell?Context.CompleteSpellDeathSweep():Context.CompletePhysicalDeathSweep();
    if(!Swept.ok){Error=UTF8_TO_TCHAR(Swept.message.c_str());return false;}
    const auto& Cleanup=Core->State().pending.cleanup;
    if(Cleanup.stage!=fd2::PhysicalCleanupStage::AwaitingRewards || Cleanup.rewardBytes.size()%3)
    {Error=TEXT("Original action reward record snapshot is unavailable");return false;}
    Actions.Reset();ActionCursor=0;ActionElapsed=0.;ActionStarted=false;
    const auto Started=Vm.Start(0x18165,{},std::vector<uint32>{static_cast<uint32>(Cleanup.recipient.value),
        static_cast<uint32>(Cleanup.rewardBytes.size()/3),fd2::SourceRuntimeContext::PhysicalRewardBuffer});
    if(!Started.ok){Error=UTF8_TO_TCHAR(Started.message.c_str());return false;}
    PhysicalRewardsRunning=true;return true;
}

bool FFd2DosStory::BindSourceUiClock(fd2::SourceRuntimeContext& Source,bool& Hydrated,FString& Error) const
{
    Hydrated=false;
    for(const uint32 Address:{0x3c13u,0x3c17u})
    {
        uint32 Value=0;
        if(!Source.ReadGlobal(Address,4,Value).ok)
        {
            if(Source.State().active || Source.State().pendingGateCaller)
            {Error=TEXT("Missing source menu clock can only be hydrated before startup or at an idle checkpoint");return false;}
            // Fixed EXE LE object2 initialized DWORD0 at both offsets. Earlier
            // UI versions did not preserve historical menu phases in saves.
            Source.BindGlobal(Address,4,0);Hydrated=true;
        }
        if(Address==0x3c13 && Value>3)
        {Error=TEXT("Saved source menu phase leaves the original0..3 domain");return false;}
    }
    return true;
}

bool FFd2DosStory::BeginSourceChoice(int32 Mode,int32 Slot,int32 ItemMode,FString& Error)
{
    if(View.AwaitingSourceChoice || (Mode!=1 && Mode!=2))
    {Error=TEXT("Source choice is already pending or has an invalid kind");return false;}
    uint32 FieldPointer=0,Phase=0,Last=0;
    if(!ReadGlobal(0x3a51,FieldPointer) || !ReadGlobal(0x3c13,Phase) || !ReadGlobal(0x3c17,Last) || Phase>3)
    {Error=TEXT("Original choice requires its shared source UI clocks and field pointer");return false;}
    if(Mode==2)
    {
        const auto* Unit=Core->FindUnit(fd2::RuntimeSlot(Slot));
        if(!Unit || ItemMode!=0)
        {Error=TEXT("Only the original unrestricted1907A inventory selection is currently bound");return false;}
        // The original selector counts occupied slots then uses the compact
        // cursor directly as an80-byte inventory index. Source192D4/1902F keep
        // this prefix packed; do not remap an invalid gap to another item.
        bool EmptySeen=false;int32 Count=0;
        for(const auto& Item:Unit->inventory)
        {if(Item.Empty())EmptySeen=true;else {if(EmptySeen){Error=TEXT("Source inventory selection requires the original packed slot prefix");return false;}++Count;}}
        if(!Count){Error=TEXT("Source1907A was invoked with no selectable inventory");return false;}
        SetGlobal(0x3c67,0xc88);View.SpeakerPortrait=Unit->form.value;View.PortraitFrame=0;
        View.PortraitPosition={8,10};View.PortraitMirrored=false;View.DialogVisible=false;
        View.CurrentTextTokens.Reset();TextOwnsBox=TextActive=ExternalTextWait=false;
        if(!BeginTextWait(false,Error))return false; // original first19126 ->1439F
    }
    else
    {
        WaitRandomDraws=0;if(!ReadWaitRandom(Error))return false; //170C4, remainder+2
        WaitPortraitClosed=false;View.WaitArrow=false;View.AwaitingConfirmation=true;
        if(FieldPointer>1)AdvanceIconClock(); //1715A, before four entrance copies
    }
    SourceChoice=Mode==1?ESourceChoice::Confirmation:ESourceChoice::Inventory;
    ChoiceSelected=ChoiceDisplaySelected=0;ChoicePhase=0;ChoiceActor=Slot;ChoiceMode=ItemMode;
    ChoiceMenus.Reset();ChoiceMenuReady=false;ChoiceButtonsVisible=Mode==1;
    SetGlobal(0x3c57,0);View.AwaitingSourceChoice=true;View.TextPrinting=false;
    TextSkipKeyPending=false;++View.Revision;return true;
}

bool FFd2DosStory::FinishSourceChoice(int32 ReturnValue,FString& Error)
{
    if(!View.AwaitingSourceChoice || (!ExternalUiConfirmationActive && !Vm.State().yielded))
    {Error=TEXT("Source choice has no pending original VM call");return false;}
    const bool Confirmation=SourceChoice==ESourceChoice::Confirmation;
    if(Confirmation)SetGlobal(0x3c13,0); //174E1/174FF, retain3C17
    SourceChoice=ESourceChoice::None;View.AwaitingSourceChoice=View.AwaitingConfirmation=false;
    View.WaitArrow=false;ChoiceMenuReady=false;ChoiceMenus.Reset();
    if(ExternalUiConfirmationActive)
    {
        ExternalConfirmationReturn=ReturnValue;ExternalConfirmationReturnSeconds=SourceExecutionSeconds;
        ExternalUiConfirmationActive=false;ExternalUiConfirmationFinished=true;++View.Revision;return true;
    }
    auto Result=Done();Result.writesEax=true;Result.eax=static_cast<uint32>(ReturnValue);
    const auto Resumed=Vm.ResumeHostCall(Result);
    if(!Resumed.ok){Error=UTF8_TO_TCHAR(Resumed.message.c_str());return false;}
    ++View.Revision;Pump();if(View.Faulted){Error=View.Error;return false;}return true;
}

bool FFd2DosStory::HandleKey(const FKey& Key)
{
    if(SourceEndPhaseMenuActive() && !RestMenuInternalEntry)return HandleSourceEndPhaseKey(Key,SourceClockSeconds);
    if((!View.Active && !ExternalUiConfirmationActive) || View.Faulted)return false;
    if(!View.AwaitingSourceChoice)
        return (Key==EKeys::Enter || Key==EKeys::SpaceBar || Key==EKeys::Insert)?Confirm():false;
    FString Error;
    if(SourceChoice==ESourceChoice::Confirmation)
    {
        if(Key==EKeys::Left)ChoiceSelected=0;
        else if(Key==EKeys::Right)ChoiceSelected=1;
        SetGlobal(0x3c57,ChoiceSelected);
        const bool Accept=Key==EKeys::Enter || Key==EKeys::SpaceBar || Key==EKeys::Insert;
        const bool Cancel=Key==EKeys::Escape || Key==EKeys::Delete;
        if((Accept || Cancel) && !FinishSourceChoice(Cancel?-1:1,Error))Fail(Error);
        return true; // selection paints only at the next source clock observation
    }
    if(SourceChoice!=ESourceChoice::Inventory || !ChoiceMenuReady || !ChoiceMenus)return true;
    //19126 accepts only Enter/Space/Escape and its four arrows. The shared
    // modern menu also has Insert/Delete aliases; those source keys instead
    // return0 and enter the next1439F wait here.
    if(Key==EKeys::Enter || Key==EKeys::SpaceBar || Key==EKeys::Escape || Key==EKeys::Up ||
       Key==EKeys::Down || Key==EKeys::Left || Key==EKeys::Right)ChoiceMenus->HandleKey(Key);
    FFd2MenuRequest Request;
    if(ChoiceMenus->DrainRequest(Request))
    {
        if(Request.Kind!=EFd2MenuRequest::Inventory && Request.Kind!=EFd2MenuRequest::Cancel)
        {Fail(TEXT("Original inventory choice received a non-selection request"));return true;}
        const bool Accept=Request.Kind==EFd2MenuRequest::Inventory;
        if(Accept){ChoiceSelected=Request.Value;SetGlobal(0x3c57,ChoiceSelected);}
        if(!FinishSourceChoice(Accept?1:0,Error))Fail(Error);
        return true;
    }
    ChoiceSelected=ChoiceMenus->StateJson()->GetIntegerField(TEXT("selected"));SetGlobal(0x3c57,ChoiceSelected);
    // Every19126 zero return enters1439F again, including ignored keys. Its
    // shared RNG draw and new blink wait happen even if selection did not move.
    if(!BeginTextWait(false,Error))Fail(Error);
    ++View.Revision;return true;
}

void FFd2DosStory::AdvanceSourceChoice(double Seconds)
{
    if(SourceChoice==ESourceChoice::None)return;
    SourceExecutionSeconds=SourceClockSeconds;
    FString Error;
    const int32 Now=static_cast<int16>(static_cast<uint16>(static_cast<uint64>(FMath::FloorToDouble(SourceClockSeconds/BiosTick+1.e-9))));
    if(SourceChoice==ESourceChoice::Confirmation)
    {
        //1709B observes4BA64 only after DD68 reports no key. External callers
        //supply this exact poll; key handling never synthesizes an idle sample.
        if(ExternalUiConfirmationActive && !ObserveExternalTextPalette(SourceClockSeconds,Error))
        {Fail(Error);return;}
        uint32 Phase=0,Last=0,FieldPointer=0;
        if(!ReadGlobal(0x3c13,Phase) || !ReadGlobal(0x3c17,Last) || !ReadGlobal(0x3a51,FieldPointer) || Phase>3)
        {Fail(TEXT("Source confirmation clock or field pointer is unbound"));return;}
        const int32 Delta=static_cast<int32>(static_cast<uint32>(Now)-Last);
        if(Delta<0 || Delta>=2)
        {
            Phase=(Phase+1)&3;SetGlobal(0x3c13,Phase);SetGlobal(0x3c17,static_cast<uint32>(Now));
            if(FieldPointer>1)AdvanceIconClock(); // original172A7
            if(WaitPortraitClosed)
            {
                if(!SetSourceChoicePortrait(0,Error) || !ReadWaitRandom(Error)){Fail(Error);return;}
                WaitBlinkCountdown+=8; //17339 is remainder+10, unlike1439F's+2
                WaitPortraitClosed=false;
            }
            else if(WaitBlinkCountdown--==0)
            {if(!SetSourceChoicePortrait(3,Error)){Fail(Error);return;}WaitPortraitClosed=true;}
            ChoiceDisplaySelected=ChoiceSelected;ChoicePhase=static_cast<int32>(Phase/2);++View.Revision;
            if(ExternalUiConfirmationActive &&
               (!CopyConfirmationVgaToBacking(Error) || !PaintConfirmationButton(0,-16,true,Error) ||
                !PaintConfirmationButton(1,16,true,Error) || !CopyConfirmationViewport(Error)))
            {Fail(Error);return;}
        }
    }
    else
    {
        if(ChoiceMenus)ChoiceMenus->Advance(Seconds);
        const int32 Last=static_cast<int16>(LastArrowTick);
        if(Now-Last>=2) // original1439F deliberately has no negative-wrap branch
        {
            if(WaitPortraitClosed)
            {
                if(!SetPortraitFrame(0,Error) || !ReadWaitRandom(Error)){Fail(Error);return;}
                WaitPortraitClosed=false;
            }
            else if(WaitBlinkCountdown--==0)
            {if(!SetPortraitFrame(3,Error)){Fail(Error);return;}WaitPortraitClosed=true;}
            LastArrowTick=static_cast<uint16>(Now);++View.Revision;
        }
    }
}

void FFd2DosStory::DrawSourceChoice(FFd2DosAssets& Assets,FFd2IndexedCanvas& Canvas)
{
    if(View.Faulted)return;
    if(ChoiceButtonsVisible)
    {
        for(int32 Index=0;Index<2;++Index)
        {
            const auto* Image=Assets.Image(FString::Printf(TEXT("ui/002/%03d"),48+Index*3+(Index==ChoiceDisplaySelected?ChoicePhase:0)));
            if(!Image){Fail(TEXT("Original1709B confirmation button is absent"));return;}
            Canvas.Blit(*Image,232+Index*32,168);
        }
    }
    if(SourceChoice!=ESourceChoice::Inventory)return;
    if(!ChoiceMenuReady)
    {
        const auto* Unit=Core->FindUnit(fd2::RuntimeSlot(ChoiceActor));FString Error;
        if(!Unit){Fail(TEXT("Original inventory choice actor disappeared"));return;}
        ChoiceMenus=MakeShared<FFd2DosMenus>();FFd2MenuCallbacks Callbacks;
        Callbacks.DrawTokens=[this,&Assets](FFd2IndexedCanvas& Target,const TArray<int32>& Tokens,int32 X,int32 Y,int32 Width,uint8 Color,int32 Pitch,bool Shadow)
        {
            const auto* Atlas=Assets.Image(TEXT("glyphs/atlas"));
            if(!Atlas){Fail(TEXT("Inventory source glyph atlas is absent"));return;}
            const int32 StartX=X,Columns=Atlas->Width/16;
            for(const int32 Token:Tokens)
            {
                if(Token==0xffff)break;
                if(Token==0xfffe || Token==0xfffd){X=StartX;Y+=Pitch;continue;}
                if(Token>=65530)continue;
                if(X+16>StartX+Width){X=StartX;Y+=Pitch;}
                const uint16* Extension=Fd2DosEasyItems::GlyphRows(Token);
                const int32 SX=(Token%Columns)*16,SY=(Token/Columns)*16;
                if(Token<0 || (!Extension && SY+16>Atlas->Height)){Fail(TEXT("Inventory source glyph token is outside the atlas"));return;}
                if(Token!=10)for(int32 Row=0;Row<16;++Row)for(int32 Col=0;Col<16;++Col)
                    if(Extension ? (Extension[Row] & (1u<<(15-Col)))!=0 : Atlas->Indices[(SY+Row)*Atlas->Width+SX+Col]!=0)
                    {
                        if(Shadow){Target.Pixel(X+Col-1,Y+Row+1,76);Target.Pixel(X+Col,Y+Row+1,76);}
                        Target.Pixel(X+Col,Y+Row,Color);
                    }
                X+=16;
            }
        };
        Callbacks.PlaySourceSound=[this](int32 Bank,int32 Sub){RequestSourceSound(Bank,Sub);};
        if(!ChoiceMenus->Initialize(Assets,*Core,MoveTemp(Callbacks),Error)){Fail(Error);return;}
        ChoiceMenus->OpenInventory(Canvas,*Unit,EFd2InventoryPurpose::Exchange);
        //15553 plays source sub5 at both no-wait entrance positions11 and5.
        RequestSourceSound(31,5);ChoiceMenuReady=true;
    }
    ChoiceMenus->Render(Canvas);
    const auto* Portrait=Assets.Image(FString::Printf(TEXT("portraits/%03d/%d"),View.SpeakerPortrait,View.PortraitFrame));
    if(!Portrait){Fail(TEXT("Inventory source blink portrait is absent"));return;}
    Canvas.Blit(*Portrait,8,10);
}

bool FFd2DosStory::BeginSourceFocus(int32 Slot,FString& Error)
{
    const auto* Unit=Core?Core->FindUnit(fd2::RuntimeSlot(Slot)):nullptr;
    if(!Unit){Error=TEXT("Original104C3 target runtime slot is absent");return false;}
    const bool Result=BeginSourceCursorFocus({Unit->cell.x,Unit->cell.y},Error);
    if(Result && ExternalFocusActive)View.Primitive=0x104c3;
    return Result;
}

bool FFd2DosStory::BeginSourceCursorFocus(FIntPoint Destination,FString& Error)
{
    Error.Reset();
    if(!CampaignBound || !Core || View.Active || View.Faulted || ExternalUiTextActive || ExternalUiConfirmationActive || !Vm.State().halted || Vm.State().yielded || Context.NativeContinuationPending())
    {Error=TEXT("External source focus requires an idle Story VM; its game action may remain pending");return false;}
    PullSourcePresentation();RefreshActorsFromCore();
    Actions.Reset();ActionCursor=0;ActionElapsed=0.;ActionStarted=false;
    View.Active=true;View.Completed=false;View.Primitive=0x10432;
    SourceExecutionSeconds=SourceClockSeconds;ExternalFocusActive=true;
    if(!QueueFocus(Destination,Error))
    {ExternalFocusActive=false;Fail(Error);return false;}
    if(Actions.IsEmpty())
    {ExternalFocusActive=false;View.Active=false;View.Completed=true;View.Primitive=0;}
    ++View.Revision;return !View.Faulted;
}

bool FFd2DosStory::SourceBasePalette(TArray<FColor>& Out,FString& Error) const
{
    Error.Reset();uint32 Pointer=0;
    if(!CampaignBound){Error=TEXT("Source palette requires a bound campaign context");return false;}
    return ReadSourcePalette(Context,Vm,Out,Pointer,Error);
}

void FFd2DosStory::SetSourceMovementObservers(TFunction<void(double)> SpriteClock,TFunction<void(double)> PaletteCycle,
    TFunction<void(double,bool,bool)> DrawFrame)
{
    SourceMoveSpriteClock=MoveTemp(SpriteClock);SourceMovePaletteCycle=MoveTemp(PaletteCycle);SourceMoveDrawFrame=MoveTemp(DrawFrame);
}

bool FFd2DosStory::BindSourceWalkClock(fd2::SourceRuntimeContext& Source,bool& Hydrated,FString& Error) const
{
    if(!BindSourceBackgroundClock(Source,Hydrated,Error))return false;
    // LE Object2 file78A54..57 initializes the complete3A40 DWORD to0.
    // F657 mutates only its low byte, but F92E/F9A0/102A9 read all four.
    // Preserve each existing saved byte; admitting only the missing original
    // bytes must not restart the tile phase from an earlier checkpoint.
    for(uint32 Address=0x3a40;Address<0x3a44;++Address)
    {
        uint32 Value=0;if(Source.ReadGlobal(Address,1,Value).ok)continue;
        if(Source.State().active || Source.State().pendingGateCaller || Source.State().pendingSourceMove)
        {Error=TEXT("Missing original tile-clock bytes require startup or an idle checkpoint");return false;}
        const auto Bound=Source.BindGlobal(Address,1,0);
        if(!Bound.ok){Error=UTF8_TO_TCHAR(Bound.message.c_str());return false;}
        Hydrated=true;
    }
    // Original108CD:109DE adds to the complete3AF5 DWORD before any
    // caller write. LE Object2 file78B09..0C initializes it to0;1073C
    // clears it only AFTER a complete step. Keep every saved byte intact.
    for(uint32 Address=0x3af5;Address<0x3af9;++Address)
    {
        uint32 Value=0;if(Source.ReadGlobal(Address,1,Value).ok)continue;
        if(Source.State().active || Source.State().pendingGateCaller || Source.State().pendingSourceMove)
        {Error=TEXT("Missing original walking offset bytes require startup or an idle checkpoint");return false;}
        const auto Bound=Source.BindGlobal(Address,1,0);
        if(!Bound.ok){Error=UTF8_TO_TCHAR(Bound.message.c_str());return false;}
        Hydrated=true;
    }
    struct FClock{uint32 Address,Width,Initial;};
    for(const FClock Clock: {FClock{0x1a87,4,13},FClock{0x1a8b,4,8},FClock{0x3a0c,4,0},FClock{0x4132,1,0}})
    {
        uint32 Value=0;
        if(Source.ReadGlobal(Clock.Address,Clock.Width,Value).ok)continue;
        if(Source.State().active || Source.State().pendingGateCaller || Source.State().pendingSourceMove)
        {Error=TEXT("Missing source walking clocks require startup or a validated idle checkpoint");return false;}
        // Object2 file76A9B/76A9F contain viewport DWORD13/8.3A0C is
        // initialized DWORD0;4132 is LE zero-fill. Earlier idle saves did
        // not bind these dimensions or preserve the historical clock phase.
        const auto Bound=Source.BindGlobal(Clock.Address,Clock.Width,Clock.Initial);
        if(!Bound.ok){Error=UTF8_TO_TCHAR(Bound.message.c_str());return false;}
        Hydrated=true;
    }
    return true;
}

bool FFd2DosStory::BindSourceBackgroundClock(fd2::SourceRuntimeContext& Source,bool& Hydrated,FString& Error) const
{
    Hydrated=false;
    // Original LE Object2 file78A0C..13 initializes DS39F8/39FC to DWORD0.
    // F636's wave/vertical branches read these before their first write.
    // Older idle checkpoints never bound them. Admit only missing bytes at
    // startup/restore; preserve a saved phase and never reset at map entry.
    for(uint32 Address=0x39f8;Address<0x3a00;++Address)
    {
        uint32 Value=0;if(Source.ReadGlobal(Address,1,Value).ok)continue;
        if(Source.State().active || Source.State().pendingGateCaller || Source.State().pendingSourceMove)
        {Error=TEXT("Missing original background clocks require startup or an idle checkpoint");return false;}
        const auto Bound=Source.BindGlobal(Address,1,0);
        if(!Bound.ok){Error=UTF8_TO_TCHAR(Bound.message.c_str());return false;}
        Hydrated=true;
    }
    return true;
}

void FFd2DosStory::AdvanceFocusFrame()
{
    if(!ExternalMovementActive && !ExternalFocusActive && SourceFieldDraw)
    {
        FFd2IndexedCanvas Frame;FString Error;
        if(!RefreshSourceFieldSurface(192,true,Frame,Error) ||
           (HasSourceHeap() && !CopyDialogueFieldToVga(Error)))Fail(Error);
        return; //Refresh owns the one original100C5 call before raster/copy.
    }
    AdvanceIconClock();
    if((ExternalMovementActive || ExternalFocusActive) && !View.Faulted &&
       SourceMoveSpriteClock && SourceMovePaletteCycle && SourceMoveDrawFrame)
    {
        // All10432/F2xx focus redraws call F3F4(0):100C5,4BA64,then
        // FEF1/FF28. Ordinary painting must not add another clock sample.
        SourceMoveFrameSeconds=SourceExecutionSeconds;
        PushSourcePresentation();
        SourceMovePaletteCycle(SourceExecutionSeconds);
        SourceMoveDrawFrame(SourceExecutionSeconds,true,true);
        SourceMoveSpriteClock(SourceExecutionSeconds);
        SourceMoveDrawFrame(SourceExecutionSeconds,false,true);
    }
}

bool FFd2DosStory::BeginSourceMovement(FString& Error)
{
    Error.Reset();
    if(!CampaignBound || !Core || View.Active || View.Faulted || !Vm.State().halted || Vm.State().yielded ||
       Context.State().active || !Context.State().pendingSourceMove || Core->HasPendingAction() ||
       !SourceMoveSpriteClock || !SourceMovePaletteCycle || !SourceMoveDrawFrame)
    {Error=TEXT("Source movement requires its retained core route, idle Story VM and source clock observers");return false;}
    const auto& Move=*Context.State().pendingSourceMove;
    if(Move.nextCell!=1 || Move.path.empty() || Move.actorFocusCount>3)
    {Error=TEXT("Source movement presentation cannot replay an already committed route prefix");return false;}
    const auto& Groups=Array(Object(Database,TEXT("field_icons")),TEXT("walk_sound_groups_by_job"));
    if(Groups.Num()!=29){Error=TEXT("Original2F978 sound table must contain its29 source bytes");return false;}
    for(const auto& Group:Groups)
    {
        double Value=0.;
        if(!Group || !Group->TryGetNumber(Value) || Value<0. || Value>255. || Value!=FMath::FloorToDouble(Value))
        {Error=TEXT("Original2F978 sound table contains a non-byte value");return false;}
    }
    uint32 Value=0;
    if(!Context.ReadGlobal(0x3a0c,4,Value).ok || !Context.ReadGlobal(0x4132,1,Value).ok)
    {Error=TEXT("Source movement starts without its initialized shared BIOS/sound clocks");return false;}
    PullSourcePresentation();if(View.Faulted){Error=View.Error;return false;}
    SourceMoveFocusRemaining=Move.actorFocusCount;SourceExecutionSeconds=SourceClockSeconds;
    ExternalMovementActive=true;ExternalMovementPlaying=false;SourceWalker.Reset();
    SourceMoveAwaitingPlayerMenu=false;SourceMoveMenuReadySeconds=0.;
    View.Active=true;View.Completed=false;View.Primitive=0x122c0;
    if(!ContinueSourceMovement(Error)){Fail(Error);return false;}
    return !View.Faulted;
}

bool FFd2DosStory::ContinueSourceMovement(FString& Error)
{
    if(!ExternalMovementActive || !Context.State().pendingSourceMove)
    {Error=TEXT("Source movement lost its original caller continuation");return false;}
    const auto& Move=*Context.State().pendingSourceMove;
    const auto* Unit=Core->FindUnit(Move.actor);
    if(!Unit){Error=TEXT("Source movement actor is unavailable");return false;}
    Actions.Reset();ActionCursor=0;ActionElapsed=0.;ActionStarted=false;
    while(SourceMoveFocusRemaining)
    {
        --SourceMoveFocusRemaining;View.Primitive=0x104c3;
        if(!QueueFocus({Unit->cell.x,Unit->cell.y},Error))return false;
        if(View.Faulted){Error=View.Error;return false;}
        if(!Actions.IsEmpty()){ExternalFocusActive=true;return true;}
    }
    //16176 follows the origin10432 return, before both the nonzero route
    //and the zero-step branch. Do not redraw or resume the VM here.
    if(Move.caller==fd2::SourceMoveCaller::PlayerPreview)SetGlobal(0x1a83,1);
    // An original search helper can return with no path and no104C3. In that
    // branch the pre-existing cursor need not point at this actor.
    if(Move.path.size()==1)return FinishSourceMovement(Error);
    TArray<uint8> Groups;
    for(const auto& Group:Array(Object(Database,TEXT("field_icons")),TEXT("walk_sound_groups_by_job")))
        Groups.Add(static_cast<uint8>(Group->AsNumber()));
    FFd2DosSourceWalkCallbacks Callbacks;
    Callbacks.AdvanceIconClock=[this](double Seconds)
    {
        if(View.Faulted)return;
        SourceExecutionSeconds=Seconds;
        if(auto* Moving=Actor(SourceWalker.View().RuntimeSlot))Moving->WalkPhase=SourceWalker.View().Phase;
        AdvanceIconClock(1,Seconds);
    };
    Callbacks.ObservePaletteCycle=[this](double Seconds){if(!View.Faulted)SourceMovePaletteCycle(Seconds);};
    Callbacks.ObserveSpriteClock=[this](double Seconds){if(!View.Faulted)SourceMoveSpriteClock(Seconds);};
    Callbacks.PlaySourceSound=[this](int32 Bank,int32 Sub){if(!View.Faulted)RequestSourceSound(Bank,Sub);};
    Callbacks.CommitCell=[this](fd2::Cell Expected,FString& Why)
    {
        if(View.Faulted){Why=View.Error;return false;}
        const auto Result=Context.CommitSourceMoveCell(Expected);
        if(!Result.ok)Why=UTF8_TO_TCHAR(Result.message.c_str());
        return Result.ok;
    };
    Callbacks.PrepareFrame=[this](const FFd2DosSourceWalkView& Frame)
    {
        if(View.Faulted)return;
        SourceMoveFrameSeconds=SourceExecutionSeconds=Frame.SourceSeconds;
        View.CameraCell=Frame.CameraCell;View.CameraPixelOffset=FVector2D(Frame.CameraPixelOffset);
        if(auto* Moving=Actor(Frame.RuntimeSlot))
        {
            Moving->Cell=Frame.ActorCell;Moving->Facing=Frame.Direction;Moving->WalkPhase=Frame.Phase;
            Moving->PixelOffset=FVector2D(Frame.ActorPixelOffset);
        }
        uint32 X=0,Y=0;
        if(ReadGlobal(0x3ab1,X) && ReadGlobal(0x3ab5,Y))View.CursorCell={static_cast<int32>(X),static_cast<int32>(Y)};
        SourceMoveDrawFrame(Frame.SourceSeconds,true,false);
    };
    Callbacks.PresentFrame=[this](const FFd2DosSourceWalkView& Frame)
    {
        if(View.Faulted)return;
        SourceMoveDrawFrame(Frame.SourceSeconds,false,false);
        ++View.Revision;
    };
    View.Primitive=0x10bd0;ExternalMovementPlaying=true;
    if(!SourceWalker.Begin(Context,*Core,Move.actor.value,Move.path,Groups,SourceExecutionSeconds,MoveTemp(Callbacks),Error))return false;
    if(View.Faulted){Error=View.Error;return false;}
    return SourceWalker.View().Active || FinishSourceMovement(Error);
}

bool FFd2DosStory::AdvanceSourceMovement(FString& Error)
{
    if(!SourceWalker.Advance(SourceClockSeconds,Error))return false;
    if(View.Faulted){Error=View.Error;return false;}
    SourceExecutionSeconds=SourceWalker.View().SourceSeconds;
    return SourceWalker.View().Active || FinishSourceMovement(Error);
}

bool FFd2DosStory::FinishSourceMovement(FString& Error)
{
    const auto& Move=Context.State().pendingSourceMove;
    if(!Move){Error=TEXT("Source movement lost its caller before returning");return false;}
    if(Move->caller==fd2::SourceMoveCaller::PlayerPreview && Move->path.size()>1)
    {
        if(!SourceMoveAwaitingPlayerMenu)
        {
            const auto Prepared=Context.PreparePlayerMoveMenu();
            if(!Prepared.ok){Error=UTF8_TO_TCHAR(Prepared.message.c_str());return false;}
            //10C2C writes all facing bytes, then waits20ms. It does not make
            //another field copy; keep the actual final phase6 framebuffer.
            SourceMoveAwaitingPlayerMenu=true;SourceMoveMenuReadySeconds=SourceExecutionSeconds+.02;
            View.Primitive=0x10c2c;
        }
        if(SourceClockSeconds+1.e-9<SourceMoveMenuReadySeconds)return true;
        SourceExecutionSeconds=SourceMoveMenuReadySeconds;
    }
    const auto Result=Context.CompleteSourceMove();
    if(!Result.ok){Error=UTF8_TO_TCHAR(Result.message.c_str());return false;}
    SourceMoveCompletedSeconds=SourceExecutionSeconds;
    SourceMoveAwaitingPlayerMenu=false;
    ExternalMovementActive=ExternalMovementPlaying=ExternalFocusActive=false;
    for(auto& ActorView:View.Actors){ActorView.PixelOffset=FVector2D::ZeroVector;ActorView.WalkPhase=0;}
    View.CameraPixelOffset=FVector2D::ZeroVector;PullSourcePresentation();
    View.Active=false;View.Completed=true;View.Primitive=0;++View.Revision;
    // The VM remains at its previous real RET. Context owns the newly created
    // Attack/Wait/March; the ordinary host resumes that caller next.
    return !View.Faulted;
}

bool FFd2DosStory::CompileEndingPrograms(std::vector<fd2::ScriptProgram>& Programs,FString& Error) const
{
    const auto Ending=Object(Object(Database,TEXT("events")),TEXT("ending"));
    const auto Data=Object(Ending,TEXT("source_data"));
    const auto Object3=Object(Ending,TEXT("source_object3"));
    const auto Relocations=Object(Ending,TEXT("instruction_relocations"));
    if(String(Object(Ending,TEXT("source")),TEXT("sha256"))!=TEXT("8f4fdf4a86826b9e6a45a9464d30f313c2506febc67162d4a349094d566cb96b") ||
       Number(Data,TEXT("target_object"))!=2 || Number(Data,TEXT("bytes"))!=0x4000 ||
       Number(Data,TEXT("source_file_offset"))!=0x75014 || Number(Data,TEXT("zero_fill_start"))!=0x4000 ||
       Number(Data,TEXT("zero_fill_length"))!=0x16b0 || String(Data,TEXT("path"))!=TEXT("source_chunks/exe_object2.bin"))
    {Error=TEXT("Ending source code and Object2 initialization provenance are unavailable");return false;}
    if(Number(Object3,TEXT("target_object"))!=3 || Number(Object3,TEXT("bytes"))!=0x34d2 ||
       Number(Object3,TEXT("source_file_offset"))!=0x79014 || Number(Object3,TEXT("zero_fill_length"))!=0 ||
       String(Object3,TEXT("path"))!=TEXT("source_chunks/exe_object3.bin"))
    {Error=TEXT("Ending Object3 raster scratch initialization provenance is unavailable");return false;}
    Programs=VmPrograms;
    for(const auto& Value:Array(Ending,TEXT("ending_programs")))
    {
        const auto Row=Value->AsObject();fd2::ScriptProgram Program;
        Program.entry=Hex(String(Row,TEXT("entry")));Program.id=TCHAR_TO_UTF8(*FString::Printf(TEXT("ending/%x"),Program.entry));
        for(const auto& Block:Array(Object(Row,TEXT("cfg")),TEXT("blocks")))
            for(const auto& Value2:Array(Block->AsObject(),TEXT("instructions")))
            {
                const auto I=Value2->AsObject();fd2::ScriptInstruction Instruction;
                Instruction.pc=Hex(String(I,TEXT("pc")));Instruction.size=Number(I,TEXT("size"),0);
                Instruction.mnemonic=TCHAR_TO_UTF8(*String(I,TEXT("mnemonic")));
                FString Operands=String(I,TEXT("op_str"));
                for(const auto& Value3:Array(Relocations,*String(I,TEXT("pc"))))
                    {
                        const auto Ref=Value3->AsObject();const int32 TargetObject=Number(Ref,TEXT("target_object"));
                        if(TargetObject==2)continue;
                        const int32 Offset=Number(Ref,TEXT("target_object_offset"));
                        const int32 OperandOffset=Number(Ref,TEXT("operand_file_offset"))-Number(I,TEXT("source_file_offset"));
                        const FString Raw=String(I,TEXT("raw_hex"));uint32 Stored=0;
                        if(OperandOffset<0 || OperandOffset+4>Instruction.size || Raw.Len()!=Instruction.size*2)
                        {Error=FString::Printf(TEXT("Ending LE operand escapes source instruction0x%x"),Instruction.pc);return false;}
                        for(int32 Byte=0;Byte<4;++Byte)Stored|=FCString::Strtoui64(*Raw.Mid((OperandOffset+Byte)*2,2),nullptr,16)<<(Byte*8);
                        // These original scratch operands are absolute WORD memory
                        // references. Their identical27xx literals in Object2
                        // remain untouched; only the proven LE operand is changed.
                        const FString From=FString::Printf(TEXT("word ptr [0x%x]"),Offset);
                        if(TargetObject!=3 || Stored!=static_cast<uint32>(Offset) ||
                           Offset<static_cast<int32>(FFd2DosSourceRaster::ScratchOffset) ||
                           Offset+2>static_cast<int32>(FFd2DosSourceRaster::ScratchOffset+FFd2DosSourceRaster::ScratchLength) ||
                           String(Ref,TEXT("target_storage"))!=TEXT("initialized") ||
                           Number(Ref,TEXT("initialized_file_offset"))!=0x79014+Offset ||
                           !Operands.Contains(From))
                        {Error=FString::Printf(TEXT("Ending instruction0x%x has an unbound LE Object%d operand0x%x"),Instruction.pc,TargetObject,Offset);return false;}
                        const FString To=FString::Printf(TEXT("word ptr [0x%x]"),FFd2DosSourceRaster::Object3Base+Offset);
                        Operands.ReplaceInline(*From,*To,ESearchCase::CaseSensitive);
                    }
                Instruction.operands=TCHAR_TO_UTF8(*Operands);
                Program.instructions.push_back(std::move(Instruction));
            }
        if(!Program.entry || Program.instructions.empty()){Error=TEXT("Ending CFG is empty");return false;}
        Programs.push_back(std::move(Program));
    }
    if(Programs.size()==VmPrograms.size()){Error=TEXT("Ending source program domain is missing");return false;}
    return true;
}

bool FFd2DosStory::ValidateEndingSnapshotMemory(const fd2::ScriptVm& Restored,FString& Error) const
{
    const bool HeapPresent=fd2::SourceHeapVm::Present(Restored);
    if(HeapPresent)
    {const auto Heap=fd2::SourceHeapVm::Validate(Restored);if(!Heap.ok){Error=UTF8_TO_TCHAR(Heap.message.c_str());return false;}}
    auto ExactRegion=[&](uint32 Address,size_t Length,bool Writable)->const fd2::VmMemoryRegion*
    {
        for(const auto& Region:Restored.State().memory)
            if(Region.address==Address && Region.bytes.size()==Length && Region.writable==Writable &&
               std::all_of(Region.initialized.begin(),Region.initialized.end(),[](uint8 Byte){return Byte==1;}))return &Region;
        return nullptr;
    };
    // MountEndingDomain folds the old readonly spans into the real writable
    // Object2 allocation. Preserve all saved bytes, including BSS and mutable
    // source globals; replaying startup bytes here would roll the game back.
    if(!ExactRegion(0,0x56b0,true) ||
       !ExactRegion(FFd2DosSourceRaster::Object3Base+FFd2DosSourceRaster::ScratchOffset,
                    FFd2DosSourceRaster::ScratchLength,true))
    {Error=TEXT("Ending checkpoint lacks its original initialized Object2/Object3 allocations");return false;}
    for(const auto& Region:Restored.State().memory)
    {
        const bool UnsharedVga=Region.address==0xa0000 && (!HeapPresent || !ExactRegion(0xa0000,64000,true));
        if(UnsharedVga || (Region.address>=FFd2DosSourceRaster::HeapBase && Region.address<FFd2DosSourceRaster::HeapEnd))
        {Error=TEXT("Raw ending raster continuations are not field checkpoints");return false;}
    }
    // Every mounted FDTXT handle is immutable and has an exact archive owner.
    // A missing/truncated/changed payload is not an old-save hydration case.
    for(int32 Chunk=0;!fd2::SourceHeapVm::Present(Restored)&&Chunk<34;++Chunk)
    {
        TArray<uint8> Bytes;if(!ReadSourceChunk('X',Chunk,Bytes,Error))return false;
        const auto* Region=ExactRegion(TextHandleBase+static_cast<uint32>(Chunk)*0x10000u,Bytes.Num(),false);
        if(!Region || !std::equal(Region->bytes.begin(),Region->bytes.end(),Bytes.GetData()))
        {Error=FString::Printf(TEXT("Ending checkpoint FDTXT%d differs from its original immutable allocation"),Chunk);return false;}
    }
    return true;
}

bool FFd2DosStory::MountEndingDomain(FString& Error)
{
    if(EndingDomainMounted)return true;
    if(!Core || !Vm.State().halted || Vm.State().yielded || Vm.State().faulted)
    {Error=TEXT("Ending programs can mount only at a completed original caller boundary");return false;}
    std::vector<fd2::ScriptProgram> Programs;
    if(!CompileEndingPrograms(Programs,Error))return false;
    const auto Ending=Object(Object(Database,TEXT("events")),TEXT("ending"));
    const auto Data=Object(Ending,TEXT("source_data"));
    const auto Object3=Object(Ending,TEXT("source_object3"));
    TArray<uint8> Initialized;
    if(!FFileHelper::LoadFileToArray(Initialized,*(FPaths::ProjectContentDir()/TEXT("Dos")/String(Data,TEXT("path")))) || Initialized.Num()!=0x4000)
    {Error=TEXT("Ending Object2 original initialized pages are absent");return false;}
    TArray<uint8> ThirdInitialized;
    if(!FFileHelper::LoadFileToArray(ThirdInitialized,*(FPaths::ProjectContentDir()/TEXT("Dos")/String(Object3,TEXT("path")))) ||
       ThirdInitialized.Num()!=0x34d2)
    {Error=TEXT("Ending Object3 original initialized pages are absent");return false;}
    auto Candidate=Vm;
    auto Result=Candidate.ExtendPrograms(std::move(Programs),Core->Data().sourceVariant);
    if(!Result.ok){Error=UTF8_TO_TCHAR(Result.message.c_str());return false;}
    // The LE loader initializes four pages from file, then zero-fills16B0.
    // Existing mapped values are copied over them; live Context globals keep
    // priority through VmHost, including later script writes to BSS.
    std::vector<uint8> Bytes(Initialized.GetData(),Initialized.GetData()+Initialized.Num());Bytes.resize(0x56b0,0);
    TArray<uint32> Replaced;
    for(const auto& Region:Candidate.State().memory)
    {
        if(Region.address>=0x56b0)continue;
        if(uint64(Region.address)+Region.bytes.size()>Bytes.size())
        {Error=TEXT("Ending data region overlaps an incompatible source memory domain");return false;}
        for(size_t I=0;I<Region.bytes.size();++I)
            if(Region.initialized[I])Bytes[Region.address+I]=Region.bytes[I];
        Replaced.Add(Region.address);
    }
    for(uint32 Base:Replaced){Result=Candidate.UnmapMemory(Base);if(!Result.ok){Error=UTF8_TO_TCHAR(Result.message.c_str());return false;}}
    Result=Candidate.MapMemory(0,std::move(Bytes),true);
    if(!Result.ok){Error=UTF8_TO_TCHAR(Result.message.c_str());return false;}
    // Only the verified scratch span is exposed. Unrelated Object3 constants
    // and relocated pointers do not acquire an invented raw-offset meaning.
    const uint8* Scratch=ThirdInitialized.GetData()+FFd2DosSourceRaster::ScratchOffset;
    const bool HasScratch=std::any_of(Candidate.State().memory.begin(),Candidate.State().memory.end(),[](const auto& R){
        return R.address==FFd2DosSourceRaster::Object3Base+FFd2DosSourceRaster::ScratchOffset && R.bytes.size()==FFd2DosSourceRaster::ScratchLength;});
    if(!HasScratch){Result=Candidate.MapMemory(FFd2DosSourceRaster::Object3Base+FFd2DosSourceRaster::ScratchOffset,
        std::vector<uint8>(Scratch,Scratch+FFd2DosSourceRaster::ScratchLength),true);
        if(!Result.ok){Error=UTF8_TO_TCHAR(Result.message.c_str());return false;}}
    Vm=std::move(Candidate);EndingDomainMounted=true;
    // FDTXT handles point at the exact original offset table and token stream.
    // The normal host uses these same deterministic handle identities.
    for(int32 Chunk=0;!fd2::SourceHeapVm::Present(Vm)&&Chunk<34;++Chunk){uint32 Handle=0;if(!BindRawTextChunk(Chunk,Handle,Error))return false;}
    return true;
}

bool FFd2DosStory::BindRawTextChunk(int32 Chunk,uint32& Handle,FString& Error)
{
    Handle=TextHandleBase+static_cast<uint32>(Chunk)*0x10000u;
    TArray<uint8> Bytes;if(!ReadSourceChunk('X',Chunk,Bytes,Error))return false;
    if(Bytes.Num()>0x10000){Error=TEXT("Source FDTXT payload leaves its original handle region");return false;}
    for(const auto& Region:Vm.State().memory)if(Region.address==Handle)
    {
        if(Region.bytes.size()!=static_cast<size_t>(Bytes.Num()) ||
           !std::equal(Region.bytes.begin(),Region.bytes.end(),Bytes.GetData()))
        {Error=TEXT("Source FDTXT handle already contains different payload bytes");return false;}
        return true;
    }
    const auto Result=Vm.MapMemory(Handle,std::vector<uint8>(Bytes.GetData(),Bytes.GetData()+Bytes.Num()),false);
    if(!Result.ok)Error=UTF8_TO_TCHAR(Result.message.c_str());return Result.ok;
}

bool FFd2DosStory::BindEndingRasterGlobals(FString& Error)
{
    if(EndingRasterActive)return true;
    if(!EndingDomainMounted){Error=TEXT("Raw ending raster requested outside its source program domain");return false;}
    for(const FIntPoint Binding:{FIntPoint(0x3a75,4),FIntPoint(0x3a81,5)})
    {
        uint32 Existing=0,Base=0;uint8 Archive=0;int32 Chunk=-1;
        const bool Bound=Context.ReadGlobal(Binding.X,4,Existing).ok && Existing;
        if(Bound)
        {
            if(!ResourceIdentity(Vm,Existing,Archive,Chunk,Base) || Archive!='O' || Chunk!=Binding.Y)
            {Error=TEXT("Ending startup raster global has an incompatible resource allocation");return false;}
            continue;
        }
        TArray<uint8> Bytes;uint32 Handle=0;
        if(!ReadSourceChunk('O',Binding.Y,Bytes,Error) || !MapSourceAllocation(Vm,'O',Binding.Y,Bytes,Handle,Error))return false;
        SetGlobal(Binding.X,Handle);
    }
    bool HasVga=false;for(const auto& Region:Vm.State().memory)if(Region.address==0xa0000)HasVga=true;
    if(!HasVga)
    {
        // The source first clears its heap then copies all64000 bytes. An
        // earlier read would fault instead of treating malloc/VGA as black.
        const auto Result=Vm.MapUninitialized(0xa0000,64000,true);
        if(!Result.ok){Error=UTF8_TO_TCHAR(Result.message.c_str());return false;}
    }
    EndingRasterActive=true;EndingKeyPending=false;View.CurrentTextTokens.Reset();View.DialogVisible=false;
    return true;
}

bool FFd2DosStory::RunEndingRasterCall(fd2::ScriptVm& Machine,const fd2::VmCall& C,fd2::VmCallResult& Result)
{
    if(!EndingDomainMounted)return false;
    FString Error;uint32 Args[7]={};
    auto Read=[&](unsigned Count){for(unsigned I=0;I<Count;++I)if(!Machine.ReadArgument(I,Args[I]))return false;return true;};
    auto Finish=[&](bool Ok){Result=Ok?Done():Fault(Error.IsEmpty()?TEXT("Original ending raster arguments or mapped bytes are unavailable"):Error);return true;};
    if(C.address==0x347b6)
    {
        uint32 Pointer=0;
        if(!Read(1) || !BindEndingRasterGlobals(Error) || !FFd2DosSourceRaster::Allocate(Machine,Args[0],Pointer,Error))return Finish(false);
        Result=Done();Result.writesEax=true;Result.eax=Pointer;return true;
    }
    if(!EndingRasterActive)return false;
    switch(C.address)
    {
        case 0x4c0d5:
            return Finish(Read(6) && FFd2DosSourceRaster::FourMode(Machine,Args[0],static_cast<int32>(Args[1]),static_cast<int32>(Args[2]),Args[3],static_cast<int32>(Args[4]),static_cast<int32>(Args[5]),Error));
        case 0x4c347:case 0x4c379:
            return Finish(Read(3) && FFd2DosSourceRaster::Pcx(Machine,Args[1],Args[0],static_cast<int32>(Args[2]),C.address==0x4c379,Error));
        case 0x4c453:
            return Finish(Read(3) && FFd2DosSourceRaster::Raw(Machine,Args[1],Args[0],static_cast<int32>(Args[2]),Error));
        case 0x4c4c2:
            return Finish(Read(7) && FFd2DosSourceRaster::Glyph(Machine,Args[0],static_cast<int32>(Args[1]),Args[2],static_cast<int32>(Args[3]),Args[4],Args[5],Args[6],Error));
        case 0x35271:
        {
            uint32 Percent=0,Kind=0,End=0;
            if(!Read(3) || !Machine.ReadMemory(Args[1],1,Percent) || !Machine.ReadMemory(Args[1]+1,1,Kind) ||
               !Machine.ReadMemory(Args[1]+2,1,End) || Percent!='%' || Kind!='d' || End)
            {Error=TEXT("Ending sprintf requires the proven original percent-d numeric token format");return Finish(false);}
            const std::string NumberText=std::to_string(static_cast<int32>(Args[2]));
            for(size_t I=0;I<=NumberText.size();++I)
                if(!Machine.WriteMemory(Args[0]+I,1,I==NumberText.size()?0:static_cast<uint8>(NumberText[I])))return Finish(false);
            Result=Done();Result.writesEax=true;Result.eax=NumberText.size();return true;
        }
        case 0x3529d:
        {
            if(!Read(1))return Finish(false);
            uint32 Byte=0;
            for(uint32 Length=0;Length<0x10000;++Length)
            {
                if(!Machine.ReadMemory(Args[0]+Length,1,Byte))return Finish(false);
                if(!Byte){Result=Done();Result.writesEax=true;Result.eax=Length;return true;}
            }
            Error=TEXT("Ending strlen did not encounter a source terminator within its bound");return Finish(false);
        }
        case 0xdd68:
            Result=Done();Result.writesEax=true;Result.eax=EndingKeyPending?1:0;return true;
        default:return false;
    }
}


bool FFd2DosStory::RebuildPartyIconCache(FString& Error)
{
    if(!CheckExternalTextEntry(Error))return false;
    if(fd2::SourceHeapVm::Present(Vm)){
        if(!FlushSourceMemory(Error))return false;
        TGuardValue<bool> OwnerScope(SourceHeapLoading,true);uint32 Previous=0;
        if(!ReadGlobal(0x3a61,Previous)){Error=TEXT("28379 original field cache is unbound");return false;}
        const auto Freed=fd2::SourceHeapVm::Release(Vm,Previous);
        if(!Freed.ok){Error=UTF8_TO_TCHAR(Freed.message.c_str());return false;}
        SetGlobal(0x3bdf,0);fd2::SourceHeapFile Stream;
        for(const auto& Member:Core->State().party){int32 Ignored=-1;if(!LoadHeapIcon(Member.form.value,Stream,Ignored,Error))return false;}
        const auto Closed=fd2::SourceHeapVm::CloseFile(Vm,Stream);
        if(!Closed.ok){Error=UTF8_TO_TCHAR(Closed.message.c_str());return false;}
        return true; // E761 return is discarded: persistent party+2 is untouched.
    }
    auto Candidate=Context;
    const auto Cleared=Candidate.BindGlobal(0x3bdf,4,0);
    if(!Cleared.ok){Error=UTF8_TO_TCHAR(Cleared.message.c_str());return false;}
    for(const auto& Member:Core->State().party)
    {
        int32 Ignored=-1;
        if(!RegisterSourceIcon(Candidate,Member.form.value,Ignored,Error))return false;
    }
    //28379..28399 calls E761 with party+7 and discards EAX. In particular,
    // do not bind or change persistent party+2 as DFD5 does for active units.
    Context=std::move(Candidate);Core->SetSourceFieldView(&Context);return true;
}
