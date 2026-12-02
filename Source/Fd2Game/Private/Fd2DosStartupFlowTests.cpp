#if WITH_DEV_AUTOMATION_TESTS
#include "Fd2DosAssets.h"
#include "Fd2DosDatabase.h"
#include "Fd2DosStory.h"
#include "Fd2DosTitle.h"
#include "Fd2DosTitleCaller.h"
#include "Fd2SourceHeapVm.h"
#include "HAL/FileManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/Crc.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
namespace {
bool StartupFlowJson(const FString& Path,TSharedPtr<FJsonObject>& Out)
{FString Text;return FFileHelper::LoadFileToString(Text,*Path)&&FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text),Out)&&Out;}
uint32 StartupDacCrc(const FFd2IndexedCanvas& Frame)
{TArray<uint8> Bytes;for(const auto& C:Frame.PaletteColors()){Bytes.Add(C.R>>2);Bytes.Add(C.G>>2);Bytes.Add(C.B>>2);}return FCrc::MemCrc32(Bytes.GetData(),Bytes.Num());}
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFd2OriginalStartupFlowTest,"Fd2.Dos.OriginalStartupFlow",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FFd2OriginalStartupFlowTest::RunTest(const FString&)
{
    // Real player-facing title and caller, on the production startup profile.
    // The expected heap is an observation only; never copied into the VM.
    FFd2DosAssets Assets;fd2::Database Data;FString Error;TSharedPtr<FJsonObject> TitleSource,HeapSource;
    if(!Assets.Load(FPaths::ProjectContentDir()/TEXT("Dos"),Error)||!FFd2DosDatabase::Build(Assets.Data(),Data,Error)||
       !StartupFlowJson(FPaths::ProjectDir()/TEXT("Tests/Core/Fixtures/title-source.json"),TitleSource)||
       !StartupFlowJson(FPaths::ProjectDir()/TEXT("Tests/Core/Fixtures/source-startup/startup-flow-source.json"),HeapSource))
    {AddError(Error.IsEmpty()?TEXT("Original startup flow source inputs are absent"):Error);return false;}
    if(!TestTrue(TEXT("Production has the actual startup/stdio profile"),Assets.Data()->HasField(TEXT("source_startup"))))return false;
    fd2::Game Game;FFd2DosStory Story;FFd2DosTitle Title;FFd2DosTitleCaller Caller;FFd2IndexedCanvas Canvas;
    const auto DumpHeap=[&](const TCHAR* Stage)
    {
        const FString Root=FPaths::ProjectDir()/TEXT("work/source-music41/actual")/Stage;
        if(!IFileManager::Get().MakeDirectory(*Root,true)){AddError(TEXT("Cannot create startup heap diagnostic path"));return;}
        TArray<TSharedPtr<FJsonValue>> Rows;
        for(const auto& Region:Story.Vm.State().memory)
        {
            const FString Name=FString::Printf(TEXT("%08x"),Region.address);
            TArray<uint8> Bytes,Known;Bytes.Append(Region.bytes.data(),static_cast<int32>(Region.bytes.size()));
            Known.Append(Region.initialized.data(),static_cast<int32>(Region.initialized.size()));
            if(!FFileHelper::SaveArrayToFile(Bytes,*(Root/(Name+TEXT(".bin")))) ||
               !FFileHelper::SaveArrayToFile(Known,*(Root/(Name+TEXT(".known")))))
            {AddError(TEXT("Cannot write startup heap diagnostic bytes"));return;}
            auto Row=MakeShared<FJsonObject>();Row->SetNumberField(TEXT("address"),Region.address);
            Row->SetNumberField(TEXT("bytes"),Bytes.Num());Row->SetStringField(TEXT("path"),Name+TEXT(".bin"));
            Row->SetStringField(TEXT("known_path"),Name+TEXT(".known"));Rows.Add(MakeShared<FJsonValueObject>(Row));
        }
        auto Record=MakeShared<FJsonObject>();Record->SetStringField(TEXT("stage"),Stage);Record->SetArrayField(TEXT("regions"),Rows);
        FString Json;FJsonSerializer::Serialize(Record,TJsonWriterFactory<>::Create(&Json));
        if(!FFileHelper::SaveStringToFile(Json,*(Root/TEXT("memory.json"))))AddError(TEXT("Cannot write startup heap diagnostic index"));
    };
    Story.SetSourceAudioHost(true,true); // explicit device fact, not a muted audio test
    if(!Game.LoadDatabase(std::move(Data))||!Game.NewGame(0x1234,fd2::ChapterId(1))||!Story.Initialize(Assets.Data(),Game,Error))
    {AddError(Error);return false;}
    if(!TestTrue(TEXT("Startup constructed a single physical heap"),Story.HasSourceHeap()))return false;
    DumpHeap(TEXT("after-startup"));
    // Original234FD precedes the first1CFDC title entry. This is a real
    // resource call, never a captured after-title heap copied into the VM.
    if(!Story.RequestSourceMusic(18,0,Error,0.)){AddError(Error);return false;}
    const auto Before=Game.Serialize();const auto Case=TitleSource->GetArrayField(TEXT("cases"))[0]->AsObject();
    const auto& Captures=Case->GetArrayField(TEXT("captures"));int32 Observed=0;TArray<uint32> Admitted;
    const auto Profile=Assets.Data()->GetObjectField(TEXT("source_startup"));
    const auto ObserveArenas=[&]()
    {
        bool Gap=false;
        for(const auto& Value:Profile->GetArrayField(TEXT("arena_returns")))
        {
            const auto Row=Value->AsObject();const uint32 Address=static_cast<uint32>(Row->GetNumberField(TEXT("address")));
            const bool Present=fd2::SourceHeapVm::OwnsAddress(Story.Vm,Address,static_cast<uint32>(Row->GetNumberField(TEXT("length"))));
            if(!Present){Gap=true;continue;}
            TestFalse(TEXT("DPMI arenas admitted in original observed order"),Gap);
            if(!Admitted.Contains(Address))Admitted.Add(Address);
        }
    };
    TArray<FColor> Dac;for(int32 I=0;I<256;++I)Dac.Emplace(((I*3*7+3)%64)<<2,(((I*3+1)*7+3)%64)<<2,(((I*3+2)*7+3)%64)<<2,255);
    Canvas.SetPalette(Dac);for(int32 Y=0;Y<200;++Y)for(int32 X=0;X<320;++X)Canvas.Pixel(X,Y,static_cast<uint8>((X*17+Y*29+(X^Y)*3)&255));
    Title.SetFrameObserver([&](const TCHAR* Kind,double Seconds,const FFd2IndexedCanvas& Frame)
    {
        if(HasAnyErrors())return;
        if(!Captures.IsValidIndex(Observed)){AddError(TEXT("Shared title emitted an extra source raster"));return;}
        const auto Expected=Captures[Observed]->AsObject();const FString At=FString::Printf(TEXT("Shared title write%d"),Observed);
        TestEqual(At+TEXT(" consumer"),FString(Kind),Expected->GetStringField(TEXT("kind")));
        TestEqual(At+TEXT(" VGA"),FCrc::MemCrc32(Frame.Pixels().GetData(),Frame.Pixels().Num()),static_cast<uint32>(Expected->GetNumberField(TEXT("pixel_crc32"))));
        TestEqual(At+TEXT(" DAC"),StartupDacCrc(Frame),static_cast<uint32>(Expected->GetNumberField(TEXT("dac_crc32"))));
        TestTrue(At+TEXT(" source time"),FMath::Abs(Seconds-Expected->GetNumberField(TEXT("time")))<1.e-8);
        ObserveArenas();++Observed;
    });
    if(!Title.Begin(Story,Assets,Canvas,Case->GetNumberField(TEXT("start")),[](){return 1;},Error)){AddError(Error);return false;}
    bool Chosen=false;
    for(int32 Step=0;Step<1000 && Title.Active() && !HasAnyErrors();++Step)
    {
        const double End=Chosen?Title.SourceSeconds()+.25:FMath::Min(Title.SourceSeconds()+.25,Case->GetNumberField(TEXT("menu_seconds")));
        if(!Title.Advance(FMath::Max(0.,End-Title.SourceSeconds()),Error)){AddError(Error);return false;}
        if(Title.AwaitingKey()&&!Chosen){if(!Title.HandleSourceKey(13,28,Title.SourceSeconds(),Error)){AddError(Error);return false;}Chosen=true;}
        Title.DrainSounds();
    }
    if(HasAnyErrors()||!TestTrue(TEXT("Full real title returned START"),Title.Finished()&&Title.Choice()==0))return false;
    TestEqual(TEXT("Complete shared title VGA/DAC golden"),Observed,Captures.Num());
    TestTrue(TEXT("Title does not construct a false battle or alter RNG"),Before==Game.Serialize());
    Title.Render(Canvas);
    DumpHeap(TEXT("after-title"));
    if(!Caller.Begin(Story,Assets,Canvas,0,Title.SourceSeconds(),{},Error)){AddError(Error);return false;}
    for(int32 Step=0;Step<10&&!Caller.WaitingForNewGame();++Step)if(!Caller.Advance(.25,Error)){AddError(Error);return false;}
    if(!TestTrue(TEXT("Original23658 invokes B0 after palette and globals"),Caller.WaitingForNewGame()))return false;
    ObserveArenas();
    DumpHeap(TEXT("before-B0"));
    const FString FixtureRoot=FPaths::ProjectDir()/TEXT("Tests/Core/Fixtures/source-startup");
    TArray<uint8> ExpectedHeap,ExpectedControl;
    if(!FFileHelper::LoadFileToArray(ExpectedHeap,*(FixtureRoot/HeapSource->GetStringField(TEXT("heap_path"))))||
       !FFileHelper::LoadFileToArray(ExpectedControl,*(FixtureRoot/HeapSource->GetStringField(TEXT("control_path")))))
    {AddError(TEXT("DOS2FA63 observation payload is absent"));return false;}
    const uint32 HeapBase=static_cast<uint32>(HeapSource->GetNumberField(TEXT("heap_base")));
    int64 Compared=0,Mismatches=0;TArray<TSharedPtr<FJsonValue>> Differences;
    for(const auto& Region:Story.Vm.State().memory)
    {
        if(Region.address<HeapBase||uint64(Region.address)+Region.bytes.size()>uint64(HeapBase)+ExpectedHeap.Num()||
           !fd2::SourceHeapVm::OwnsAddress(Story.Vm,Region.address,static_cast<uint32>(Region.bytes.size())))continue;
        for(size_t I=0;I<Region.bytes.size();++I)
        {
            const uint8 Expected=ExpectedHeap[Region.address-HeapBase+I];
            if(Region.bytes[I]!=Expected || !Region.initialized[I])
            {
                ++Mismatches;if(Differences.Num()<32){auto D=MakeShared<FJsonObject>();D->SetNumberField(TEXT("address"),Region.address+I);D->SetNumberField(TEXT("expected"),Expected);D->SetNumberField(TEXT("actual"),Region.bytes[I]);D->SetNumberField(TEXT("known"),Region.initialized[I]);Differences.Add(MakeShared<FJsonValueObject>(D));}
            }
            ++Compared;
        }
    }
    // The control block is VM owned, but deliberately not a malloc payload.
    // Snapshot rejects it; compare the actual complete mapped control region.
    const uint32 ControlBase=static_cast<uint32>(HeapSource->GetNumberField(TEXT("control_base")));
    const fd2::VmMemoryRegion* Control=nullptr;
    for(const auto& Region:Story.Vm.State().memory)
        if(Region.address==ControlBase&&Region.bytes.size()==static_cast<size_t>(ExpectedControl.Num())){Control=&Region;break;}
    TestTrue(TEXT("Actual allocator control block remains mapped"),Control!=nullptr);
    TestTrue(TEXT("All original allocator control bytes"),Control&&Control->bytes==std::vector<uint8>(ExpectedControl.GetData(),ExpectedControl.GetData()+ExpectedControl.Num()));
    TestEqual(TEXT("Admitted title arenas before B0"),Admitted.Num(),HeapSource->GetIntegerField(TEXT("future_arenas_at_entry")));
    TestTrue(TEXT("Whole admitted raw heap including freed ANI and tall scroll payload"),Compared>0&&Mismatches==0);
    const auto Report=MakeShared<FJsonObject>();Report->SetNumberField(TEXT("compared_heap_bytes"),Compared);Report->SetNumberField(TEXT("heap_mismatches"),Mismatches);Report->SetArrayField(TEXT("first_differences"),Differences);Report->SetNumberField(TEXT("title_rasters"),Observed);
    for(const auto& Value:HeapSource->GetArrayField(TEXT("globals")))
    {const auto Row=Value->AsObject();uint32 Actual=0;const auto Read=Story.Context.ReadGlobal(Row->GetIntegerField(TEXT("address")),Row->GetIntegerField(TEXT("width")),Actual);TestTrue(TEXT("Actual B0 entry source global"),Read.ok&&Actual==static_cast<uint32>(Row->GetNumberField(TEXT("value"))));}
    // Same real GI handoff: flush before replacing Game, discard presenter
    // references without freeing3A45, then reset presentation and enter B0.
    uint32 TitleUnits=0;Story.Context.ReadGlobal(0x3a45,4,TitleUnits);
    if(!Story.FlushSourceMemory(Error)){AddError(Error);return false;}
    Title.HandoffSourceAllocation();
    if(!Game.NewGame(0x1234,fd2::ChapterId(1))){AddError(TEXT("New game host reset failed"));return false;}
    Story.Reset();
    const bool Began=Story.BeginIntro(1,Error,Caller.SourceSeconds());
    TestTrue(FString(TEXT("Real B0 first call: "))+Error,Began);
    if(Began)
    {
        TestTrue(TEXT("B0 runs original map32 reload before its first wait"),Story.Context.State().field.value==32);
        TestTrue(TEXT("Shared A00 bound before source construction"),Story.Context.State().partyAllocationBound);
        uint32 ActiveUnits=0;
        TestTrue(TEXT("Scene has its actual active allocation"),Story.Context.ReadGlobal(0x3a45,4,ActiveUnits).ok&&ActiveUnits!=0);
        TestTrue(TEXT("Map32 source roster is present"),!Story.Presentation().Actors.IsEmpty());
        for(const auto& Actor:Story.Presentation().Actors)
        {
            // 10134→1C8CB reads form/race/job from the complete E398 record.
            // Compare the public render reader against the actual physical
            // bytes, rather than inferring these values from the atlas form.
            for(const uint32 Offset:{7u,0x1fu,0x20u})
            {
                const uint32 Address=ActiveUnits+Actor.RuntimeSlot*80+Offset;uint32 Physical=0,Rendered=0;
                const bool Read=Story.Vm.ReadMemory(Address,1,Physical)&&Story.ReadSourceMemory(Address,1,Rendered,Error);
                TestTrue(*FString::Printf(TEXT("Scene slot%d byte%02x comes from E398 memory"),Actor.RuntimeSlot,Offset),Read&&Physical==Rendered);
            }
        }
        fd2::SourceHeapAllocation OldTitle;
        TestFalse(TEXT("Original E10E retired title160B at actual reload"),fd2::SourceHeapVm::Allocation(Story.Vm,TitleUnits,OldTitle).ok&&OldTitle.length==160);
        Report->SetNumberField(TEXT("first_source_pc"),Story.Vm.State().pc);Report->SetNumberField(TEXT("first_source_call"),Story.Vm.State().pendingCall.address);
    }
    FString Json;FJsonSerializer::Serialize(Report,TJsonWriterFactory<>::Create(&Json));FFileHelper::SaveStringToFile(Json,*(FPaths::ProjectDir()/TEXT("work/source-music41/startup-flow-native41-result.json")));
    AddInfo(TEXT("Actual title→23603→B0 uses one source allocator and production data. Original raster golden and DOS full heap observations are independent expected data. First map32 suspension is not full B0/field/RHI acceptance."));
    return !HasAnyErrors();
}
#endif
