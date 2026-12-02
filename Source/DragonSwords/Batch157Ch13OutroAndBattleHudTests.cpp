#if WITH_DEV_AUTOMATION_TESTS
#include "CoreMinimal.h"
#include "BattleDirector.h"
#include "Containers/Ticker.h"
#include "Dom/JsonObject.h"
#include "DragonGameInstance.h"
#include "DragonUiResources.h"
#include "Fd2DosDatabase.h"
#include "Fd2DosGameInstance.h"
#include "Fd2DosStory.h"
#include "Fd2SourceRuntime.h"
#include "HAL/FileManager.h"
#include "InputCoreTypes.h"
#include "Misc/AutomationTest.h"
#include "Misc/Base64.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "UObject/UObjectGlobals.h"

namespace
{
TSharedPtr<FJsonObject> ParseB157Json(const FString& Raw)
{
    TSharedPtr<FJsonObject> Obj;
    FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Raw), Obj);
    return Obj;
}

int32 CountPartyIdentity(const TSharedPtr<FJsonObject>& State, int32 CharacterId)
{
    int32 Count = 0;
    if (!State.IsValid() || !State->HasTypedField<EJson::Array>(TEXT("party")))
    {
        return 0;
    }
    for (const auto& V : State->GetArrayField(TEXT("party")))
    {
        const auto Obj = V->AsObject();
        if (Obj.IsValid() && Obj->GetIntegerField(TEXT("character_id")) == CharacterId)
        {
            ++Count;
        }
    }
    return Count;
}

int32 CountUnitIdentity(const TSharedPtr<FJsonObject>& State, int32 CharacterId)
{
    int32 Count = 0;
    if (!State.IsValid() || !State->HasTypedField<EJson::Array>(TEXT("units")))
    {
        return 0;
    }
    for (const auto& V : State->GetArrayField(TEXT("units")))
    {
        const auto Obj = V->AsObject();
        if (Obj.IsValid() && !Obj->GetBoolField(TEXT("dead")) && Obj->GetIntegerField(TEXT("character_id")) == CharacterId)
        {
            ++Count;
        }
    }
    return Count;
}

struct FB157Ch13FixtureBuilder
{
    TSharedPtr<FJsonObject> DbJson;
    TSharedPtr<FJsonObject> BaseDoc;
    fd2::Database Data;
    std::string CoreBytes;
    FString ContextBase64;
    FString VmBase64;

