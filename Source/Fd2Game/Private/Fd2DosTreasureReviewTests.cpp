#if WITH_DEV_AUTOMATION_TESTS
#include "Fd2DosAssets.h"
#include "Fd2DosDatabase.h"
#include "Fd2DosMenus.h"
#include "Fd2DosStory.h"
#include "Fd2SourceRuntime.h"
#include "Misc/AutomationTest.h"
#include "Misc/Base64.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "Serialization/JsonSerializer.h"

// Component setup only. Real chapter-one treasure cells, their actual contents,
// and original Wait/treasure callers remain unchanged. Never a player save.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFd2TreasureReviewFixtures,"Fd2.Dos.TreasureReviewFixtures",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FFd2TreasureReviewFixtures::RunTest(const FString&)
{
    FFd2DosAssets Assets;FString Error,Text,Input=FPaths::ProjectDir()/TEXT("work/review89-natural-chapter1/before-action001.fd2");
    FParse::Value(FCommandLine::Get(),TEXT("TreasureFixtureBase="),Input);
    TSharedPtr<FJsonObject> Base;fd2::Database Data;
    if(!Assets.Load(FPaths::ProjectContentDir()/TEXT("Dos"),Error)||!FFd2DosDatabase::Build(Assets.Data(),Data,Error)||
       !FFileHelper::LoadFileToString(Text,*Input)||!FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text),Base)||!Base)
    {AddError(Error.IsEmpty()?TEXT("Missing ordinary natural chapter-one checkpoint"):Error);return false;}
    TArray<uint8> Bytes;if(!FBase64::Decode(Base->GetStringField(TEXT("core")),Bytes))return false;
    for(const FString Kind:{TEXT("item"),TEXT("full"),TEXT("gold"),TEXT("hidden")})
    {
        fd2::Game Game;FFd2DosStory Story;
        const auto Ok=[this](fd2::CommandResult R){if(!R.ok)AddError(UTF8_TO_TCHAR(R.message.c_str()));return R.ok;};
        if(!Ok(Game.LoadDatabase(Data))||!Ok(Game.Deserialize(std::string_view(reinterpret_cast<const char*>(Bytes.GetData()),Bytes.Num())))||
           !Story.Initialize(Assets.Data(),Game,Error)||!Story.RestoreRuntimeState(Base->GetStringField(TEXT("source_context")),Base->GetStringField(TEXT("source_vm")),Error))
        {if(!Error.IsEmpty())AddError(Error);return false;}
        auto* Context=Story.SourceRuntime();const auto* Original=Game.FindUnit(fd2::RuntimeSlot(0));
        if(!Context||!Original||!TestEqual(TEXT("First natural chapter"),Game.State().chapter.value,1)||
           !TestEqual(TEXT("Original Saul remains friendly"),int32(Original->camp),0))return false;
        const auto Previous=*Original;const auto Rng=Game.State().rng;
        auto Write=[&](uint32 Offset,int32 Width,uint32 Value){return TestTrue(TEXT("Explicit source fixture write"),Context->WriteMemory(fd2::SourceRuntimeContext::UnitBuffer+Offset,Width,Value)==fd2::VmMemoryResult::Handled);};
        const int32 X=Kind==TEXT("gold")?3:Kind==TEXT("hidden")?0:7,Y=Kind==TEXT("gold")?12:Kind==TEXT("hidden")?10:13;
        if(!Write(0,1,X)||!Write(1,1,Y))return false;
        if(Kind==TEXT("full"))for(int32 I=0;I<8;++I)if(Previous.inventory[I].Empty()&&!Write(0xa+I*2,2,192u<<8))return false;
        TestEqual(TEXT("Declared setup consumes no rule RNG"),Game.State().rng,Rng);
        TestEqual(TEXT("Declared setup preserves cached attack"),Game.FindUnit(fd2::RuntimeSlot(0))->attack,Previous.attack);
        TestEqual(TEXT("Declared setup preserves current HP"),Game.FindUnit(fd2::RuntimeSlot(0))->hp,Previous.hp);
        const auto Core=Game.Serialize();FString State,Machine;
        if(!Story.SaveRuntimeState(State,Machine,Error)||!Story.ValidateRuntimeState(Game,State,Machine,Error)){AddError(Error);return false;}
        FFd2DosMenus Menus;FFd2MenuCallbacks Callbacks;
        Callbacks.DrawTokens=[](FFd2IndexedCanvas&,const TArray<int32>&,int32,int32,int32,uint8,int32,bool){};
        if(!Menus.Initialize(Assets,Game,Callbacks,Error)){AddError(Error);return false;}
        for(int32 Index=0;Index<8;++Index)
        {
            const auto View=Menus.TreasureInventoryJson(*Game.FindUnit(fd2::RuntimeSlot(0)),Index);
            TestEqual(TEXT("View retains real source inventory slot"),View->GetIntegerField(TEXT("selected")),Index);
            TestEqual(TEXT("View retains eight inventory entries"),View->GetArrayField(TEXT("rows")).Num(),8);
        }
        TestTrue(TEXT("Reading inventory UI never opens a source menu"),!Menus.Active());
        TestTrue(TEXT("Reading inventory UI never mutates rules or RNG"),Game.Serialize()==Core);
        auto Row=MakeShared<FJsonObject>();Row->Values=Base->Values;
        Row->SetStringField(TEXT("core"),FBase64::Encode(reinterpret_cast<const uint8*>(Core.data()),Core.size()));
        Row->SetStringField(TEXT("source_context"),State);Row->SetStringField(TEXT("source_vm"),Machine);
        Row->SetNumberField(TEXT("cursor_x"),X);Row->SetNumberField(TEXT("cursor_y"),Y);
        Row->SetStringField(TEXT("qa_case"),Kind);
        Row->SetStringField(TEXT("qa_provenance"),TEXT("SYNTHETIC COMPONENT INPUT: copied ordinary natural first-control save; only Saul's cell is placed on an actual original chapter-one treasure. Full case fills empty inventory entries with unequipped original herbs. No treasure, gold, damage, flags or RNG outcome is supplied. Enemy identities and camps unchanged. Not natural campaign acceptance."));
        FString Json;FJsonSerializer::Serialize(Row,TJsonWriterFactory<>::Create(&Json));
        if(!FFileHelper::SaveStringToFile(Json,*(FPaths::ProjectSavedDir()/FString::Printf(TEXT("Checks/treasure89-%s.fd2"),*Kind)),FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM))return false;
    }
    return true;
}
#endif
