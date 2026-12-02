#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "Misc/Paths.h"
#include "Misc/FileHelper.h"
#include "Misc/Base64.h"
#include "Misc/Crc.h"
#include "Serialization/JsonSerializer.h"
#include "Fd2DosAssets.h"
#include "Fd2DosDatabase.h"
#include "Fd2DosStory.h"
#include "Fd2DosFxVm.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFd2OriginalAudioGatesTest,"Fd2.Dos.OriginalAudioGates",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FFd2OriginalAudioGatesTest::RunTest(const FString&)
{
    FString Error,Text;TSharedPtr<FJsonObject> Fixture;FFd2DosAssets Assets;fd2::Database Data;
    if(!Assets.Load(FPaths::ProjectContentDir()/TEXT("Dos"),Error) || !FFd2DosDatabase::Build(Assets.Data(),Data,Error) ||
       !FFileHelper::LoadFileToString(Text,*(FPaths::ProjectDir()/TEXT("Tests/Core/Fixtures/audio-gates-source.json"))) ||
       !FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text),Fixture) || !Fixture)
    {AddError(Error.IsEmpty()?TEXT("Missing fixed-EXE sample-gate oracle"):Error);return false;}
    if(!TestEqual(TEXT("Original instruction source"),Fixture->GetStringField(TEXT("source_sha256")),
        FString(TEXT("8f4fdf4a86826b9e6a45a9464d30f313c2506febc67162d4a349094d566cb96b"))))return false;
    auto ArgMachine=[](std::initializer_list<uint32> Values)
    {
        fd2::ScriptVm Machine;std::vector<uint8> Bytes(4,0);
        for(uint32 Value:Values)for(unsigned Byte=0;Byte<4;++Byte)Bytes.push_back(static_cast<uint8>(Value>>(8*Byte)));
        Machine.MapMemory(0x71000000u,std::move(Bytes));Machine.SetRegister(fd2::VmRegister::Esp,0x71000000u);return Machine;
    };
    auto Complete=[&](const FString& Label,const fd2::VmCallResult& Result)
    {
        if(Result.disposition==fd2::VmCallDisposition::Completed)return true;
        AddError(Label+TEXT(": ")+UTF8_TO_TCHAR(Result.message.c_str()));return false;
    };
    // Unconfigured context is intentional here: test the original ordered
    // reads, rather than satisfying later fields with invented zero bytes.
    fd2::SourceRuntimeContext Partial;bool Allowed=true;
    TestFalse(TEXT("Missing first source gate remains an error"),Partial.ReadSourceSampleGate(Allowed).ok);
    Partial.BindGlobal(0x3ef1,1,0);
    TestTrue(TEXT("No driver returns before missing setting/mode"),Partial.ReadSourceSampleGate(Allowed).ok && !Allowed);
    Partial.BindGlobal(0x3ef1,1,1);Partial.BindGlobal(0x1e62,1,0);
    TestTrue(TEXT("Disabled effects return before missing mode"),Partial.ReadSourceSampleGate(Allowed).ok && !Allowed);
    Partial.BindGlobal(0x1e62,1,1);
    TestFalse(TEXT("Open first two gates require the actual mode"),Partial.ReadSourceSampleGate(Allowed).ok);

    fd2::Game Game;FFd2DosStory Story;
    if(!Game.LoadDatabase(Data) || !Game.NewGame(0x1234,fd2::ChapterId(1)) || !Story.Initialize(Assets.Data(),Game,Error))
    {AddError(Error);return false;}
    uint32 Value=99;
    TestTrue(TEXT("Unconfigured host uses original pre-device startup zero"),Story.Context.ReadGlobal(0x3ef1,1,Value).ok && Value==0);
    TestTrue(TEXT("Original initial SFX setting is enabled"),Story.SourceEffectsEnabled());
    Story.Context.BindGlobal(0x3ef2,1,0xa5);Story.Context.BindGlobal(0x1e63,1,0x5a);
    Story.SetSourceAudioHost(true,true);
    TestTrue(TEXT("Device binding has byte width"),Story.Context.ReadGlobal(0x3ef2,1,Value).ok && Value==0xa5);
    TestTrue(TEXT("Setting binding has byte width"),Story.Context.ReadGlobal(0x1e63,1,Value).ok && Value==0x5a);
    if(!Story.BeginIntro(1,Error)){AddError(Error);return false;}
    TestTrue(TEXT("BeginIntro retains actual driver fact"),Story.Context.ReadGlobal(0x3ef1,1,Value).ok && Value==1);
    double Time=0.;
    for(int32 Step=0;Step<30000 && Story.Presentation().Active;++Step)
    {
        Time+=.0625;Story.Advance(.0625,Time);
        if(Story.Presentation().AwaitingConfirmation)Story.Confirm();
        if(Story.Presentation().Faulted){AddError(Story.Presentation().Error);return false;}
    }
    if(!TestTrue(TEXT("Real B0 reaches idle with the declared enabled device"),Story.Presentation().Completed))return false;
    TestTrue(TEXT("Enabled B0 actually emits original sample cues"),Story.View.SoundRevision>0);
    Story.SetSourceAudioHost(true,false);
    FString SavedContext,SavedVm;
    if(!Story.SaveRuntimeState(SavedContext,SavedVm,Error)){AddError(Error);return false;}
    const std::string SavedGame=Game.Serialize();

    // Execute the original load/free wrapper CFGs on the production host.
    // This is bounded resource-lifetime verification, not DOS heap reuse.
    std::vector<fd2::ScriptProgram> Programs;
    for(const auto& Item:Fixture->GetArrayField(TEXT("lifecycle_programs")))
    {
        const auto Object=Item->AsObject();fd2::ScriptProgram Program;
        const FString Entry=Object->GetStringField(TEXT("entry"));Program.id=TCHAR_TO_UTF8(*Entry);
        Program.entry=FCString::Strtoui64(*Entry,nullptr,0);
        for(const auto& Block:Object->GetObjectField(TEXT("cfg"))->GetArrayField(TEXT("blocks")))
            for(const auto& Instruction:Block->AsObject()->GetArrayField(TEXT("instructions")))
            {
                const auto I=Instruction->AsObject();fd2::ScriptInstruction Out;
                Out.pc=FCString::Strtoui64(*I->GetStringField(TEXT("pc")),nullptr,0);Out.size=I->GetIntegerField(TEXT("size"));
                Out.mnemonic=TCHAR_TO_UTF8(*I->GetStringField(TEXT("mnemonic")));Out.operands=TCHAR_TO_UTF8(*I->GetStringField(TEXT("op_str")));
                Program.instructions.push_back(std::move(Out));
            }
        Programs.push_back(std::move(Program));
    }
    auto Lifetime=[&](uint32 Entry)
    {
        fd2::ScriptVm Machine;
        if(!Machine.LoadPrograms(Programs,Game.Data().sourceVariant) || !Machine.Start(Entry,{}))return false;
        const auto Result=Machine.Run(Story,1000);
        if(Result.state!=fd2::VmRunState::Halted){AddError(UTF8_TO_TCHAR(Result.message.c_str()));return false;}return true;
    };
    if(!Lifetime(0x1ac13))return false;
    uint32 Bank=0;Story.ReadGlobal(0x3b13,Bank);
    if(!TestEqual(TEXT("Source load produces real FDOTHER80 even while muted"),Story.ResourceChunk(Bank),80))return false;
    FFd2DosFxVm Fx;if(!Fx.Initialize(Assets.Data(),Error)){AddError(Error);return false;}
    Fx.Context=&Story.Context;Fx.AudioChunk=80;
    auto BindCase=[&](const TSharedPtr<FJsonObject>& Case)
    {
        Story.Context.BindGlobal(0x3ef1,1,Case->GetIntegerField(TEXT("driver")));
        Story.Context.BindGlobal(0x1e62,1,Case->GetIntegerField(TEXT("effects")));
        Story.Context.BindGlobal(0x4133,4,Case->GetIntegerField(TEXT("mode")));
    };
    int32 StoryCalls=0,FxCalls=0,PositiveCues=0;
    for(const auto& Item:Fixture->GetArrayField(TEXT("direct_cases")))
    {
        const auto Case=Item->AsObject();BindCase(Case);const bool Enabled=Case->GetBoolField(TEXT("enabled"));
        const auto Call=Case->GetArrayField(TEXT("events"))[0]->AsObject();
        const uint32 Entry=FCString::Strtoui64(*Call->GetStringField(TEXT("function")),nullptr,0);
        const auto& Arguments=Call->GetArrayField(TEXT("arguments"));const uint32 Sub=Arguments[1]->AsNumber();
        const bool Stop=Sub==0xffffffffu;const FString Label=Case->GetStringField(TEXT("name"));
        const uint16 Rng=Game.State().rng;
        if(Entry==0x231de)
        {
            const auto Revision=Story.View.SoundRevision;
            auto Machine=ArgMachine({Enabled&&!Stop?Bank:0x70000000u,Sub,3});
            if(!Complete(Label,Story.Call(Machine,{Entry,0,0})))return false;
            TestEqual(Label+TEXT(" Story cue count"),Story.View.SoundRevision-Revision,Enabled?uint64(1):uint64(0));
            if(Enabled)
            {
                TestEqual(Label+TEXT(" original sub"),Story.View.SoundSub,static_cast<int32>(Sub));
                TestEqual(Label+TEXT(" original stop"),Story.View.SoundStop,Stop);
                if(!Stop)TestEqual(Label+TEXT(" original loop argument"),Story.View.SoundLoopCount,3);
                ++PositiveCues;
            }
            ++StoryCalls;
        }
        auto Machine=ArgMachine({Enabled&&!Stop?FFd2DosFxVm::Sound:0x70000000u,Sub,3});
        if(!Complete(Label+TEXT(" FX"),Fx.Call(Machine,{Entry,0,0})))return false;
        const auto Cues=Fx.DrainAudio();TestEqual(Label+TEXT(" FX cue count"),Cues.Num(),Enabled?1:0);
        if(Enabled && Cues.Num()==1)
        {
            TestEqual(Label+TEXT(" original channel"),Cues[0].Channel,Entry==0x2328d?1:0);
            TestEqual(Label+TEXT(" original sub"),Cues[0].Sub,static_cast<int32>(Sub));
            TestEqual(Label+TEXT(" stop bypasses bank read"),Cues[0].Stop,Stop);
            if(!Stop)TestEqual(Label+TEXT(" loop count retained"),Cues[0].LoopCount,3);
            ++PositiveCues;
        }
        TestEqual(Label+TEXT(" no RNG side effect"),Game.State().rng,Rng);++FxCalls;
    }
    TestTrue(TEXT("Matrix has real positive cues, not always-muted success"),PositiveCues>0);
    Story.SetSourceAudioHost(false,true);fd2::ScriptVm Unmapped;
    TestTrue(TEXT("Closed Story gate precedes argument access"),Complete(TEXT("closed absent stack"),Story.Call(Unmapped,{0x231de,0,0})));
    TestTrue(TEXT("Closed FX gate precedes argument access"),Complete(TEXT("closed absent FX stack"),Fx.Call(Unmapped,{0x2328d,0,0})));
    Story.SetSourceAudioHost(true,true);Story.Context.BindGlobal(0x4133,4,0);
    auto Invalid=ArgMachine({0x70000000u,1,1});
    TestTrue(TEXT("Enabled Story still rejects an invalid live bank"),Story.Call(Invalid,{0x231de,0,0}).disposition==fd2::VmCallDisposition::Fault);
    TestTrue(TEXT("Enabled FX still rejects an invalid bank"),Fx.Call(Invalid,{0x2328d,0,0}).disposition==fd2::VmCallDisposition::Fault);

    // Raster equality across every gate combination uses a declared patterned
    // backing and an actual B0 actor/icon cache. The independent ISA fixture
    // proves11 copies/10 BIOS waits; here compare actual host timed frames.
    Story.Actions.Reset();Story.View.Faulted=false;Story.View.Error.Reset();
    const auto* Hero=Game.FindUnit(fd2::RuntimeSlot(0));if(!Hero){AddError(TEXT("Missing real B0 actor0"));return false;}
    Story.View.CameraCell={Hero->cell.x,Hero->cell.y};Story.PushSourcePresentation();
    if(!Story.Vm.MapMemory(0x71000000u,{0})){AddError(TEXT("Cannot map declared flash slot list"));return false;}
    FFd2IndexedCanvas Baseline;
    if(const auto* Palette=Assets.Palette(TEXT("master")))Baseline.SetPalette(*Palette);
    for(int32 Y=0;Y<200;++Y)for(int32 X=0;X<320;++X)Baseline.Pixel(X,Y,(17*X+29*Y)&255);
    TArray<uint32> ExpectedRasters;int32 FlashCases=0,Lifecycles=0;
    for(const auto& Item:Fixture->GetArrayField(TEXT("flash_cases")))
    {
        const auto Case=Item->AsObject();BindCase(Case);const bool Enabled=Case->GetBoolField(TEXT("enabled"));
        bool HasLifetime=false;int32 SourceCopies=0,SourceWaits=0;
        for(const auto& E:Case->GetArrayField(TEXT("events")))
        {
            const FString Event=E->AsObject()->GetStringField(TEXT("event"));
            HasLifetime|=Event==TEXT("load");SourceCopies+=Event==TEXT("screen_copy");SourceWaits+=Event==TEXT("wait_bios");
        }
        if(HasLifetime)
        {if(!Lifetime(0x1ac13))return false;Story.ReadGlobal(0x3b13,Bank);if(!TestEqual(TEXT("Closed paths still load80"),Story.ResourceChunk(Bank),80))return false;}
        else Story.SetGlobal(0x3b13,0x70000000u);
        Story.Actions.Reset();const auto Revision=Story.View.SoundRevision;const auto Rng=Game.State().rng;
        auto Arguments=ArgMachine({0,19,1,0x71000000u});
        const auto Queued=Story.Call(Arguments,{0x19a22,0x22b47,0});
        if(!TestTrue(TEXT("Original19A22 yields its visual action despite closed sound"),Queued.disposition==fd2::VmCallDisposition::Yielded && Story.Actions.Num()==1))
        {AddError(UTF8_TO_TCHAR(Queued.message.c_str()));return false;}
        const auto Action=Story.Actions[0];const double Bios=65536./1193182.;
        TestTrue(TEXT("Original10 BIOS waits retained"),FMath::Abs(Action.Duration-SourceWaits*Bios)<1e-12 && SourceCopies==11);
        TestEqual(TEXT("19A22 emits only an allowed cue"),Story.View.SoundRevision-Revision,Enabled?uint64(1):uint64(0));
        if(!TestTrue(TEXT("Fixture actor has a genuine nonempty source cache sprite"),Story.UnitFlash.Sprites.Num()==1))return false;
        FFd2IndexedCanvas Frame=Baseline;TArray<uint32> Rasters;Story.ActionElapsed=0.;Story.BeginAction(Action);
        for(int32 Tick=0;Tick<10;++Tick)
        {
            Story.ActionElapsed=Tick*Bios+1e-9;Story.UpdateAction(Action,(Tick+.000001)/10.);
            Story.DrawSourceUnitFlash(Assets,Frame);Rasters.Add(FCrc::MemCrc32(Frame.Pixels().GetData(),Frame.Pixels().Num()));
        }
        Story.EndAction(Action);Frame=Baseline;Story.DrawSourceUnitFlash(Assets,Frame);
        Rasters.Add(FCrc::MemCrc32(Frame.Pixels().GetData(),Frame.Pixels().Num()));
        if(ExpectedRasters.IsEmpty())ExpectedRasters=Rasters;
        else TestTrue(TEXT("Muting leaves all10 timed raster phases and caller restoration unchanged"),ExpectedRasters==Rasters);
        TestTrue(TEXT("Flash actually alternates visible original/override frames"),Rasters[0]!=Rasters[1] && Rasters[0]==Rasters[10]);
        TestFalse(TEXT("Flash reaches its end"),Story.UnitFlash.Active);
        TestEqual(TEXT("Flash preserves source RNG"),Game.State().rng,Rng);
        if(HasLifetime)
        {
            const auto BeforeFree=Story.View.SoundRevision;if(!Lifetime(0x1ac3e))return false;
            TestEqual(TEXT("Muted release still frees the actual allocation"),Story.ResourceChunk(Bank),-1);
            Story.ReadGlobal(0x3b13,Value);TestEqual(TEXT("Original release retains its stale global value"),Value,Bank);
            TestEqual(TEXT("Closed release makes no device stop"),Story.View.SoundRevision-BeforeFree,Enabled?uint64(1):uint64(0));++Lifecycles;
        }
        ++FlashCases;
    }

    // Saved effect setting outranks a different current host preference;
    // the saved device byte never outranks the actual restored host device.
    for(const bool Device:{false,true})
    {
        fd2::Game Restored;FFd2DosStory Reader;
        if(!Restored.LoadDatabase(Data)||!Restored.Deserialize(SavedGame)){AddError(TEXT("Cannot prepare saved gate owner"));return false;}
        Reader.SetSourceAudioHost(Device,true);
        if(!Reader.Initialize(Assets.Data(),Restored,Error)||!Reader.RestoreRuntimeState(SavedContext,SavedVm,Error)){AddError(Error);return false;}
        TestFalse(TEXT("Saved byte1E62 wins over current enabled preference"),Reader.SourceEffectsEnabled());
        TestTrue(TEXT("Restored driver always comes from current host"),Reader.Context.ReadGlobal(0x3ef1,1,Value).ok && Value==static_cast<uint32>(Device));
        Reader.SetSourceAudioHost(Device,Reader.SourceEffectsEnabled());Reader.Reset();
        if(!Reader.Initialize(Assets.Data(),Restored,Error)||!Reader.BeginIntro(1,Error)){AddError(Error);return false;}
        TestFalse(TEXT("Muted host setting survives Reset/Initialize/BeginIntro"),Reader.SourceEffectsEnabled());
        TestTrue(TEXT("Driver survives Reset/Initialize/BeginIntro"),Reader.Context.ReadGlobal(0x3ef1,1,Value).ok && Value==static_cast<uint32>(Device));
    }
    TSharedPtr<FJsonObject> Legacy;TArray<uint8> CoreBytes,ContextBytes;
    if(!FFileHelper::LoadFileToString(Text,*(FPaths::ProjectDir()/TEXT("Tests/Core/Fixtures/chapter2-first-control.fd2"))) ||
       !FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text),Legacy)||!Legacy ||
       !FBase64::Decode(Legacy->GetStringField(TEXT("core")),CoreBytes) || !FBase64::Decode(Legacy->GetStringField(TEXT("source_context")),ContextBytes))
    {AddError(TEXT("Missing unchanged legacy field checkpoint"));return false;}
    for(const bool Enabled:{false,true})
    {
        fd2::Game Restored;FFd2DosStory Reader;
        if(!Restored.LoadDatabase(Data)||!Restored.Deserialize(std::string_view(reinterpret_cast<const char*>(CoreBytes.GetData()),CoreBytes.Num())))return false;
        Reader.SetSourceAudioHost(true,Enabled);
        if(!Reader.Initialize(Assets.Data(),Restored,Error))return false;
        auto Original=Reader.Context;
        if(!Original.Deserialize(std::string_view(reinterpret_cast<const char*>(ContextBytes.GetData()),ContextBytes.Num())))return false;
        TestFalse(TEXT("Legacy fixture truly has no saved sample setting"),Original.ReadGlobal(0x1e62,1,Value).ok);
        if(!Reader.RestoreRuntimeState(Legacy->GetStringField(TEXT("source_context")),Legacy->GetStringField(TEXT("source_vm")),Error)){AddError(Error);return false;}
        TestEqual(TEXT("Legacy missing setting uses current host preference"),Reader.SourceEffectsEnabled(),Enabled);
        TestTrue(TEXT("Legacy no-device byte is replaced with current device fact"),Reader.Context.ReadGlobal(0x3ef1,1,Value).ok && Value==1);
    }
    AddInfo(FString::Printf(TEXT("Original source matrix: %d Story calls, %d FX calls, %d visible flash cases, %d real load/free cycles; actual audible output remains separate"),StoryCalls,FxCalls,FlashCases,Lifecycles));
    return true;
}
#endif
