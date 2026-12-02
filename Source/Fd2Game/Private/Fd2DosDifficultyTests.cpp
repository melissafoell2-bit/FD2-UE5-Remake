#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "Misc/Paths.h"
#include "Misc/FileHelper.h"
#include "Misc/Base64.h"
#include "Serialization/JsonSerializer.h"
#include "Fd2DosAssets.h"
#include "Fd2DosDatabase.h"
#include "Fd2DosTown.h"
#include "Fd2DosStory.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFd2DifficultyRulesTest,"Fd2.Dos.DifficultyRules",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FFd2DifficultyRulesTest::RunTest(const FString&)
{
    FFd2DosAssets Assets;fd2::Database Database;FString Error;
    if(!Assets.Load(FPaths::ProjectContentDir()/TEXT("Dos"),Error)||!FFd2DosDatabase::Build(Assets.Data(),Database,Error)){AddError(Error);return false;}
    const auto Expect=[this](fd2::CommandResult R){if(!R.ok)AddError(UTF8_TO_TCHAR(R.message.c_str()));return R.ok;};
    for(const auto Mode:{fd2::Difficulty::Normal,fd2::Difficulty::Beginner,fd2::Difficulty::Easy}){
        fd2::Game Game;if(!Expect(Game.LoadDatabase(Database))||!Expect(Game.NewGame(0,fd2::ChapterId(1),Mode)))return false;
        Game.CompleteNewGameInitialization();Game.CompleteNewGameInitialization();
        TestEqual(TEXT("one startup grant"),Game.State().gold,Mode==fd2::Difficulty::Easy?200000:0);
        const auto* Hero=Game.FindUnit(fd2::RuntimeSlot(0));
        if(!TestNotNull(TEXT("initial friendly recipient"),Hero))return false;
        TestEqual(TEXT("mode XP multiplier"),Game.ExperienceReward(*Hero,33),fd2::Number(Mode==fd2::Difficulty::Easy?495:Mode==fd2::Difficulty::Beginner?99:33));
        TestEqual(TEXT("only Easy changes money"),Game.GoldReward(17),Mode==fd2::Difficulty::Easy?255:17);
        TestEqual(TEXT("only Easy unlocks progression"),Hero->unrestrictedProgression,Mode==fd2::Difficulty::Easy);
        fd2::Game Roundtrip;if(!Expect(Roundtrip.LoadDatabase(Database))||!Expect(Roundtrip.Deserialize(Game.Serialize())))return false;
        TestEqual(TEXT("all three mode identities survive save/load"),static_cast<int32>(Roundtrip.State().difficulty),static_cast<int32>(Mode));
        FFd2DosTown Town;Town.Game=&Game;Town.Shop=Assets.Data()->GetArrayField(TEXT("shops"))[0]->AsObject();
        for(const int32 Option:{1,3}){
            Town.TownOption=Option;Town.OpenStock();
            const auto Original=Town.Shop->GetArrayField(Option==1?TEXT("equipment_shop"):TEXT("item_shop"));
            for(const auto& Id:Original)TestTrue(TEXT("original first-shop stock retained"),Town.Choices.Contains(static_cast<int32>(Id->AsNumber())));
            if(Mode==fd2::Difficulty::Easy){
                if(Option==1)for(int32 Id:fd2::EasyEquipment)TestTrue(TEXT("weapon and armor additions visible in first stock"),Town.Choices.Contains(Id));
                else
                {
                    for(int32 Id:fd2::EasyPromotionItems)TestTrue(TEXT("promotion additions visible in first stock"),Town.Choices.Contains(Id));
                    TestTrue(TEXT("Wind Feather96 available from the first Easy item shop"),Town.Choices.Contains(96));
                    TestTrue(TEXT("Experience pill215 available from first Easy item shop"),Town.Choices.Contains(fd2::EasyExperiencePillId));
                }
            }else TestEqual(TEXT("Normal stock exactly original"),Town.Choices.Num(),Original.Num());
            TSet<int32> Unique(Town.Choices);TestEqual(TEXT("stock deduplicated"),Unique.Num(),Town.Choices.Num());
        }
        for(const auto& Shop:Assets.Data()->GetArrayField(TEXT("shops"))){
            Town.Shop=Shop->AsObject();
            for(int32 Option:{1,3,5}){
                Town.TownOption=Option;Town.OpenStock();
                const TCHAR* Key=Option==1?TEXT("equipment_shop"):Option==3?TEXT("item_shop"):TEXT("secret_shop");
                const auto Original=Town.Shop->GetArrayField(Key);
                if(Mode!=fd2::Difficulty::Easy){
                    TestEqual(TEXT("all Beginner/Normal shop sizes original"),Town.Choices.Num(),Original.Num());
                    for(int32 I=0;I<FMath::Min(Town.Choices.Num(),Original.Num());++I)
                        TestEqual(TEXT("all Beginner/Normal shop IDs and order original"),Town.Choices[I],static_cast<int32>(Original[I]->AsNumber()));
                }
                if(Option==3){
                    TestEqual(TEXT("experience pill only in Easy"),Town.Choices.Contains(fd2::EasyExperiencePillId),Mode==fd2::Difficulty::Easy);
                    TestEqual(TEXT("running pill only in Easy"),Town.Choices.Contains(fd2::EasyRunningPillId),Mode==fd2::Difficulty::Easy);
                }
            }
        }
        const auto* Pill=Game.FindItem(fd2::ItemId(fd2::EasyExperiencePillId));
        if(!TestNotNull(TEXT("separate extension preserves all215 DOS items"),Pill))return false;
        TestEqual(TEXT("pill costs10"),Pill->price,10);TestEqual(TEXT("pill grants20000"),Pill->effectAmount,20000);
        const auto* Running=Game.FindItem(fd2::ItemId(fd2::EasyRunningPillId));
        if(!TestNotNull(TEXT("independent running pill216"),Running))return false;
        TestEqual(TEXT("running price10"),Running->price,10);TestEqual(TEXT("running movement10"),Running->effectAmount,10);
        TestEqual(TEXT("running zero distance"),Running->useDistance,0);TestEqual(TEXT("running independent effect26"),Running->effectKind,26);
        Town.TownOption=5;Town.OpenStock();TestEqual(TEXT("secret stock unchanged"),Town.Choices.Num(),Town.Shop->GetArrayField(TEXT("secret_shop")).Num());
        int32 Total=0;for(int32 Id:fd2::EasyEquipment){const auto* Item=Game.FindItem(fd2::ItemId(Id));if(!TestNotNull(TEXT("actual equipment record"),Item))return false;Total+=Item->price;}
        for(int32 Id:fd2::EasyPromotionItems){const auto* Item=Game.FindItem(fd2::ItemId(Id));if(!TestNotNull(TEXT("actual promotion item record"),Item))return false;Total+=Item->price;}
        const auto* Feather=Game.FindItem(fd2::ItemId(96));if(!TestNotNull(TEXT("original Wind Feather"),Feather))return false;
        TestEqual(TEXT("Wind Feather keeps original20000 price"),Feather->price,20000);
        TestEqual(TEXT("Wind Feather keeps original effect19"),Feather->effectKind,19);
        TestEqual(TEXT("Wind Feather keeps original amount1"),Feather->effectAmount,1);
        TestEqual(TEXT("all23 additions use source prices"),Total+Feather->price,196116);
    }
    // Production checkpoint10 from the prior release must stay Normal.
    const auto LoadDocument=[&](const FString& Path,TSharedPtr<FJsonObject>& Document){FString Text;return FFileHelper::LoadFileToString(Text,*Path)&&FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text),Document)&&Document.IsValid();};
    TSharedPtr<FJsonObject> Document;
    if(!TestTrue(TEXT("real previous checkpoint present"),LoadDocument(FPaths::ProjectSavedDir()/TEXT("Checks/chapter1-fresh-source53.fd2"),Document)))return false;
    TArray<uint8> Bytes;if(!TestTrue(TEXT("previous Core bytes decode"),FBase64::Decode(Document->GetStringField(TEXT("core")),Bytes)))return false;
    fd2::Game Loaded;if(!Expect(Loaded.LoadDatabase(Database))||!Expect(Loaded.Deserialize(std::string_view(reinterpret_cast<const char*>(Bytes.GetData()),Bytes.Num()))))return false;
    TestFalse(TEXT("real Core10 migrates to Normal"),Loaded.IsEasy());TestFalse(TEXT("old save never receives Easy money"),Loaded.State().easyStartingGoldGranted);
    if(!TestTrue(TEXT("real Easy B0 checkpoint present"),LoadDocument(FPaths::ProjectSavedDir()/TEXT("Checks/chapter1-fresh-easy54.fd2"),Document)))return false;
    if(!FBase64::Decode(Document->GetStringField(TEXT("core")),Bytes)||!Expect(Loaded.Deserialize(std::string_view(reinterpret_cast<const char*>(Bytes.GetData()),Bytes.Num()))))return false;
    TestTrue(TEXT("real menu mode persists"),Loaded.IsEasy());TestEqual(TEXT("real B0 gives startup money once"),Loaded.State().gold,200000);
    Loaded.CompleteNewGameInitialization();TestEqual(TEXT("load does not regrant"),Loaded.State().gold,200000);
    FFd2DosStory Story;if(!Story.Initialize(Assets.Data(),Loaded,Error)){AddError(Error);return false;}
    if(!Story.RestoreRuntimeState(Document->GetStringField(TEXT("source_context")),Document->GetStringField(TEXT("source_vm")),Error)){AddError(Error);return false;}
    auto* Context=Story.SourceRuntime();if(!TestNotNull(TEXT("production source stat owner"),Context))return false;
    for(uint32 Base:{fd2::SourceRuntimeContext::UnitBuffer,fd2::SourceRuntimeContext::PartyBuffer}){
        TestTrue(TEXT("extended fixture level"),Context->WriteProgressionNumber(Base+0x21,1,10000));
        for(const auto& Pair:std::initializer_list<std::pair<uint32,fd2::Number>>{{0x37,fd2::Number{1}<<33},{0x48,(fd2::Number{1}<<33)+400},{0x39,90000},{0x4a,90300},{0x40,(fd2::Number{1}<<34)-1},{0x42,fd2::Number{1}<<34},{0x44,5000000000LL},{0x46,6000000000LL}})
            TestTrue(TEXT("extended fixture stat"),Context->WriteProgressionNumber(Base+Pair.first,2,Pair.second));
    }
    const auto Core=Loaded.Serialize();Document->SetStringField(TEXT("core"),FBase64::Encode(reinterpret_cast<const uint8*>(Core.data()),Core.size()));
    Document->SetStringField(TEXT("review_scope"),TEXT("Synthetic high-level visual fixture derived from real Easy B0. Not naturally earned levels."));
    FString Text;FJsonSerializer::Serialize(Document.ToSharedRef(),TJsonWriterFactory<>::Create(&Text));
    TestTrue(TEXT("explicit high-stat visual fixture"),FFileHelper::SaveStringToFile(Text,*(FPaths::ProjectDir()/TEXT("work/difficulty54/high-stat-visual.fd2"))));
    return true;
}
#endif
