#if WITH_DEV_AUTOMATION_TESTS
#include "Fd2DosTown.h"
#include "Fd2DosStory.h"
#include "Fd2DosDatabase.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "HAL/FileManager.h"
#include "Serialization/JsonSerializer.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFd2OriginalDeploymentOrderTest,"Fd2.Dos.OriginalDeploymentOrder",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FFd2OriginalDeploymentOrderTest::RunTest(const FString&)
{
    FFd2DosAssets Assets;fd2::Database Data;FString Error,Text;TSharedPtr<FJsonObject> Original;
    const FString Fixture=FPaths::ProjectDir()/TEXT("Tests/Core/Fixtures/deployment-source.json");
    if(!Assets.Load(FPaths::ProjectContentDir()/TEXT("Dos"),Error)||!FFd2DosDatabase::Build(Assets.Data(),Data,Error)||
       !FFileHelper::LoadFileToString(Text,*Fixture)||!FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text),Original)||!Original)
    {AddError(Error.IsEmpty()?TEXT("Original deployment control fixture unavailable"):Error);return false;}
    const auto Ok=[&](fd2::CommandResult Result){if(!Result.ok)AddError(UTF8_TO_TCHAR(Result.message.c_str()));return Result.ok;};
    const auto Decode=[&](const FString& Hex)
    {TArray<uint8> Bytes;Bytes.SetNumUninitialized(Hex.Len()/2);HexToBytes(Hex,Bytes.GetData());return Bytes;};
    const auto Seed=Decode(Original->GetStringField(TEXT("seed_hex")));
    if(!TestEqual(TEXT("Captured original A00 input size"),Seed.Num(),0xa00))return false;
    // Component-only B0 establishes the independent Story/VM owner.
    // Title/OS allocation history is absent from these declared E9ED parties.
    // No natural recruitment/victory, full Town pixels or timing is claimed.
    const auto ComponentData=MakeShared<FJsonObject>(*Assets.Data());
    ComponentData->RemoveField(TEXT("source_startup"));
    fd2::Game SeedGame;FFd2DosStory SeedStory;
    if(!Ok(SeedGame.LoadDatabase(Data))||!Ok(SeedGame.NewGame(0x4321))||
       !SeedStory.Initialize(ComponentData,SeedGame,Error)||SeedStory.HasSourceHeap()||!SeedStory.BeginIntro(1,Error))
    {AddError(Error);return false;}
    for(int32 I=0;I<30000&&SeedStory.Presentation().Active;++I)
    {
        SeedStory.Advance(.0625,(I+1)*.0625);
        if(SeedStory.Presentation().AwaitingConfirmation)SeedStory.Confirm();
        if(SeedStory.Presentation().Faulted){AddError(SeedStory.Presentation().Error);return false;}
    }
    FString SourceSeed,VmSeed;
    if(SeedStory.Presentation().Active||!SeedStory.SaveRuntimeState(SourceSeed,VmSeed,Error)){AddError(Error);return false;}
    const auto CoreSeed=SeedGame.Serialize();TArray<TSharedPtr<FJsonValue>> Results;int32 Compared=0;
    for(const auto& CaseValue:Original->GetArrayField(TEXT("cases")))
    {
        const auto Case=CaseValue->AsObject();const FString Name=Case->GetStringField(TEXT("name"));
        fd2::Game Game;FFd2DosStory Story;
        if(!Ok(Game.LoadDatabase(Data))||!Ok(Game.Deserialize(CoreSeed))||!Story.Initialize(ComponentData,Game,Error)||Story.HasSourceHeap()||
           !Story.RestoreRuntimeState(SourceSeed,VmSeed,Error)){AddError(Name+TEXT(": ")+Error);return false;}
        auto* Context=Story.SourceRuntime();if(!Context){AddError(TEXT("Missing bound campaign"));return false;}
        std::vector<uint8> Known(Seed.Num(),1);
        if(!Ok(Context->ResetNewGame())||!Ok(Context->BindInitialPartyAllocation(std::span<const uint8>(Seed.GetData(),Seed.Num()),Known)))return false;
        for(const auto& IdValue:Case->GetArrayField(TEXT("identities")))
        {
            fd2::ScriptProgram Program;Program.id="deployment-E9ED-ABI";Program.entry=0xe9ed;
            Program.instructions={{0xe9ed,1,"ret",""}};fd2::ScriptVm Abi;
            if(!Ok(Abi.LoadPrograms({Program},Data.sourceVariant))||!Ok(Abi.Start(0xe9ed,{},
                {static_cast<uint32>(IdValue->AsNumber())})))return false;
            const auto Result=Context->Call(Abi,{0xe9ed,0,0});
            if(Result.disposition!=fd2::VmCallDisposition::Completed)
            {AddError(Name+TEXT(": ")+UTF8_TO_TCHAR(Result.message.c_str()));return false;}
        }
        const auto Compare=[&](const FString& ExpectedHex,const TCHAR* Boundary)
        {
            const auto Expected=Decode(ExpectedHex);if(Expected.Num()!=0xa00){AddError(TEXT("Bad original A00 reference"));return false;}
            for(uint32 Offset=0;Offset<0xa00;++Offset)
            {
                uint32 Actual=0;++Compared;
                if(Context->ReadMemory(fd2::SourceRuntimeContext::PartyBuffer+Offset,1,Actual)!=fd2::VmMemoryResult::Handled||Actual!=Expected[Offset])
                {AddError(FString::Printf(TEXT("%s %s byte0x%x: actual%d expected%d"),*Name,Boundary,Offset,Actual,Expected[Offset]));return false;}
            }
            return true;
        };
        const FString Input=Case->GetStringField(TEXT("input_hex"));
        if(!Compare(Input,TEXT("actual E9ED input")))return false;
        fd2::SourceDispatch Dispatch;fd2::SourceDispatchCompletion Completion;fd2::VmState Returned;Returned.halted=true;
        if(!Ok(Context->BeginDispatch({fd2::SourceDispatchKind::Outro,fd2::ChapterId(1)},Dispatch))||
           !Ok(Context->BindGlobal(0x3c03,4,Case->GetIntegerField(TEXT("chapter_index"))))||
           !Ok(Context->CompleteDispatch(Returned,Completion)))return false;
        TArray<int32> MusicCalls;
        FFd2TownCallbacks Callbacks;
        Callbacks.SourceSeconds=[](){return 0.;}; // isolated deployment fixture clock
        //This declared deployment component omits the Title/3A65 owner.
        Callbacks.ReadSourcePaletteBase=[&](TArray<FColor>& Out,FString&){const auto* Base=Assets.Palette(TEXT("master"));if(!Base)return false;Out=*Base;return true;};
        Callbacks.WriteSourcePalette=[](const TArray<FColor>&){}; //deployment assertions do not render
        Callbacks.RequestMusic=[&](int32 Track,int32 Loop,double Seconds,FString&)
        {MusicCalls.Add(Track);TestEqual(TEXT("deployment source music loop"),Loop,0);return true;};
        Callbacks.DrawTokens=[](FFd2IndexedCanvas&,const TArray<int32>&,int32,int32,int32,uint8,int32,bool){};
        FFd2DosTown Town;FFd2IndexedCanvas Screen;
        if(!Town.Initialize(Assets,Game,Story,MoveTemp(Callbacks),Error)||!Town.Begin(Screen,Error)){AddError(Name+TEXT(": ")+Error);return false;}
        const bool Skip=Case->GetBoolField(TEXT("skip"));FFd2TownRequest Request;
        TestTrue(TEXT("skip239B5 has no music; normal23AF7 requests10"),Skip?MusicCalls.IsEmpty():MusicCalls==TArray<int32>({10}));
        while(Town.DrainRequest(Request)){}
        if(Skip)Town.HandleKey(EKeys::Escape); // native save choiceNo, then23A99
        else
        {
            Town.HandleKey(EKeys::Left);Town.HandleKey(EKeys::Left);Town.HandleKey(EKeys::Enter);
            if(!TestEqual(Name+TEXT(" initial normal leave prompt"),Town.MessageId,513))return false;
            Town.HandleKey(EKeys::Enter);
        }
        if(!Compare(Input,TEXT("before selection")))return false;
        const bool Bypass=Case->GetBoolField(TEXT("bypass"));
        if(!Bypass&&(!TestTrue(Name+TEXT(" enters original selection"),Town.Page==FFd2DosTown::EPage::Deploy)||
           !TestEqual(Name+TEXT(" source goal"),Town.DeploymentCount,Case->GetIntegerField(TEXT("goal")))))return false;
        const auto& Keys=Case->GetArrayField(TEXT("keys"));
        for(int32 I=0;I<Keys.Num();++I)
        {
            const int32 Scan=Keys[I]->AsNumber();
            Town.HandleKey(Scan==0x4d?EKeys::Right:Scan==0x1c?EKeys::Enter:EKeys::Escape);
            if(!Town.LastError().IsEmpty()){AddError(Name+TEXT(": ")+Town.LastError());return false;}
            if(I+1<Keys.Num()&&!Compare(Input,TEXT("selection before exact goal")))return false;
        }
        const TSharedPtr<FJsonObject>* Prompt=nullptr;
        if(Case->TryGetObjectField(TEXT("prompt"),Prompt))
        {
            const int32 Sid=(*Prompt)->GetIntegerField(TEXT("sid"));
            if(!TestTrue(Name+TEXT(" order committed before validation/confirmation"),Town.bDeploymentCommitted)||
               !TestEqual(Name+TEXT(" exact source prompt"),Town.MessageId,Sid)||
               !Compare((*Prompt)->GetStringField(TEXT("party_hex")),TEXT("before source657/658")))return false;
            if(Sid==657&&!TestEqual(Name+TEXT(" source rejected identity name"),Town.NameSid,(*Prompt)->GetIntegerField(TEXT("name_sid"))))return false;
            // Read the single Story-owned E761 cache, not a renderer-local map.
            TArray<int32> UniqueForms;for(const auto& U:Game.State().party)UniqueForms.AddUnique(U.form.value);
            uint32 CacheCount=0;if(!Ok(Context->ReadGlobal(0x3bdf,4,CacheCount))||
                !TestEqual(Name+TEXT(" rebuilt source cache count"),static_cast<int32>(CacheCount),UniqueForms.Num()))return false;
            for(int32 I=0;I<UniqueForms.Num();++I)
            {uint32 Form=0;if(!Ok(Context->ReadGlobal(0x3b17+I*4,4,Form))||!TestEqual(Name+TEXT(" source cache new order"),static_cast<int32>(Form),UniqueForms[I]))return false;}
            if(Sid==657)Town.HandleKey(EKeys::Enter);
            else
            {
                const FString Answer=Case->GetStringField(TEXT("answer"));
                if(Answer==TEXT("escape"))Town.HandleKey(EKeys::Escape);
                else{if(Answer==TEXT("no"))Town.HandleKey(EKeys::Right);Town.HandleKey(EKeys::Enter);}
            }
        }
        if(!Compare(Case->GetStringField(TEXT("output_hex")),TEXT("actual return/reentry")))return false;
        const FString Boundary=Case->GetStringField(TEXT("boundary"));const bool Accepted=Boundary.Contains(TEXT("accepted"));
        int32 Continued=0;while(Town.DrainRequest(Request))if(Request.Kind==EFd2TownRequest::ContinueIntro)++Continued;
        if(!TestEqual(Name+TEXT(" exact continuation count"),Continued,Accepted?1:0)||
           !TestFalse(Name+TEXT(" commit flag cleared at caller return"),Town.bDeploymentCommitted))return false;
        if(Accepted){if(!TestTrue(Name+TEXT(" accepted reaches native host"),Town.Page==FFd2DosTown::EPage::External))return false;}
        else if(Skip)
        {
            bool Any=false;for(bool Selected:Town.DeploymentSelected)Any|=Selected;
            if(!TestTrue(Name+TEXT(" skip reentry starts a fresh selection"),Town.Page==FFd2DosTown::EPage::Deploy&&Town.Index==0&&!Any))return false;
        }
        else if(!TestTrue(Name+TEXT(" No/failure returns to normal outer Town"),Town.Page==FFd2DosTown::EPage::Outer))return false;
        auto Row=MakeShared<FJsonObject>();Row->SetStringField(TEXT("name"),Name);Row->SetStringField(TEXT("boundary"),Boundary);
        Row->SetBoolField(TEXT("ok"),true);Results.Add(MakeShared<FJsonValueObject>(Row));
    }
    auto Report=MakeShared<FJsonObject>();Report->SetBoolField(TEXT("ok"),true);Report->SetNumberField(TEXT("compared_original_bytes"),Compared);
    Report->SetArrayField(TEXT("cases"),Results);Report->SetStringField(TEXT("scope"),TEXT("Declared E9ED parties over captured original A00 and declared returned-A boundary; real Town key/controller and shared Core/Story raw/cache owners versus original ISA control/copy records. Not natural deployment, full UI timing, VGA/DAC or RNG acceptance."));
    const FString Directory=FPaths::ProjectSavedDir()/TEXT("Checks");IFileManager::Get().MakeDirectory(*Directory,true);
    FJsonSerializer::Serialize(Report,TJsonWriterFactory<>::Create(&Text));
    return FFileHelper::SaveStringToFile(Text,*(Directory/TEXT("deployment35-native.json")),FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
}
#endif
