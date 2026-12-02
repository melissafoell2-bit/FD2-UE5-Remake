#if WITH_DEV_AUTOMATION_TESTS
#include "CoreMinimal.h"
#include "Containers/Ticker.h"
#include "Dom/JsonObject.h"
#include "DragonGameInstance.h"
#include "Fd2Core.h"
#include "Fd2DosDatabase.h"
#include "Fd2DosGameInstance.h"
#include "HAL/FileManager.h"
#include "InputCoreTypes.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "StoryDirector.h"
#include "UObject/UObjectGlobals.h"

namespace
{
TSharedPtr<FJsonObject> ParseB181Json(const FString& Raw)
{
    TSharedPtr<FJsonObject> Obj;
    FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Raw), Obj);
    return Obj;
}

bool LoadB181Database(fd2::Database& OutDb, FString& OutError)
{
    const FString DbPath = FPaths::Combine(FPaths::ProjectContentDir(), TEXT("Dos/db.json"));
    FString Raw;
    if (!FFileHelper::LoadFileToString(Raw, *DbPath))
    {
        OutError = TEXT("Failed to read Content/Dos/db.json");
        return false;
    }
    TSharedPtr<FJsonObject> Json;
    if (!FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Raw), Json) || !Json.IsValid())
    {
        OutError = TEXT("Failed to parse Content/Dos/db.json");
        return false;
    }
    return FFd2DosDatabase::Build(Json, OutDb, OutError);
}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FBatch181Ch27LaserTurretUseLineTest,
    "DragonSwords.Batch181.Ch27LaserTurretUseLine",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FBatch181Ch27LaserTurretUseLineTest::RunTest(const FString&)
{
    // 1. Direct Fd2Core Game::UseItem regression test for useLine=true items (Item 79 laser beam).
    {
        fd2::Database Db;
        FString DbError;
        if (!TestTrue(TEXT("Load real Content/Dos/db.json"), LoadB181Database(Db, DbError)))
        {
            AddError(DbError);
            return false;
        }

        const auto* Item79 = [&]() -> const fd2::Item*
        {
            for (const auto& It : Db.items)
            {
                if (It.id.value == 79) return &It;
            }
            return nullptr;
        }();
        if (!TestNotNull(TEXT("Item 79 exists in DOS database"), Item79)) return false;
        TestEqual(TEXT("Item 79 effectKind == 24"), Item79->effectKind, 24);
        TestEqual(TEXT("Item 79 effectAmount == 3"), static_cast<int32>(Item79->effectAmount), 3);
        TestTrue(TEXT("Item 79 useLine == true"), Item79->useLine);
        TestEqual(TEXT("Item 79 useDistance == 15"), Item79->useDistance, 15);
        TestEqual(TEXT("Item 79 useArea == 4"), Item79->useArea, 4);

        // Construct a clean synthetic 31x57 tactical test using real Item 79 & Spell 3 definitions.
        fd2::Database Synth = Db;
        fd2::Map TestMap;
        TestMap.id = fd2::MapId(99);
        TestMap.width = 31;
        TestMap.height = 57;
        TestMap.terrain.assign(31 * 57, 1);
        Synth.maps.push_back(TestMap);

        fd2::Chapter TestChapter;
        TestChapter.id = fd2::ChapterId(99);
        TestChapter.map = fd2::MapId(99);
        TestChapter.playerStarts = {{16, 42}, {15, 35}, {16, 48}, {16, 49}};

        fd2::Unit Turret;
        Turret.camp = fd2::Camp::Enemy;
        Turret.form = fd2::ResourceIndex(113);
        Turret.job = 25;
        Turret.level = 15;
        Turret.hp = Turret.maxHp = 1500;
        Turret.cell = {16, 33};
        Turret.inventory[0] = {0x40, fd2::ItemId(79)};
        Turret.inventory[1] = {0x40, fd2::ItemId(181)};
        Turret.sourceRecord = fd2::RosterRecordIndex(0);
        fd2::Spawn TurretSpawn;
        TurretSpawn.unit = Turret;
        TurretSpawn.startsActive = true;
        TestChapter.spawns.push_back(TurretSpawn);

        fd2::Unit AllyDist9;
        AllyDist9.camp = fd2::Camp::Friend;
        AllyDist9.character = fd2::CharacterId(0);
        AllyDist9.form = fd2::ResourceIndex(50);
        AllyDist9.job = 17;
        AllyDist9.level = 20;
        AllyDist9.hp = AllyDist9.maxHp = 2000;
        AllyDist9.cell = {16, 42}; // distance 9 straight south of turret (16,33) — previously FAILED UseItem!
        AllyDist9.sourceRecord = fd2::RosterRecordIndex(1);

        fd2::Unit AllyOffAxis;
        AllyOffAxis.camp = fd2::Camp::Friend;
        AllyOffAxis.character = fd2::CharacterId(1);
        AllyOffAxis.form = fd2::ResourceIndex(52);
        AllyOffAxis.job = 21;
        AllyOffAxis.level = 20;
        AllyOffAxis.hp = AllyOffAxis.maxHp = 2000;
        AllyOffAxis.cell = {15, 35}; // Manhattan 2 from (16,34) (old buggy area=4!), OFF the x=16 ray!
        AllyOffAxis.sourceRecord = fd2::RosterRecordIndex(2);

        fd2::Unit AllyDist15 = AllyDist9;
        AllyDist15.character = fd2::CharacterId(2);
        AllyDist15.cell = {16, 48}; // exact max ray range 15!
        AllyDist15.sourceRecord = fd2::RosterRecordIndex(3);

        fd2::Unit AllyDist16 = AllyDist9;
        AllyDist16.character = fd2::CharacterId(3);
        AllyDist16.cell = {16, 49}; // distance 16 — outside range 15!
        AllyDist16.sourceRecord = fd2::RosterRecordIndex(4);

        Synth.chapters.push_back(TestChapter);
        Synth.initialParty = {AllyDist9, AllyOffAxis, AllyDist15, AllyDist16};

        fd2::Game G;
        if (!TestTrue(TEXT("Load synthetic database"), G.LoadDatabase(Synth).ok)) return false;
        if (!TestTrue(TEXT("Start chapter 99"), G.NewGame(1234, fd2::ChapterId(99)).ok)) return false;
        if (!TestTrue(TEXT("End player phase -> NPC"), G.EndPhase().ok)) return false;
        if (!TestTrue(TEXT("End NPC phase -> Enemy"), G.EndPhase().ok)) return false;

        fd2::RuntimeSlot TurretSlot, SlotDist9, SlotOffAxis, SlotDist15, SlotDist16;
        for (const auto& U : G.State().units)
        {
            if (U.camp == fd2::Camp::Enemy) TurretSlot = U.slot;
            else if (U.cell == fd2::Cell{16, 42}) SlotDist9 = U.slot;
            else if (U.cell == fd2::Cell{15, 35}) SlotOffAxis = U.slot;
            else if (U.cell == fd2::Cell{16, 48}) SlotDist15 = U.slot;
            else if (U.cell == fd2::Cell{16, 49}) SlotDist16 = U.slot;
        }
        if (!TestTrue(TEXT("Found all synthetic units"),
                TurretSlot.Valid() && SlotDist9.Valid() && SlotOffAxis.Valid() && SlotDist15.Valid() && SlotDist16.Valid()))
        {
            return false;
        }

        // Empty north ray must still be rejected cleanly.
        const auto NorthRes = G.UseItem(TurretSlot, 0, {16, 32});
        TestFalse(TEXT("Item 79 on empty north ray fails cleanly"), NorthRes.ok);

        // Self-cell must be rejected cleanly (ray has no direction).
        const auto SelfRes = G.UseItem(TurretSlot, 0, {16, 33});
        TestFalse(TEXT("Item 79 on actor self cell fails cleanly"), SelfRes.ok);

        // South ray (direction cell (16,34), matching Fd2SourceAi.cpp:80) must SUCCEED
        // and collect ONLY distance 9 and distance 15 in nearest-first order, excluding off-axis (15,35) and distance 16!
        const auto SouthRes = G.UseItem(TurretSlot, 0, {16, 34});
        if (!TestTrue(FString::Printf(TEXT("Item 79 south ray succeeds (err=%s)"), UTF8_TO_TCHAR(SouthRes.message.c_str())), SouthRes.ok))
        {
            return false;
        }

        TArray<int32> HitSlots;
        for (const auto& Step : G.State().pending.steps)
        {
            if (Step.kind == fd2::StepKind::ItemTarget) HitSlots.Add(Step.target.value);
        }
        TestEqual(TEXT("Item 79 hits exactly 2 on-ray targets (dist 9 and dist 15)"), HitSlots.Num(), 2);
        if (HitSlots.Num() == 2)
        {
            TestEqual(TEXT("Nearest target first: dist 9"), HitSlots[0], SlotDist9.value);
            TestEqual(TEXT("Second target: dist 15"), HitSlots[1], SlotDist15.value);
        }
        TestFalse(TEXT("Off-axis unit (15,35) inside old buggy area=4 is NOT hit"), HitSlots.Contains(SlotOffAxis.value));
        TestFalse(TEXT("Out-of-range unit (16,49) at distance 16 is NOT hit"), HitSlots.Contains(SlotDist16.value));
    }

    // 2. Full live Ch27 campaign test: place a player unit directly on a form=113 Laser Turret's
    // cardinal ray at distance 6..15, end Turn 1, and assert Enemy Phase fires Item 79 & reaches Turn 2
    // with zero hang, zero RuntimeError, and zero "No affected living targets in item area" notice.
    const FString TempSavesDir = FPaths::Combine(FPaths::ProjectDir(), TEXT("work/b181_unit_saves"));
    IFileManager::Get().MakeDirectory(*TempSavesDir, true);
    const FString Ch2Ckpt = FPaths::ProjectSavedDir() / TEXT("Checks/chapter2-idle-saul.fd2");
    if (!TestTrue(TEXT("Copy Ch2 idle fixture into isolated b181 saves dir"),
            IFileManager::Get().Copy(*(TempSavesDir / TEXT("field-checkpoint-1.fd2")), *Ch2Ckpt) == COPY_OK))
    {
        return false;
    }

    auto* GI = NewObject<UDragonGameInstance>();
    GI->Init();
    GI->SetSavesDirectoryOverride(TempSavesDir);
    GI->UFd2DosGameInstance::OnStart();
    GI->SetRulesPaused(false);
    ON_SCOPE_EXIT { GI->Shutdown(); };

    const auto LoadRep = ParseB181Json(GI->SubmitCommandJson(TEXT("{\"action\":\"load\",\"slot\":0,\"pool\":\"field\"}")));
    if (!TestTrue(TEXT("Load Ch2 checkpoint"), LoadRep.IsValid() && LoadRep->GetBoolField(TEXT("ok")) && GI->RuntimeError().IsEmpty()))
    {
        return false;
    }
    for (int32 I = 0; I < 6; ++I) FTSTicker::GetCoreTicker().Tick(1.f / 60.f);

    const auto PartyRep = ParseB181Json(GI->SubmitCommandJson(
        TEXT("{\"action\":\"audit_party\",\"identities\":[0,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15]}")));
    const auto IntroRep = ParseB181Json(GI->SubmitCommandJson(TEXT("{\"action\":\"audit_intro\",\"chapter\":27}")));
    if (!TestTrue(TEXT("audit_party + audit_intro(27) succeed"),
            PartyRep.IsValid() && PartyRep->GetBoolField(TEXT("ok")) &&
            IntroRep.IsValid() && IntroRep->GetBoolField(TEXT("ok"))))
    {
        return false;
    }

    TSharedPtr<FJsonObject> State;
    bool bCh27Ready = false;
    for (int32 Guard = 0; Guard < 3000; ++Guard)
    {
        FTSTicker::GetCoreTicker().Tick(0.05f);
        State = ParseB181Json(GI->GetDiagnosticsJson());
        if (!State.IsValid()) continue;
        if (!TestTrue(FString::Printf(TEXT("No RuntimeError during Ch27 intro (%s)"), *GI->RuntimeError()), GI->RuntimeError().IsEmpty()))
        {
            return false;
        }
        const auto Story = State->GetObjectField(TEXT("story"));
        if (State->GetStringField(TEXT("surface")) == TEXT("field") &&
            State->GetIntegerField(TEXT("chapter")) == 27 &&
            State->GetIntegerField(TEXT("map")) == 26 &&
            State->GetIntegerField(TEXT("turn")) == 1 &&
            State->GetIntegerField(TEXT("phase")) == 0 &&
            !Story->GetBoolField(TEXT("active")) &&
            State->GetIntegerField(TEXT("source_boundary_work")) == 0 &&
            !State->GetBoolField(TEXT("pending_action")))
        {
            bCh27Ready = true;
            break;
        }
        if (Story->GetBoolField(TEXT("active"))) GI->ConfirmCampaignDialogue();
    }
    if (!TestTrue(TEXT("Ch27 Turn 1 Phase 0 reached cleanly"), bCh27Ready)) return false;

    // Locate a natural Ch27 friend unit near x=14 or x=16 at the southern start (y=54..56),
    // march north over Turn 1 -> Turn 2 until reaching a legal cell on a form=113 turret's cardinal ray
    // at distance 6..15 (naturally ~y=45..48, far south of frontline enemies at y<=37!), then end turn
    // and assert Enemy Phase fires Item 79 and completes cleanly into the next turn!
    struct FTurretInfo { int32 Slot = -1; FIntPoint Cell; };
    TArray<FTurretInfo> Turrets;
    int32 MarchActor = -1;
    int32 BestMarchY = 999;
    int32 BestMarchAxisDist = 999;
    for (const auto& V : State->GetArrayField(TEXT("units")))
    {
        const auto U = V->AsObject();
        if (!U || !U->GetBoolField(TEXT("alive"))) continue;
        const int32 Form = U->GetIntegerField(TEXT("form"));
        const int32 Camp = U->GetIntegerField(TEXT("camp"));
        const int32 Slot = U->GetIntegerField(TEXT("slot"));
        const auto C = U->GetObjectField(TEXT("cell"));
        const FIntPoint Cell(C->GetIntegerField(TEXT("x")), C->GetIntegerField(TEXT("y")));
        if (Camp == 2 && Form == 113)
        {
            Turrets.Add({Slot, Cell});
        }
        else if (Camp == 0)
        {
            const int32 AxisDist = FMath::Min(FMath::Abs(Cell.X - 14), FMath::Abs(Cell.X - 16));
            if (AxisDist < BestMarchAxisDist || (AxisDist == BestMarchAxisDist && Cell.Y < BestMarchY))
            {
                BestMarchAxisDist = AxisDist;
                BestMarchY = Cell.Y;
                MarchActor = Slot;
            }
        }
    }
    if (!TestTrue(TEXT("Ch27 has >= 8 form=113 laser turrets and a marching friend"), Turrets.Num() >= 8 && MarchActor >= 0))
    {
        return false;
    }

    // Give the marching friend generous HP (using a distant turret as dummy target with place_adjacent=false) so it survives Item 79.
    const FString BuffCmd = FString::Printf(
        TEXT("{\"action\":\"audit_boss_duel_prereq\",\"actor\":%d,\"target\":%d,\"place_adjacent\":false,\"actor_hp\":4000,\"actor_max_hp\":4000}"),
        MarchActor, Turrets[0].Slot);
    const auto BuffRep = ParseB181Json(GI->SubmitCommandJson(BuffCmd));
    if (!TestTrue(TEXT("Buff marching friend HP cleanly without relocating"), BuffRep.IsValid() && BuffRep->GetBoolField(TEXT("ok"))))
    {
        return false;
    }

    constexpr float StepDt = 1.f / 60.f;
    double Elapsed = 0.0;
    bool bSawNoticeFailure = false;
    bool bSawTurretItemAction = false;
    bool bItem79HitMarcher = false;
    bool bCompletedLaserEnemyPhase = false;
    int32 Item79ReceiptsAcked = 0;
    int32 BattlesSeen = 0;
    int32 ConfirmationsPressed = 0;
    int32 MarcherHpStart = 4000;
    int32 MarcherHpMin = 4000;
    FIntPoint ChosenRayCell(-1, -1);
    int32 ChosenTurretSlot = -1;
    int32 ChosenDist = -1;

    // Advance up to 3 natural turns (T1 -> T2 -> T3): walk north toward x=14/16 until standing
    // at distance 6..15 straight south of a form=113 laser turret (around y=45..48), then verify Enemy Phase!
    for (int32 TurnAttempt = 0; TurnAttempt < 3 && !bCompletedLaserEnemyPhase; ++TurnAttempt)
    {
        State = ParseB181Json(GI->GetDiagnosticsJson());
        const int32 StartTurn = State->GetIntegerField(TEXT("turn"));
        const auto MoveRep = ParseB181Json(GI->SubmitCommandJson(
            FString::Printf(TEXT("{\"action\":\"movement\",\"actor\":%d}"), MarchActor)));
        if (!TestTrue(TEXT("Query marcher reachable cells"), MoveRep.IsValid() && MoveRep->GetBoolField(TEXT("ok")))) return false;

        // Collect treasure cells so the marcher does not accidentally open a treasure modal mid-test.
        TSet<FIntPoint> TreasureCells;
        const TArray<TSharedPtr<FJsonValue>>* TreasureArr = nullptr;
        if (State->TryGetArrayField(TEXT("map_treasures"), TreasureArr) && TreasureArr)
        {
            for (const auto& TV : *TreasureArr)
            {
                if (const auto TObj = TV->AsObject())
                {
                    TreasureCells.Add(FIntPoint(TObj->GetIntegerField(TEXT("x")), TObj->GetIntegerField(TEXT("y"))));
                }
            }
        }

        // First prefer any legal non-treasure cell directly on a turret's cardinal ray at distance 6..15.
        FIntPoint BestCell(-1, -1);
        int32 BestRayTurret = -1;
        int32 BestRayDist = -1;
        int32 BestRayScore = -100000;
        FIntPoint BestApproachCell(-1, -1);
        int32 BestApproachScore = -100000;
        for (const auto& CV : MoveRep->GetArrayField(TEXT("cells")))
        {
            const auto CObj = CV->AsObject();
            if (!CObj || !CObj->GetBoolField(TEXT("can_stop"))) continue;
            const FIntPoint Cell(CObj->GetIntegerField(TEXT("x")), CObj->GetIntegerField(TEXT("y")));
            if (TreasureCells.Contains(Cell)) continue;
            // Approach score: move north toward (14, 46) / (16, 46)
            const int32 ApproachScore = -Cell.Y * 10 - FMath::Min(FMath::Abs(Cell.X - 14), FMath::Abs(Cell.X - 16)) * 3;
            if (ApproachScore > BestApproachScore)
            {
                BestApproachScore = ApproachScore;
                BestApproachCell = Cell;
            }
            for (const FTurretInfo& T : Turrets)
            {
                const bool bSameAxis = (Cell.X == T.Cell.X) || (Cell.Y == T.Cell.Y);
                const int32 Dist = FMath::Abs(Cell.X - T.Cell.X) + FMath::Abs(Cell.Y - T.Cell.Y);
                if (bSameAxis && Dist >= 6 && Dist <= 15)
                {
                    // Prefer southernmost ray cell (largest Y) so frontline melee enemies don't open a battle world in -NullRHI
                    const int32 RayScore = Cell.Y * 100 + Dist;
                    if (RayScore > BestRayScore)
                    {
                        BestRayScore = RayScore;
                        BestCell = Cell;
                        BestRayTurret = T.Slot;
                        BestRayDist = Dist;
                    }
                }
            }
        }

        const bool bOnLaserRayThisTurn = (BestRayTurret >= 0);
        const FIntPoint TargetCell = bOnLaserRayThisTurn ? BestCell : BestApproachCell;
        if (bOnLaserRayThisTurn)
        {
            ChosenRayCell = BestCell;
            ChosenTurretSlot = BestRayTurret;
            ChosenDist = BestRayDist;
        }

        const auto SelRep = ParseB181Json(GI->SubmitCommandJson(
            FString::Printf(TEXT("{\"action\":\"select\",\"actor\":%d}"), MarchActor)));
        const auto GoRep = ParseB181Json(GI->SubmitCommandJson(
            FString::Printf(TEXT("{\"action\":\"move\",\"actor\":%d,\"x\":%d,\"y\":%d}"), MarchActor, TargetCell.X, TargetCell.Y)));
        if (!TestTrue(TEXT("Select and move marcher"),
                SelRep.IsValid() && SelRep->GetBoolField(TEXT("ok")) && GoRep.IsValid() && GoRep->GetBoolField(TEXT("ok"))))
        {
            return false;
        }
        for (int32 Guard = 0; Guard < 600; ++Guard)
        {
            FTSTicker::GetCoreTicker().Tick(StepDt);
            State = ParseB181Json(GI->GetDiagnosticsJson());
            const auto Story = State->GetObjectField(TEXT("story"));
            if (!Story->GetBoolField(TEXT("active")) && !Story->GetBoolField(TEXT("source_movement_active"))) break;
        }
        const auto WaitRep = ParseB181Json(GI->SubmitCommandJson(
            FString::Printf(TEXT("{\"action\":\"wait\",\"actor\":%d}"), MarchActor)));
        if (!TestTrue(TEXT("Wait marcher"), WaitRep.IsValid() && WaitRep->GetBoolField(TEXT("ok")))) return false;
        for (int32 Guard = 0; Guard < 240; ++Guard)
        {
            FTSTicker::GetCoreTicker().Tick(StepDt);
            State = ParseB181Json(GI->GetDiagnosticsJson());
            const auto Story = State->GetObjectField(TEXT("story"));
            if (!State->GetBoolField(TEXT("pending_action")) &&
                State->GetIntegerField(TEXT("source_boundary_work")) == 0 &&
                !Story->GetBoolField(TEXT("active")))
            {
                break;
            }
        }

        const auto EndRep = ParseB181Json(GI->SubmitCommandJson(TEXT("{\"action\":\"end_phase\"}")));
        if (!TestTrue(TEXT("end_phase accepted"), EndRep.IsValid() && EndRep->GetBoolField(TEXT("ok")))) return false;

        bool bAdvancedTurn = false;
        bool bWasBattleVisible = false;
        for (int32 Guard = 0; Guard < 2400; ++Guard) // up to 40s simulated per enemy phase
        {
            FTSTicker::GetCoreTicker().Tick(StepDt);
            Elapsed += StepDt;
            State = ParseB181Json(GI->GetDiagnosticsJson());
            if (!State.IsValid()) continue;
            if (!TestTrue(FString::Printf(TEXT("No RuntimeError during Ch27 enemy phase (%s)"), *GI->RuntimeError()), GI->RuntimeError().IsEmpty()))
            {
                return false;
            }

            const FString Notice = State->GetStringField(TEXT("notice"));
            if (Notice.Contains(TEXT("No affected living targets in item area")))
            {
                bSawNoticeFailure = true;
                break;
            }

            const auto ItemRcpt = GI->OriginalItemReceipt();
            if (ItemRcpt->GetBoolField(TEXT("active")))
            {
                const uint64 Serial = static_cast<uint64>(ItemRcpt->GetNumberField(TEXT("serial")));
                const int32 ItemId = ItemRcpt->GetIntegerField(TEXT("item_id"));
                const int32 EffKind = ItemRcpt->GetIntegerField(TEXT("effect_kind"));
                const int32 ActorSlot = ItemRcpt->GetIntegerField(TEXT("actor"));
                if (ItemId == 79 && EffKind == 24)
                {
                    ++Item79ReceiptsAcked;
                    if (ActorSlot == ChosenTurretSlot) bSawTurretItemAction = true;
                    for (const auto& TV : ItemRcpt->GetArrayField(TEXT("targets")))
                    {
                        if (const auto TObj = TV->AsObject(); TObj && TObj->GetIntegerField(TEXT("target")) == MarchActor)
                        {
                            bItem79HitMarcher = true;
                        }
                    }
                }
                FString AckErr;
                TestTrue(FString::Printf(TEXT("Acknowledge Item %d receipt serial %llu"), ItemId, Serial),
                    GI->AcknowledgeItemPresentation(Serial, AckErr));
            }
            const auto ProgRcpt = GI->OriginalProgressionReceipt();
            if (ProgRcpt->GetBoolField(TEXT("active")))
            {
                const uint64 Serial = static_cast<uint64>(ProgRcpt->GetNumberField(TEXT("serial")));
                FString AckErr;
                TestTrue(TEXT("Acknowledge progression receipt"), GI->AcknowledgeProgressionPresentation(Serial, AckErr));
            }
            const auto PoisRcpt = GI->OriginalPoisonReceipt();
            if (PoisRcpt->GetBoolField(TEXT("active")))
            {
                const uint64 Serial = static_cast<uint64>(PoisRcpt->GetNumberField(TEXT("serial")));
                FString AckErr;
                TestTrue(TEXT("Acknowledge poison receipt"), GI->AcknowledgePoisonPresentation(Serial, AckErr));
            }

            const auto Story = State->GetObjectField(TEXT("story"));
            if (Story->GetBoolField(TEXT("end_phase_choice_active")))
            {
                GI->HandleKey(EKeys::Enter);
                ++ConfirmationsPressed;
            }
            else if (Story->GetBoolField(TEXT("awaiting_confirmation")) ||
                     (Story->GetBoolField(TEXT("dialog_visible")) && !Story->GetBoolField(TEXT("text_printing"))))
            {
                GI->ConfirmCampaignDialogue();
                ++ConfirmationsPressed;
            }

            const auto Bat = State->GetObjectField(TEXT("battle_presentation"));
            const bool bBatVis = Bat.IsValid() && Bat->GetBoolField(TEXT("visible"));
            if (bBatVis && !bWasBattleVisible) ++BattlesSeen;
            bWasBattleVisible = bBatVis;

            for (const auto& V : State->GetArrayField(TEXT("units")))
            {
                const auto U = V->AsObject();
                if (U && U->GetIntegerField(TEXT("slot")) == MarchActor)
                {
                    MarcherHpMin = FMath::Min(MarcherHpMin, U->GetIntegerField(TEXT("hp")));
                }
                if (U && bOnLaserRayThisTurn && U->GetIntegerField(TEXT("slot")) == ChosenTurretSlot && U->GetBoolField(TEXT("acted")))
                {
                    bSawTurretItemAction = true;
                }
            }

            const int32 Turn = State->GetIntegerField(TEXT("turn"));
            const int32 Phase = State->GetIntegerField(TEXT("phase"));
            if (Turn > StartTurn && Phase == 0 &&
                !Story->GetBoolField(TEXT("active")) &&
                !Story->GetBoolField(TEXT("source_phase_presentation_active")) &&
                !Story->GetBoolField(TEXT("source_player_phase_caller_active")) &&
                State->GetIntegerField(TEXT("source_phase_stage")) == 0 &&
                State->GetIntegerField(TEXT("source_boundary_work")) == 0 &&
                !State->GetBoolField(TEXT("pending_action")))
            {
                bAdvancedTurn = true;
                break;
            }
        }

        if (!TestTrue(FString::Printf(TEXT("Turn %d Enemy Phase advanced cleanly (onRay=%d)"), StartTurn, bOnLaserRayThisTurn ? 1 : 0), bAdvancedTurn))
        {
            break;
        }
        if (bOnLaserRayThisTurn)
        {
            bCompletedLaserEnemyPhase = true;
            break;
        }
    }

    TestFalse(TEXT("NEVER saw 'No affected living targets in item area' StepAi loop"), bSawNoticeFailure);
    TestTrue(FString::Printf(TEXT("Laser turret slot %d fired Item 79 receipt targeting slot %d at dist %d (item79_receipts=%d hit=%d)"),
        ChosenTurretSlot, MarchActor, ChosenDist, Item79ReceiptsAcked, bItem79HitMarcher ? 1 : 0),
        bSawTurretItemAction && Item79ReceiptsAcked >= 1 && bItem79HitMarcher);
    TestTrue(FString::Printf(TEXT("Ch27 multi-turn Enemy Phase with live distance-%d laser turret completed cleanly (elapsed=%.2fs, item79=%d, Hp %d->%d)"),
        ChosenDist, Elapsed, Item79ReceiptsAcked, MarcherHpStart, MarcherHpMin), bCompletedLaserEnemyPhase);

    AddInfo(FString::Printf(TEXT("[Batch181] Ch27 Laser Turret useLine verified: actor=%d turret=%d rayCell=(%d,%d) dist=%d elapsed=%.2fs item79=%d battles=%d Hp=%d->%d"),
        MarchActor, ChosenTurretSlot, ChosenRayCell.X, ChosenRayCell.Y, ChosenDist, Elapsed, Item79ReceiptsAcked, BattlesSeen, MarcherHpStart, MarcherHpMin));

    return true;
}
#endif