    bool LoadBase(const FString& CheckpointPath, FString& OutError)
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
            OutError = FString::Printf(TEXT("Failed to load Ch13 checkpoint: %s"), *CheckpointPath);
            return false;
        }
        TArray<uint8> DecodedCore;
        if (!FBase64::Decode(BaseDoc->GetStringField(TEXT("core")), DecodedCore))
        {
            OutError = TEXT("Failed to base64-decode Ch13 checkpoint core");
            return false;
        }
        CoreBytes.assign(reinterpret_cast<const char*>(DecodedCore.GetData()), DecodedCore.Num());
        ContextBase64 = BaseDoc->GetStringField(TEXT("source_context"));
        VmBase64 = BaseDoc->GetStringField(TEXT("source_vm"));
        return true;
    }

    bool WriteSlot(
        const FString& SavesDir,
        int32 FieldSlotZeroBased,
        int32 FocusSlot,
        TFunctionRef<bool(fd2::Game&, FFd2DosStory&, fd2::SourceRuntimeContext&, FString&)> MutateFn,
        FString& OutError) const
    {
        fd2::Game Game;
        FFd2DosStory Story;
        if (!Game.LoadDatabase(Data).ok || !Game.Deserialize(CoreBytes) ||
            !Story.Initialize(DbJson, Game, OutError) ||
            !Story.RestoreRuntimeState(ContextBase64, VmBase64, OutError))
        {
            if (OutError.IsEmpty()) OutError = TEXT("Failed to restore Ch13 base checkpoint");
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
        const auto* FocusUnit = Game.FindUnit(fd2::RuntimeSlot(FocusSlot));
        const fd2::Cell Cursor = FocusUnit ? FocusUnit->cell : fd2::Cell{23, 6};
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
            OutError = TEXT("Failed to write Ch13 test checkpoint");
            return false;
        }
        return true;
    }
};
} // namespace

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FBatch157Ch13OutroTransitionTest,
    "DragonSwords.Chapter13.EarlyAndLateClearOutroTransition",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FBatch157Ch13OutroTransitionTest::RunTest(const FString&)
{
    const FString BaseCkpt = FPaths::ProjectSavedDir() / TEXT("Checks/player-ch13-hasmir.fd2");
    const FString UnitSavesDir = FPaths::ProjectSavedDir() / TEXT("Checks/b157-ch13-outro-unit");
    const FString VisualSavesDir = FPaths::ProjectSavedDir() / TEXT("Checks/b157-ch13-outro");
    IFileManager::Get().MakeDirectory(*UnitSavesDir, true);
    IFileManager::Get().MakeDirectory(*VisualSavesDir, true);
    FFileHelper::SaveStringToFile(TEXT("1\n"), *(UnitSavesDir / TEXT("field-pool-migrated.marker")));
    FFileHelper::SaveStringToFile(TEXT("1\n"), *(VisualSavesDir / TEXT("field-pool-migrated.marker")));

    FB157Ch13FixtureBuilder Builder;
    FString Error;
    if (!Builder.LoadBase(BaseCkpt, Error))
    {
        AddError(Error);
        return false;
    }

    auto PlaceUnactedSaulOnSafeCell = [](fd2::Game& Game, fd2::SourceRuntimeContext& Context, int32 X, int32 Y) -> bool
    {
        for (const auto& U : Game.State().units)
        {
            if (U.Alive() && U.slot.value != 0 && U.cell.x == X && U.cell.y == Y)
            {
                const uint32 UBase = fd2::SourceRuntimeContext::UnitBuffer + U.slot.value * 80;
                if (Context.WriteMemory(UBase + 0, 1, 21) != fd2::VmMemoryResult::Handled ||
                    Context.WriteMemory(UBase + 1, 1, 7) != fd2::VmMemoryResult::Handled)
                {
                    return false;
                }
            }
        }
        const uint32 SaulBase = fd2::SourceRuntimeContext::UnitBuffer;
        uint32 Flags = 0;
        if (Context.ReadMemory(SaulBase + 5, 1, Flags) != fd2::VmMemoryResult::Handled)
        {
            return false;
        }
        Flags &= ~0x80u;
        return Context.WriteMemory(SaulBase + 5, 1, Flags) == fd2::VmMemoryResult::Handled &&
               Context.WriteMemory(SaulBase + 0, 1, static_cast<uint32>(X)) == fd2::VmMemoryResult::Handled &&
               Context.WriteMemory(SaulBase + 1, 1, static_cast<uint32>(Y)) == fd2::VmMemoryResult::Handled;
    };

    // Unit Slot 0: Turn-3 Early Clear (all enemies defeated BEFORE Turn 4 spawns Hawat cid=3)
    if (!Builder.WriteSlot(UnitSavesDir, 0, 0, [&](fd2::Game& Game, FFd2DosStory&, fd2::SourceRuntimeContext& Context, FString& Why) {
        if (!PlaceUnactedSaulOnSafeCell(Game, Context, 23, 6))
        {
            Why = TEXT("Failed placing unacted Saul on (23,6)");
            return false;
        }
        for (const auto& U : Game.State().units)
        {
            if (U.camp == fd2::Camp::Enemy)
            {
                if (Context.WriteMemory(fd2::SourceRuntimeContext::UnitBuffer + U.slot.value * 80 + 5, 1, 1) != fd2::VmMemoryResult::Handled)
                {
                    Why = TEXT("Failed marking enemy dead");
                    return false;
                }
            }
        }
        return true;
    }, Error))
    {
        AddError(Error);
        return false;
    }

    // Unit Slot 1: Unmodified Turn-3 state with Saul unacted on (23,6), used to trigger D_events[5] (Hawat spawn) for Branch B
    if (!Builder.WriteSlot(UnitSavesDir, 1, 0, [&](fd2::Game& Game, FFd2DosStory&, fd2::SourceRuntimeContext& Context, FString& Why) {
        if (!PlaceUnactedSaulOnSafeCell(Game, Context, 23, 6))
        {
            Why = TEXT("Failed placing unacted Saul on (23,6) for Branch B");
            return false;
        }
        return true;
    }, Error))
    {
        AddError(Error);
        return false;
    }

    // Visual Slot 0 (field-checkpoint-1.fd2): Saul at (23,6) next to 1 remaining 1-HP Orc (form 102) at (23,5), all other enemies defeated
    int32 VisualOrcSlot = -1;
    if (!Builder.WriteSlot(VisualSavesDir, 0, 0, [&](fd2::Game& Game, FFd2DosStory&, fd2::SourceRuntimeContext& Context, FString& Why) {
        if (!PlaceUnactedSaulOnSafeCell(Game, Context, 23, 6))
        {
            Why = TEXT("Failed placing Saul on (23,6) for visual slot 0");
            return false;
        }
        // Clear any non-enemy occupant on (23,5)
        for (const auto& U : Game.State().units)
        {
            if (U.Alive() && U.camp != fd2::Camp::Enemy && U.cell.x == 23 && U.cell.y == 5)
            {
                const uint32 UBase = fd2::SourceRuntimeContext::UnitBuffer + U.slot.value * 80;
                if (Context.WriteMemory(UBase + 0, 1, 20) != fd2::VmMemoryResult::Handled ||
                    Context.WriteMemory(UBase + 1, 1, 7) != fd2::VmMemoryResult::Handled)
                {
                    return false;
                }
            }
        }
        for (const auto& U : Game.State().units)
        {
            if (U.camp != fd2::Camp::Enemy) continue;
            const uint32 EBase = fd2::SourceRuntimeContext::UnitBuffer + U.slot.value * 80;
            if (VisualOrcSlot < 0 && U.Alive() && U.form.value == 102)
            {
                VisualOrcSlot = U.slot.value;
                if (Context.WriteMemory(EBase + 0, 1, 23) != fd2::VmMemoryResult::Handled ||
                    Context.WriteMemory(EBase + 1, 1, 5) != fd2::VmMemoryResult::Handled ||
                    Context.WriteMemory(EBase + 0x40, 2, 1) != fd2::VmMemoryResult::Handled ||
                    Context.WriteMemory(EBase + 0x4e, 2, 0) != fd2::VmMemoryResult::Handled)
                {
                    Why = TEXT("Failed positioning final 1-HP Orc on (23,5)");
                    return false;
                }
            }
            else
            {
                if (Context.WriteMemory(EBase + 5, 1, 1) != fd2::VmMemoryResult::Handled)
                {
                    Why = TEXT("Failed marking other Ch13 enemies dead");
                    return false;
                }
            }
        }
        if (VisualOrcSlot < 0)
        {
            Why = TEXT("No living Orc (form 102) found in base Ch13 checkpoint");
            return false;
        }
        // Guarantee high HIT on Saul so the 4K verification blow never misses
        return Context.WriteMemory(fd2::SourceRuntimeContext::UnitBuffer + 0x4c, 2, 999) == fd2::VmMemoryResult::Handled;
    }, Error))
    {
        AddError(Error);
        return false;
    }

    // Visual Slot 1 (field-checkpoint-2.fd2): Saul at (23,6) next to durable Dark Mage (黑暗法師, form 91, job 5) at (23,5)
    if (!Builder.WriteSlot(VisualSavesDir, 1, 0, [&](fd2::Game& Game, FFd2DosStory&, fd2::SourceRuntimeContext& Context, FString& Why) {
        if (!PlaceUnactedSaulOnSafeCell(Game, Context, 23, 6))
        {
            Why = TEXT("Failed placing Saul on (23,6) for visual slot 1");
            return false;
        }
        for (const auto& U : Game.State().units)
        {
            if (U.Alive() && U.slot.value != 0 && U.cell.x == 23 && U.cell.y == 5)
            {
                const uint32 UBase = fd2::SourceRuntimeContext::UnitBuffer + U.slot.value * 80;
                if (Context.WriteMemory(UBase + 0, 1, 19) != fd2::VmMemoryResult::Handled ||
                    Context.WriteMemory(UBase + 1, 1, 7) != fd2::VmMemoryResult::Handled)
                {
                    return false;
                }
            }
        }
        int32 DarkMageSlot = -1;
        for (const auto& U : Game.State().units)
        {
            if (U.camp == fd2::Camp::Enemy && U.Alive() && U.form.value == 91)
            {
                DarkMageSlot = U.slot.value;
                const uint32 EBase = fd2::SourceRuntimeContext::UnitBuffer + DarkMageSlot * 80;
                if (Context.WriteMemory(EBase + 0, 1, 23) != fd2::VmMemoryResult::Handled ||
                    Context.WriteMemory(EBase + 1, 1, 5) != fd2::VmMemoryResult::Handled ||
                    Context.WriteMemory(EBase + 0x40, 2, 9000) != fd2::VmMemoryResult::Handled ||
                    Context.WriteMemory(EBase + 0x42, 2, 9000) != fd2::VmMemoryResult::Handled)
                {
                    Why = TEXT("Failed positioning Dark Mage on (23,5)");
                    return false;
                }
                break;
            }
        }
        if (DarkMageSlot < 0)
        {
            Why = TEXT("No living Dark Mage (form 91) found in base Ch13 checkpoint");
            return false;
        }
        return true;
    }, Error))
    {
        AddError(Error);
        return false;
    }

    auto* GI = NewObject<UFd2DosGameInstance>();
    GI->SetExternalPresentation(true);
    GI->Init();
    GI->SetSavesDirectoryOverride(UnitSavesDir);
    GI->OnStart();
    ON_SCOPE_EXIT { GI->Shutdown(); };

    auto StepTicks = [&](int32 Count, float Dt = 0.025f)
    {
        for (int32 I = 0; I < Count; ++I)
        {
            FTSTicker::GetCoreTicker().Tick(Dt);
        }
    };
    auto LoadSlot = [&](int32 SlotZeroBased) -> bool
    {
        const FString Cmd = FString::Printf(TEXT("{\"action\":\"load\",\"slot\":%d,\"pool\":\"field\"}"), SlotZeroBased);
        const auto Rep = ParseB157Json(GI->SubmitCommandJson(Cmd));
        StepTicks(4);
        return Rep.IsValid() && Rep->GetBoolField(TEXT("ok")) && GI->RuntimeError().IsEmpty();
    };
    auto AdvanceUntilDialogueOrSurface = [&]() -> TSharedPtr<FJsonObject>
    {
        for (int32 Step = 0; Step < 800; ++Step)
        {
            FTSTicker::GetCoreTicker().Tick(0.025f);
            auto State = ParseB157Json(GI->GetDiagnosticsJson());
            if (!State.IsValid()) continue;
            const auto Story = State->GetObjectField(TEXT("story"));
            if (Story->GetBoolField(TEXT("faulted")) || !GI->RuntimeError().IsEmpty())
            {
                return State;
            }
            if (State->GetStringField(TEXT("surface")) == TEXT("town"))
            {
                return State;
            }
            if (Story->GetBoolField(TEXT("active")) && Story->GetBoolField(TEXT("awaiting_confirmation")))
            {
                return State;
            }
            const bool bPendingAction = State->GetBoolField(TEXT("pending_action"));
            const int32 BoundaryWork = State->GetIntegerField(TEXT("source_boundary_work"));
            if (!bPendingAction && BoundaryWork == 0 && !Story->GetBoolField(TEXT("active")) &&
                State->GetStringField(TEXT("surface")) == TEXT("field"))
            {
                return State;
            }
        }
        return ParseB157Json(GI->GetDiagnosticsJson());
    };

    // =========================================================================
    // Branch A: Turn-3 Early Clear (Hawat cid=3 not yet spawned or in party)
    // =========================================================================
    if (!TestTrue(TEXT("Branch A: Load Ch13 Turn-3 early-clear checkpoint"), LoadSlot(0)))
    {
        return false;
    }
    auto InitialA = ParseB157Json(GI->GetDiagnosticsJson());
    TestEqual(TEXT("Branch A: Hawat (cid=3) initially absent from party"), CountPartyIdentity(InitialA, 3), 0);
    TestEqual(TEXT("Branch A: Hawat (cid=3) initially absent from active units"), CountUnitIdentity(InitialA, 3), 0);
    TestEqual(TEXT("Branch A: Initial party size is 14"), InitialA->GetArrayField(TEXT("party")).Num(), 14);

    TestTrue(TEXT("Branch A: Saul waits on (23,6) to trigger c_1dead Victory -> A_outro[12]"),
        ParseB157Json(GI->SubmitCommandJson(TEXT("{\"action\":\"wait\",\"actor\":0}")))->GetBoolField(TEXT("ok")));

    int32 OutroPages = 0;
    bool bSawHawatPage = false;
    TSharedPtr<FJsonObject> StateA;
    for (int32 Guard = 0; Guard < 40; ++Guard)
    {
        StateA = AdvanceUntilDialogueOrSurface();
        const auto Story = StateA->GetObjectField(TEXT("story"));
        if (!TestFalse(TEXT("Branch A: Story never faults during A_outro[12]"), Story->GetBoolField(TEXT("faulted"))) ||
            !TestTrue(TEXT("Branch A: RuntimeError stays empty during A_outro[12]"), GI->RuntimeError().IsEmpty()))
        {
            AddError(FString::Printf(TEXT("Branch A fault at page %d: story='%s' runtime='%s'"),
                OutroPages, *Story->GetStringField(TEXT("error")), *GI->RuntimeError()));
            return false;
        }
        if (StateA->GetStringField(TEXT("surface")) == TEXT("town"))
        {
            break;
        }
        if (Story->GetBoolField(TEXT("active")) && Story->GetBoolField(TEXT("awaiting_confirmation")))
        {
            ++OutroPages;
            if (Story->GetIntegerField(TEXT("speaker_identity")) == 3)
            {
                bSawHawatPage = true;
                TestEqual(TEXT("Branch A: Unspawned Hawat resolves speaker_portrait == 3"), Story->GetIntegerField(TEXT("speaker_portrait")), 3);
                TestTrue(TEXT("Branch A: Hawat speaks in top box with non-empty text tokens"),
                    Story->GetBoolField(TEXT("dialog_top")) && Story->GetArrayField(TEXT("text_tokens")).Num() >= 15);
            }
            GI->HandleKey(EKeys::Enter);
        }
    }

    TestTrue(TEXT("Branch A: Saw Hawat (<0xffef:3>) page in FDTXT [13:9]"), bSawHawatPage);
    TestTrue(TEXT("Branch A: Played all 12 dialogue pages of FDTXT [13:9]"), OutroPages >= 12);
    TestEqual(TEXT("Branch A: Reached Interchapter Town surface cleanly"), StateA->GetStringField(TEXT("surface")), FString(TEXT("town")));
    TestTrue(TEXT("Branch A: Town active"), StateA->GetObjectField(TEXT("town"))->GetBoolField(TEXT("active")));
    TestEqual(TEXT("Branch A: Hawat (cid=3) recruited into party via 0xe9ed(3)"), CountPartyIdentity(StateA, 3), 1);
    TestEqual(TEXT("Branch A: Party size grew from 14 to 15"), StateA->GetArrayField(TEXT("party")).Num(), 15);

    // Leave Interchapter Town (Left x2 -> TownOption 2 Leave -> Enter -> Confirm Yes Enter) -> Ch14 (Map 13)!
    GI->HandleKey(EKeys::Left);
    StepTicks(2);
    GI->HandleKey(EKeys::Left);
    StepTicks(2);
    GI->HandleKey(EKeys::Enter);
    StepTicks(4);
    GI->HandleKey(EKeys::Enter);

    TSharedPtr<FJsonObject> StateCh14;
    for (int32 Guard = 0; Guard < 80; ++Guard)
    {
        StateCh14 = AdvanceUntilDialogueOrSurface();
        const auto Story = StateCh14->GetObjectField(TEXT("story"));
        if (!TestFalse(TEXT("Branch A -> Ch14 B_intro[13]: Story never faults"), Story->GetBoolField(TEXT("faulted"))) ||
            !TestTrue(TEXT("Branch A -> Ch14 B_intro[13]: RuntimeError empty"), GI->RuntimeError().IsEmpty()))
        {
            AddError(FString::Printf(TEXT("Ch14 intro fault: story='%s' runtime='%s'"),
                *Story->GetStringField(TEXT("error")), *GI->RuntimeError()));
            return false;
        }
        if (Story->GetBoolField(TEXT("active")) && Story->GetBoolField(TEXT("awaiting_confirmation")))
        {
            GI->HandleKey(EKeys::Enter);
            continue;
        }
        if (StateCh14->GetStringField(TEXT("surface")) == TEXT("field") &&
            StateCh14->GetIntegerField(TEXT("chapter")) == 14 &&
            !Story->GetBoolField(TEXT("active")) &&
            !StateCh14->GetBoolField(TEXT("pending_action")) &&
            StateCh14->GetIntegerField(TEXT("source_boundary_work")) == 0)
        {
            break;
        }
        StepTicks(4);
    }
    TestEqual(TEXT("Branch A -> Ch14: Arrived on field surface"), StateCh14->GetStringField(TEXT("surface")), FString(TEXT("field")));
    TestEqual(TEXT("Branch A -> Ch14: Chapter is 14"), StateCh14->GetIntegerField(TEXT("chapter")), 14);
    TestEqual(TEXT("Branch A -> Ch14: Map is 13"), StateCh14->GetIntegerField(TEXT("map")), 13);
    TestEqual(TEXT("Branch A -> Ch14: Hawat (cid=3) deployed in Ch14 party"), CountPartyIdentity(StateCh14, 3), 1);

    // =========================================================================
    // Branch B: Post-Turn-4 Clear (AFTER D_events[5] spawned Hawat onto units)
    // =========================================================================
    if (!TestTrue(TEXT("Branch B: Load Ch13 checkpoint for Turn-4 Hawat spawn"), LoadSlot(1)))
    {
        return false;
    }
    TestTrue(TEXT("Branch B: Trigger D_events[5] (Turn 4 Hawat reinforcement)"),
        ParseB157Json(GI->SubmitCommandJson(TEXT("{\"action\":\"audit_event\",\"event\":5,\"actor\":0}")))->GetBoolField(TEXT("ok")));

    for (int32 Guard = 0; Guard < 30; ++Guard)
    {
        auto StateB = AdvanceUntilDialogueOrSurface();
        const auto Story = StateB->GetObjectField(TEXT("story"));
        if (!TestFalse(TEXT("Branch B D_events[5]: Story does not fault"), Story->GetBoolField(TEXT("faulted"))))
        {
            return false;
        }
        if (!Story->GetBoolField(TEXT("active")) && StateB->GetIntegerField(TEXT("source_boundary_work")) == 0)
        {
            break;
        }
        if (Story->GetBoolField(TEXT("awaiting_confirmation")))
        {
            GI->HandleKey(EKeys::Enter);
        }
    }
    auto PostSpawnState = ParseB157Json(GI->GetDiagnosticsJson());
    TestEqual(TEXT("Branch B: Hawat (cid=3) is now active on field units"), CountUnitIdentity(PostSpawnState, 3), 1);
    TestEqual(TEXT("Branch B: Hawat (cid=3) is still not in party before A_outro[12]"), CountPartyIdentity(PostSpawnState, 3), 0);

    TestTrue(TEXT("Branch B: Save post-Hawat-spawn checkpoint to slot 2"),
        ParseB157Json(GI->SubmitCommandJson(TEXT("{\"action\":\"save\",\"slot\":2,\"pool\":\"field\"}")))->GetBoolField(TEXT("ok")));

    FB157Ch13FixtureBuilder PostSpawnBuilder;
    if (!PostSpawnBuilder.LoadBase(UnitSavesDir / TEXT("field-checkpoint-3.fd2"), Error))
    {
        AddError(Error);
        return false;
    }
    if (!PostSpawnBuilder.WriteSlot(UnitSavesDir, 2, 0, [&](fd2::Game& Game, FFd2DosStory&, fd2::SourceRuntimeContext& Context, FString& Why) {
        if (!PlaceUnactedSaulOnSafeCell(Game, Context, 23, 6))
        {
            Why = TEXT("Branch B: Failed placing unacted Saul on (23,6)");
            return false;
        }
        for (const auto& U : Game.State().units)
        {
            if (U.camp == fd2::Camp::Enemy)
            {
                if (Context.WriteMemory(fd2::SourceRuntimeContext::UnitBuffer + U.slot.value * 80 + 5, 1, 1) != fd2::VmMemoryResult::Handled)
                {
                    Why = TEXT("Branch B: Failed marking enemy dead");
                    return false;
                }
            }
        }
        return true;
    }, Error))
    {
        AddError(Error);
        return false;
    }

    if (!TestTrue(TEXT("Branch B: Reload post-Hawat-spawn defeated-enemies checkpoint"), LoadSlot(2)))
    {
        return false;
    }
    TestTrue(TEXT("Branch B: Saul waits to trigger post-Turn-4 A_outro[12]"),
        ParseB157Json(GI->SubmitCommandJson(TEXT("{\"action\":\"wait\",\"actor\":0}")))->GetBoolField(TEXT("ok")));

    TSharedPtr<FJsonObject> StateBDone;
    for (int32 Guard = 0; Guard < 40; ++Guard)
    {
        StateBDone = AdvanceUntilDialogueOrSurface();
        const auto Story = StateBDone->GetObjectField(TEXT("story"));
        if (!TestFalse(TEXT("Branch B: Post-Turn-4 A_outro[12] never faults"), Story->GetBoolField(TEXT("faulted"))))
        {
            return false;
        }
        if (StateBDone->GetStringField(TEXT("surface")) == TEXT("town"))
        {
            break;
        }
        if (Story->GetBoolField(TEXT("active")) && Story->GetBoolField(TEXT("awaiting_confirmation")))
        {
            GI->HandleKey(EKeys::Enter);
        }
    }
    TestEqual(TEXT("Branch B: Post-Turn-4 clear also reaches Interchapter Town cleanly"), StateBDone->GetStringField(TEXT("surface")), FString(TEXT("town")));
    TestEqual(TEXT("Branch B: Exactly 1 Hawat (cid=3) in party (no duplicate)"), CountPartyIdentity(StateBDone, 3), 1);
    TestEqual(TEXT("Branch B: Party size is 15"), StateBDone->GetArrayField(TEXT("party")).Num(), 15);

    // =========================================================================
    // Branch C: Multi-Chapter Campaign Early-Clear Unspawned Speaker Audit (Ch03 Tieno cid=2 & Ch05 Marin cid=10)
    // =========================================================================
    const FString Ch2Ckpt = FPaths::ProjectSavedDir() / TEXT("Checks/chapter2-idle-saul.fd2");
    if (!TestTrue(TEXT("Branch C: Copy chapter2-idle-saul.fd2 to slot 3"),
            IFileManager::Get().Copy(*(UnitSavesDir / TEXT("field-checkpoint-4.fd2")), *Ch2Ckpt) == COPY_OK) ||
        !TestTrue(TEXT("Branch C: Load Chapter 2 campaign checkpoint"), LoadSlot(3)))
    {
        return false;
    }

    auto DrainOutroToTown = [&](const TCHAR* Label, int32 ExpectUnspawnedIdentity) -> TSharedPtr<FJsonObject>
    {
        const auto OutroRep = ParseB157Json(GI->SubmitCommandJson(TEXT("{\"action\":\"audit_outro\"}")));
        if (!OutroRep.IsValid() || !OutroRep->GetBoolField(TEXT("ok")))
        {
            AddError(FString::Printf(TEXT("%s: audit_outro failed (%s)"),
                Label, OutroRep.IsValid() ? *OutroRep->GetStringField(TEXT("message")) : TEXT("invalid json")));
            return nullptr;
        }
        bool bSawExpected = ExpectUnspawnedIdentity < 0;
        TSharedPtr<FJsonObject> Cur;
        for (int32 Guard = 0; Guard < 400; ++Guard)
        {
            Cur = AdvanceUntilDialogueOrSurface();
            const auto Story = Cur->GetObjectField(TEXT("story"));
            if (Story->GetBoolField(TEXT("faulted")) || !GI->RuntimeError().IsEmpty())
            {
                AddError(FString::Printf(TEXT("%s fault: story='%s' runtime='%s'"),
                    Label, *Story->GetStringField(TEXT("error")), *GI->RuntimeError()));
                return nullptr;
            }
            if (Cur->GetStringField(TEXT("surface")) == TEXT("town"))
            {
                break;
            }
            if (Story->GetBoolField(TEXT("active")) && Story->GetBoolField(TEXT("awaiting_confirmation")))
            {
                if (ExpectUnspawnedIdentity >= 0 && Story->GetIntegerField(TEXT("speaker_identity")) == ExpectUnspawnedIdentity)
                {
                    bSawExpected = true;
                    TestEqual(*FString::Printf(TEXT("%s: unspawned speaker cid=%d resolves portrait %d"), Label, ExpectUnspawnedIdentity, ExpectUnspawnedIdentity),
                        Story->GetIntegerField(TEXT("speaker_portrait")), ExpectUnspawnedIdentity);
                }
                GI->HandleKey(EKeys::Enter);
            }
            else
            {
                StepTicks(8);
            }
        }
        TestTrue(*FString::Printf(TEXT("%s: saw expected speaker"), Label), bSawExpected);
        TestEqual(*FString::Printf(TEXT("%s: reached town"), Label), Cur->GetStringField(TEXT("surface")), FString(TEXT("town")));
        return Cur;
    };

    auto LeaveTownAndDrainIntro = [&](const TCHAR* Label, int32 ExpectedChapter) -> TSharedPtr<FJsonObject>
    {
        GI->HandleKey(EKeys::Left);
        StepTicks(2);
        GI->HandleKey(EKeys::Left);
        StepTicks(2);
        GI->HandleKey(EKeys::Enter);
        StepTicks(4);
        GI->HandleKey(EKeys::Enter);
        TSharedPtr<FJsonObject> Cur;
        for (int32 Guard = 0; Guard < 400; ++Guard)
        {
            Cur = AdvanceUntilDialogueOrSurface();
            const auto Story = Cur->GetObjectField(TEXT("story"));
            if (Story->GetBoolField(TEXT("faulted")) || !GI->RuntimeError().IsEmpty())
            {
                AddError(FString::Printf(TEXT("%s intro fault: story='%s' runtime='%s'"),
                    Label, *Story->GetStringField(TEXT("error")), *GI->RuntimeError()));
                return nullptr;
            }
            if (Story->GetBoolField(TEXT("active")) && Story->GetBoolField(TEXT("awaiting_confirmation")))
            {
                GI->HandleKey(EKeys::Enter);
                continue;
            }
            if (Cur->GetStringField(TEXT("surface")) == TEXT("field") &&
                Cur->GetIntegerField(TEXT("chapter")) == ExpectedChapter &&
                !Story->GetBoolField(TEXT("active")) &&
                !Cur->GetBoolField(TEXT("pending_action")) &&
                Cur->GetIntegerField(TEXT("source_boundary_work")) == 0)
            {
                break;
            }
            StepTicks(8);
        }
        TestEqual(*FString::Printf(TEXT("%s: arrived on Chapter %d field"), Label, ExpectedChapter),
            Cur->GetIntegerField(TEXT("chapter")), ExpectedChapter);
        TestFalse(*FString::Printf(TEXT("%s: Chapter %d intro finished to idle"), Label, ExpectedChapter),
            Cur->GetObjectField(TEXT("story"))->GetBoolField(TEXT("active")));
        return Cur;
    };

    // Ch02 -> Town -> Ch03 -> Town -> Ch04 -> Town -> Ch05 campaign outro + recruitment regression
    if (!DrainOutroToTown(TEXT("Branch C Ch02->Town"), -1)) return false;
    auto StCh3 = LeaveTownAndDrainIntro(TEXT("Branch C Town->Ch03"), 3);
    if (!StCh3.IsValid()) return false;
    TestEqual(TEXT("Branch C Ch03 Turn 1: Tieno (cid=2) not yet in party"), CountPartyIdentity(StCh3, 2), 0);
    auto StCh3Done = DrainOutroToTown(TEXT("Branch C Ch03 A_outro[2]"), 2);
    if (!StCh3Done.IsValid()) return false;
    TestEqual(TEXT("Branch C Ch03: Tieno (cid=2) recruited into party"), CountPartyIdentity(StCh3Done, 2), 1);

    if (!LeaveTownAndDrainIntro(TEXT("Branch C Town->Ch04"), 4).IsValid()) return false;
    if (!DrainOutroToTown(TEXT("Branch C Ch04->Town"), -1)) return false;
    auto StCh5 = LeaveTownAndDrainIntro(TEXT("Branch C Town->Ch05"), 5);
    if (!StCh5.IsValid()) return false;
    TestEqual(TEXT("Branch C Ch05 Turn 1: Marin (cid=10) not yet in party"), CountPartyIdentity(StCh5, 10), 0);
    auto StCh5Done = DrainOutroToTown(TEXT("Branch C Ch05 A_outro[4]"), 10);
    if (!StCh5Done.IsValid()) return false;
    TestEqual(TEXT("Branch C Ch05: Marin (cid=10) recruited into party"), CountPartyIdentity(StCh5Done, 10), 1);

    return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FBatch157BattleHudEnemyNameAndJobTest,
    "DragonSwords.BattleHud.EnemyNameAndJobDisplay",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FBatch157BattleHudEnemyNameAndJobTest::RunTest(const FString&)
{
    auto* GI = NewObject<UDragonGameInstance>();
    GI->SetExternalPresentation(true);
    GI->Init();
    ON_SCOPE_EXIT { GI->Shutdown(); };

    auto* UI = GI->GetSubsystem<UDragonUiResources>();
    if (!TestNotNull(TEXT("UDragonUiResources subsystem initialized"), UI))
    {
        return false;
    }

    auto MakeUnitJson = [](int32 Cid, int32 Job, int32 Camp) -> TSharedPtr<FJsonObject>
    {
        auto Obj = MakeShared<FJsonObject>();
        Obj->SetNumberField(TEXT("character_id"), Cid);
        Obj->SetNumberField(TEXT("name_sid"), Cid + 1);
        Obj->SetStringField(TEXT("name"), TEXT(""));
        Obj->SetNumberField(TEXT("job"), Job);
        Obj->SetNumberField(TEXT("camp"), Camp);
        return Obj;
    };

    struct FHudExpectation
    {
        int32 Cid;
        int32 Job;
        int32 Camp;
        const TCHAR* ExpectedName;
        const TCHAR* ExpectedJob;
    };
    const FHudExpectation Cases[] = {
        // Playable party
        {0, 1, 0, TEXT("索爾"), TEXT("劍士")},
        {0, 17, 0, TEXT("索爾"), TEXT("英雄")},
        {3, 10, 0, TEXT("哈瓦特"), TEXT("聖戰士")},
        {17, 21, 0, TEXT("米亞斯多德"), TEXT("召喚師")},
        {18, 0, 0, TEXT("蜜蒂"), TEXT("龍")},
        // Chapter 13 enemies & NPCs
        {72, 12, 1, TEXT("精靈"), TEXT("狙擊手")},
        {102, 2, 2, TEXT("獸人"), TEXT("戰士")},
        {103, 2, 2, TEXT("獸人隊長"), TEXT("戰士")},
        {91, 5, 2, TEXT("黑暗法師"), TEXT("法師")},
        {88, 4, 2, TEXT("黑暗射手"), TEXT("弓兵")},
        // Generic enemies where Name == Job (must not duplicate e.g. "盜賊 盜賊")
        {96, 7, 2, TEXT("盜賊"), TEXT("")},
        {93, 6, 2, TEXT("僧侶"), TEXT("")},
        {89, 12, 2, TEXT("狙擊手"), TEXT("")},
        {86, 19, 2, TEXT("龍騎士"), TEXT("")},
        // Widest regular enemies
        {112, 25, 2, TEXT("機甲突擊兵"), TEXT("機兵")},
        {84, 11, 2, TEXT("地獄騎士"), TEXT("聖騎士")},
        // Named Bosses (previously overwritten by job or "？？？"!)
        {117, 7, 2, TEXT("卡特那"), TEXT("盜賊")},
        {118, 3, 2, TEXT("萊汀"), TEXT("騎士")},
        {119, 10, 2, TEXT("薩卡"), TEXT("聖戰士")},
        {120, 10, 2, TEXT("瑪爾"), TEXT("聖戰士")},
        {121, 28, 2, TEXT("沼澤怪物"), TEXT("")},
        {122, 26, 2, TEXT("地魔神"), TEXT("")},
        {123, 26, 2, TEXT("水魔神"), TEXT("")},
        {124, 26, 2, TEXT("風魔神"), TEXT("")},
        {125, 26, 2, TEXT("火魔神"), TEXT("")},
        {126, 26, 2, TEXT("空魔神"), TEXT("")},
        {127, 26, 2, TEXT("暗黑龍"), TEXT("")},
        {133, 27, 1, TEXT("女村民"), TEXT("")},
        {134, 27, 1, TEXT("男村民"), TEXT("")},
        {135, 27, 2, TEXT("卡納恩三世"), TEXT("")},
    };

    for (const auto& C : Cases)
    {
        FString ActualName, ActualJob;
        ABattleDirector::ResolveHudLabels(UI, MakeUnitJson(C.Cid, C.Job, C.Camp), ActualName, ActualJob);
        TestEqual(*FString::Printf(TEXT("Battle HUD Name (cid=%d, job=%d)"), C.Cid, C.Job), ActualName, FString(C.ExpectedName));
        TestEqual(*FString::Printf(TEXT("Battle HUD Job (cid=%d, job=%d)"), C.Cid, C.Job), ActualJob, FString(C.ExpectedJob));
    }

    // Exhaustive audit across all db["enemies"] entries with non-empty string table names:
    FString RawDb;
    TSharedPtr<FJsonObject> DbJson;
    if (TestTrue(TEXT("Load Content/Dos/db.json"), FFileHelper::LoadFileToString(RawDb, *(FPaths::ProjectContentDir() / TEXT("Dos/db.json"))) &&
        FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(RawDb), DbJson) && DbJson.IsValid()))
    {
        for (const auto& EV : DbJson->GetArrayField(TEXT("enemies")))
        {
            const auto EObj = EV->AsObject();
            const int32 Cid = EObj->GetIntegerField(TEXT("portrait"));
            const int32 Job = EObj->GetIntegerField(TEXT("job_code"));
            const FString ExpectedRealName = UI->String(Cid + 1).Replace(TEXT("\u3000"), TEXT(" ")).TrimStartAndEnd();
            if (ExpectedRealName.IsEmpty()) continue;

            FString ActualName, ActualJob;
            ABattleDirector::ResolveHudLabels(UI, MakeUnitJson(Cid, Job, 2), ActualName, ActualJob);
            TestEqual(*FString::Printf(TEXT("db.enemies portrait=%d preserves real enemy name '%s'"), Cid, *ExpectedRealName),
                ActualName, ExpectedRealName);
            TestFalse(*FString::Printf(TEXT("db.enemies portrait=%d never shows placeholder '？？？'"), Cid),
                ActualName == TEXT("？？？") || ActualJob == TEXT("？？？"));
        }
    }

    return !HasAnyErrors();
}
#endif
