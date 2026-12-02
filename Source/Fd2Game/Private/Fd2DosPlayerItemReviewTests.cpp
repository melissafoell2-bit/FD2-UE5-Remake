#if WITH_DEV_AUTOMATION_TESTS
#include "Fd2DosAssets.h"
#include "Fd2DosDatabase.h"
#include "Fd2DosStory.h"
#include "Fd2SourceRuntime.h"
#include "Misc/AutomationTest.h"
#include "Misc/Base64.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Serialization/JsonSerializer.h"

// Explicit review inputs for actual GI/menu/RHI checks. No production save
// slot is written by this test; the original checkpoint remains untouched.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFd2PlayerItemReviewFixtures,"Fd2.Dos.PlayerItemReviewFixtures",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FFd2PlayerItemReviewFixtures::RunTest(const FString&)
{
    FFd2DosAssets Assets;FString Error,Text;TSharedPtr<FJsonObject> Base;
    fd2::Database Data;
    if(!Assets.Load(FPaths::ProjectContentDir()/TEXT("Dos"),Error) || !FFd2DosDatabase::Build(Assets.Data(),Data,Error) ||
       !FFileHelper::LoadFileToString(Text,*(FPaths::ProjectDir()/TEXT("Tests/Core/Fixtures/chapter2-spell0-precast.fd2"))) ||
       !FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text),Base) || !Base)
    {AddError(Error.IsEmpty()?TEXT("Missing legal B1T4 review inputs"):Error);return false;}
    TArray<uint8> GameBytes;
    if(!FBase64::Decode(Base->GetStringField(TEXT("core")),GameBytes))return false;
    for(const FString Kind:{TEXT("exchange"),TEXT("teleport-spell"),TEXT("teleport-item"),TEXT("item-reward")})
    {
        fd2::Game Game;FFd2DosStory Story;
        const auto Ok=[this](fd2::CommandResult R){if(!R.ok)AddError(UTF8_TO_TCHAR(R.message.c_str()));return R.ok;};
        if(!Ok(Game.LoadDatabase(Data)) || !Ok(Game.Deserialize(std::string_view(reinterpret_cast<const char*>(GameBytes.GetData()),GameBytes.Num()))) ||
           !Story.Initialize(Assets.Data(),Game,Error) ||
           !Story.RestoreRuntimeState(Base->GetStringField(TEXT("source_context")),Base->GetStringField(TEXT("source_vm")),Error))
        {if(!Error.IsEmpty())AddError(Error);return false;}
        // Restore the unchanged legal checkpoint first. Only its original
        // party identities may establish an omitted legacy E761 icon cache.
        // Synthetic identity24 below must retain that already-owned cache.
        auto* Restored=Story.SourceRuntime();if(!Restored)return false;
        auto& Context=*Restored;
        const int32 OriginalIcon=Story.SourceFieldIconResource(0);
        const auto Rng=Game.State().rng;
        const auto Write=[&](int32 Slot,uint32 Offset,int32 Width,uint32 Value)
        {
            const bool Bound=Context.WriteMemory(fd2::SourceRuntimeContext::UnitBuffer+Slot*80+Offset,Width,Value)==fd2::VmMemoryResult::Handled;
            if(!Bound)AddError(FString::Printf(TEXT("Review source write unbound: slot%d +0x%x"),Slot,Offset));
            return Bound;
        };
        FString Facts;
        if(Kind==TEXT("exchange"))
        {
            // Keep the receiver's real equipped weapon, armor and cached stats.
            // Fill only absent slots with the original herb definition.
            const auto* Receiver=Game.FindUnit(fd2::RuntimeSlot(1));if(!Receiver)return false;
            const auto Previous=*Receiver;
            for(int32 I=0;I<8;++I)if(Previous.inventory[I].Empty() && !Write(1,0xa+I*2,2,192u<<8))return false;
            if(!TestEqual(TEXT("Fixture construction preserves receiver cached AP"),Game.FindUnit(fd2::RuntimeSlot(1))->attack,Previous.attack))return false;
            Facts=TEXT("Only slot1 empty inventory entries become unequipped item192. Receiver's real equipped items and cached stats remain. Transfer/exchange has not occurred.");
        }
        else if(Kind==TEXT("teleport-spell"))
        {
            if(!Write(0,0x44,2,100) || !Write(0,0x46,2,100))return false;
            for(int32 Byte=0;Byte<5;++Byte)if(!Write(0,0x1a+Byte,1,((std::uint64_t{1}<<23)>>(Byte*8))&255))return false;
            if(!TestTrue(TEXT("Pinned original spell23 is available in declared review input"),Game.CanCast(fd2::RuntimeSlot(0),fd2::SpellId(23))))return false;
            Facts=TEXT("Only slot0 current/max MP100 and spell23 mask are declared. Form, cached field icon, coordinates, inventories and campaign flags remain. Not natural spell learning.");
        }
        else if(Kind==TEXT("teleport-item"))
        {
            if(!Write(0,8,1,24) || !Write(0,0x44,2,100) || !Write(0,0x46,2,100) || !Write(0,0xe,2,101u<<8))return false;
            if(!TestEqual(TEXT("Synthetic identity change retains the original source icon cache"),Story.SourceFieldIconResource(0),OriginalIcon))return false;
            fd2::RuntimeSlot Recipient;
            if(!Ok(Game.ValidateTeleportItemTarget(fd2::RuntimeSlot(0),2,{16,15},Recipient)) ||
               !TestTrue(TEXT("Original item101 selector resolves adjacent player1"),Recipient==fd2::RuntimeSlot(1)))return false;
            Facts=TEXT("Only slot0 identity byte8=24, current/max MP100 and inventory slot2=item101 are declared for original19514. Form/cached field icon remain the checkpoint's Sol art; this is a caller test, not a naturally recruited identity24 visual fixture.");
        }
        else
        {
            for(int32 I=0;I<8;++I)if(!Write(0,0xa+I*2,2,static_cast<uint32>(I==2?56:192)<<8))return false;
            if(!Write(16,0x31,1,0) || !Write(16,0x32,2,192))return false;
            Facts=TEXT("Only slot0 full bag of original herbs with reusable item56 in slot2, and live enemy16's source reward record type0/item192 are declared. The enemy retains its legal HP10; damage, death, reward choice and acted return must run through production callers.");
        }
        TestEqual(TEXT("Review setup consumes no RNG"),Game.State().rng,Rng);
        const auto Core=Game.Serialize();FString State64,Machine64;
        if(!Story.SaveRuntimeState(State64,Machine64,Error) || !Story.ValidateRuntimeState(Game,State64,Machine64,Error))
        {AddError(Error);return false;}
        auto Row=MakeShared<FJsonObject>();Row->Values=Base->Values;
        Row->SetStringField(TEXT("core"),FBase64::Encode(reinterpret_cast<const uint8*>(Core.data()),Core.size()));
        Row->SetStringField(TEXT("source_context"),State64);
        Row->SetStringField(TEXT("source_vm"),Machine64);
        Row->SetStringField(TEXT("qa_provenance"),TEXT("SYNTHETIC REVIEW ONLY on legal B1T4. ")+Facts+TEXT(" No natural campaign completion is claimed."));
        Row->SetStringField(TEXT("qa_case"),Kind);
        FString Json;FJsonSerializer::Serialize(Row,TJsonWriterFactory<>::Create(&Json));
        if(!FFileHelper::SaveStringToFile(Json,*(FPaths::ProjectSavedDir()/FString::Printf(TEXT("Checks/player22-review-%s.fd2"),*Kind)),FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM))return false;
    }
    return true;
}
#endif
