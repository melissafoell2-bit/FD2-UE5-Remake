#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "Misc/Paths.h"
#include "Misc/FileHelper.h"
#include "Misc/SecureHash.h"
#include "Serialization/JsonSerializer.h"
#include "Fd2DosTown.h"
#include "Fd2DosDatabase.h"
#include "Fd2DosStory.h"

namespace
{
FString RevivalHash(const TArray<uint8>& Bytes)
{FSHAHash Hash;FSHA1::HashBuffer(Bytes.GetData(),Bytes.Num(),Hash.Hash);return Hash.ToString().ToLower();}
TArray<FColor> RevivalColors(const FString& Hex)
{
    TArray<FColor> Out;
    for(int32 I=0;I+5<Hex.Len();I+=6)
    {
        const auto Byte=[&](int32 At){return static_cast<uint8>(FCString::Strtoui64(*Hex.Mid(At,2),nullptr,16)<<2);};
        Out.Add(FColor(Byte(I),Byte(I+2),Byte(I+4),255));
    }
    return Out;
}
FString RevivalDacHash(const TArray<FColor>& Colors)
{
    TArray<uint8> Raw;Raw.Reserve(768);
    for(const auto& C:Colors){Raw.Add(C.R>>2);Raw.Add(C.G>>2);Raw.Add(C.B>>2);}
    return RevivalHash(Raw);
}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFd2OriginalTownRevivalTest,"Fd2.Dos.OriginalTownRevival",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FFd2OriginalTownRevivalTest::RunTest(const FString&)
{
    FFd2DosAssets Assets;FString Error,Text;TSharedPtr<FJsonObject> Fixture;fd2::Database Database;
    if(!Assets.Load(FPaths::ProjectContentDir()/TEXT("Dos"),Error)||!FFd2DosDatabase::Build(Assets.Data(),Database,Error)||
       !FFileHelper::LoadFileToString(Text,*(FPaths::ProjectDir()/TEXT("Tests/Core/Fixtures/town-revival-source.json")))||
       !FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text),Fixture))
    {AddError(Error.IsEmpty()?TEXT("Missing original town revival fixture"):Error);return false;}
    const auto Interior=Assets.Data()->GetObjectField(TEXT("ui"))->GetObjectField(TEXT("interiors"))->GetObjectField(TEXT("church"));
    const auto Visual=Interior->GetObjectField(TEXT("revival"))->GetObjectField(TEXT("visual"));
    const auto Expect=[this](fd2::CommandResult R,const TCHAR* Label)
    {if(!R.ok){AddError(FString(Label)+TEXT(": ")+UTF8_TO_TCHAR(R.message.c_str()));return false;}return true;};

    // Original26289 fixtures retain real art and execute the actual source
    // keeper/F53A/151F1 consumers. Only their starting game state is isolated.
    for(const auto& CaseValue:Fixture->GetArrayField(TEXT("cases")))
    {
        const auto Case=CaseValue->AsObject();fd2::Game Game;auto Data=Database;
        Data.initialGold=Case->GetIntegerField(TEXT("gold"));
        if(!Expect(Game.LoadDatabase(Data),TEXT("revival raster database"))||!Expect(Game.NewGame(0),TEXT("revival raster game")))return false;
        const auto Base=RevivalColors(Case->GetStringField(TEXT("base_dac6_hex")));
        const auto Initial=RevivalColors(Case->GetStringField(TEXT("initial_dac6_hex")));
        FFd2DosTown Town;Town.Assets=&Assets;Town.Game=&Game;Town.Ui=Assets.Data()->GetObjectField(TEXT("ui"));
        Town.Interior=Interior;Town.RevivalVisual=Visual;Town.bActive=true;Town.TownOption=4;
        int32 PaletteWrites=0;
        Town.Callbacks.WriteSourcePalette=[&](const TArray<FColor>&){++PaletteWrites;};
        //26289 is an isolated raster leaf; its caller-owned music is a spy.
        Town.Callbacks.RequestMusic=[](int32,int32,double,FString&){return true;};
        FFd2IndexedCanvas Screen;Screen.SetPalette(Initial);Town.DrawInterior(Screen,false);
        if(!TestEqual(TEXT("original church baseline raster"),RevivalHash(Screen.Pixels()),Case->GetStringField(TEXT("baseline_pixels_sha1"))))return false;
        const auto GameBefore=Game.Serialize();
        Town.StartRevival(Screen,Base,Case->GetNumberField(TEXT("start_seconds")));
        for(const auto& Value:Case->GetArrayField(TEXT("waits")))
        {
            const auto Wait=Value->AsObject();const double At=Wait->GetNumberField(TEXT("at_seconds"));
            //Sample inside the interval; the absolute-clock oracle can round3.2ps early.
            Town.Advance(FMath::Max(0.,At+1e-9-Town.RevivalElapsed));
            Town.Render(Screen);
            if(!TestEqual(TEXT("source revival indexed pixels"),RevivalHash(Screen.Pixels()),Wait->GetStringField(TEXT("pixels_sha1")))||
               !TestEqual(TEXT("source revival full DAC"),RevivalDacHash(Screen.PaletteColors()),Wait->GetStringField(TEXT("dac6_sha1"))))return false;
            TestTrue(TEXT("original mixed BIOS/ms deadline"),FMath::Abs(Town.RevivalRemaining-Wait->GetNumberField(TEXT("duration_seconds")))<1e-8);
            const uint64 Revision=Town.PresentationRevision();const auto Pixels=Screen.Pixels();const auto Colors=Screen.PaletteColors();
            Town.Render(Screen);Town.Render(Screen);
            TestTrue(TEXT("render repeats preserve every index and DAC color"),Pixels==Screen.Pixels()&&Colors==Screen.PaletteColors());
            TestEqual(TEXT("render repeats never advance presentation"),Town.PresentationRevision(),Revision);
        }
        Town.Advance(Case->GetNumberField(TEXT("duration_seconds"))-Town.RevivalElapsed+1e-9);
        TestFalse(TEXT("original revival reaches RET"),Town.PresentationActive());
        TestEqual(TEXT("nine original scene frames"),Town.RevivalFrameCount,9);
        TestEqual(TEXT("all64 original F53A writes"),PaletteWrites,64);
        TestEqual(TEXT("pose0 original return raster"),RevivalHash(Town.RevivalCanvas.Pixels()),Case->GetObjectField(TEXT("final"))->GetStringField(TEXT("pixels_sha1")));
        TestEqual(TEXT("last F53A0 restores the original base, not the initial cycle"),RevivalDacHash(Town.RevivalCanvas.PaletteColors()),RevivalDacHash(Base));
        TestTrue(TEXT("presentation-only fixture cannot mutate rules"),Game.Serialize()==GameBefore);
    }

    // Declared component input: B0 over the independent resource owner.
    // These synthetic transaction cases omit the Title/OS allocation history;
    // full startup and natural Town acceptance use the production profile.
    const auto ComponentData=MakeShared<FJsonObject>(*Assets.Data());
    ComponentData->RemoveField(TEXT("source_startup"));
    fd2::Game SeedGame;FFd2DosStory SeedStory;
    if(!Expect(SeedGame.LoadDatabase(Database),TEXT("town source seed database"))||
       !Expect(SeedGame.NewGame(0x4321),TEXT("town source seed game"))||
       !SeedStory.Initialize(ComponentData,SeedGame,Error)||SeedStory.HasSourceHeap()||!SeedStory.BeginIntro(1,Error))
    {AddError(Error);return false;}
    for(int32 Step=0;Step<30000&&SeedStory.Presentation().Active;++Step)
    {
        SeedStory.Advance(.0625,(Step+1)*.0625);
        if(SeedStory.Presentation().AwaitingConfirmation)SeedStory.Confirm();
        if(SeedStory.Presentation().Faulted){AddError(SeedStory.Presentation().Error);return false;}
    }
    FString SeedSource,SeedMachine;
    if(SeedStory.Presentation().Active||!SeedStory.SaveRuntimeState(SeedSource,SeedMachine,Error))
    {AddError(Error.IsEmpty()?TEXT("Town fixture needs the source campaign at idle"):Error);return false;}
    const auto SeedState=SeedGame.Serialize();

    // Public menu inputs over explicitly synthetic casualties/cash/A return.
    // These edits create the interchapter test boundary; they do not claim a
    // chapter victory or actual A0 execution. B0 is prepared just once above.
    for(int32 Scenario=0;Scenario<3;++Scenario)
    {
        fd2::Game Game;FFd2DosStory Story;
        if(!Expect(Game.LoadDatabase(Database),TEXT("town transaction database"))||
           !Expect(Game.Deserialize(SeedState),TEXT("town transaction game"))||
           !Story.Initialize(ComponentData,Game,Error)||Story.HasSourceHeap()||!Story.RestoreRuntimeState(SeedSource,SeedMachine,Error))
        {AddError(Error);return false;}
        auto* Context=Story.SourceRuntime();if(!Context){AddError(TEXT("Town source context is absent"));return false;}
        if(!Expect(Context->BindGlobal(0x3bf3,4,Scenario==1?0:50000),TEXT("seed isolated transaction cash")))return false;
        for(const int32 Slot:{1,2})
        {
            const uint32 At=fd2::SourceRuntimeContext::PartyBuffer+Slot*80;
            if(!TestTrue(TEXT("seed isolated persistent casualty"),Context->WriteMemory(At+5,1,0x81)==fd2::VmMemoryResult::Handled)||
               !TestTrue(TEXT("seed casualty zero HP"),Context->WriteMemory(At+0x40,2,0)==fd2::VmMemoryResult::Handled)||
               !TestTrue(TEXT("seed partial MP for revival"),Context->WriteMemory(At+0x44,2,Slot==1?3:0)==fd2::VmMemoryResult::Handled))return false;
        }
        fd2::SourceDispatch Dispatch;fd2::SourceDispatchCompletion Completion;fd2::VmState Returned;
        if(!Expect(Context->BeginDispatch({fd2::SourceDispatchKind::Outro,fd2::ChapterId(1)},Dispatch),TEXT("synthetic outro boundary"))||
           !Expect(Context->BindGlobal(0x3c03,4,1),TEXT("synthetic A chapter advancement"))||
           !Expect(Context->CompleteDispatch(Returned,Completion),TEXT("synthetic A return")))return false;
        TArray<int32> MusicSpans,MusicLoops;TArray<double> MusicSeconds;TArray<FName> Cues;
        FFd2TownCallbacks Callbacks;Callbacks.PresentationCue=[&](FName Cue){Cues.Add(Cue);};
        Callbacks.RequestMusic=[&](int32 Track,int32 Loop,double Seconds,FString&)
        {MusicSpans.Add(Track);MusicLoops.Add(Loop);MusicSeconds.Add(Seconds);return true;};
        Callbacks.DrawTokens=[](FFd2IndexedCanvas&,const TArray<int32>&,int32,int32,int32,uint8,int32,bool){};
        const auto* Master=Assets.Palette(TEXT("master"));if(!Master)return false;
        bool RevivalStarted=false;
        int32 Writes=0;Callbacks.ReadCurrentPalette=[&](TArray<FColor>& Out){Out=*Master;};
        Callbacks.ReadSourcePaletteBase=[&](TArray<FColor>& Out,FString& Why)
        {if(Scenario==2&&RevivalStarted){Why=TEXT("Synthetic missing source palette");return false;}Out=*Master;return true;};
        Callbacks.WriteSourcePalette=[&](const TArray<FColor>&){++Writes;};Callbacks.SourceSeconds=[](){return .37*(65536.0/1193182.0);};
        FFd2DosTown Town;FFd2IndexedCanvas Screen;
        if(!Town.Initialize(Assets,Game,Story,MoveTemp(Callbacks),Error)||!Town.Begin(Screen,Error)){AddError(Error);return false;}
        RevivalStarted=true;Writes=0; //entry restoration is separate from the revival transaction
        Town.OpenInterior(4);FFd2TownRequest Request;while(Town.DrainRequest(Request)){}
        MusicSpans.Empty();MusicLoops.Empty();MusicSeconds.Empty();
        Town.HandleKey(EKeys::Right);Town.HandleKey(EKeys::Right);Town.HandleKey(EKeys::Enter);
        TestEqual(TEXT("source revive greeting before candidate list"),Town.MessageId,589);
        TestTrue(TEXT("31FDC only offers dead persistent records"),Town.Choices==TArray<int32>({1,2}));
        Town.HandleKey(EKeys::Enter);Town.HandleKey(EKeys::Enter);
        const auto Before=Game.Serialize();const int32 Gold=Game.State().gold;const auto Rng=Game.State().rng;
        int Cost=0;Context->PartyRevivalCost(fd2::PartyIndex(1),Cost);
        Town.HandleKey(EKeys::Enter);
        if(Scenario!=0)
        {
            TestFalse(TEXT("rejected revival never starts animation"),Town.PresentationActive());
            TestTrue(TEXT("rejected revival is atomic"),Before==Game.Serialize());
            TestEqual(TEXT("rejected revival never writes DAC"),Writes,0);
            TestTrue(TEXT("rejected revival never requests music"),MusicSpans.IsEmpty());
            if(Scenario==1)
            {
                TestTrue(TEXT("unaffordable revival is not a fatal host fault"),Town.ErrorText.IsEmpty());
                TestEqual(TEXT("unaffordable revival uses source SID504"),Town.MessageId,504);
                TestTrue(TEXT("dismissal retains original revival candidate list"),Town.ReturnPage==FFd2DosTown::EPage::Revive);
                TestTrue(TEXT("one rejection cue without payment cue"),Cues==TArray<FName>({TEXT("error")}));
                Town.HandleKey(EKeys::Enter);
                TestTrue(TEXT("ordinary rejection remains interactive"),Town.Page==FFd2DosTown::EPage::Revive);
            }
            else TestFalse(TEXT("missing source palette remains a real host fault"),Town.ErrorText.IsEmpty());
            continue;
        }
        TestTrue(TEXT("confirmation starts original presentation"),Town.PresentationActive());
        TestEqual(TEXT("one source cash debit precedes26289"),Game.State().gold,Gold-Cost);
        TestTrue(TEXT("cash roll retains death until242D9 returns"),Game.State().party[1].dead);
        TestTrue(TEXT("cash roll retains acted until242D9 returns"),Game.State().party[1].acted);
        TestEqual<fd2::Number>(TEXT("cash roll retains zero HP"),Game.State().party[1].hp,0);
        TestEqual<fd2::Number>(TEXT("source revival keeps partial MP"),Game.State().party[1].mp,3);
        TestTrue(TEXT("cash roll has no premature music17"),MusicSpans.IsEmpty());
        const auto Paid=Game.Serialize();const auto Page=Town.Page;
        Town.HandleKey(EKeys::Escape);Town.HandleKey(EKeys::Right);Town.HandlePointer(FIntPoint(275,170),true);
        TestTrue(TEXT("animation consumes input without changing pages or rules"),Town.Page==Page&&Game.Serialize()==Paid);
        Town.Advance(.001);
        TestTrue(TEXT("first cash subframe has not committed HP"),Game.Serialize()==Paid);
        Town.Advance(10.); // no intervening Render: all snapshots are logically prepared
        TestFalse(TEXT("large-frame catchup completes revival"),Town.PresentationActive());
        TestEqual(TEXT("catchup contains64 source palette writes"),Writes,64);
        TestEqual(TEXT("revival consumes no RNG"),Game.State().rng,Rng);
        TestFalse(TEXT("cash RET clears death"),Game.State().party[1].dead);
        TestFalse(TEXT("cash RET clears acted"),Game.State().party[1].acted);
        TestEqual(TEXT("cash RET restores HP"),Game.State().party[1].hp,Game.State().party[1].maxHp);
        TestEqual<fd2::Number>(TEXT("cash RET still keeps MP"),Game.State().party[1].mp,3);
        TestEqual(TEXT("cash debit is not repeated at HP commit"),Game.State().gold,Gold-Cost);
        const auto Committed=Game.Serialize();Town.Advance(1.);
        TestTrue(TEXT("completed animation cannot debit or revive twice"),Game.Serialize()==Committed);
        TestTrue(TEXT("source music17 then11 follows RET synchronously"),MusicSpans==TArray<int32>({17,11}));
        TestTrue(TEXT("source one-shot arguments are retained"),MusicLoops==TArray<int32>({1,1}));
        if(MusicSeconds.Num()!=2)return false;
        TestTrue(TEXT("27DB8 occurs at cash RET inside coarse update"),FMath::Abs(MusicSeconds[0]-(Town.CashStarted+Town.CashElapsed))<1e-9);
        TestTrue(TEXT("27DC9 occurs at revival RET inside coarse update"),FMath::Abs(MusicSeconds[1]-(Town.RevivalStarted+Town.RevivalElapsed))<1e-9);
        TestEqual(TEXT("source loops into remaining revival candidates"),Town.MessageId,589);
        TestTrue(TEXT("revived record is removed from fresh candidate list"),Town.Choices==TArray<int32>({2}));
        Town.HandleKey(EKeys::Enter);Town.HandleKey(EKeys::Enter);Town.HandleKey(EKeys::Enter);Town.Advance(10.);
        TestEqual(TEXT("no casualties remaining uses original SID588"),Town.MessageId,588);
        TestTrue(TEXT("empty source candidate collection"),Town.Choices.IsEmpty());
        Town.HandleKey(EKeys::Enter);
        TestTrue(TEXT("dismissal returns to church menu"),Town.Page==FFd2DosTown::EPage::Interior);
        TestEqual(TEXT("church return text follows source caller"),Town.MessageId,586);
    }
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFd2OriginalTownCashTest,"Fd2.Dos.OriginalTownCash",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FFd2OriginalTownCashTest::RunTest(const FString&)
{
    FFd2DosAssets Assets;FString Error,Text;TSharedPtr<FJsonObject> Fixture;fd2::Database Database;
    if(!Assets.Load(FPaths::ProjectContentDir()/TEXT("Dos"),Error)||!FFd2DosDatabase::Build(Assets.Data(),Database,Error)||
       !FFileHelper::LoadFileToString(Text,*(FPaths::ProjectDir()/TEXT("Tests/Core/Fixtures/town-cash-source.json")))||
       !FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text),Fixture))
    {AddError(Error.IsEmpty()?TEXT("Missing original town cash fixture"):Error);return false;}
    const auto* Palette=Assets.Palette(TEXT("master"));if(!Palette){AddError(TEXT("Missing source palette"));return false;}
    const auto Interior=Assets.Data()->GetObjectField(TEXT("ui"))->GetObjectField(TEXT("interiors"))->GetObjectField(TEXT("church"));
    const auto Visual=Interior->GetObjectField(TEXT("money_panel"))->GetObjectField(TEXT("cash_debit"));
    for(const auto& CaseValue:Fixture->GetArrayField(TEXT("cases")))
    {
        const auto Case=CaseValue->AsObject();fd2::Game Game;auto Data=Database;
        Data.initialGold=Case->GetIntegerField(TEXT("initial_gold"));
        if(!Game.LoadDatabase(Data)||!Game.NewGame(0)){AddError(TEXT("Invalid isolated cash fixture state"));return false;}
        FFd2DosTown Town;Town.Assets=&Assets;Town.Game=&Game;Town.Ui=Assets.Data()->GetObjectField(TEXT("ui"));
        Town.Interior=Interior;Town.CashVisual=Visual;Town.bActive=true;Town.TownOption=4;
        FFd2IndexedCanvas Screen;Screen.SetPalette(*Palette);Town.DrawInterior(Screen,false);
        if(!TestEqual(TEXT("cash baseline uses original art"),RevivalHash(Screen.Pixels()),Case->GetStringField(TEXT("baseline_pixels_sha1"))))return false;
        const auto GameBefore=Game.Serialize();
        Town.StartCash(Screen,Data.initialGold,Case->GetIntegerField(TEXT("final_gold")),0.);
        for(const auto& WaitValue:Case->GetArrayField(TEXT("waits")))
        {
            const auto Wait=WaitValue->AsObject();
            Town.Advance(FMath::Max(0.,Wait->GetNumberField(TEXT("at_seconds"))-Town.CashElapsed));Town.Render(Screen);
            if(!TestEqual(TEXT("original242D9 exact cash strip window"),RevivalHash(Screen.Pixels()),Wait->GetStringField(TEXT("pixels_sha1"))))return false;
            TestTrue(TEXT("cash frame waits exactly10ms"),FMath::Abs(Town.CashRemaining-.01)<1e-8);
            TestEqual(TEXT("original cash subframe"),Town.CashSubframe,Wait->GetIntegerField(TEXT("subframe")));
            for(int32 I=0;I<8;++I)
            {
                TestEqual(TEXT("original current digit"),Town.CashDigits[I],static_cast<int32>(Wait->GetArrayField(TEXT("current_digits"))[I]->AsNumber()));
                TestEqual(TEXT("original rolling offset"),Town.CashOffsets[I],static_cast<int32>(Wait->GetArrayField(TEXT("rolling_offsets_after_draw"))[I]->AsNumber()));
            }
            const auto Revision=Town.PresentationRevision();const auto Pixels=Screen.Pixels();
            Town.Render(Screen);Town.HandleKey(EKeys::Escape);Town.HandlePointer(FIntPoint(275,170),true);
            TestTrue(TEXT("cash redraw/input does not change pixels or DAC"),Screen.Pixels()==Pixels&&Screen.PaletteColors()==*Palette);
            TestEqual(TEXT("cash redraw/input does not step animation"),Town.PresentationRevision(),Revision);
        }
        Town.Advance(Case->GetNumberField(TEXT("duration_seconds"))-Town.CashElapsed+1e-9);
        TestFalse(TEXT("cash returns at original final deadline"),Town.PresentationActive());
        TestEqual(TEXT("cash final exact source raster"),RevivalHash(Town.CashCanvas.Pixels()),Case->GetStringField(TEXT("final_pixels_sha1")));
        TestEqual(TEXT("cash source frame count"),Town.CashFrameCount,Case->GetArrayField(TEXT("waits")).Num());
        TestTrue(TEXT("isolated visual cannot own transaction writes"),Game.Serialize()==GameBefore);
    }
    return true;
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFd2OriginalTownPromotionTest,"Fd2.Dos.OriginalTownPromotion",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FFd2OriginalTownPromotionTest::RunTest(const FString&)
{
    FFd2DosAssets Assets;FString Error,Text;TSharedPtr<FJsonObject> Fixture,Metadata;fd2::Database Database;
    const FString Directory=FPaths::ProjectDir()/TEXT("Tests/Core/Fixtures/town-promotion");
    if(!Assets.Load(FPaths::ProjectContentDir()/TEXT("Dos"),Error)||!FFd2DosDatabase::Build(Assets.Data(),Database,Error)||
       !FFileHelper::LoadFileToString(Text,*(Directory/TEXT("town-promotion-source.json")))||
       !FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text),Fixture)||
       !FFileHelper::LoadFileToString(Text,*(Directory/TEXT("promotion-metadata.json")))||
       !FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text),Metadata))
    {AddError(Error.IsEmpty()?TEXT("Missing original promotion work fixture/metadata"):Error);return false;}
    const auto Interior=Assets.Data()->GetObjectField(TEXT("ui"))->GetObjectField(TEXT("interiors"))->GetObjectField(TEXT("church"));
    if(!Interior->GetObjectField(TEXT("promotion"))->HasField(TEXT("visual")))
    {AddError(TEXT("Production resource bundle lacks original promotion visual metadata"));return false;}
    for(const auto& Value:Fixture->GetArrayField(TEXT("cases")))
    {
        const auto Case=Value->AsObject();fd2::Game Game;auto Data=Database;Data.initialGold=Case->GetIntegerField(TEXT("gold"));
        if(!Game.LoadDatabase(Data)||!Game.NewGame(0)){AddError(TEXT("Invalid isolated promotion fixture game"));return false;}
        const auto Base=RevivalColors(Case->GetStringField(TEXT("base_dac6_hex")));
        const auto Initial=RevivalColors(Case->GetStringField(TEXT("initial_dac6_hex")));
        FFd2DosTown Town;Town.Assets=&Assets;Town.Game=&Game;Town.Ui=Assets.Data()->GetObjectField(TEXT("ui"));
        Town.Interior=Interior;Town.bActive=true;Town.TownOption=4;
        TArray<FString> ActualWrites;
        Town.Callbacks.ReadSourcePaletteBase=[&](TArray<FColor>& Out,FString&){Out=Base;return true;};
        Town.Callbacks.ReadCurrentPalette=[&](TArray<FColor>& Out){Out=Initial;};
        Town.Callbacks.WriteSourcePalette=[&](const TArray<FColor>& Colors){ActualWrites.Add(RevivalDacHash(Colors));};
        Town.Callbacks.SourceSeconds=[&](){return Case->GetNumberField(TEXT("start_seconds"));};
        TArray<FColor> CheckedBase,CheckedCurrent;
        if(!Town.PreparePromotionVisual(Case->GetIntegerField(TEXT("old_form")),Case->GetIntegerField(TEXT("new_form")),CheckedBase,CheckedCurrent))
        {AddError(Town.LastError());return false;}
        FFd2IndexedCanvas Screen;Screen.SetPalette(Initial);Town.DrawInterior(Screen,false);
        if(!TestEqual(TEXT("promotion baseline uses the actual original church pixels"),RevivalHash(Screen.Pixels()),Case->GetStringField(TEXT("baseline_pixels_sha1"))))return false;
        const auto GameBefore=Game.Serialize();
        Town.StartPromotionVisual(Screen,Base,Case->GetNumberField(TEXT("start_seconds")));
        for(const auto& WaitValue:Case->GetArrayField(TEXT("waits")))
        {
            const auto Wait=WaitValue->AsObject();
            //Sample1ns inside each original wait, including BIOS low16 wrap.
            Town.Advance(FMath::Max(0.,Wait->GetNumberField(TEXT("at_seconds"))+1e-9-Town.PromotionElapsed));Town.Render(Screen);
            if(!TestEqual(TEXT("source2D274 indexed promotion surface"),RevivalHash(Screen.Pixels()),Wait->GetStringField(TEXT("pixels_sha1")))||
               !TestEqual(TEXT("source2D274 complete RGB6 DAC"),RevivalDacHash(Screen.PaletteColors()),Wait->GetStringField(TEXT("dac6_sha1"))))return false;
            TestTrue(TEXT("source promotion mixed BIOS/ms wait boundary"),FMath::Abs(Town.PromotionRemaining-Wait->GetNumberField(TEXT("duration_seconds")))<1e-8);
            const auto Revision=Town.PresentationRevision();const auto Pixels=Screen.Pixels();const auto Colors=Screen.PaletteColors();
            Town.Render(Screen);Town.Render(Screen);Town.HandleKey(EKeys::Escape);Town.HandlePointer(FIntPoint(275,170),true);
            TestTrue(TEXT("promotion repeated Render and input preserve the prepared pixels and DAC"),Pixels==Screen.Pixels()&&Colors==Screen.PaletteColors());
            TestEqual(TEXT("promotion Render and input cannot advance source time"),Town.PresentationRevision(),Revision);
        }
        Town.Advance(Case->GetNumberField(TEXT("duration_seconds"))-Town.PromotionElapsed+1e-9);
        TestFalse(TEXT("original promotion visual reaches RET"),Town.PresentationActive());
        TestEqual(TEXT("original fifty screen compositions"),Town.PromotionDrawCount,50);
        TestEqual(TEXT("original223 DAC write calls"),ActualWrites.Num(),223);
        TestEqual(TEXT("original saved church indices restored"),RevivalHash(Town.PromotionCanvas.Pixels()),Case->GetStringField(TEXT("baseline_pixels_sha1")));
        TestEqual(TEXT("return restores source base DAC rather than initial cycle"),RevivalDacHash(Town.PromotionCanvas.PaletteColors()),RevivalDacHash(Base));
        TestTrue(TEXT("visual leaf does not consume items or mutate forms, stats, cash or RNG"),Game.Serialize()==GameBefore);

        TMap<int32,FString> ExpectedWrites;
        for(const TCHAR* Key:{TEXT("waits"),TEXT("untimed_events")})for(const auto& EventValue:Case->GetArrayField(Key))
        {
            const auto Event=EventValue->AsObject();const int32 Count=Event->GetIntegerField(TEXT("palette_writes"));
            if(Count>0)ExpectedWrites.Add(Count,Event->GetStringField(TEXT("dac6_sha1")));
        }
        if(!TestEqual(TEXT("oracle observed every original DAC call"),ExpectedWrites.Num(),223))return false;
        for(int32 I=0;I<ActualWrites.Num();++I)
            if(!TestEqual(TEXT("ordered source DAC writes including the ten untimed copies"),ActualWrites[I],ExpectedWrites.FindChecked(I+1)))return false;
        //The nine intro copies and new-form x+200 copy have no waits. Check
        //their actual raw-consumer rasters separately; none are invented holds.
        int32 UntimedCopies=0;
        for(const auto& EventValue:Case->GetArrayField(TEXT("untimed_events")))
        {
            const auto Event=EventValue->AsObject();const auto Stage=Event->GetStringField(TEXT("stage"));
            if(Event->GetStringField(TEXT("event"))!=TEXT("screen_copy")||(Stage!=TEXT("old_slide")&&Stage!=TEXT("new_initial")))continue;
            Town.DrawPromotionScene(Stage==TEXT("new_initial"),Event->GetIntegerField(TEXT("background_chunk")),
                                    Event->GetIntegerField(TEXT("frame")),Event->GetIntegerField(TEXT("destination_offset")));
            if(!TestEqual(TEXT("original untimed intro/new initial frame crop"),RevivalHash(Town.PromotionCanvas.Pixels()),Event->GetStringField(TEXT("pixels_sha1"))))return false;
            ++UntimedCopies;
        }
        TestEqual(TEXT("ten original untimed copies are retained without adding waits"),UntimedCopies,10);
    }
    return true;
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFd2OriginalTownPromotionFlowTest,"Fd2.Dos.OriginalTownPromotionFlow",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FFd2OriginalTownPromotionFlowTest::RunTest(const FString&)
{
    FFd2DosAssets Assets;fd2::Database Database;FString Error,Text;TSharedPtr<FJsonObject> Metadata;
    if(!Assets.Load(FPaths::ProjectContentDir()/TEXT("Dos"),Error)||!FFd2DosDatabase::Build(Assets.Data(),Database,Error)||
       !FFileHelper::LoadFileToString(Text,*(FPaths::ProjectDir()/TEXT("Tests/Core/Fixtures/town-promotion/promotion-metadata.json")))||
       !FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text),Metadata))
    {AddError(Error.IsEmpty()?TEXT("Missing promotion21 source metadata"):Error);return false;}
    if(!Assets.Data()->GetObjectField(TEXT("ui"))->GetObjectField(TEXT("interiors"))->GetObjectField(TEXT("church"))->GetObjectField(TEXT("promotion"))->HasField(TEXT("commit_boundaries")))
    {AddError(TEXT("Production bundle lacks promotion commit boundaries"));return false;}
    TSharedPtr<FJsonObject> RestoreFixture;
    if(!FFileHelper::LoadFileToString(Text,*(FPaths::ProjectDir()/TEXT("Tests/Core/Fixtures/town-promotion/dialog-restore-source.json")))||
       !FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text),RestoreFixture))
    {AddError(TEXT("Missing original240DE raster fixture"));return false;}
    for(const auto& Value:RestoreFixture->GetArrayField(TEXT("cases")))
    {
        const auto Case=Value->AsObject();const int32 Variant=Case->GetIntegerField(TEXT("pattern_variant"));
        FFd2DosTown Town;FFd2IndexedCanvas Dialog;
        for(int32 Y=0;Y<200;++Y)for(int32 X=0;X<320;++X)
        {Town.PromotionReturnCanvas.Pixel(X,Y,(X*7+Y*11+23+Variant*43)&255);Dialog.Pixel(X,Y,(X*19+Y*5+67+Variant*17)&255);}
        const auto& Copies=Case->GetArrayField(TEXT("copies"));
        for(int32 I=0;I<5;++I)
        {
            Town.DrawPromotionDialogRestoreStep(Dialog,125+I*13);
            if(!TestEqual(TEXT("original240DE downward copy raster"),RevivalHash(Town.PromotionCanvas.Pixels()),Copies[I]->AsObject()->GetStringField(TEXT("sha1"))))return false;
        }
        Town.PromotionCanvas=Dialog;Town.RestorePromotionDialog();
        if(!TestEqual(TEXT("original240DE final full saved screen"),RevivalHash(Town.PromotionCanvas.Pixels()),Case->GetStringField(TEXT("baseline_sha1"))))return false;
    }
    const auto Expect=[this](const fd2::CommandResult& Result,const TCHAR* Label)
    {if(Result)return true;AddError(FString(Label)+TEXT(": ")+UTF8_TO_TCHAR(Result.message.c_str()));return false;};
    // Isolate the declared promotion-party fixture from startup history.
    const auto ComponentData=MakeShared<FJsonObject>(*Assets.Data());
    ComponentData->RemoveField(TEXT("source_startup"));
    fd2::Game Seed;FFd2DosStory SeedStory;
    if(!Expect(Seed.LoadDatabase(Database),TEXT("promotion source database"))||!Expect(Seed.NewGame(0x4321),TEXT("promotion source game"))||
       !SeedStory.Initialize(ComponentData,Seed,Error)||SeedStory.HasSourceHeap()||!SeedStory.BeginIntro(1,Error)){AddError(Error);return false;}
    for(int32 Step=0;Step<30000&&SeedStory.Presentation().Active;++Step)
    {
        SeedStory.Advance(.0625,(Step+1)*.0625);
        if(SeedStory.Presentation().AwaitingConfirmation)SeedStory.Confirm();
        if(SeedStory.Presentation().Faulted){AddError(SeedStory.Presentation().Error);return false;}
    }
    FString SeedContext,SeedMachine;
    if(SeedStory.Presentation().Active||!SeedStory.SaveRuntimeState(SeedContext,SeedMachine,Error)){AddError(Error);return false;}
    const auto SeedState=Seed.Serialize();
    for(int32 Scenario=0;Scenario<2;++Scenario)
    {
        fd2::Game Game;FFd2DosStory Story;
        if(!Expect(Game.LoadDatabase(Database),TEXT("promotion flow database"))||!Expect(Game.Deserialize(SeedState),TEXT("promotion flow game"))||
           !Story.Initialize(ComponentData,Game,Error)||Story.HasSourceHeap()||!Story.RestoreRuntimeState(SeedContext,SeedMachine,Error)){AddError(Error);return false;}
        auto* Context=Story.SourceRuntime();const int32 Member=Scenario;const uint32 At=fd2::SourceRuntimeContext::PartyBuffer+Member*80;
        const auto Write=[&](uint32 Address,int32 Width,uint32 Value)
        {return TestTrue(TEXT("explicit isolated promotion fixture write"),Context->WriteMemory(Address,Width,Value)==fd2::VmMemoryResult::Handled);};
        if(!Write(At+5,1,0)||!Write(At+0x21,1,20)||!Write(At+0x3c,1,37)||!Write(At+0x40,2,11)||!Write(At+0x44,2,Scenario?2:0))return false;
        for(int32 Slot=0;Slot<8;++Slot)if(!Write(At+0x0a+Slot*2,2,0x0080))return false;
        if(Scenario&&!Write(At+0x0a,2,0x5a00))return false; // flags at0A; item at0B (18FEE/18E6A)
        // Verify the declared input before exercising the UI: an off-by-one
        // fixture writes90 into flags and leaves item128, which the original
        //28556 correctly routes to41. The actual item90 route must remain52.
        uint32 RawItem=0;
        if(!TestTrue(TEXT("fixture source item byte is the actual raw0B consumer"),Context->ReadMemory(At+0x0b,1,RawItem)==fd2::VmMemoryResult::Handled && RawItem==static_cast<uint32>(Scenario?90:0)))return false;
        if(Scenario && !TestTrue(TEXT("fixture really owns live item90 before confirmation"),!Game.State().party[Member].inventory[0].Empty() && Game.State().party[Member].inventory[0].item==fd2::ItemId(90)))return false;
        fd2::SourceDispatch Dispatch;fd2::SourceDispatchCompletion Completion;fd2::VmState Returned;
        if(!Expect(Context->BeginDispatch({fd2::SourceDispatchKind::Outro,fd2::ChapterId(1)},Dispatch),TEXT("isolated A boundary"))||
           !Expect(Context->BindGlobal(0x3c03,4,1),TEXT("isolated next chapter"))||!Expect(Context->CompleteDispatch(Returned,Completion),TEXT("isolated A return")))return false;
        const auto* Master=Assets.Palette(TEXT("master"));if(!Master)return false;TArray<FColor> Current=*Master;double Clock=3000.37;
        TArray<int32> MusicSpans,MusicLoops;TArray<double> MusicSeconds;
        FFd2TownCallbacks Callbacks;
        Callbacks.RequestMusic=[&](int32 Track,int32 Loop,double Seconds,FString&)
        {MusicSpans.Add(Track);MusicLoops.Add(Loop);MusicSeconds.Add(Seconds);return true;};
        Callbacks.DrawTokens=[](FFd2IndexedCanvas&,const TArray<int32>&,int32,int32,int32,uint8,int32,bool){};
        Callbacks.ReadSourcePaletteBase=[&](TArray<FColor>& Out,FString&){Out=*Master;return true;};
        Callbacks.ReadCurrentPalette=[&](TArray<FColor>& Out){Out=Current;};
        Callbacks.WriteSourcePalette=[&](const TArray<FColor>& Colors){Current=Colors;};Callbacks.SourceSeconds=[&](){return Clock;};
        FFd2DosTown Town;FFd2IndexedCanvas Frame;Frame.SetPalette(Current);
        if(!Town.Initialize(Assets,Game,Story,MoveTemp(Callbacks),Error)||!Town.Begin(Frame,Error)){AddError(Error);return false;}
        Town.OpenInterior(4);MusicSpans.Empty();MusicLoops.Empty();MusicSeconds.Empty();
        for(int32 I=0;I<3;++I)Town.HandleKey(EKeys::Right);Town.HandleKey(EKeys::Enter);
        const auto Advance=[&](double Delta)
        {
            Clock+=Delta;Town.Advance(Delta);
            if(!Town.LastError().IsEmpty()){AddError(Town.LastError());return false;}
            return true;
        };
        for(int32 Step=0;Step<2000&&Town.PromotionFlow!=FFd2DosTown::EPromotionFlow::GreetingWait;++Step)if(!Advance(.025))return false;
        if(!TestEqual(TEXT("source592 returns into its separate1439F1"),static_cast<int32>(Town.PromotionFlow),static_cast<int32>(FFd2DosTown::EPromotionFlow::GreetingWait)))return false;
        TestTrue(TEXT("candidate greeting has not mutated party"),!Context->State().pendingPartyPromotion.has_value());
        Town.HandleKey(EKeys::Enter);if(!Advance(.025))return false;
        if(!TestTrue(TEXT("original candidate list follows greeting return"),Town.Page==FFd2DosTown::EPage::Promote&&Town.Choices==TArray<int32>({Member})))return false;
        Town.HandleKey(EKeys::Enter);
        for(int32 Step=0;Step<2000&&Town.Page!=FFd2DosTown::EPage::Confirm;++Step)if(!Advance(.025))return false;
        if(!TestTrue(TEXT("source594 returns into confirmation"),Town.Page==FFd2DosTown::EPage::Confirm))return false;
        const auto Before=Game.State().party[Member];const auto Rng=Game.State().rng;const int32 Gold=Game.State().gold;
        Town.HandleKey(EKeys::Enter);
        if(!TestTrue(TEXT("confirmation begins one persistent source transaction"),Context->State().pendingPartyPromotion.has_value()&&Town.PromotionActive))return false;
        TestEqual(TEXT("item removal precedes2D274 but form does not"),Game.State().party[Member].form.value,Before.form.value);
        TestEqual(TEXT("visual begins before growth RNG"),Game.State().rng,Rng);
        const auto ViewState=Town.StateJson();const auto Ceremony=ViewState->GetObjectField(TEXT("promotion_ceremony"));
        TestEqual(TEXT("native projection uses original old form"),Ceremony->GetIntegerField(TEXT("old_form")),Before.form.value);
        TestEqual(TEXT("native projection uses original target form"),Ceremony->GetIntegerField(TEXT("new_form")),Scenario?52:32);
        TestEqual(TEXT("native projection does not consume RNG"),Game.State().rng,Rng);
        if(Scenario)TestTrue(TEXT("special item90 consumed once before first visual wait"),Game.State().party[Member].inventory[0].Empty());
        if(!Advance(.3))return false;
        TestEqual(TEXT("source old-form scene retains HP"),Game.State().party[Member].hp,Before.hp);
        TestEqual<fd2::Number>(TEXT("source old-form scene retains level"),Game.State().party[Member].level,20);
        const auto During=Game.Serialize();Town.Render(Frame);Town.Render(Frame);Town.HandleKey(EKeys::Escape);
        TestTrue(TEXT("render and keys inside2D274 never change rules"),During==Game.Serialize());
        if(!Advance(10.))return false; // cross visualRET, intro text and zero-time result boundaries
        if(!TestFalse(TEXT("large update crosses original visualRET without a Render prerequisite"),Town.PromotionActive))return false;
        TestEqual(TEXT("form commit follows2D274 return"),Game.State().party[Member].form.value,Scenario?52:32);
        TestTrue(TEXT("promotion requests16 then11 at source boundaries"),MusicSpans==TArray<int32>({16,11}));
        TestTrue(TEXT("promotion loop arguments1 then0 are retained"),MusicLoops==TArray<int32>({1,0}));
        if(MusicSeconds.Num()!=2)return false;
        TestEqual(TEXT("28307 precedes the first2D274 frame"),MusicSeconds[0],Town.PromotionStarted);
        TestTrue(TEXT("28320 uses exact visual RET, not frame end"),FMath::Abs(MusicSeconds[1]-(Town.PromotionStarted+Town.PromotionElapsed))<1e-9);
        TestEqual(TEXT("result messages retain partial HP"),Game.State().party[Member].hp,Before.hp);
        TestEqual(TEXT("result messages retain partial MP"),Game.State().party[Member].mp,Before.mp);
        TSet<int32> SeenGrowth;bool SawMoveWait=false;
        for(int32 Step=0;Step<5000&&Context->State().pendingPartyPromotion;++Step)
        {
            const auto Pending=*Context->State().pendingPartyPromotion;
            if(Pending.receipt&&Pending.receipt->gain)
            {
                const auto Receipt=*Pending.receipt;uint32 Word=0;
                if(!TestTrue(TEXT("prepared result word exists in unique source owner"),Context->ReadMemory(At+Receipt.wordOffset,Receipt.width,Word)==fd2::VmMemoryResult::Handled))return false;
                if(!TestEqual(TEXT("result word is unchanged while its source text is active"),static_cast<int32>(Word),Receipt.before))return false;
                if(Receipt.index<5)SeenGrowth.Add(Receipt.index);else if(Town.PromotionFlow==FFd2DosTown::EPromotionFlow::MoveWait)SawMoveWait=true;
            }
            if(Story.Presentation().AwaitingConfirmation)
            {
                const auto Snapshot=Game.Serialize();const auto Revision=Town.PresentationRevision();Town.Render(Frame);Town.Render(Frame);
                TestTrue(TEXT("waiting text Render is a pure retained-frame copy"),Snapshot==Game.Serialize());
                TestEqual(TEXT("waiting text Render has no clock calls"),Town.PresentationRevision(),Revision);
                Town.HandleKey(EKeys::Escape);
                TestTrue(TEXT("source wait key alone cannot commit a growth word"),Snapshot==Game.Serialize());
            }
            if(!Advance(Scenario?.5:.025))return false;
            if(Context->State().pendingPartyPromotion)
            {TestEqual<fd2::Number>(TEXT("before240DE return level remains20"),Game.State().party[Member].level,20);TestEqual<fd2::Number>(TEXT("before240DE return XP remains37"),Game.State().party[Member].experience,37);}
        }
        if(!TestFalse(TEXT("all source growth and extra movement wait return"),Context->State().pendingPartyPromotion.has_value()))return false;
        const auto& After=Game.State().party[Member];TestEqual(TEXT("promotion has no cash charge"),Game.State().gold,Gold);
        TestEqual<fd2::Number>(TEXT("original final level write"),After.level,1);TestEqual<fd2::Number>(TEXT("original final XP write"),After.experience,0);
        TestEqual(TEXT("original final HP restore"),After.hp,After.maxHp);TestEqual(TEXT("original final MP restore"),After.mp,After.maxMp);
        TestEqual(TEXT("source identity byte8 survives promotion"),After.sourceIdentityByte8,Before.sourceIdentityByte8);
        TestTrue(TEXT("source result text was actually traversed"),SeenGrowth.Num()>0&&Town.PromotionTextCalls>=3);
        TestTrue(TEXT("five-copy restore occurs before final stats"),Town.PromotionRestoreCopies>=5);
        TestTrue(TEXT("movement nonzero uses an independent wait"),After.move==Before.move||SawMoveWait);
        for(int32 Step=0;Step<2000&&Town.PresentationActive();++Step)
        {if(Story.Presentation().AwaitingConfirmation)Town.HandleKey(EKeys::Enter);if(!Advance(.05))return false;}
        TestFalse(TEXT("original post-promotion candidate pass returns to player UI"),Town.PresentationActive());
        TestTrue(TEXT("no ordinary chapter dispatcher was pumped by native text"),Context->State().awaitingInterchapterMenu&&!Context->State().active);
    }
    return true;
}
#endif
