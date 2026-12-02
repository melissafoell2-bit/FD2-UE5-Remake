#if WITH_DEV_AUTOMATION_TESTS
#include "Fd2DosAssets.h"
#include "Fd2DosDatabase.h"
#include "Fd2DosStory.h"
#include "Misc/AutomationTest.h"
#include "Misc/Base64.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Serialization/JsonSerializer.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFd2PlayerTargetReviewFixtures,"Fd2.Dos.PlayerTargetReviewFixtures",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FFd2PlayerTargetReviewFixtures::RunTest(const FString&)
{
    FFd2DosAssets Assets;fd2::Database Data;FString Error,Text;TSharedPtr<FJsonObject> Base;
    if(!Assets.Load(FPaths::ProjectContentDir()/TEXT("Dos"),Error) || !FFd2DosDatabase::Build(Assets.Data(),Data,Error) ||
       !FFileHelper::LoadFileToString(Text,*(FPaths::ProjectDir()/TEXT("Tests/Core/Fixtures/chapter2-spell0-precast.fd2"))) ||
       !FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text),Base) || !Base)
    {AddError(Error.IsEmpty()?TEXT("Missing legal B1T4 checkpoint"):Error);return false;}
    TArray<uint8> Bytes;if(!FBase64::Decode(Base->GetStringField(TEXT("core")),Bytes))return false;
    for(const int32 Spell:{2,6,10,30,33})
    {
        fd2::Game Game;FFd2DosStory Story;
        if(!Game.LoadDatabase(Data) || !Game.Deserialize(std::string_view(reinterpret_cast<const char*>(Bytes.GetData()),Bytes.Num())) ||
           !Story.Initialize(Assets.Data(),Game,Error) ||
           !Story.RestoreRuntimeState(Base->GetStringField(TEXT("source_context")),Base->GetStringField(TEXT("source_vm")),Error))
        {AddError(Error);return false;}
        auto* Context=Story.SourceRuntime();if(!Context)return false;
        const auto BeforeRng=Game.State().rng;const int32 BeforeIcon=Story.SourceFieldIconResource(0);
        auto Write=[&](uint32 Offset,uint32 Width,uint32 Value)
        {return Context->WriteMemory(fd2::SourceRuntimeContext::UnitBuffer+Offset,Width,Value)==fd2::VmMemoryResult::Handled;};
        if(!Write(0x44,2,200) || !Write(0x46,2,200))return false;
        for(int32 I=0;I<5;++I)if(!Write(0x1a+I,1,((std::uint64_t{1}<<Spell)>>(I*8))&255))return false;
        if(!TestTrue(TEXT("Declared source spell is available without a form change"),Game.CanCast(fd2::RuntimeSlot(0),fd2::SpellId(Spell))) ||
           !TestEqual(TEXT("Spell availability does not change icon cache"),Story.SourceFieldIconResource(0),BeforeIcon) ||
           !TestEqual(TEXT("Review input consumes no shared RNG"),Game.State().rng,BeforeRng))return false;
        FString Context64,Machine64;
        if(!Story.SaveRuntimeState(Context64,Machine64,Error) || !Story.ValidateRuntimeState(Game,Context64,Machine64,Error))
        {AddError(Error);return false;}
        const auto Core=Game.Serialize();auto Row=MakeShared<FJsonObject>();Row->Values=Base->Values;
        Row->SetStringField(TEXT("core"),FBase64::Encode(reinterpret_cast<const uint8*>(Core.data()),Core.size()));
        Row->SetStringField(TEXT("source_context"),Context64);Row->SetStringField(TEXT("source_vm"),Machine64);
        Row->SetStringField(TEXT("qa_provenance"),FString::Printf(TEXT("SYNTHETIC REVIEW ONLY on legal B1T4: slot0 source spell mask contains only spell%d; current/max MP200. Identity, form, cached icon, positions, HP, inventory, flags and RNG unchanged. No natural learning or campaign completion claimed."),Spell));
        Row->SetNumberField(TEXT("qa_spell"),Spell);
        FString Json;FJsonSerializer::Serialize(Row,TJsonWriterFactory<>::Create(&Json));
        if(!FFileHelper::SaveStringToFile(Json,*(FPaths::ProjectSavedDir()/FString::Printf(TEXT("Checks/player25-review-spell%d.fd2"),Spell)),FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM))return false;
    }
    return true;
}
#endif
