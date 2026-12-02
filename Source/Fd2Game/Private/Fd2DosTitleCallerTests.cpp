#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "Misc/Crc.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Fd2DosAssets.h"
#include "Fd2DosDatabase.h"
#include "Fd2DosStory.h"
#include "Fd2DosTitleCaller.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFd2OriginalTitleCallerTest,"Fd2.Dos.OriginalTitleCaller",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FFd2OriginalTitleCallerTest::RunTest(const FString&)
{
    FFd2DosAssets Assets;fd2::Database Data;FString Error,Text;TSharedPtr<FJsonObject> Fixture;
    if(!Assets.Load(FPaths::ProjectContentDir()/TEXT("Dos"),Error) || !FFd2DosDatabase::Build(Assets.Data(),Data,Error) ||
       !FFileHelper::LoadFileToString(Text,*(FPaths::ProjectDir()/TEXT("Tests/Core/Fixtures/title-caller-source.json"))) ||
       !FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text),Fixture) || !Fixture)
    {AddError(Error.IsEmpty()?TEXT("Original23603 caller oracle is absent"):Error);return false;}
    auto DacCrc=[](const FFd2IndexedCanvas& Frame)
    {
        TArray<uint8> Bytes;Bytes.Reserve(768);
        for(const FColor& C:Frame.PaletteColors()){Bytes.Add(C.R>>2);Bytes.Add(C.G>>2);Bytes.Add(C.B>>2);}
        return FCrc::MemCrc32(Bytes.GetData(),Bytes.Num());
    };
    // The original caller oracle declares loaded field/slot/music leaves.
    // Its semantic Context.ReloadField is not the shared DFD5 allocation path.
    // Keep this leaf fixture in its explicit legacy memory domain; real startup
    // and the B0 first-yield clock cases both omit a real Title prefix.
    // Full shared startup remains the separate OriginalStartupFlow test.
    auto CallerData=MakeShared<FJsonObject>(*Assets.Data());
    CallerData->Values.Remove(TEXT("source_startup"));
    int32 Runs=0,Compared=0;bool RejectedMusicChecked=false;
    for(const auto& Value:Fixture->GetArrayField(TEXT("cases")))for(double Delta:{1./240.,.25})
    {
        const auto Case=Value->AsObject();fd2::Game Game;FFd2DosStory Story;FFd2DosTitleCaller Caller;FFd2IndexedCanvas Canvas;
        if(!Game.LoadDatabase(Data) || !Game.NewGame(0x1234,fd2::ChapterId(2)) || !Story.Initialize(CallerData,Game,Error))
        {AddError(Error);return false;}
        if(!TestFalse(TEXT("declared caller leaf does not claim a physical startup heap"),Story.HasSourceHeap()))return false;
        // Declared presentation inputs: idle native field owner, chapter1 and
        // chosen turn count; no claim to deserialize the originalFD2.SAV.
        const auto Loaded=Story.Context.ReloadField(fd2::MapId(1),true);
        if(!Loaded.ok){AddError(UTF8_TO_TCHAR(Loaded.message.c_str()));return false;}
        Story.CampaignBound=true;
        if(!Story.BindSourceFieldBacking(Story.Context,Story.Vm,Error)){AddError(Error);return false;}
        for(const auto Pair:{TPair<uint32,uint32>(0x3c03,1),TPair<uint32,uint32>(0x3bef,Case->GetIntegerField(TEXT("turn"))),
                             TPair<uint32,uint32>(0x3a2c,0),TPair<uint32,uint32>(0x3f66,0)})
            if(!Story.Context.BindGlobal(Pair.Key,4,Pair.Value).ok){AddError(TEXT("Caller fixture global input is unbound"));return false;}
        uint32 Palette=0;
        if(!Story.LoadSourceResource(0x1a4d,0,8,Palette,Error) || !Story.Context.BindGlobal(0x3a65,4,Palette).ok ||
           !Story.CaptureSourcePalette(Error)){AddError(Error);return false;}
        TArray<FColor> Black;Black.Init(FColor(0,0,0,255),256);Canvas.SetPalette(Black);Canvas.Clear();
        const auto Before=Game.Serialize();const auto VmBefore=Story.Vm.State();
        const auto& Captures=Case->GetArrayField(TEXT("captures"));int32 Observed=0,FieldCalls=0;
        TArray<int32> FieldArguments;TArray<double> FieldTimes;
        const FString Label=FString::Printf(TEXT("Title caller run%d choice%d turn%d delta%.6f"),Runs,
            Case->GetIntegerField(TEXT("choice")),Case->GetIntegerField(TEXT("turn")),Delta);
        Caller.SetFrameObserver([&](const TCHAR* Kind,double Seconds,const FFd2IndexedCanvas& Frame)
        {
            if(HasAnyErrors())return;
            if(!Captures.IsValidIndex(Observed)){AddError(Label+TEXT(" extra original VGA/DAC operation"));return;}
            const auto Expected=Captures[Observed]->AsObject();const FString At=Label+FString::Printf(TEXT(" write%d"),Observed);
            TestEqual(At+TEXT(" source consumer"),FString(Kind),Expected->GetStringField(TEXT("kind")));
            TestEqual(At+TEXT(" complete VGA"),FCrc::MemCrc32(Frame.Pixels().GetData(),Frame.Pixels().Num()),static_cast<uint32>(Expected->GetNumberField(TEXT("pixel_crc32"))));
            TestEqual(At+TEXT(" actual DAC"),DacCrc(Frame),static_cast<uint32>(Expected->GetNumberField(TEXT("dac_crc32"))));
            TestTrue(At+TEXT(" original time"),FMath::Abs(Seconds-Expected->GetNumberField(TEXT("time")))<1.e-8);
            TestEqual(At+TEXT(" live3A65 bank"),Caller.PaletteChunk(),Expected->GetIntegerField(TEXT("palette_chunk")));
            ++Observed;
        });
        struct FMusicRequest {int32 Span,RawMode;double SourceSeconds;uint32 Pc;};
        TArray<FMusicRequest> Music;
        FFd2TitleCallerHost Host;
        Host.RequestMusic=[&](int32 Track,int32 LoopCount,double Seconds,FString&)
        {Music.Add({Track,LoopCount,Seconds,Caller.SourcePc()});return true;};
        Host.OpenSlots=[&](double,FFd2IndexedCanvas& Frame,FString& Why)
        {
            const auto* Window=Assets.Image(TEXT("ui/013/016"));
            if(!Window){Why=TEXT("Original27313 bank13 record16 is absent");return false;}
            Frame.Blit(*Window,5,112);
            // Identical explicit271FA row input as the pinned ISA fixture.
            // The production host supplies the existing native save metadata.
            for(int32 Row=0;Row<4;++Row)for(int32 X=10;X<304;++X)Frame.Pixel(X,119+19*Row,static_cast<uint8>((X+17*Row)&255));
            return true;
        };
        Host.RedrawField=[&](int32 Argument,double Seconds,FFd2IndexedCanvas& Frame,FString& Why)
        {
            FieldArguments.Add(Argument);FieldTimes.Add(Seconds);++FieldCalls;
            if(!Story.ImportSourceFieldViewport(Frame,192,Why))return false;
            // Exact source-compositor leaf input; the native field clock and
            // renderer have their own originalISA tests, not a second owner.
            for(int32 Y=4;Y<196;++Y)for(int32 X=4;X<316;++X)
                Frame.Pixel(X,Y,static_cast<uint8>((X*17+Y*29+(X^Y)*3)&255));
            return Story.ExportSourceFieldViewport(Frame,192,Why);
        };
        if(!RejectedMusicChecked && Case->GetIntegerField(TEXT("choice"))==2)
        {
            FFd2DosTitleCaller Rejected;FFd2TitleCallerHost RejectHost;FString Why;int32 Requests=0,Writes=0;
            RejectHost.RequestMusic=[&](int32 Track,int32 LoopCount,double Seconds,FString& Failure)
            {++Requests;TestEqual(TEXT("rejected23870 stop track"),Track,-1);TestEqual(TEXT("rejected23870 loop"),LoopCount,0);
             TestTrue(TEXT("rejected23870 source clock"),FMath::Abs(Seconds-Case->GetNumberField(TEXT("start")))<1.e-8);Failure=TEXT("declared source music failure");return false;};
            Rejected.SetFrameObserver([&](const TCHAR*,double,const FFd2IndexedCanvas&){++Writes;});
            const auto SourceBefore=Story.Context.Serialize();
            TestFalse(TEXT("title music failure is returned to host"),Rejected.Begin(Story,Assets,Canvas,2,Case->GetNumberField(TEXT("start")),MoveTemp(RejectHost),Why));
            TestEqual(TEXT("title failure remains at23870"),Rejected.SourcePc(),uint32(0x23870));
            TestEqual(TEXT("title failure requests exactly once"),Requests,1);TestEqual(TEXT("no fade after rejected music"),Writes,0);
            TestTrue(TEXT("title caller does not impersonate failed230BF"),Story.Context.Serialize()==SourceBefore);
            TestEqual(TEXT("title source failure text retained"),Why,FString(TEXT("declared source music failure")));RejectedMusicChecked=true;
        }
        if(!Caller.Begin(Story,Assets,Canvas,Case->GetIntegerField(TEXT("choice")),Case->GetNumberField(TEXT("start")),MoveTemp(Host),Error))
        {AddError(Label+TEXT(": ")+Error);return false;}
        for(int32 Step=0;Step<3000 && !Caller.Finished() && !HasAnyErrors();++Step)
        {
            if(Caller.WaitingForNewGame())Caller.CompleteNewGame();
            else if(Caller.WaitingForLoad())
            {if(!Caller.ResumeLoadedField(true,Error)){AddError(Label+TEXT(": ")+Error);return false;}}
            else if(Caller.SlotsActive())
            {if(!Caller.CloseSlots(0,Caller.SourceSeconds(),Error)){AddError(Label+TEXT(": ")+Error);return false;}}
            else if(!Caller.Advance(Delta,Error)){AddError(Label+TEXT(": ")+Error);return false;}
        }
        if(HasAnyErrors())return false;
        if(!TestTrue(Label+TEXT(" original caller returns"),Caller.Finished()))return false;
        TestEqual(Label+TEXT(" all original VGA/DAC writes"),Observed,Captures.Num());
        TestTrue(Label+TEXT(" exact return time"),FMath::Abs(Caller.SourceSeconds()-Case->GetObjectField(TEXT("final"))->GetNumberField(TEXT("time")))<1.e-8);
        TArray<TSharedPtr<FJsonObject>> ExpectedMusic,ExpectedField;
        for(const auto& Event:Case->GetArrayField(TEXT("events")))
        {
            const auto Obj=Event->AsObject();const auto Kind=Obj->GetStringField(TEXT("kind"));
            if(Kind==TEXT("music"))ExpectedMusic.Add(Obj);if(Kind==TEXT("field"))ExpectedField.Add(Obj);
        }
        TestEqual(Label+TEXT(" exact music calls"),Music.Num(),ExpectedMusic.Num());
        for(int32 I=0;I<FMath::Min(Music.Num(),ExpectedMusic.Num());++I)
        {
            TestEqual(Label+TEXT(" music span"),Music[I].Span,ExpectedMusic[I]->GetIntegerField(TEXT("span")));
            const uint32 SourceCallPcs[3]={0x23870,0xdbc3,0x2388c};
            TestEqual(Label+TEXT(" synchronous source230BF caller PC"),Music[I].Pc,SourceCallPcs[I]);
            TestEqual(Label+TEXT(" music raw mode"),Music[I].RawMode,ExpectedMusic[I]->GetIntegerField(TEXT("mode")));
            TestTrue(Label+TEXT(" music call time"),FMath::Abs(Music[I].SourceSeconds-ExpectedMusic[I]->GetNumberField(TEXT("time")))<1.e-8);
        }
        TestEqual(Label+TEXT(" exactF3F4 calls"),FieldCalls,ExpectedField.Num());
        for(int32 I=0;I<FMath::Min(FieldCalls,ExpectedField.Num());++I)
        {
            TestEqual(Label+TEXT(" F3F4 argument"),FieldArguments[I],ExpectedField[I]->GetIntegerField(TEXT("argument")));
            TestTrue(Label+TEXT(" F3F4 call time"),FMath::Abs(FieldTimes[I]-ExpectedField[I]->GetNumberField(TEXT("time")))<1.e-8);
        }
        TestTrue(Label+TEXT(" no world/party/RNG alteration"),Game.Serialize()==Before);
        TestEqual(Label+TEXT(" no sourceVM instruction execution"),Story.Vm.State().executed,VmBefore.executed);
        TestEqual(Label+TEXT(" originalVM pc retained"),Story.Vm.State().pc,VmBefore.pc);
        Caller.Render(Canvas);const auto Pixels=Canvas.Pixels();const auto Colors=Canvas.PaletteColors();const double Time=Caller.SourceSeconds();
        Caller.Render(Canvas);Caller.Render(Canvas);
        TestTrue(Label+TEXT(" render never advances clocks"),Canvas.Pixels()==Pixels && Canvas.PaletteColors()==Colors && Caller.SourceSeconds()==Time);
        TestEqual(Label+TEXT(" final original VGA"),FCrc::MemCrc32(Pixels.GetData(),Pixels.Num()),static_cast<uint32>(Case->GetObjectField(TEXT("final"))->GetNumberField(TEXT("pixel_crc32"))));
        if(Case->GetIntegerField(TEXT("choice"))==1)
        {
            uint32 Archive=~0u;
            TestTrue(Label+TEXT(" manual bank13 is explicitly cleared after free"),Story.Context.ReadGlobal(0x3f66,4,Archive).ok && Archive==0);
            for(uint32 Address:{0x3c5bu,0x3c5fu,0x3c63u})
            {
                uint32 Freed=0,Byte=0;Story.Context.ReadGlobal(Address,4,Freed);
                TestTrue(Label+TEXT(" 240DE frees screen buffers while leaving stale globals"),Freed!=0 && !Story.Vm.ReadMemory(Freed,1,Byte));
            }
        }
        ++Runs;Compared+=Observed;
    }
    // B0 calls1DD22 at2FA78 before camera10D25 and drama10DB2.
    //Original1DD22 calls1CC6D at1DDB1; the host reload queues that fade
    //and yields. Check the first synchronousPump boundary, not a later drama.
    std::string DefaultGame;uint64 DefaultExecuted=0;
    for(int32 Mode=0;Mode<3;++Mode)
    {
        fd2::Game Game;FFd2DosStory Story;
        if(!Game.LoadDatabase(Data) || !Game.NewGame(0x1234,fd2::ChapterId(1)) || !Story.Initialize(CallerData,Game,Error))
        {AddError(Error);return false;}
        if(!TestFalse(TEXT("B0 first-yield clock fixture does not claim a Title heap prefix"),Story.HasSourceHeap()))return false;
        Story.SourceClockSeconds=77.;Story.SourceExecutionSeconds=77.;
        const bool Began=Mode==0?Story.BeginIntro(1,Error):Story.BeginIntro(1,Error,Mode==1?-1.:100.141);
        if(!Began){AddError(TEXT("Original new-game caller clock: ")+Error);return false;}
        TestEqual(TEXT("B0 default clock is unchanged; explicit time survives Reset"),Story.SourceClockSeconds,Mode==2?100.141:0.);
        TestEqual(TEXT("first synchronousPump uses the source caller time"),Story.SourceExecutionSeconds,Mode==2?100.141:0.);
        const auto& FirstYield=Story.Vm.State();
        AddInfo(FString::Printf(TEXT("B0 mode%d first yield: pc0x%x call0x%x site0x%x return0x%x instructions%llu source%.9f execution%.9f"),
            Mode,FirstYield.pc,FirstYield.pendingCall.address,FirstYield.pendingCall.callSite,FirstYield.pendingCall.returnAddress,
            static_cast<unsigned long long>(FirstYield.executed),Story.SourceClockSeconds,Story.SourceExecutionSeconds));
        TestTrue(TEXT("actual B0 first reload fade is suspended in the same VM"),FirstYield.yielded && !FirstYield.halted && !FirstYield.faulted && FirstYield.pendingCall.address==0x1dd22);
        TestEqual(TEXT("reload remains at original B0 call instruction"),FirstYield.pc,uint32(0x2fa78));
        TestEqual(TEXT("reload call site is original2FA78"),FirstYield.pendingCall.callSite,uint32(0x2fa78));
        TestEqual(TEXT("reload returns before camera and drama"),FirstYield.pendingCall.returnAddress,uint32(0x2fa7d));
        TestEqual(TEXT("only five original B0 instructions execute before reload suspension"),FirstYield.executed,uint64(5));
        uint32 PushedReturn=0;
        TestTrue(TEXT("same VM stack retains original reload return"),Story.Vm.ReadMemory(Story.Vm.Register(fd2::VmRegister::Esp),4,PushedReturn) && PushedReturn==0x2fa7d);
        if(Mode==0){DefaultGame=Game.Serialize();DefaultExecuted=Story.Vm.State().executed;}
        else
        {
            TestTrue(TEXT("new caller time does not change B0 world/party/RNG before its first wait"),Game.Serialize()==DefaultGame);
            TestEqual(TEXT("new caller time does not execute extra B0 instructions"),Story.Vm.State().executed,DefaultExecuted);
        }
    }
    AddInfo(FString::Printf(TEXT("Original23603/D758/27313: %d native runs / %d complete VGA-DAC comparisons against %.0f pinned instructions. Includes signed BIOS wraps and240Hz/250ms, plus realB0 caller-clock/default checks. Checkpoint decode, slot rows and field composition are explicit host inputs; no legacy DOS save import."),Runs,Compared,Fixture->GetNumberField(TEXT("instructions"))));
    return !HasAnyErrors();
}
#endif
