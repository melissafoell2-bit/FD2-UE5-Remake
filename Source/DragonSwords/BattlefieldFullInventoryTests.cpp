#if WITH_DEV_AUTOMATION_TESTS
#include "CoreMinimal.h"
#include "Containers/Ticker.h"
#include "Dom/JsonObject.h"
#include "DragonPhaseBannerUi.h"
#include "Fd2DosDatabase.h"
#include "Fd2DosGameInstance.h"
#include "Fd2DosStory.h"
#include "Fd2SourceRuntime.h"
#include "HAL/FileManager.h"
#include "InputCoreTypes.h"
#include "Misc/AutomationTest.h"
#include "Misc/Base64.h"
#include "Misc/FileHelper.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "UObject/UObjectGlobals.h"

namespace
{
struct FFullInventoryFixtureBuilder
{
    TSharedPtr<FJsonObject> DbJson;
    TSharedPtr<FJsonObject> BaseDoc;
    fd2::Database Data;
    std::string CoreBytes;
    FString ContextBase64;
    FString VmBase64;

    bool LoadBaseCheckpoint(const FString& CheckpointPath, FString& OutError)
    {
        FString RawDb;
        if (!FFileHelper::LoadFileToString(RawDb, *(FPaths::ProjectContentDir() / TEXT("Dos/db.json"))) ||
            !FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(RawDb), DbJson) || !DbJson.IsValid())
        {
            OutError = TEXT("Failed to load Content/Dos/db.json");
            return false;
        }
        if (!FFd2DosDatabase::Build(DbJson, Data, OutError))
        {
            return false;
        }
        FString RawCkpt;
        if (!FFileHelper::LoadFileToString(RawCkpt, *CheckpointPath) ||
            !FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(RawCkpt), BaseDoc) || !BaseDoc.IsValid())
        {
            OutError = FString::Printf(TEXT("Failed to load base checkpoint: %s"), *CheckpointPath);
            return false;
        }
        TArray<uint8> DecodedCore;
        if (!FBase64::Decode(BaseDoc->GetStringField(TEXT("core")), DecodedCore))
        {
            OutError = TEXT("Failed to base64-decode checkpoint core");
            return false;
        }
        CoreBytes.assign(reinterpret_cast<const char*>(DecodedCore.GetData()), DecodedCore.Num());
        ContextBase64 = BaseDoc->GetStringField(TEXT("source_context"));
        VmBase64 = BaseDoc->GetStringField(TEXT("source_vm"));
        return true;
    }

    bool WriteFieldCheckpoint(
        const FString& SavesDir,
        int32 FieldSlotZeroBased,
        TFunctionRef<bool(fd2::Game&, FFd2DosStory&, fd2::SourceRuntimeContext&, FString&)> MutateFn,
        FString& OutError) const
    {
        fd2::Game Game;
        FFd2DosStory Story;
        if (!Game.LoadDatabase(Data).ok || !Game.Deserialize(CoreBytes) ||
            !Story.Initialize(DbJson, Game, OutError) ||
            !Story.RestoreRuntimeState(ContextBase64, VmBase64, OutError))
        {
            if (OutError.IsEmpty()) OutError = TEXT("Failed to restore base checkpoint");
            return false;
        }
        auto* Context = Story.SourceRuntime();
        if (!Context)
        {
            OutError = TEXT("Missing SourceRuntimeContext");
            return false;
        }
        if (!MutateFn(Game, Story, *Context, OutError))
        {
            return false;
        }
        const auto* Friend0 = Game.FindUnit(fd2::RuntimeSlot(0));
        const fd2::Cell Cursor = Friend0 ? Friend0->cell : fd2::Cell{7, 13};
        const auto* Map = Game.CurrentMap();
        const int32 MaxCamX = Map ? FMath::Max(0, Map->width * 24 - 312) : 0;
        const int32 MaxCamY = Map ? FMath::Max(0, Map->height * 24 - 192) : 0;
        const int32 CamX = FMath::Clamp((Cursor.x - 6) * 24, 0, MaxCamX);
        const int32 CamY = FMath::Clamp((Cursor.y - 4) * 24, 0, MaxCamY);
        Story.SyncFieldPresentation(FIntPoint(CamX / 24, CamY / 24), FIntPoint(Cursor.x, Cursor.y));

        FString NewCtx, NewVm;
        if (!Story.SaveRuntimeState(NewCtx, NewVm, OutError))
        {
            return false;
        }
        const std::string Serialized = Game.Serialize();
        auto Doc = MakeShared<FJsonObject>();
        Doc->Values = BaseDoc->Values;
        Doc->SetStringField(TEXT("core"), FBase64::Encode(reinterpret_cast<const uint8*>(Serialized.data()), Serialized.size()));
        Doc->SetNumberField(TEXT("chapter"), Game.State().chapter.value);
        Doc->SetNumberField(TEXT("turn"), Game.State().turn);
        Doc->SetBoolField(TEXT("campaign_bound"), true);
        Doc->SetStringField(TEXT("source_context"), NewCtx);
        Doc->SetStringField(TEXT("source_vm"), NewVm);
        Doc->SetNumberField(TEXT("camera_x"), CamX);
        Doc->SetNumberField(TEXT("camera_y"), CamY);
        Doc->SetNumberField(TEXT("cursor_x"), Cursor.x);
        Doc->SetNumberField(TEXT("cursor_y"), Cursor.y);
        Doc->SetStringField(TEXT("surface"), TEXT("field"));

        IFileManager::Get().MakeDirectory(*SavesDir, true);
        const FString OutPath = FPaths::Combine(SavesDir, FString::Printf(TEXT("field-checkpoint-%d.fd2"), FieldSlotZeroBased + 1));
        FString JsonText;
        FJsonSerializer::Serialize(Doc, TJsonWriterFactory<>::Create(&JsonText));
        if (!FFileHelper::SaveStringToFile(JsonText, *OutPath, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM))
        {
            OutError = TEXT("Failed to write isolated field checkpoint");
            return false;
        }
        return true;
    }
};

TSharedPtr<FJsonObject> ParseJsonObj(const FString& Raw)
{
    TSharedPtr<FJsonObject> Obj;
    FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Raw), Obj);
    return Obj;
}

TArray<int32> ReadUnitInventoryIds(const TSharedPtr<FJsonObject>& State, int32 RuntimeSlot)
{
    TArray<int32> Out;
    if (!State.IsValid() || !State->HasTypedField<EJson::Array>(TEXT("units")))
    {
        return Out;
    }
    for (const auto& V : State->GetArrayField(TEXT("units")))
    {
        const auto U = V->AsObject();
        if (U.IsValid() && U->GetIntegerField(TEXT("slot")) == RuntimeSlot)
        {
            for (const auto& IV : U->GetArrayField(TEXT("inventory")))
            {
                Out.Add(IV->AsObject()->GetIntegerField(TEXT("id")));
            }
            break;
        }
    }
    return Out;
}

