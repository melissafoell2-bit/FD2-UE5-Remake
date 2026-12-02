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

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFd2OriginalExternalTextTest,"Fd2.Dos.OriginalExternalText",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FFd2OriginalExternalTextTest::RunTest(const FString&)
{
    FFd2DosAssets Assets;fd2::Database Data;FString Error,FixtureText;
    TSharedPtr<FJsonObject> Fixture;
    if(!Assets.Load(FPaths::ProjectContentDir()/TEXT("Dos"),Error) ||
       !FFd2DosDatabase::Build(Assets.Data(),Data,Error) ||
       !FFileHelper::LoadFileToString(FixtureText,*(FPaths::ProjectDir()/TEXT("Tests/Core/Fixtures/external-text-source.json"))) ||
       !FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(FixtureText),Fixture) || !Fixture)
    {AddError(Error.IsEmpty()?TEXT("Original external text oracle fixture is unavailable"):Error);return false;}
    const auto* Palette=Assets.Palette(TEXT("master"));
    if(!Palette || Palette->Num()!=256){AddError(TEXT("Source master palette is absent"));return false;}
    constexpr double Bios=65536./1193182.;
    // This oracle declares a native UI leaf with logical field buffers;
    // it never executed Title/DFD5 or admitted their physical heap.
    const auto LeafData=MakeShared<FJsonObject>(*Assets.Data());
    LeafData->RemoveField(TEXT("source_startup"));
    auto Prepare=[&](fd2::Game& Game,FFd2DosStory& Story,FFd2IndexedCanvas& Canvas,double Start)
    {
        if(!Game.LoadDatabase(Data) || !Game.NewGame(0x1234,fd2::ChapterId(1)) ||
           !Story.Initialize(LeafData,Game,Error))return false;
        if(!TestFalse(TEXT("Native UI leaf has no partial shared startup heap"),Story.HasSourceHeap()))return false;
        Story.SetSourceAudioHost(true,true); // declared device/config inputs for original nonzero glyph-sound expectations
        const auto Loaded=Story.Context.ReloadField(fd2::MapId(0),true);
        if(!Loaded.ok){Error=UTF8_TO_TCHAR(Loaded.message.c_str());return false;}
        // A declared native-UI leaf fixture, not a campaign checkpoint: an idle
        // source VM, original field-pointer owner and the proven startup mouth
        // globals. Seed1234 and the patterned existing VGA are oracle inputs.
        Story.CampaignBound=true;Story.BindExternalTextAssets(Assets);
        for(const uint32 Address:{0x3a10u,0x3a14u,0x3a2cu,0x3c67u})Story.SetGlobal(Address,0);
        if(!Story.SetExternalTextSourceSeconds(Start,Error))return false;
        Canvas.SetPalette(*Palette);
        for(int32 Y=0;Y<200;++Y)for(int32 X=0;X<320;++X)
            Canvas.Pixel(X,Y,static_cast<uint8>((X*17+Y*29+(X^Y)*3)&255));
        return TestEqual(TEXT("Native UI fixture starts with the declared source RNG"),static_cast<uint32>(Game.State().rng),0x1234u);
    };
    auto CheckPixels=[&](const FString& Label,const FFd2IndexedCanvas& Canvas,const TSharedPtr<FJsonObject>& Expected)
    {
        return TestEqual(Label,FCrc::MemCrc32(Canvas.Pixels().GetData(),Canvas.Pixels().Num()),
            static_cast<uint32>(Expected->GetNumberField(TEXT("crc32"))));
    };
    auto CheckState=[&](const FString& Label,fd2::Game& Game,FFd2DosStory& Story,const TSharedPtr<FJsonObject>& Expected)
    {
        uint32 Phase=0,Half=0,LastBios=0;
        if(!Story.ReadGlobal(0x3a10,Phase) || !Story.ReadGlobal(0x3a14,Half) || !Story.ReadGlobal(0x3a2c,LastBios))
        {AddError(Label+TEXT(" lost source mouth/timer globals"));return false;}
        bool Ok=true;
        Ok=TestEqual(Label+TEXT(" source mouth phase"),Phase,static_cast<uint32>(Expected->GetNumberField(TEXT("mouth_phase"))))&&Ok;
        Ok=TestEqual(Label+TEXT(" source half-glyph counter"),Half,static_cast<uint32>(Expected->GetNumberField(TEXT("mouth_half"))))&&Ok;
        Ok=TestEqual(Label+TEXT(" source151F1 last BIOS word"),LastBios,static_cast<uint32>(Expected->GetNumberField(TEXT("bios_global"))))&&Ok;
        Ok=TestEqual(Label+TEXT(" shared source RNG"),static_cast<uint32>(Game.State().rng),static_cast<uint32>(Expected->GetNumberField(TEXT("rng"))))&&Ok;
        Ok=TestEqual(Label+TEXT(" source1439F random calls"),Story.WaitRandomDraws,Expected->GetIntegerField(TEXT("rng_calls")))&&Ok;
        Ok=TestEqual(Label+TEXT(" original glyph sound count"),Story.View.SoundRevision,static_cast<uint64>(Expected->GetNumberField(TEXT("sound_calls"))))&&Ok;
        return Ok;
    };
    int32 Compared=0;
    for(const auto& Value:Fixture->GetArrayField(TEXT("cases")))
    {
        const auto Case=Value->AsObject();const FString Kind=Case->GetStringField(TEXT("kind"));
        const auto Expected=Case->GetObjectField(TEXT("final"));
        const bool TextCase=Kind==TEXT("text");
        const bool HasImmediateWait=TextCase && !Expected->GetArrayField(TEXT("waits")).IsEmpty();
        const int32 Rates=TextCase && !HasImmediateWait?2:1;
        for(int32 Rate=0;Rate<Rates;++Rate)
        {
            const double Start=Kind==TEXT("wait")?Case->GetNumberField(TEXT("start_tick"))*Bios:
                TextCase?Case->GetNumberField(TEXT("start")):100.013;
            fd2::Game Game;FFd2DosStory Story;FFd2IndexedCanvas Canvas;
            if(!Prepare(Game,Story,Canvas,Start)){AddError(Error);return false;}
            const FString Label=FString::Printf(TEXT("External %s case%d rate%d"),*Kind,Compared,Rate);
            const auto VmBefore=Story.Vm.Serialize(),GameBefore=Game.Serialize();
            if(TextCase)
            {
                if(!Story.BeginExternalPortrait(Case->GetIntegerField(TEXT("portrait")),Canvas,Error))
                {AddError(Error);return false;}
                Story.DrawExternalText(Assets,Canvas);
                CheckPixels(Label+TEXT(" original16CB3 entrance pixels"),Canvas,Case->GetObjectField(TEXT("entrance")));
                TestEqual(Label+TEXT(" original16CB3 has six immediate copies"),Story.ExternalUiEntranceCopies,uint64(6));
                Story.SetGlobal(0x3ad9,Case->GetIntegerField(TEXT("name")));
                Story.SetGlobal(0x3ae1,Case->GetIntegerField(TEXT("number")));
                FFd2DosExternalTextRequest Request;Request.Entry=Case->GetIntegerField(TEXT("entry"));
                if(!Story.BeginExternalText(Request,Canvas,Error)){AddError(Error);return false;}
                double Time=Start;
                double KeyTime=0.;
                if(Case->TryGetNumberField(TEXT("key_time"),KeyTime))
                {
                    Story.AdvanceExternalText(KeyTime-Time,KeyTime);Time=KeyTime;
                    if(!Story.ConfirmExternalText()){AddError(Label+TEXT(" typewriter did not retain the source peek key"));return false;}
                }
                for(int32 Step=0;Step<2000 && Story.ExternalTextActive();++Step)
                {
                    if(Story.View.AwaitingConfirmation)
                    {
                        // The raw fixture supplies Enter at this exactFFFD
                        // boundary. Do not substitute a later host-frame key.
                        if(!Story.ConfirmExternalText()){AddError(Label+TEXT(" did not consume the source wait key"));return false;}
                        continue;
                    }
                    const double Delta=HasImmediateWait?Story.TextDelayRemaining:(Rate==0?1./240.:.25);
                    Time+=Delta;const double Unused=Story.AdvanceExternalText(Delta,Time);
                    if(Story.View.Faulted){AddError(Story.View.Error);return false;}
                    if(Story.ExternalTextFinished())
                        TestTrue(Label+TEXT(" preserves unused caller time afterRET"),FMath::Abs(Time-Unused-Story.ExternalTextContinuationSeconds())<1.e-8);
                }
                if(!TestTrue(Label+TEXT(" original136CC returns"),Story.ExternalTextFinished() && !Story.ExternalTextActive()))return false;
                TestTrue(Label+TEXT(" exact source136CC return time"),FMath::Abs(Story.ExternalTextContinuationSeconds()-Expected->GetNumberField(TEXT("time")))<1.e-8);
            }
            else if(Kind==TEXT("scroll"))
            {
                Story.SetGlobal(0x3c67,Case->GetIntegerField(TEXT("position")));
                if(!Story.ScrollExternalText(Canvas,Error)){AddError(Error);return false;}
            }
            else if(Kind==TEXT("wait"))
            {
                const int32 Position=Case->GetIntegerField(TEXT("position"));
                if(!Story.BeginExternalPortrait(Position==0x576?131:32,Canvas,Error)){AddError(Error);return false;}
                Story.DrawExternalText(Assets,Canvas);Story.SetGlobal(0x3c67,Position);
                if(!Story.SetExternalPortraitPose(0,Canvas,Error)){AddError(Error);return false;}
                Story.DrawExternalText(Assets,Canvas);
                CheckPixels(Label+TEXT(" original13CA1 entrance pixels"),Canvas,Case->GetObjectField(TEXT("entrance")));
                TArray<double> PaletteSamples;
                Story.SetExternalTextPaletteObserver([&](double Seconds,TArray<FColor>& Colors)
                {PaletteSamples.Add(Seconds);TestEqual(TEXT("Palette observer receives the current DAC"),Colors.Num(),256);});
                if(!Story.BeginExternalTextWait(Case->GetIntegerField(TEXT("arrow"))!=0,Canvas,Error)){AddError(Error);return false;}
                TestEqual(Label+TEXT(" initial1439F polling observes palette once"),PaletteSamples.Num(),1);
                double Time=Start;
                for(const auto& Sample:Case->GetArrayField(TEXT("sample_ticks")))
                {
                    const double End=Sample->AsNumber()*Bios;
                    Story.AdvanceExternalText(End-Time,End);Time=End;
                    if(Story.View.Faulted){AddError(Story.View.Error);return false;}
                }
                TestEqual(Label+TEXT(" one palette callback per original idle observation"),PaletteSamples.Num(),1+Case->GetArrayField(TEXT("sample_ticks")).Num());
                if(!Story.ConfirmExternalText()){AddError(Label+TEXT(" final Enter was not consumed"));return false;}
                TestTrue(Label+TEXT(" wait returns at its key observation"),FMath::Abs(Story.ExternalTextContinuationSeconds()-Expected->GetNumberField(TEXT("time")))<1.e-8);
            }
            else {AddError(TEXT("Unknown original external text fixture kind"));return false;}
            Story.DrawExternalText(Assets,Canvas);CheckPixels(Label+TEXT(" original final64000 pixels"),Canvas,Expected);
            CheckState(Label,Game,Story,Expected);
            TestTrue(Label+TEXT(" retains the entire idle chapterVM snapshot"),VmBefore==Story.Vm.Serialize());
            if(Expected->GetIntegerField(TEXT("rng_calls"))==0)
                TestTrue(Label+TEXT(" leaves complete Game state unchanged"),GameBefore==Game.Serialize());
            const auto BeforeDraw=Canvas.Pixels();const auto SourceBeforeDraw=Story.Context.Serialize();
            Story.DrawExternalText(Assets,Canvas);Story.DrawExternalText(Assets,Canvas);
            TestTrue(Label+TEXT(" repeated renders preserve pixels and source clocks"),BeforeDraw==Canvas.Pixels() && SourceBeforeDraw==Story.Context.Serialize());
            ++Compared;
        }
    }
    // Promotion's original28390 discards E761's return value. Explicit raw+2
    // canaries belong to this fixture and must survive cache reconstruction.
    {
        fd2::Game Game;FFd2DosStory Story;FFd2IndexedCanvas Canvas;
        if(!Prepare(Game,Story,Canvas,100.013)){AddError(Error);return false;}
        for(std::size_t Index=0;Index<Game.State().party.size();++Index)
            if(Story.Context.WriteMemory(fd2::SourceRuntimeContext::PartyBuffer+Index*80+2,1,0x80+Index)!=fd2::VmMemoryResult::Handled)
            {AddError(TEXT("Cannot bind declared original party byte2 canary"));return false;}
        const auto Before=Game.Serialize(),VmBefore=Story.Vm.Serialize();
        if(!Story.RebuildPartyIconCache(Error)){AddError(Error);return false;}
        TestTrue(TEXT("Promotion cache leaves all persistent gameplay bytes unchanged"),Before==Game.Serialize());
        TestTrue(TEXT("Promotion cache does not run or remap the chapterVM"),VmBefore==Story.Vm.Serialize());
        TArray<int32> Forms;
        for(std::size_t Index=0;Index<Game.State().party.size();++Index)
        {
            uint32 Byte=0;
            TestTrue(TEXT("Party byte2 remains bound"),Story.Context.ReadMemory(fd2::SourceRuntimeContext::PartyBuffer+Index*80+2,1,Byte)==fd2::VmMemoryResult::Handled);
            TestEqual(TEXT("Original28390 preserves each party cache byte"),Byte,static_cast<uint32>(0x80+Index));
            Forms.AddUnique(Game.State().party[Index].form.value);
        }
        uint32 Count=0;TestTrue(TEXT("Rebuilt original cache count is bound"),Story.ReadGlobal(0x3bdf,Count));
        TestEqual(TEXT("E761 caches each source appearance once"),Count,static_cast<uint32>(Forms.Num()));
        for(int32 Index=0;Index<Forms.Num();++Index)
        {uint32 Form=0;TestTrue(TEXT("Rebuilt original appearance is bound"),Story.ReadGlobal(0x3b17+Index*4,Form));TestEqual(TEXT("E761 retains original party order"),Form,static_cast<uint32>(Forms[Index]));}
    }
    // Cursor restoration can target a saved cell which is not a current actor.
    // It shares the independent source-frame observer, without a VM call.
    {
        fd2::Game Game;FFd2DosStory Story;FFd2IndexedCanvas Canvas;
        if(!Prepare(Game,Story,Canvas,100.013)){AddError(Error);return false;}
        bool Hydrated=false;
        if(!Story.BindSourceIconClock(Story.Context,Hydrated,Error)){AddError(Error);return false;}
        Story.SetGlobal(0x1a83,6);
        int32 Terrain=0,Composite=0;
        Story.SetSourceMovementObservers([](double){},[](double){},[&](double,bool TerrainOnly,bool FullRedraw)
        {TestTrue(TEXT("Independent cursor focus supplies originalF3F4 frames"),FullRedraw);if(TerrainOnly)++Terrain;else ++Composite;});
        const auto Before=Game.Serialize(),VmBefore=Story.Vm.Serialize();
        if(!Story.BeginSourceCursorFocus({2,1},Error)){AddError(Error);return false;}
        TestEqual(TEXT("Independent original10432 restores the supplied cursor"),Story.View.CursorCell,FIntPoint(2,1));
        TestEqual(TEXT("Mode6 cursor focus draws entry plus three steps"),Terrain,4);
        TestEqual(TEXT("Each independent focus terrain has its matching composite"),Composite,Terrain);
        TestFalse(TEXT("Mode6 focus has no asynchronous wait"),Story.SourceFocusActive());
        TestTrue(TEXT("Cursor focus leaves Game and chapterVM unchanged"),Before==Game.Serialize() && VmBefore==Story.Vm.Serialize());
    }
    AddInfo(FString::Printf(TEXT("Original external UI: %d original pixel/state comparisons, cache and independent cursor focus; oracle executes%.0f instructions."),Compared,Fixture->GetNumberField(TEXT("instructions"))));
    return true;
}
#endif
