#if WITH_DEV_AUTOMATION_TESTS
#include "Fd2DosAssets.h"
#include "Fd2DosDatabase.h"
#include "Fd2DosStory.h"
#include "Misc/AutomationTest.h"
#include "Misc/Base64.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Misc/SecureHash.h"
#include "HAL/FileManager.h"
#include "Serialization/JsonSerializer.h"
#include "D55Actor.generated.h"

namespace
{
FString D55Hash(const TArray<uint8>& Bytes)
{
    uint8 Digest[20];FSHA1::HashBuffer(Bytes.GetData(),Bytes.Num(),Digest);
    return BytesToHex(Digest,20).ToLower();
}
bool D55Json(const TSharedRef<FJsonObject>& Object,const FString& Path)
{
    FString Text;FJsonSerializer::Serialize(Object,TJsonWriterFactory<>::Create(&Text));
    return FFileHelper::SaveStringToFile(Text,*Path,FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
}
TArray<int32> D55Raw(fd2::SourceRuntimeContext& Source,uint32 Base,int32 Count)
{
    TArray<int32> Result;Result.Reserve(Count*80);
    for(int32 I=0;I<Count*80;++I)
    {
        uint32 Value=0;
        Result.Add(Source.ReadMemory(Base+I,1,Value)==fd2::VmMemoryResult::Handled?static_cast<int32>(Value):-1);
    }
    return Result;
}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFd2D55ReviewFixtureTest,"Fd2.Dos.D55ReviewFixtures",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FFd2D55ReviewFixtureTest::RunTest(const FString&)
{
    const FString Input=FPaths::ProjectDir()/TEXT("work/field-review24/results/b24-after-intro.fd2");
    const FString Output=FPaths::ProjectDir()/TEXT("work/d55-review30/results");
    FFd2DosAssets Assets;fd2::Database Data;FString Error,Text;TSharedPtr<FJsonObject> Base;TArray<uint8> OriginalBytes;
    if(!Assets.Load(FPaths::ProjectContentDir()/TEXT("Dos"),Error) || !FFd2DosDatabase::Build(Assets.Data(),Data,Error) ||
       !FFileHelper::LoadFileToArray(OriginalBytes,*Input) || !FFileHelper::LoadFileToString(Text,*Input) ||
       !FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text),Base) || !Base)
    {AddError(Error.IsEmpty()?TEXT("The original B24 after-intro fixture is missing"):Error);return false;}
    if(!TestEqual(TEXT("Pinned prior actual B24 fixture is the declared input"),D55Hash(OriginalBytes),FString(TEXT("e3f920809b63d21a17b1fd86854498a57e9197cb"))))return false;
    int32 OriginalAnimationGroups=0;
    for(const auto& Value:Assets.Data()->GetArrayField(TEXT("animations")))
    {
        const auto Animation=Value->AsObject();const int32 Id=Animation->GetIntegerField(TEXT("id"));
        if(Id<312 || Id>314)continue;
        if(!TestEqual(TEXT("Guardian animation group retains original form104"),Animation->GetIntegerField(TEXT("appearance")),104))return false;
        for(const auto& FrameValue:Animation->GetArrayField(TEXT("frames")))
            if(!TestNotNull(TEXT("Every actual guardian FIGANI frame exists"),Assets.Image(FrameValue->AsObject()->GetStringField(TEXT("image_key")))))return false;
        ++OriginalAnimationGroups;
    }
    if(!TestEqual(TEXT("Only original FIGANI312/313/314 provide the guardian"),OriginalAnimationGroups,3))return false;
    TArray<uint8> CoreBytes;
    if(!FBase64::Decode(Base->GetStringField(TEXT("core")),CoreBytes))return false;
    const auto Ok=[this](fd2::CommandResult Result)
    {if(!Result.ok)AddError(UTF8_TO_TCHAR(Result.message.c_str()));return Result.ok;};
    IFileManager::Get().MakeDirectory(*Output,true);TArray<TSharedPtr<FJsonValue>> Reports;
    for(int32 Branch=0;Branch<2;++Branch)
    {
        fd2::Game Game;FFd2DosStory Story;
        if(!Ok(Game.LoadDatabase(Data)) || !Ok(Game.Deserialize(std::string_view(reinterpret_cast<const char*>(CoreBytes.GetData()),CoreBytes.Num()))) ||
           !Story.Initialize(Assets.Data(),Game,Error) || !Story.RestoreRuntimeState(Base->GetStringField(TEXT("source_context")),Base->GetStringField(TEXT("source_vm")),Error))
        {AddError(Error);return false;}
        auto* Source=Story.SourceRuntime();if(!Source){AddError(TEXT("Missing original B24 source owner"));return false;}
        const auto* BeforeSol=Game.FindUnit(fd2::RuntimeSlot(0));const auto* BeforeGuard=Game.FindUnit(fd2::RuntimeSlot(17));
        if(!TestTrue(TEXT("Original B24 runtime domains are intact"),BeforeSol && BeforeGuard &&
            BeforeSol->sourceIdentityByte8==0 && BeforeSol->form.value==0 && BeforeGuard->form.value==104 &&
            BeforeGuard->cell==fd2::Cell{10,0} && BeforeGuard->hp==1280 && BeforeGuard->maxHp==1280 &&
            BeforeGuard->attack==670 && BeforeGuard->defense==420 && Source->State().field==fd2::MapId(24) &&
            Game.State().chapter==fd2::ChapterId(25) && Game.State().phase==fd2::Camp::Friend &&
            Game.State().sourcePhaseStage==fd2::SourcePhaseStage::None && !Game.HasPendingAction()))return false;
        const auto BeforeUnits=D55Raw(*Source,fd2::SourceRuntimeContext::UnitBuffer,Game.State().units.size());
        const auto BeforeParty=D55Raw(*Source,fd2::SourceRuntimeContext::PartyBuffer,Game.State().party.size());
        const auto OriginalCells=Source->State().cells,OriginalControl=Source->State().control;
        const auto OriginalFlags=Source->State().flags;const auto Rng=Game.State().rng;
        const auto Write=[&](uint32 Address,uint32 Width,uint32 Value)
        {
            if(Source->WriteMemory(Address,Width,Value)==fd2::VmMemoryResult::Handled)return true;
            AddError(FString::Printf(TEXT("Declared D55 fixture write is unbound at0x%X/%u"),Address,Width));return false;
        };
        // Only bytes written by original E9ED0,39 level gains,18E98 and227D1.
        // This keeps Sol's original identity/form/growth and FDICON cache0.
        // Source generator seed1 is separate from the unchanged B24 live RNG.
        for(const auto& Pair:D55OriginalSol40)
            for(uint32 Address:{fd2::SourceRuntimeContext::UnitBuffer,fd2::SourceRuntimeContext::PartyBuffer})
                if(!Write(Address+Pair.first,1,Pair.second))return false;
        if(!Write(fd2::SourceRuntimeContext::UnitBuffer,2,10|(2<<8)))return false;
        // Only the death-branch review reduces current guard HP. Its real
        // maximum, stats, form, source identity, flags and cache are retained.
        if(Branch && !Write(fd2::SourceRuntimeContext::UnitBuffer+17*80+0x40,2,1))return false;
        const auto* Sol=Game.FindUnit(fd2::RuntimeSlot(0));const auto* Guard=Game.FindUnit(fd2::RuntimeSlot(17));
        if(!TestTrue(TEXT("Source-derived Sol40 keeps actual equipment and sufficient stats"),Sol && Sol->form.value==0 &&
            Sol->sourceIdentityByte8==0 && Sol->level==40 && Sol->hp==411 && Sol->maxHp==411 &&
            Sol->attack==578 && Sol->defense==379 && Sol->hit==200 && Sol->evade==90 &&
            Sol->inventory[0].item==fd2::ItemId(10) && Sol->inventory[1].item==fd2::ItemId(143) &&
            Sol->inventory[2].item==fd2::ItemId(192) && Sol->inventory[3].Empty()))return false;
        for(int32 Item:{10,143})
        {
            const auto* Definition=Game.FindItem(fd2::ItemId(Item));const auto& Types=Data.equipTypes[Sol->job];
            if(!TestTrue(TEXT("Both declared equipment types are source-allowed for Sol"),Definition &&
                std::find(Types.begin(),Types.end(),Definition->type)!=Types.end()))return false;
        }
        if(!TestEqual(TEXT("Guardian uses the actual form104 field cache"),Story.SourceFieldIconResource(17),104) ||
           !TestEqual(TEXT("Sol still uses actual form0 cache"),Story.SourceFieldIconResource(0),0))return false;
        const auto AfterUnits=D55Raw(*Source,fd2::SourceRuntimeContext::UnitBuffer,Game.State().units.size());
        const auto AfterParty=D55Raw(*Source,fd2::SourceRuntimeContext::PartyBuffer,Game.State().party.size());
        for(int32 I=80;I<AfterUnits.Num();++I)
        {
            if(Branch && (I==17*80+0x40 || I==17*80+0x41))continue;
            if(!TestEqual(TEXT("All other active bytes and unknown-byte states are preserved"),AfterUnits[I],BeforeUnits[I]))return false;
        }
        for(int32 I=80;I<AfterParty.Num();++I)
            if(!TestEqual(TEXT("Other persistent records are unchanged"),AfterParty[I],BeforeParty[I]))return false;
        if(!TestEqual(TEXT("Unknown named heap byte34 remains unknown"),AfterUnits[0x34],BeforeUnits[0x34]) ||
           !TestEqual(TEXT("Review preparation does not consume or replace live RNG"),Game.State().rng,Rng) ||
           !TestTrue(TEXT("Original field cells, control and flags are not rewritten"),Source->State().cells==OriginalCells &&
                Source->State().control==OriginalControl && Source->State().flags==OriginalFlags))return false;
        uint32 Width=0;if(!Ok(Source->ReadGlobal(0x3ac1,4,Width)))return false;
        const size_t Trigger=4+4*(Width+10),Sword=4+4*10;
        const auto& Cells=Source->State().cells;
        if(!TestTrue(TEXT("1118C binds action-end cell10,1 to D55; sword remains on10,0"),
            Cells[Trigger]==66 && (Cells[Trigger+2]&31)==1 && OriginalControl[0x33]==55 && OriginalControl[0x34]==1 &&
            Cells[Sword]==48 && (Cells[Sword+2]&31)==0 && OriginalFlags[0]==0))return false;
        const auto Movement=Game.Movement(fd2::RuntimeSlot(0));
        const auto Destination=std::find_if(Movement.begin(),Movement.end(),[](const fd2::ReachableCell& Cell){return Cell.cell==fd2::Cell{10,1};});
        if(!TestTrue(TEXT("Normal movement offers the actual adjacent event cell"),Destination!=Movement.end() &&
            Destination->canStop && Destination->path==std::vector<fd2::Cell>{{10,2},{10,1}}))return false;
        const auto Occupied=std::find_if(Movement.begin(),Movement.end(),[](const fd2::ReachableCell& Cell){return Cell.cell==fd2::Cell{10,0};});
        if(!TestTrue(TEXT("Guardian's sword cell is not a legal player stop"),Occupied==Movement.end() || !Occupied->canStop))return false;
        Story.SyncFieldPresentation(FIntPoint(5,0),FIntPoint(10,2));
        FString SourceSave,MachineSave;
        if(!Story.SaveRuntimeState(SourceSave,MachineSave,Error) || !Story.ValidateRuntimeState(Game,SourceSave,MachineSave,Error))
        {AddError(Error);return false;}
        const auto SavedCore=Game.Serialize();fd2::Game Restored;FFd2DosStory RestoredStory;
        if(!Ok(Restored.LoadDatabase(Data)) || !Ok(Restored.Deserialize(SavedCore)) ||
            !RestoredStory.Initialize(Assets.Data(),Restored,Error) || !RestoredStory.RestoreRuntimeState(SourceSave,MachineSave,Error))
        {AddError(Error);return false;}
        FString RoundSource,RoundMachine;
        if(!RestoredStory.SaveRuntimeState(RoundSource,RoundMachine,Error))
        {AddError(Error);return false;}
        if(!TestTrue(TEXT("Strict whole checkpoint roundtrip preserves all three source domains"),Restored.Serialize()==SavedCore &&
            RoundSource==SourceSave && RoundMachine==MachineSave) ||
           !TestEqual(TEXT("Strict restore retains guardian form104 cache"),RestoredStory.SourceFieldIconResource(17),104))return false;
        auto Row=MakeShared<FJsonObject>();Row->Values=Base->Values;
        Row->SetStringField(TEXT("core"),FBase64::Encode(reinterpret_cast<const uint8*>(SavedCore.data()),SavedCore.size()));
        Row->SetStringField(TEXT("source_context"),SourceSave);Row->SetStringField(TEXT("source_vm"),MachineSave);
        Row->SetNumberField(TEXT("camera_x"),120);Row->SetNumberField(TEXT("camera_y"),0);
        Row->SetNumberField(TEXT("cursor_x"),10);Row->SetNumberField(TEXT("cursor_y"),2);
        Row->SetStringField(TEXT("qa_case"),Branch?TEXT("d55_guard_death"):TEXT("d55_guard_survival"));
        Row->SetStringField(TEXT("qa_provenance"),TEXT("CONSTRUCTED REVIEW INPUT: unchanged actual source B24 after-intro fixture; Sol runtime0/identity0/form0 imports only actual E9ED0 +39 original XP100 grants(seed1) + source-allowed sword10/armor143 +18E98/227D1 known bytes. Sol40 HP411/AP578/DP379; move origin explicitly10,2. Live campaign RNG and all other source facts stay unchanged. Death variant additionally declares guardian current HP1; survival variant retains1280. No natural recruitment, XP, equipment acquisition or campaign completion is claimed."));
        Row->SetNumberField(TEXT("qa_rng_before"),Rng);Row->SetNumberField(TEXT("qa_guard_hp_before"),Guard->hp);
        const FString Name=Branch?TEXT("d55-guard-defeated.fd2"):TEXT("d55-guard-survives.fd2");
        if(!D55Json(Row,Output/Name))return false;
        auto Report=MakeShared<FJsonObject>();Report->SetStringField(TEXT("file"),Name);
        Report->SetNumberField(TEXT("sol_level"),Sol->level);Report->SetNumberField(TEXT("sol_hp"),Sol->hp);
        Report->SetNumberField(TEXT("sol_attack"),Sol->attack);Report->SetNumberField(TEXT("sol_defense"),Sol->defense);
        Report->SetNumberField(TEXT("guard_hp"),Guard->hp);Report->SetNumberField(TEXT("live_rng"),Rng);
        Report->SetBoolField(TEXT("strict_roundtrip"),true);Reports.Add(MakeShared<FJsonValueObject>(Report));
    }
    TArray<uint8> AfterInput;if(!FFileHelper::LoadFileToArray(AfterInput,*Input) ||
        !TestTrue(TEXT("Original B24 checkpoint file is unchanged"),AfterInput==OriginalBytes))return false;
    auto Report=MakeShared<FJsonObject>();Report->SetArrayField(TEXT("fixtures"),Reports);
    Report->SetBoolField(TEXT("passed"),!HasAnyErrors());
    Report->SetStringField(TEXT("scope"),TEXT("Strict review checkpoint generator; the complete original D55 visible path must still run by normal UE input."));
    return D55Json(Report,Output/TEXT("fixture-results.json")) && !HasAnyErrors();
}
#endif