TSharedPtr<FJsonObject> FindUnitJson(const TSharedPtr<FJsonObject>& State, int32 RuntimeSlot)
{
    if (!State.IsValid() || !State->HasTypedField<EJson::Array>(TEXT("units")))
    {
        return nullptr;
    }
    for (const auto& V : State->GetArrayField(TEXT("units")))
    {
        const auto U = V->AsObject();
        if (U.IsValid() && U->GetIntegerField(TEXT("slot")) == RuntimeSlot)
        {
            return U;
        }
    }
    return nullptr;
}
} // namespace

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FBattlefieldFullChestInventoryTest,
    "DragonSwords.Inventory.FullChestExchangeAndCancel",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FBattlefieldFullChestInventoryTest::RunTest(const FString&)
{
    FFullInventoryFixtureBuilder Builder;
    FString Error;
    if (!Builder.LoadBaseCheckpoint(FPaths::ProjectSavedDir() / TEXT("Checks/treasure89-item.fd2"), Error))
    {
        AddError(Error);
        return false;
    }

    const FString SavesDir = FPaths::Combine(
        FPaths::ProjectIntermediateDir(),
        FString::Printf(TEXT("FullChestTest_%s"), *FGuid::NewGuid().ToString()));

    // Keep Saul's original equipped weapon/armor in treasure89-item.fd2 (already at chest cell 7,13)
    // and fill remaining empty slots with distinct unequipped items so all 8 slots have unique IDs.
    TArray<int32> BagIds;
    if (!Builder.WriteFieldCheckpoint(SavesDir, 3, [&](fd2::Game& Game, FFd2DosStory&, fd2::SourceRuntimeContext& Ctx, FString& Why)
    {
        const auto* Orig = Game.FindUnit(fd2::RuntimeSlot(0));
        if (!Orig) { Why = TEXT("Missing slot 0"); return false; }
        const int32 Pool[] = {132, 193, 196, 206, 45, 198, 194, 195};
        int32 PoolIdx = 0;
        TSet<int32> Used;
        for (int32 I = 0; I < 8; ++I)
        {
            if (!Orig->inventory[I].Empty())
            {
                Used.Add(Orig->inventory[I].item.value);
            }
        }
        for (int32 I = 0; I < 8; ++I)
        {
            if (Orig->inventory[I].Empty())
            {
                while (PoolIdx < UE_ARRAY_COUNT(Pool) && Used.Contains(Pool[PoolIdx])) ++PoolIdx;
                const int32 FillId = Pool[PoolIdx++];
                Used.Add(FillId);
                if (Ctx.WriteMemory(fd2::SourceRuntimeContext::UnitBuffer + 0x0au + I * 2, 2, static_cast<uint32>(FillId) << 8) != fd2::VmMemoryResult::Handled)
                {
                    Why = TEXT("Failed to populate empty inventory slot");
                    return false;
                }
            }
        }
        const auto* Updated = Game.FindUnit(fd2::RuntimeSlot(0));
        BagIds.Reset();
        for (int32 I = 0; I < 8; ++I) BagIds.Add(Updated->inventory[I].item.value);
        return BagIds.Num() == 8;
    }, Error))
    {
        AddError(Error);
        return false;
    }

    auto* GI = NewObject<UFd2DosGameInstance>();
    GI->SetExternalPresentation(true);
    GI->Init();
    GI->SetSavesDirectoryOverride(SavesDir);
    GI->OnStart();
    ON_SCOPE_EXIT { GI->Shutdown(); };

    auto LoadFixture = [&]() -> bool
    {
        const auto Rep = ParseJsonObj(GI->SubmitCommandJson(TEXT("{\"action\":\"load\",\"slot\":3,\"pool\":\"field\"}")));
        return Rep.IsValid() && Rep->GetBoolField(TEXT("ok"));
    };
    auto StepTicks = [&](int32 Count, float Dt = 0.05f)
    {
        for (int32 I = 0; I < Count; ++I)
        {
            FTSTicker::GetCoreTicker().Tick(Dt);
        }
    };

    // Branch A: Decline exchange at Stage 2 (NO) -> chest remains unconsumed and all 8 items stay intact.
    if (!TestTrue(TEXT("Load full-chest fixture (Branch A)"), LoadFixture())) return false;
    StepTicks(2);
    TestTrue(TEXT("Wait on chest cell (7,13)"), ParseJsonObj(GI->SubmitCommandJson(TEXT("{\"action\":\"wait\",\"actor\":0}")))->GetBoolField(TEXT("ok")));
    StepTicks(4);
    auto State = ParseJsonObj(GI->GetDiagnosticsJson());
    auto Treasure = State->GetObjectField(TEXT("treasure"));
    TestTrue(TEXT("Chest coroutine active at Stage 0 (ConfirmOpen)"), Treasure->GetBoolField(TEXT("active")) && Treasure->GetIntegerField(TEXT("stage")) == 0);

    GI->HandleKey(EKeys::Enter); // YES -> Open chest
    StepTicks(2);
    Treasure = ParseJsonObj(GI->GetDiagnosticsJson())->GetObjectField(TEXT("treasure"));
    TestEqual(TEXT("Chest reaches Stage 1 (FoundItem)"), Treasure->GetIntegerField(TEXT("stage")), 1);
    TestEqual(TEXT("Chest content is Herb (192)"), Treasure->GetIntegerField(TEXT("content")), 192);
    TestEqual(TEXT("Chest exposes item_stat +HP"), Treasure->GetStringField(TEXT("item_stat")), FString(TEXT("+HP")));
    TestEqual(TEXT("Chest exposes item_amount 40"), Treasure->GetIntegerField(TEXT("item_amount")), 40);

    GI->HandleKey(EKeys::Enter); // Advance to Stage 2 (ConfirmExchange)
    StepTicks(2);
    Treasure = ParseJsonObj(GI->GetDiagnosticsJson())->GetObjectField(TEXT("treasure"));
    TestEqual(TEXT("Full inventory reaches Stage 2 (ConfirmExchange)"), Treasure->GetIntegerField(TEXT("stage")), 2);
    TestEqual(TEXT("ConfirmExchange message SID is 423"), Treasure->GetIntegerField(TEXT("message_sid")), 423);

    GI->HandleKey(EKeys::Right); // Select NO
    GI->HandleKey(EKeys::Enter);
    StepTicks(2);
    Treasure = ParseJsonObj(GI->GetDiagnosticsJson())->GetObjectField(TEXT("treasure"));
    TestEqual(TEXT("Declining exchange reaches Stage 4 (SID 424)"), Treasure->GetIntegerField(TEXT("message_sid")), 424);
    TestFalse(TEXT("Declined chest is not consumed"), Treasure->GetBoolField(TEXT("consumed")));
    GI->HandleKey(EKeys::Enter);
    StepTicks(4);
    State = ParseJsonObj(GI->GetDiagnosticsJson());
    TestFalse(TEXT("Treasure modal closed after declining"), State->GetObjectField(TEXT("treasure"))->GetBoolField(TEXT("active")));
    TestEqual(TEXT("All 8 original items preserved after declining"), ReadUnitInventoryIds(State, 0), BagIds);

    // Branch B: Enter Stage 3 (8-slot ChooseExchange) then cancel with Escape -> original 8 items preserved.
    if (!TestTrue(TEXT("Reload full-chest fixture (Branch B)"), LoadFixture())) return false;
    StepTicks(2);
    GI->SubmitCommandJson(TEXT("{\"action\":\"wait\",\"actor\":0}"));
    StepTicks(4);
    GI->HandleKey(EKeys::Enter); // Stage 0 -> 1
    GI->HandleKey(EKeys::Enter); // Stage 1 -> 2
    GI->HandleKey(EKeys::Enter); // Stage 2 (YES) -> Stage 3
    StepTicks(2);
    Treasure = ParseJsonObj(GI->GetDiagnosticsJson())->GetObjectField(TEXT("treasure"));
    TestEqual(TEXT("Reached Stage 3 (ChooseExchange)"), Treasure->GetIntegerField(TEXT("stage")), 3);
    TestEqual(TEXT("Inventory view has 8 rows"), Treasure->GetObjectField(TEXT("inventory_view"))->GetArrayField(TEXT("rows")).Num(), 8);

    GI->HandleKey(EKeys::Escape); // Cancel in Stage 3
    StepTicks(2);
    Treasure = ParseJsonObj(GI->GetDiagnosticsJson())->GetObjectField(TEXT("treasure"));
    TestEqual(TEXT("Escape in Stage 3 yields SID 424"), Treasure->GetIntegerField(TEXT("message_sid")), 424);
    GI->HandleKey(EKeys::Enter);
    StepTicks(4);
    State = ParseJsonObj(GI->GetDiagnosticsJson());
    TestEqual(TEXT("All 8 original items preserved after Stage 3 Escape"), ReadUnitInventoryIds(State, 0), BagIds);

    // Branch C: Enter Stage 3, select slot 3 and confirm exchange -> compacted + new item 192 at slot 7!
    if (!TestTrue(TEXT("Reload full-chest fixture (Branch C)"), LoadFixture())) return false;
    StepTicks(2);
    GI->SubmitCommandJson(TEXT("{\"action\":\"wait\",\"actor\":0}"));
    StepTicks(4);
    GI->HandleKey(EKeys::Enter); // Stage 0 -> 1
    GI->HandleKey(EKeys::Enter); // Stage 1 -> 2
    GI->HandleKey(EKeys::Enter); // Stage 2 -> 3
    for (int32 K = 0; K < 3; ++K) GI->HandleKey(EKeys::Down); // Select index 3
    StepTicks(1);
    Treasure = ParseJsonObj(GI->GetDiagnosticsJson())->GetObjectField(TEXT("treasure"));
    TestEqual(TEXT("Stage 3 selected slot is 3"), Treasure->GetIntegerField(TEXT("selected")), 3);
    GI->HandleKey(EKeys::Enter); // Confirm exchange
    StepTicks(2);
    Treasure = ParseJsonObj(GI->GetDiagnosticsJson())->GetObjectField(TEXT("treasure"));
    TestEqual(TEXT("Exchange reaches Stage 4 (SID 425)"), Treasure->GetIntegerField(TEXT("message_sid")), 425);
    GI->HandleKey(EKeys::Enter);
    StepTicks(4);
    State = ParseJsonObj(GI->GetDiagnosticsJson());
    TArray<int32> ExpectedAfterExchange;
    for (int32 I = 0; I < 8; ++I)
    {
        if (I != 3) ExpectedAfterExchange.Add(BagIds[I]);
    }
    ExpectedAfterExchange.Add(192);
    TestEqual(TEXT("Slot 3 removed, slots 4..7 compacted, chest item 192 appended at slot 7"), ReadUnitInventoryIds(State, 0), ExpectedAfterExchange);
    TestTrue(TEXT("Saul marked acted after chest wait completion"), FindUnitJson(State, 0)->GetBoolField(TEXT("acted")));
    TestTrue(TEXT("RuntimeError remains empty"), GI->RuntimeError().IsEmpty());
    return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FBattlefieldFullEnemyDropInventoryTest,
    "DragonSwords.Inventory.FullEnemyDropDiscardAndCancel",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FBattlefieldFullEnemyDropInventoryTest::RunTest(const FString&)
{
    FFullInventoryFixtureBuilder Builder;
    FString Error;
    if (!Builder.LoadBaseCheckpoint(FPaths::ProjectDir() / TEXT("Tests/Core/Fixtures/chapter2-spell0-precast.fd2"), Error))
    {
        AddError(Error);
        return false;
    }

    const FString SavesDir = FPaths::Combine(
        FPaths::ProjectIntermediateDir(),
        FString::Printf(TEXT("FullDropTest_%s"), *FGuid::NewGuid().ToString()));

    TArray<int32> BagIds;
    int32 AttackItemSlot = -1;
    int32 EnemySlot = 16;
    fd2::Cell EnemyCell{0, 0};

    if (!Builder.WriteFieldCheckpoint(SavesDir, 3, [&](fd2::Game& Game, FFd2DosStory&, fd2::SourceRuntimeContext& Ctx, FString& Why)
    {
        const auto* Saul = Game.FindUnit(fd2::RuntimeSlot(0));
        const auto* Enemy = Game.FindUnit(fd2::RuntimeSlot(EnemySlot));
        if (!Saul || !Enemy || !Enemy->Alive())
        {
            Why = TEXT("Missing live Saul or enemy 16 in chapter2 fixture");
            return false;
        }
        if (Saul->inventory[0].Empty() || !Saul->inventory[0].Equipped())
        {
            Why = TEXT("Expected equipped weapon in Saul slot 0");
            return false;
        }
        EnemyCell = Enemy->cell;

        auto WriteUnit = [&](int32 Slot, uint32 Off, unsigned W, uint32 Val)
        {
            return Ctx.WriteMemory(fd2::SourceRuntimeContext::UnitBuffer + Slot * 80 + Off, W, Val) == fd2::VmMemoryResult::Handled;
        };
        // Enemy 16 in chapter2-spell0-precast.fd2 is already adjacent to Saul; set 1 HP, 0 evade, and drop item 198 (力量藥水).
        if (!WriteUnit(EnemySlot, 0x40, 2, 1) ||
            !WriteUnit(EnemySlot, 0x4e, 2, 0) ||
            !WriteUnit(EnemySlot, 0x31, 1, 0) || !WriteUnit(EnemySlot, 0x32, 2, 198))
        {
            Why = TEXT("Failed to configure Enemy 16 drop fixture");
            return false;
        }

        // Keep Saul's real equipped weapon/armor & cached stats intact; fill empty slots starting with attack item 56.
        const int32 Pool[] = {56, 192, 193, 206, 196, 194, 195, 45};
        int32 PoolIdx = 0;
        TSet<int32> Used;
        for (int32 I = 0; I < 8; ++I)
        {
            if (!Saul->inventory[I].Empty()) Used.Add(Saul->inventory[I].item.value);
        }
        for (int32 I = 0; I < 8; ++I)
        {
            if (Saul->inventory[I].Empty())
            {
                while (PoolIdx < UE_ARRAY_COUNT(Pool) && Used.Contains(Pool[PoolIdx])) ++PoolIdx;
                const int32 FillId = Pool[PoolIdx++];
                Used.Add(FillId);
                if (FillId == 56) AttackItemSlot = I;
                if (!WriteUnit(0, 0x0au + I * 2, 2, static_cast<uint32>(FillId) << 8))
                {
                    Why = TEXT("Failed to populate Saul 8/8 bag");
                    return false;
                }
            }
        }
        const auto* UpdatedSaul = Game.FindUnit(fd2::RuntimeSlot(0));
        BagIds.Reset();
        for (int32 I = 0; I < 8; ++I) BagIds.Add(UpdatedSaul->inventory[I].item.value);
        return BagIds.Num() == 8 && AttackItemSlot >= 0;
    }, Error))
    {
        AddError(Error);
        return false;
    }
    IFileManager::Get().Copy(
        *(FPaths::ProjectDir() / TEXT("work/fixes152/review-b3d-drop-198.fd2")),
        *(SavesDir / TEXT("field-checkpoint-4.fd2")),
        /*bReplace=*/ true);

    auto* GI = NewObject<UFd2DosGameInstance>();
    GI->SetExternalPresentation(true);
    GI->Init();
    GI->SetSavesDirectoryOverride(SavesDir);
    GI->OnStart();
    ON_SCOPE_EXIT { GI->Shutdown(); };

    auto LoadAndKillForRewardStage1 = [&](bool bViaItemKill) -> bool
    {
        const auto LoadRep = ParseJsonObj(GI->SubmitCommandJson(TEXT("{\"action\":\"load\",\"slot\":3,\"pool\":\"field\"}")));
        if (!LoadRep.IsValid() || !LoadRep->GetBoolField(TEXT("ok"))) return false;
        FTSTicker::GetCoreTicker().Tick(0.05f);
        const FString KillCmd = bViaItemKill
            ? FString::Printf(TEXT("{\"action\":\"item\",\"actor\":0,\"index\":%d,\"x\":%d,\"y\":%d}"), AttackItemSlot, EnemyCell.x, EnemyCell.y)
            : FString::Printf(TEXT("{\"action\":\"attack\",\"actor\":0,\"target\":%d}"), EnemySlot);
        const auto KillRep = ParseJsonObj(GI->SubmitCommandJson(KillCmd));
        if (!KillRep.IsValid() || !KillRep->GetBoolField(TEXT("ok"))) return false;

        for (int32 Step = 0; Step < 280; ++Step)
        {
            FTSTicker::GetCoreTicker().Tick(0.05f);
            const auto D = ParseJsonObj(GI->GetDiagnosticsJson());
            const auto Reward = D->GetObjectField(TEXT("story_reward"));
            if (Reward->GetBoolField(TEXT("active")) && Reward->GetIntegerField(TEXT("stage")) == 1 &&
                Reward->GetBoolField(TEXT("awaiting_confirmation")))
            {
                return true;
            }
            const auto StoryObj = D->GetObjectField(TEXT("story"));
            if (!Reward->GetBoolField(TEXT("active")) && StoryObj->GetBoolField(TEXT("awaiting_confirmation")))
            {
                GI->HandleKey(EKeys::Enter);
            }
        }
        return false;
    };

    auto AdvanceToStage2ChoiceReady = [&]() -> TSharedPtr<FJsonObject>
    {
        GI->HandleKey(EKeys::Enter); // Confirm SID 432
        for (int32 Step = 0; Step < 60; ++Step)
        {
            FTSTicker::GetCoreTicker().Tick(0.05f);
            auto D = ParseJsonObj(GI->GetDiagnosticsJson());
            auto R = D->GetObjectField(TEXT("story_reward"));
            if (R->GetBoolField(TEXT("active")) && R->GetIntegerField(TEXT("stage")) == 2 && R->GetBoolField(TEXT("choice_ready")))
            {
                return D;
            }
        }
        return nullptr;
    };

    auto DrainRewardCompletion = [&]() -> TSharedPtr<FJsonObject>
    {
        for (int32 Step = 0; Step < 200; ++Step)
        {
            FTSTicker::GetCoreTicker().Tick(0.05f);
            auto D = ParseJsonObj(GI->GetDiagnosticsJson());
            const auto StoryObj = D->GetObjectField(TEXT("story"));
            const auto RewardObj = D->GetObjectField(TEXT("story_reward"));
            // After 0x18165 finishes, PhysicalCleanup runs 1B9DA (XP / level-up dialog) awaiting confirmation before marking acted=true.
            if (!RewardObj->GetBoolField(TEXT("active")) && StoryObj->GetBoolField(TEXT("awaiting_confirmation")))
            {
                GI->HandleKey(EKeys::Enter);
                continue;
            }
            if (!StoryObj->GetBoolField(TEXT("active")) &&
                D->GetIntegerField(TEXT("source_boundary_work")) == 0 &&
                !D->GetBoolField(TEXT("pending_action")))
            {
                return D;
            }
        }
        return ParseJsonObj(GI->GetDiagnosticsJson());
    };

    // Subcase 1: Physical kill -> SID 432 -> SID 433 -> Choose NO -> SID 434 -> Original 8 items preserved.
    if (!TestTrue(TEXT("Physical kill reaches 0x18165 Stage 1 (SID 432)"), LoadAndKillForRewardStage1(false))) return false;
    {
        const auto D1 = ParseJsonObj(GI->GetDiagnosticsJson());
        TestFalse(TEXT("IsStoryCutsceneState is false during 0x18165 so HUD renders"), FDragonPhaseBannerUi::IsStoryCutsceneState(D1));
        const auto R1 = D1->GetObjectField(TEXT("story_reward"));
        TestEqual(TEXT("Stage 1 message SID is 432"), R1->GetIntegerField(TEXT("message_sid")), 432);
        TestEqual(TEXT("Dropped item content is 198 (力量藥水)"), R1->GetIntegerField(TEXT("content")), 198);
        TestEqual(TEXT("Dropped item kind is item"), R1->GetStringField(TEXT("item_kind")), FString(TEXT("item")));

        const auto D2 = AdvanceToStage2ChoiceReady();
        if (!TestTrue(TEXT("Reached Stage 2 (SID 433 YES/NO choice)"), D2.IsValid())) return false;
        GI->HandleKey(EKeys::Right); // Select NO (1)
        GI->HandleKey(EKeys::Enter);
        FTSTicker::GetCoreTicker().Tick(0.05f);
        const auto D434 = ParseJsonObj(GI->GetDiagnosticsJson());
        TestEqual(TEXT("Declining reaches Stage 4 SID 434"), D434->GetObjectField(TEXT("story_reward"))->GetIntegerField(TEXT("message_sid")), 434);

        const auto FinalD = DrainRewardCompletion();
        TestEqual(TEXT("All 8 original items preserved after declining drop"), ReadUnitInventoryIds(FinalD, 0), BagIds);
        TestTrue(TEXT("Saul marked acted after physical drop sequence finishes"), FindUnitJson(FinalD, 0)->GetBoolField(TEXT("acted")));
    }

    // Subcase 2: Physical kill -> Stage 2 YES -> Stage 3 (0x1907a 8-slot panel) -> Press Escape to give up new item -> Slot 0 weapon preserved!
    if (!TestTrue(TEXT("Physical kill #2 reaches Stage 1"), LoadAndKillForRewardStage1(false))) return false;
    {
        if (!TestTrue(TEXT("Reached Stage 2"), AdvanceToStage2ChoiceReady().IsValid())) return false;
        GI->HandleKey(EKeys::Enter); // YES -> Enter 0x1907a (Stage 3)
        TSharedPtr<FJsonObject> D3;
        for (int32 Step = 0; Step < 20; ++Step)
        {
            FTSTicker::GetCoreTicker().Tick(0.05f);
            auto Cand = ParseJsonObj(GI->GetDiagnosticsJson());
            auto R = Cand->GetObjectField(TEXT("story_reward"));
            if (R->GetBoolField(TEXT("active")) && R->GetIntegerField(TEXT("stage")) == 3 && R->GetBoolField(TEXT("layout_ready")))
            {
                D3 = Cand;
                break;
            }
        }
        if (!TestTrue(TEXT("Reached Stage 3 with layout_ready == true"), D3.IsValid())) return false;
        TestEqual(TEXT("Stage 3 exposes 8-slot inventory_view"), D3->GetObjectField(TEXT("story_reward"))->GetObjectField(TEXT("inventory_view"))->GetArrayField(TEXT("rows")).Num(), 8);

        GI->HandleKey(EKeys::Escape); // Cancel inside 0x1907a
        const auto FinalD = DrainRewardCompletion();
        TestEqual(TEXT("Escape inside Stage 3 preserves all 8 original items including equipped weapon"), ReadUnitInventoryIds(FinalD, 0), BagIds);
    }

    // Subcase 3: Physical kill -> Stage 2 YES -> Stage 3 select unequipped slot 4 -> Confirm discard -> Compacted + 198 at slot 7!
    if (!TestTrue(TEXT("Physical kill #3 reaches Stage 1"), LoadAndKillForRewardStage1(false))) return false;
    {
        const int32 BaseAttack = FindUnitJson(ParseJsonObj(GI->GetDiagnosticsJson()), 0)->GetIntegerField(TEXT("attack"));
        if (!TestTrue(TEXT("Reached Stage 2"), AdvanceToStage2ChoiceReady().IsValid())) return false;
        GI->HandleKey(EKeys::Enter); // YES -> Stage 3
        for (int32 Step = 0; Step < 10; ++Step)
        {
            FTSTicker::GetCoreTicker().Tick(0.05f);
            if (ParseJsonObj(GI->GetDiagnosticsJson())->GetObjectField(TEXT("story_reward"))->GetBoolField(TEXT("layout_ready"))) break;
        }
        for (int32 K = 0; K < 4; ++K) GI->HandleKey(EKeys::Down); // Select unequipped slot 4
        TestEqual(TEXT("Selected slot 4 in 0x1907a"), ParseJsonObj(GI->GetDiagnosticsJson())->GetObjectField(TEXT("story_reward"))->GetIntegerField(TEXT("selected")), 4);
        GI->HandleKey(EKeys::Enter); // Confirm discard slot 4

        const auto FinalD = DrainRewardCompletion();
        TArray<int32> Expected;
        for (int32 I = 0; I < 8; ++I)
        {
            if (I != 4) Expected.Add(BagIds[I]);
        }
        Expected.Add(198);
        TestEqual(TEXT("Slot 4 discarded, slots 5..7 compacted, drop 198 added at slot 7"), ReadUnitInventoryIds(FinalD, 0), Expected);
        TestEqual(TEXT("Equipped weapon attack preserved when discarding unequipped slot 4"), FindUnitJson(FinalD, 0)->GetIntegerField(TEXT("attack")), BaseAttack);
    }

    // Subcase 4: Map attack-item kill (ItemCleanup -> 0x18165) -> Discard equipped weapon at slot 0 -> Compacted + 198 at slot 7!
    if (!TestTrue(TEXT("Map item kill reaches 0x18165 Stage 1"), LoadAndKillForRewardStage1(true))) return false;
    {
        const int32 AttackBefore = FindUnitJson(ParseJsonObj(GI->GetDiagnosticsJson()), 0)->GetIntegerField(TEXT("attack"));
        if (!TestTrue(TEXT("Reached Stage 2 on item kill"), AdvanceToStage2ChoiceReady().IsValid())) return false;
        GI->HandleKey(EKeys::Enter); // YES -> Stage 3
        for (int32 Step = 0; Step < 10; ++Step)
        {
            FTSTicker::GetCoreTicker().Tick(0.05f);
            if (ParseJsonObj(GI->GetDiagnosticsJson())->GetObjectField(TEXT("story_reward"))->GetBoolField(TEXT("layout_ready"))) break;
        }
        // Slot 0 is Saul's equipped weapon; original 0x18165 memmoves slots 1..7 left via 34E64 and places new drop at slot 7 without calling 18E98.
        GI->HandleKey(EKeys::Enter); // Discard slot 0
        const auto FinalD = DrainRewardCompletion();
        TArray<int32> Expected;
        for (int32 I = 1; I < 8; ++I) Expected.Add(BagIds[I]);
        Expected.Add(198);
        TestEqual(TEXT("Equipped slot 0 discarded, remaining 7 compacted, drop 198 at slot 7"), ReadUnitInventoryIds(FinalD, 0), Expected);
        TestEqual(TEXT("Original 0x18165 preserves cached attack without 18E98 recalculate"), FindUnitJson(FinalD, 0)->GetIntegerField(TEXT("attack")), AttackBefore);
        TestTrue(TEXT("Saul marked acted after item-kill drop sequence finishes"), FindUnitJson(FinalD, 0)->GetBoolField(TEXT("acted")));
        TestTrue(TEXT("RuntimeError remains empty across all drop branches"), GI->RuntimeError().IsEmpty());
    }
    return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FBattlefieldFullAllyGiveExchangeTest,
    "DragonSwords.Inventory.FullAllyGiveExchangeAndCancel",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FBattlefieldFullAllyGiveExchangeTest::RunTest(const FString&)
{
    FFullInventoryFixtureBuilder Builder;
    FString Error;
    if (!Builder.LoadBaseCheckpoint(FPaths::ProjectDir() / TEXT("Tests/Core/Fixtures/chapter2-spell0-precast.fd2"), Error))
    {
        AddError(Error);
        return false;
    }

    const FString SavesDir = FPaths::Combine(
        FPaths::ProjectIntermediateDir(),
        FString::Printf(TEXT("FullGiveTest_%s"), *FGuid::NewGuid().ToString()));

    TArray<int32> SaulBag;
    TArray<int32> AllyBag;
    int32 GiveSlotIdx = -1;

    if (!Builder.WriteFieldCheckpoint(SavesDir, 3, [&](fd2::Game& Game, FFd2DosStory&, fd2::SourceRuntimeContext& Ctx, FString& Why)
    {
        const auto* Saul = Game.FindUnit(fd2::RuntimeSlot(0));
        const auto* Ally = Game.FindUnit(fd2::RuntimeSlot(1));
        if (!Saul || !Ally || !Saul->Alive() || !Ally->Alive())
        {
            Why = TEXT("Missing live slot 0 or slot 1 in chapter2 fixture");
            return false;
        }
        auto WriteUnit = [&](int32 Slot, uint32 Off, unsigned W, uint32 Val)
        {
            return Ctx.WriteMemory(fd2::SourceRuntimeContext::UnitBuffer + Slot * 80 + Off, W, Val) == fd2::VmMemoryResult::Handled;
        };
        // Fill empty slots on Saul (guaranteeing item 192 at GiveSlotIdx) and fill all empty slots on Ally (ending with 198 at slot 7).
        const int32 SaulPool[] = {192, 193, 206, 196, 194, 195, 45, 0};
        int32 SPIdx = 0;
        for (int32 I = 0; I < 8; ++I)
        {
            if (Saul->inventory[I].Empty())
            {
                const int32 FillId = SaulPool[SPIdx++];
                if (GiveSlotIdx < 0 && FillId == 192) GiveSlotIdx = I;
                if (!WriteUnit(0, 0x0au + I * 2, 2, static_cast<uint32>(FillId) << 8))
                {
                    Why = TEXT("Failed to fill Saul empty slot");
                    return false;
                }
            }
            else if (GiveSlotIdx < 0 && !Saul->inventory[I].Equipped() && Saul->inventory[I].item.value == 192)
            {
                GiveSlotIdx = I;
            }
        }
        const int32 AllyPool[] = {193, 196, 206, 194, 195, 197, 45, 198};
        int32 APIdx = 0;
        for (int32 I = 0; I < 8; ++I)
        {
            if (Ally->inventory[I].Empty())
            {
                const int32 FillId = (I == 7) ? 198 : AllyPool[APIdx++];
                if (!WriteUnit(1, 0x0au + I * 2, 2, static_cast<uint32>(FillId) << 8))
                {
                    Why = TEXT("Failed to fill Ally empty slot");
                    return false;
                }
            }
        }
        const auto* UpSaul = Game.FindUnit(fd2::RuntimeSlot(0));
        const auto* UpAlly = Game.FindUnit(fd2::RuntimeSlot(1));
        for (int32 I = 0; I < 8; ++I)
        {
            SaulBag.Add(UpSaul->inventory[I].item.value);
            AllyBag.Add(UpAlly->inventory[I].item.value);
        }
        return SaulBag.Num() == 8 && AllyBag.Num() == 8 && GiveSlotIdx >= 0 && AllyBag[7] == 198;
    }, Error))
    {
        AddError(Error);
        return false;
    }
    IFileManager::Get().Copy(
        *(FPaths::ProjectDir() / TEXT("work/fixes152/review-ally-give-198.fd2")),
        *(SavesDir / TEXT("field-checkpoint-4.fd2")),
        /*bReplace=*/ true);

    auto* GI = NewObject<UFd2DosGameInstance>();
    GI->SetExternalPresentation(true);
    GI->Init();
    GI->SetSavesDirectoryOverride(SavesDir);
    GI->OnStart();
    ON_SCOPE_EXIT { GI->Shutdown(); };

    TestTrue(TEXT("Load full-give fixture"), ParseJsonObj(GI->SubmitCommandJson(TEXT("{\"action\":\"load\",\"slot\":3,\"pool\":\"field\"}")))->GetBoolField(TEXT("ok")));
    FTSTicker::GetCoreTicker().Tick(0.05f);

    // Original GivePlayerItem requires an active player movement preview caller (select -> move in-place -> command ring).
    const auto InitialSaulCell = FindUnitJson(ParseJsonObj(GI->GetDiagnosticsJson()), 0)->GetObjectField(TEXT("cell"));
    const int32 SX = InitialSaulCell->GetIntegerField(TEXT("x"));
    const int32 SY = InitialSaulCell->GetIntegerField(TEXT("y"));
    TestTrue(TEXT("Select Saul before movement preview"), ParseJsonObj(GI->SubmitCommandJson(TEXT("{\"action\":\"select\",\"actor\":0}")))->GetBoolField(TEXT("ok")));
    TestTrue(TEXT("Begin Saul in-place movement preview"), ParseJsonObj(GI->SubmitCommandJson(FString::Printf(TEXT("{\"action\":\"move\",\"actor\":0,\"x\":%d,\"y\":%d}"), SX, SY)))->GetBoolField(TEXT("ok")));
    for (int32 Step = 0; Step < 20; ++Step)
    {
        FTSTicker::GetCoreTicker().Tick(0.05f);
        const auto M = ParseJsonObj(GI->GetDiagnosticsJson())->GetObjectField(TEXT("source_menu"));
        if (M->GetBoolField(TEXT("active")) && M->GetIntegerField(TEXT("page")) == 1) break;
    }

    const FString GiveCmd = FString::Printf(TEXT("{\"action\":\"give\",\"actor\":0,\"index\":%d,\"target\":1}"), GiveSlotIdx);
    TestTrue(TEXT("Submit give to full-inventory ally"), ParseJsonObj(GI->SubmitCommandJson(GiveCmd))->GetBoolField(TEXT("ok")));
    for (int32 Step = 0; Step < 20; ++Step) FTSTicker::GetCoreTicker().Tick(0.05f);

    auto State = ParseJsonObj(GI->GetDiagnosticsJson());
    auto Menu = State->GetObjectField(TEXT("source_menu"));
    auto GiveInfo = State->GetObjectField(TEXT("player_give_info"));
    TestTrue(TEXT("Recipient exchange menu opened (Page 2, Purpose 4)"),
        Menu->GetBoolField(TEXT("active")) && Menu->GetIntegerField(TEXT("page")) == 2 && Menu->GetIntegerField(TEXT("inventory_purpose")) == 4);
    TestTrue(TEXT("player_give_info active and exposes offered Herb (192)"),
        GiveInfo->GetBoolField(TEXT("active")) && GiveInfo->GetIntegerField(TEXT("item_id")) == 192 && GiveInfo->GetStringField(TEXT("item_stat")) == TEXT("+HP"));

    // Cancel exchange with Escape -> returns to Item command ring (movePreview remains active!), both 8-item bags intact, Saul unacted.
    GI->HandleKey(EKeys::Escape);
    FTSTicker::GetCoreTicker().Tick(0.05f);
    State = ParseJsonObj(GI->GetDiagnosticsJson());
    TestEqual(TEXT("Saul bag unchanged after Escape"), ReadUnitInventoryIds(State, 0), SaulBag);
    TestEqual(TEXT("Ally bag unchanged after Escape"), ReadUnitInventoryIds(State, 1), AllyBag);
    TestFalse(TEXT("Saul remains unacted after cancelling Give exchange"), FindUnitJson(State, 0)->GetBoolField(TEXT("acted")));

    // While movePreview is still active on Item command ring, re-open Give and confirm exchanging with Ally's slot 7 (力量藥水=198)!
    TestTrue(TEXT("Re-submit give to full-inventory ally"), ParseJsonObj(GI->SubmitCommandJson(GiveCmd))->GetBoolField(TEXT("ok")));
    for (int32 Step = 0; Step < 20; ++Step) FTSTicker::GetCoreTicker().Tick(0.05f);

    TestTrue(TEXT("Mouse/presentation choice selects Ally slot 7 and confirms"), GI->HandlePresentationChoice(7, true));
    for (int32 Step = 0; Step < 20; ++Step) FTSTicker::GetCoreTicker().Tick(0.05f);

    State = ParseJsonObj(GI->GetDiagnosticsJson());
    const auto SaulAfter = ReadUnitInventoryIds(State, 0);
    const auto AllyAfter = ReadUnitInventoryIds(State, 1);
    TestTrue(TEXT("Saul received Ally's exchanged item 198"), SaulAfter.Contains(198));
    TestTrue(TEXT("Ally received Saul's offered item 192"), AllyAfter.Contains(192));
    TestTrue(TEXT("RuntimeError remains empty"), GI->RuntimeError().IsEmpty());
    return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FBattlefieldEasyModePillsFullEnemyDropTest,
    "DragonSwords.Inventory.EasyModePillsFullEnemyDropExchange",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FBattlefieldEasyModePillsFullEnemyDropTest::RunTest(const FString&)
{
    FFullInventoryFixtureBuilder Builder;
    FString Error;
    if (!Builder.LoadBaseCheckpoint(FPaths::ProjectSavedDir() / TEXT("Checks/chapter1-fresh-easy54.fd2"), Error))
    {
        AddError(Error);
        return false;
    }

    const FString SavesDir = FPaths::Combine(
        FPaths::ProjectIntermediateDir(),
        FString::Printf(TEXT("EasyPillDropTest_%s"), *FGuid::NewGuid().ToString()));

    TArray<int32> BagIds;
    int32 EnemySlot = -1;
    int32 ExpPillSlot = -1;

    auto BuildEasyDropSlot = [&](int32 FieldSlot, int32 DropItemId, TArray<int32>& OutBag, int32& OutEnemy, int32& OutExpSlot) -> bool
    {
        return Builder.WriteFieldCheckpoint(SavesDir, FieldSlot, [&](fd2::Game& Game, FFd2DosStory&, fd2::SourceRuntimeContext& Ctx, FString& Why)
        {
            if (!Game.IsEasy())
            {
                Why = TEXT("Expected Easy difficulty in chapter1-fresh-easy54.fd2");
                return false;
            }
            const auto* Saul = Game.FindUnit(fd2::RuntimeSlot(0));
            if (!Saul || !Saul->Alive())
            {
                Why = TEXT("Missing live Saul at slot 0");
                return false;
            }
            const fd2::Unit* TargetEnemy = nullptr;
            for (const auto& U : Game.State().units)
            {
                if (U.camp == fd2::Camp::Enemy && U.Alive())
                {
                    TargetEnemy = &U;
                    break;
                }
            }
            if (!TargetEnemy)
            {
                Why = TEXT("Missing live enemy in Easy chapter1 fixture");
                return false;
            }
            OutEnemy = TargetEnemy->slot.value;

            const auto* Map = Game.CurrentMap();
            fd2::Cell AdjCell{-1, -1};
            const fd2::Cell Offsets[] = {{1, 0}, {-1, 0}, {0, 1}, {0, -1}};
            for (const auto& D : Offsets)
            {
                const fd2::Cell Cand{Saul->cell.x + D.x, Saul->cell.y + D.y};
                if (Map && Cand.x >= 0 && Cand.x < Map->width && Cand.y >= 0 && Cand.y < Map->height && !Game.UnitAt(Cand))
                {
                    AdjCell = Cand;
                    break;
                }
            }
            if (AdjCell.x < 0)
            {
                Why = TEXT("No open adjacent cell next to Saul");
                return false;
            }
            if (!Game.SetSourceCell(fd2::RuntimeSlot(OutEnemy), AdjCell).ok)
            {
                Why = TEXT("Failed to place enemy adjacent to Saul");
                return false;
            }

            auto WriteUnit = [&](int32 Slot, uint32 Off, unsigned W, uint32 Val)
            {
                return Ctx.WriteMemory(fd2::SourceRuntimeContext::UnitBuffer + Slot * 80 + Off, W, Val) == fd2::VmMemoryResult::Handled;
            };
            // Enemy 1 HP, 0 evade, drops DropItemId.
            if (!WriteUnit(OutEnemy, 0x40, 2, 1) ||
                !WriteUnit(OutEnemy, 0x4e, 2, 0) ||
                !WriteUnit(OutEnemy, 0x31, 1, 0) ||
                !WriteUnit(OutEnemy, 0x32, 2, static_cast<uint32>(DropItemId)))
            {
                Why = TEXT("Failed to configure Easy enemy drop fixture");
                return false;
            }
            // Populate Saul's remaining slots to 8/8 including BOTH Easy pills (215 經驗丸 & 216 跑步丸).
            const int32 Pool[] = {
                fd2::EasyExperiencePillId,
                fd2::EasyRunningPillId,
                192, 193, 196, 206, 194, 195
            };
            int32 PoolIdx = 0;
            OutExpSlot = -1;
            for (int32 I = 0; I < 8; ++I)
            {
                if (Saul->inventory[I].Empty())
                {
                    const int32 FillId = Pool[PoolIdx++];
                    if (FillId == fd2::EasyExperiencePillId && OutExpSlot < 0) OutExpSlot = I;
                    if (!WriteUnit(0, 0x0au + I * 2, 2, static_cast<uint32>(FillId) << 8))
                    {
                        Why = TEXT("Failed to populate Easy pill in Saul 8/8 bag");
                        return false;
                    }
                }
            }
            const auto* UpdatedSaul = Game.FindUnit(fd2::RuntimeSlot(0));
            OutBag.Reset();
            for (int32 I = 0; I < 8; ++I) OutBag.Add(UpdatedSaul->inventory[I].item.value);
            return OutBag.Num() == 8 && OutExpSlot >= 0 &&
                OutBag.Contains(fd2::EasyExperiencePillId) && OutBag.Contains(fd2::EasyRunningPillId);
        }, Error);
    };

    if (!BuildEasyDropSlot(2, 198, BagIds, EnemySlot, ExpPillSlot))
    {
        AddError(Error);
        return false;
    }
    TArray<int32> BagIdsPillDrop;
    int32 EnemySlotPillDrop = -1, ExpPillSlot2 = -1;
    if (!BuildEasyDropSlot(3, fd2::EasyRunningPillId, BagIdsPillDrop, EnemySlotPillDrop, ExpPillSlot2))
    {
        AddError(Error);
        return false;
    }

    // Export standalone review fixture for live 4K packaged verification (Batch 193).
    IFileManager::Get().MakeDirectory(*(FPaths::ProjectDir() / TEXT("work/fixes193")), true);
    IFileManager::Get().Copy(
        *(FPaths::ProjectDir() / TEXT("work/fixes193/easy-pills-full-drop-198.fd2")),
        *(SavesDir / TEXT("field-checkpoint-3.fd2")),
        /*bReplace=*/ true);

    auto* GI = NewObject<UFd2DosGameInstance>();
    GI->SetExternalPresentation(true);
    GI->Init();
    GI->SetSavesDirectoryOverride(SavesDir);
    GI->OnStart();
    ON_SCOPE_EXIT { GI->Shutdown(); };

    auto KillAndReachStage1 = [&](int32 FieldSlot, int32 TargetSlot) -> bool
    {
        const auto LoadRep = ParseJsonObj(GI->SubmitCommandJson(FString::Printf(TEXT("{\"action\":\"load\",\"slot\":%d,\"pool\":\"field\"}"), FieldSlot)));
        if (!LoadRep.IsValid() || !LoadRep->GetBoolField(TEXT("ok"))) return false;
        FTSTicker::GetCoreTicker().Tick(0.05f);
        const auto KillRep = ParseJsonObj(GI->SubmitCommandJson(FString::Printf(TEXT("{\"action\":\"attack\",\"actor\":0,\"target\":%d}"), TargetSlot)));
        if (!KillRep.IsValid() || !KillRep->GetBoolField(TEXT("ok"))) return false;
        for (int32 Step = 0; Step < 280; ++Step)
        {
            FTSTicker::GetCoreTicker().Tick(0.05f);
            if (!GI->RuntimeError().IsEmpty()) return false;
            const auto D = ParseJsonObj(GI->GetDiagnosticsJson());
            const auto Reward = D->GetObjectField(TEXT("story_reward"));
            if (Reward->GetBoolField(TEXT("active")) && Reward->GetIntegerField(TEXT("stage")) == 1 &&
                Reward->GetBoolField(TEXT("awaiting_confirmation")))
            {
                return true;
            }
            const auto StoryObj = D->GetObjectField(TEXT("story"));
            if (!Reward->GetBoolField(TEXT("active")) && StoryObj->GetBoolField(TEXT("awaiting_confirmation")))
            {
                GI->HandleKey(EKeys::Enter);
            }
        }
        return false;
    };

    auto AdvanceStage1ToStage2 = [&]() -> bool
    {
        GI->HandleKey(EKeys::Enter);
        for (int32 Step = 0; Step < 60; ++Step)
        {
            FTSTicker::GetCoreTicker().Tick(0.05f);
            if (!GI->RuntimeError().IsEmpty()) return false;
            const auto R = ParseJsonObj(GI->GetDiagnosticsJson())->GetObjectField(TEXT("story_reward"));
            if (R->GetBoolField(TEXT("active")) && R->GetIntegerField(TEXT("stage")) == 2 && R->GetBoolField(TEXT("choice_ready")))
            {
                return true;
            }
        }
        return false;
    };

    auto DrainReward = [&]() -> TSharedPtr<FJsonObject>
    {
        for (int32 Step = 0; Step < 240; ++Step)
        {
            FTSTicker::GetCoreTicker().Tick(0.05f);
            auto D = ParseJsonObj(GI->GetDiagnosticsJson());
            const auto StoryObj = D->GetObjectField(TEXT("story"));
            const auto RewardObj = D->GetObjectField(TEXT("story_reward"));
            if (!RewardObj->GetBoolField(TEXT("active")) && StoryObj->GetBoolField(TEXT("awaiting_confirmation")))
            {
                GI->HandleKey(EKeys::Enter);
                continue;
            }
            if (!StoryObj->GetBoolField(TEXT("active")) &&
                D->GetIntegerField(TEXT("source_boundary_work")) == 0 &&
                !D->GetBoolField(TEXT("pending_action")))
            {
                return D;
            }
        }
        return ParseJsonObj(GI->GetDiagnosticsJson());
    };

    // Case 1: Easy-mode 8/8 bag with 經驗丸 (215) & 跑步丸 (216), enemy drops 198 (力量藥水).
    // Entering 0x1907a Stage 3 triggers DrawSourceChoice -> ChoiceMenus->Render(Canvas) with tokens 1824/1825/1826.
    // Previously crashed with: "Inventory source glyph token is outside the atlas".
    if (!TestTrue(TEXT("Easy-mode enemy drop reaches Stage 1"), KillAndReachStage1(2, EnemySlot))) return false;
    if (!TestTrue(TEXT("Easy-mode drop reaches Stage 2 (YES/NO)"), AdvanceStage1ToStage2())) return false;
    GI->HandleKey(EKeys::Enter); // YES -> Stage 3 (0x1907a full-inventory exchange menu)
    bool bReachedStage3 = false;
    for (int32 Step = 0; Step < 30; ++Step)
    {
        FTSTicker::GetCoreTicker().Tick(0.05f);
        if (!TestTrue(TEXT("No RuntimeError while rendering Easy pills in 0x1907a"), GI->RuntimeError().IsEmpty())) return false;
        const auto D = ParseJsonObj(GI->GetDiagnosticsJson());
        const auto R = D->GetObjectField(TEXT("story_reward"));
        if (R->GetBoolField(TEXT("active")) && R->GetIntegerField(TEXT("stage")) == 3 && R->GetBoolField(TEXT("layout_ready")))
        {
            bReachedStage3 = true;
            break;
        }
    }
    if (!TestTrue(TEXT("Easy-mode Stage 3 inventory exchange menu rendered cleanly without atlas fault"), bReachedStage3)) return false;
    for (int32 K = 0; K < ExpPillSlot; ++K) GI->HandleKey(EKeys::Down);
    FTSTicker::GetCoreTicker().Tick(0.05f);
    GI->HandleKey(EKeys::Enter); // Discard 經驗丸 (215) in favor of 198
    const auto FinalD1 = DrainReward();
    TArray<int32> ExpectedAfterDiscard;
    for (int32 I = 0; I < 8; ++I)
    {
        if (I != ExpPillSlot) ExpectedAfterDiscard.Add(BagIds[I]);
    }
    ExpectedAfterDiscard.Add(198);
    TestEqual(TEXT("Discarded Easy 經驗丸 (215) and appended drop 198 at slot 7"), ReadUnitInventoryIds(FinalD1, 0), ExpectedAfterDiscard);
    TestTrue(TEXT("RuntimeError empty after Easy pill discard"), GI->RuntimeError().IsEmpty());

    // Case 2: Enemy drops Easy pill 216 (跑步丸) into 8/8 Easy bag -> exercises ExpandText / NextTextPage / SourceRaster::Glyph with tokens 1825/1826/1824.
    if (!TestTrue(TEXT("Easy-pill (216) drop reaches Stage 1 without glyph fault"), KillAndReachStage1(3, EnemySlotPillDrop))) return false;
    if (!TestTrue(TEXT("Easy-pill (216) drop reaches Stage 2"), AdvanceStage1ToStage2())) return false;
    GI->HandleKey(EKeys::Right); // NO -> SID 434 ("那麼就放棄跑步丸吧！")
    GI->HandleKey(EKeys::Enter);
    const auto FinalD2 = DrainReward();
    TestEqual(TEXT("Declining dropped Easy pill preserves all 8 original items"), ReadUnitInventoryIds(FinalD2, 0), BagIdsPillDrop);
    TestTrue(TEXT("RuntimeError empty after Easy pill dialogue & drop sequence"), GI->RuntimeError().IsEmpty());
    return !HasAnyErrors();
}
#endif
