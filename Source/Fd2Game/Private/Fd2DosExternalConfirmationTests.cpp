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
#include "Fd2DosSourceRaster.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFd2OriginalExternalConfirmationTest,"Fd2.Dos.OriginalExternalConfirmation",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FFd2OriginalExternalConfirmationTest::RunTest(const FString&)
{
    FFd2DosAssets Assets;fd2::Database Data;FString Error,FixtureText;
    TSharedPtr<FJsonObject> Fixture;
    if(!Assets.Load(FPaths::ProjectContentDir()/TEXT("Dos"),Error) ||
       !FFd2DosDatabase::Build(Assets.Data(),Data,Error) ||
       !FFileHelper::LoadFileToString(FixtureText,*(FPaths::ProjectDir()/TEXT("Tests/Core/Fixtures/external-confirmation-source.json"))) ||
       !FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(FixtureText),Fixture) || !Fixture)
    {AddError(Error.IsEmpty()?TEXT("Original1709B/16F2D oracle is unavailable"):Error);return false;}
    const auto* Palette=Assets.Palette(TEXT("master"));
    if(!Palette || Palette->Num()!=256){AddError(TEXT("Source master palette is absent"));return false;}
    constexpr double Bios=65536./1193182.;
    auto Pattern=[&](FFd2IndexedCanvas& Frame)
    {
        Frame.SetPalette(*Palette);
        for(int32 Y=0;Y<200;++Y)for(int32 X=0;X<320;++X)
            Frame.Pixel(X,Y,static_cast<uint8>((X*17+Y*29+(X^Y)*3)&255));
    };
    auto CheckPixels=[&](const FString& Label,const FFd2IndexedCanvas& Frame,const TSharedPtr<FJsonObject>& Expected)
    {return TestEqual(Label,FCrc::MemCrc32(Frame.Pixels().GetData(),Frame.Pixels().Num()),static_cast<uint32>(Expected->GetNumberField(TEXT("crc32"))));};
    auto CheckClock=[&](const FString& Label,fd2::Game& Game,FFd2DosStory& Story,const TSharedPtr<FJsonObject>& Expected)
    {
        uint32 Phase=0,Last=0,Selected=0;
        if(!Story.ReadGlobal(0x3c13,Phase) || !Story.ReadGlobal(0x3c17,Last) || !Story.ReadGlobal(0x3c57,Selected))
        {AddError(Label+TEXT(" source clock or selection disappeared"));return;}
        TestEqual(Label+TEXT(" phase"),Phase,static_cast<uint32>(Expected->GetNumberField(TEXT("phase"))));
        TestEqual(Label+TEXT(" signed BIOS snapshot"),Last,static_cast<uint32>(Expected->GetNumberField(TEXT("last"))));
        TestEqual(Label+TEXT(" selection"),Selected,static_cast<uint32>(Expected->GetNumberField(TEXT("selected"))));
        TestEqual(Label+TEXT(" shared RNG"),static_cast<uint32>(Game.State().rng),static_cast<uint32>(Expected->GetNumberField(TEXT("rng"))));
    };
    int32 Compared=0,FrameCount=0;
    for(const auto& Value:Fixture->GetArrayField(TEXT("cases")))
    {
        const auto Case=Value->AsObject();const auto& Frames=Case->GetArrayField(TEXT("frames"));
        const int32 Mode=Case->GetIntegerField(TEXT("mode"));const double Start=Case->GetNumberField(TEXT("start_tick"))*Bios;
        fd2::Game Game;FFd2DosStory Story;FFd2IndexedCanvas Canvas;
        if(!Game.LoadDatabase(Data) || !Game.NewGame(0x1234,fd2::ChapterId(1)) || !Story.Initialize(Assets.Data(),Game,Error))
        {AddError(Error.IsEmpty()?TEXT("Cannot prepare native Town confirmation fixture"):Error);return false;}
        const auto Loaded=Story.Context.ReloadField(fd2::MapId(0),true);
        if(!Loaded.ok){AddError(UTF8_TO_TCHAR(Loaded.message.c_str()));return false;}
        // Explicit Town1709B leaf inputs: actual source0/1 mode, original
        // keeper/bottom portrait, UI clock and patterned current VGA. This is
        // not a natural interchapter checkpoint or a field-mode confirmation.
        Story.CampaignBound=true;Story.BindExternalTextAssets(Assets);Story.SetGlobal(0x3a51,Mode);
        for(const uint32 Address:{0x3a10u,0x3a14u,0x3a2cu,0x3c67u})Story.SetGlobal(Address,0);
        Pattern(Canvas);
        if(!Story.SetExternalTextSourceSeconds(Start,Error) || !Story.BeginExternalPortrait(Mode?75:131,Canvas,Error))
        {AddError(Error);return false;}
        Story.DrawExternalText(Assets,Canvas);
        if(!Story.SetExternalPortraitPose(2,Canvas,Error)){AddError(Error);return false;}
        Story.DrawExternalText(Assets,Canvas);const FString Label=FString::Printf(TEXT("Town confirmation%d"),Compared);
        CheckPixels(Label+TEXT(" original16CB3/13CA1 input"),Canvas,Case->GetObjectField(TEXT("input")));
        Story.SetGlobal(0x3c13,Case->GetIntegerField(TEXT("phase")));
        Story.SetGlobal(0x3c17,static_cast<uint32>(Case->GetNumberField(TEXT("last"))));
        auto BeforeVm=Story.Vm;BeforeVm.UnmapMemory(FFd2DosSourceRaster::FieldBackingBase);
        int32 ObservedFrames=0;TArray<double> PaletteObservations;
        Story.SetExternalTextPaletteObserver([&](double Seconds,TArray<FColor>& Colors)
        {PaletteObservations.Add(Seconds);TestEqual(TEXT("Confirmation palette receives complete DAC"),Colors.Num(),256);});
        Story.SetExternalConfirmationFrameObserver([&](double Seconds,const FFd2IndexedCanvas& Frame)
        {
            if(!Frames.IsValidIndex(ObservedFrames)){AddError(Label+TEXT(" generated an extra original screen copy"));++ObservedFrames;return;}
            const auto Expected=Frames[ObservedFrames]->AsObject();
            const FString FrameLabel=Label+FString::Printf(TEXT(" copy%d "),ObservedFrames)+Expected->GetStringField(TEXT("kind"));
            CheckPixels(FrameLabel,Frame,Expected);CheckClock(FrameLabel,Game,Story,Expected);
            TestTrue(FrameLabel+TEXT(" exact copy time"),FMath::Abs(Seconds-Expected->GetNumberField(TEXT("time")))<1.e-8);
            ++ObservedFrames;
        });
        if(!Story.BeginExternalConfirmation(Canvas,Error)){AddError(Error);return false;}
        TestEqual(Label+TEXT(" four untimed entrance copies"),Story.ExternalConfirmationEntryCopies,4);
        TestEqual(Label+TEXT(" stops at first DD68 before palette polling"),PaletteObservations.Num(),0);
        double Time=Start;
        for(const auto& EventValue:Case->GetArrayField(TEXT("events")))
        {
            const auto Event=EventValue->AsObject();const double End=Event->GetNumberField(TEXT("tick"))*Bios;
            double Scan=0.;
            if(Event->TryGetNumberField(TEXT("scan"),Scan))
            {
                FKey Key;
                switch(static_cast<int32>(Scan))
                {
                case 0x1c:Key=EKeys::Enter;break;case 0x39:Key=EKeys::SpaceBar;break;
                case 0x52:Key=EKeys::Insert;break;case 1:Key=EKeys::Escape;break;
                case 0x53:Key=EKeys::Delete;break;case 0x4d:Key=EKeys::Right;break;case 0x4b:Key=EKeys::Left;break;
                default:AddError(TEXT("Unsupported fixture keyboard scan"));return false;
                }
                if(!Story.HandleExternalConfirmationKey(Key,End)){AddError(Label+TEXT(" source key was not consumed"));return false;}
            }
            else Story.AdvanceExternalConfirmation(End-Time,End);
            Time=End;if(Story.View.Faulted){AddError(Story.View.Error);return false;}
        }
        TestTrue(Label+TEXT(" original1709B returned"),Story.ExternalConfirmationFinished() && !Story.ExternalConfirmationActive());
        TestEqual(Label+TEXT(" original return"),static_cast<uint32>(Story.ExternalConfirmationResult()),static_cast<uint32>(Case->GetNumberField(TEXT("return"))));
        TestEqual(Label+TEXT(" original selected button"),Story.ExternalConfirmationSelection(),Case->GetIntegerField(TEXT("selected")));
        TestTrue(Label+TEXT(" caller continues at exact key time"),FMath::Abs(Story.ExternalConfirmationContinuationSeconds()-Time)<1.e-8);
        Story.DrawExternalText(Assets,Canvas);CheckPixels(Label+TEXT(" return framebuffer"),Canvas,Case->GetObjectField(TEXT("after_choice")));
        TestEqual(Label+TEXT(" blink RNG calls"),Story.WaitRandomDraws,Case->GetObjectField(TEXT("after_choice"))->GetIntegerField(TEXT("rng_calls")));
        const auto& ExpectedPalette=Case->GetArrayField(TEXT("palette_observations"));
        TestEqual(Label+TEXT(" only source no-key polls observe4BA64"),PaletteObservations.Num(),ExpectedPalette.Num());
        for(int32 I=0;I<FMath::Min(PaletteObservations.Num(),ExpectedPalette.Num());++I)
            TestTrue(Label+TEXT(" exact palette observation time"),FMath::Abs(PaletteObservations[I]-ExpectedPalette[I]->AsNumber())<1.e-8);
        if(!Story.CloseExternalConfirmation(Error)){AddError(Error);return false;}
        TestEqual(Label+TEXT(" four untimed exit copies"),Story.ExternalConfirmationExitCopies,4);
        TestEqual(Label+TEXT(" complete source copy count"),ObservedFrames,Frames.Num());
        Story.DrawExternalText(Assets,Canvas);CheckPixels(Label+TEXT(" final original16F2D dialog restore"),Canvas,Case->GetObjectField(TEXT("final")));
        auto AfterVm=Story.Vm;AfterVm.UnmapMemory(FFd2DosSourceRaster::FieldBackingBase);
        TestTrue(Label+TEXT(" only the real3A49 allocation changes in chapterVM"),BeforeVm.Serialize()==AfterVm.Serialize());
        const auto BeforeDraw=Canvas.Pixels();const auto BeforeSource=Story.Context.Serialize(),BeforeMachine=Story.Vm.Serialize();
        Story.DrawExternalText(Assets,Canvas);Story.DrawExternalText(Assets,Canvas);
        TestTrue(Label+TEXT(" rendering has no clock or memory side effects"),BeforeDraw==Canvas.Pixels() && BeforeSource==Story.Context.Serialize() && BeforeMachine==Story.Vm.Serialize());
        FrameCount+=ObservedFrames;++Compared;
    }
    // GI binds the non-owning observer once, before BeginIntro's internal
    // Reset and before later save restores. Real native1439F calls below must
    // still reach it; rebinding after each lifecycle transition would hide the bug.
    {
        fd2::Game Game;FFd2DosStory Story;FFd2IndexedCanvas Canvas;Pattern(Canvas);
        if(!Game.LoadDatabase(Data) || !Game.NewGame(0x1234,fd2::ChapterId(1)) || !Story.Initialize(Assets.Data(),Game,Error))
        {AddError(Error);return false;}
        Story.BindExternalTextAssets(Assets);int32 PaletteCalls=0;
        const FColor Marker(19,37,53,255);
        Story.SetExternalTextPaletteObserver([&](double,TArray<FColor>& Colors){++PaletteCalls;Colors[77]=Marker;});
        if(!Story.BeginIntro(1,Error)){AddError(Error);return false;}
        for(int32 Step=0;Step<30000 && Story.View.Active;++Step)
        {
            Story.Advance(.0625,(Step+1)*.0625);if(Story.View.AwaitingConfirmation)Story.Confirm();
            if(Story.View.Faulted){AddError(Story.View.Error);return false;}
        }
        if(!TestTrue(TEXT("Observer lifecycle fixture completes original B0"),Story.View.Completed && Story.Vm.State().halted))return false;
        FString SavedContext,SavedVm;
        if(!Story.SaveRuntimeState(SavedContext,SavedVm,Error)){AddError(Error);return false;}
        for(int32 Pass=0;Pass<3;++Pass)
        {
            if(Pass==2)Story.Reset();
            if(Pass>0 && !Story.RestoreRuntimeState(SavedContext,SavedVm,Error)){AddError(Error);return false;}
            if(!Story.SetExternalTextSourceSeconds(100.+Pass,Error) || !Story.BeginExternalPortrait(131,Canvas,Error))
            {AddError(Error);return false;}
            Story.DrawExternalText(Assets,Canvas);
            const int32 Before=PaletteCalls;
            if(!Story.BeginExternalTextWait(false,Canvas,Error)){AddError(Error);return false;}
            Story.DrawExternalText(Assets,Canvas);
            TestEqual(TEXT("Native1439F retains observer after intro Reset / restore / explicit Reset"),PaletteCalls,Before+1);
            TestEqual(TEXT("Observer still writes actual caller DAC after lifecycle"),Canvas.PaletteColors()[77],Marker);
            if(!Story.ConfirmExternalText()){AddError(TEXT("Lifecycle wait cannot return"));return false;}
        }
    }
    AddInfo(FString::Printf(TEXT("Original1709B/16F2D: %d original ISA cases / %d complete indexed screen copies; %.0f instructions. Host observers survive Reset and strict restore."),Compared,FrameCount,Fixture->GetNumberField(TEXT("instructions"))));
    return !HasAnyErrors();
}
#endif
