#if WITH_DEV_AUTOMATION_TESTS
#include "CoreMinimal.h"
#include "Containers/Ticker.h"
#include "Dom/JsonObject.h"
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
constexpr int32 HeroBadgeItemId = 89; // 勇者徽章 (0x59)
constexpr int32 HerbItemId = 192;     // 藥草

TSharedPtr<FJsonObject> ParseCh13Json(const FString& Raw)
{
    TSharedPtr<FJsonObject> Obj;
    FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Raw), Obj);
    return Obj;
}

TArray<int32> ReadUnitBagIds(const TSharedPtr<FJsonObject>& State, int32 RuntimeSlot)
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
                const auto ItemObj = IV->AsObject();
                const int32 Flags = ItemObj->GetIntegerField(TEXT("flags"));
                const int32 Id = ItemObj->GetIntegerField(TEXT("id"));
                if ((Flags & 0x80) == 0 && Id >= 0)
                {
                    Out.Add(Id);
                }
            }
            break;
        }
    }
    return Out;
}

int32 CountItemInBag(const TSharedPtr<FJsonObject>& State, int32 RuntimeSlot, int32 ItemId)
{
    int32 Count = 0;
    for (const int32 Id : ReadUnitBagIds(State, RuntimeSlot))
    {
        if (Id == ItemId)
        {
            ++Count;
        }
    }
    return Count;
}

struct FCh13HeroBadgeFixtureBuilder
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
        const fd2::Cell Cursor = FocusUnit ? FocusUnit->cell : fd2::Cell{24, 5};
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
    FChapter13HeroBadgeElderDialogueTest,
    "DragonSwords.Chapter13.HeroBadgeElderDialogue",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FChapter13HeroBadgeElderDialogueTest::RunTest(const FString&)
{
    const FString BaseCkpt = FPaths::ProjectSavedDir() / TEXT("Checks/player-ch13-hasmir.fd2");
    const FString SavesDir = FPaths::ProjectSavedDir() / TEXT("Checks/b156-ch13-herobadge");
    IFileManager::Get().MakeDirectory(*SavesDir, true);
    FFileHelper::SaveStringToFile(TEXT("1\n"), *(SavesDir / TEXT("field-pool-migrated.marker")));

    FCh13HeroBadgeFixtureBuilder Builder;
    FString Error;
    if (!Builder.LoadBase(BaseCkpt, Error))
    {
        AddError(Error);
        return false;
    }

    auto ClearCell24x5AndResetFlag16 = [](fd2::Game& Game, fd2::SourceRuntimeContext& Context, int32 PlaceSlot) -> bool
    {
        if (Game.State().map.value != 12)
        {
            return false;
        }
        // Ensure flags[16] == 0 and move any occupant off (24,5) before placing PlaceSlot on (24,5)
        if (Context.WriteMemory(fd2::SourceRuntimeContext::FlagBuffer + 16, 1, 0) != fd2::VmMemoryResult::Handled)
        {
            return false;
        }
        for (const auto& U : Game.State().units)
        {
            if (U.Alive() && U.slot.value != PlaceSlot && U.cell.x == 24 && U.cell.y == 5)
            {
                const uint32 UBase = fd2::SourceRuntimeContext::UnitBuffer + U.slot.value * 80;
                if (Context.WriteMemory(UBase + 0, 1, 23) != fd2::VmMemoryResult::Handled ||
                    Context.WriteMemory(UBase + 1, 1, 6) != fd2::VmMemoryResult::Handled)
                {
                    return false;
                }
            }
        }
        const uint32 TargetBase = fd2::SourceRuntimeContext::UnitBuffer + PlaceSlot * 80;
        // Clear acted bit (0x80) and place on (24, 5)
        uint32 Flags = 0;
        if (Context.ReadMemory(TargetBase + 5, 1, Flags) != fd2::VmMemoryResult::Handled)
        {
            return false;
        }
        Flags &= ~0x80u;
        return Context.WriteMemory(TargetBase + 5, 1, Flags) == fd2::VmMemoryResult::Handled &&
               Context.WriteMemory(TargetBase + 0, 1, 24) == fd2::VmMemoryResult::Handled &&
               Context.WriteMemory(TargetBase + 1, 1, 5) == fd2::VmMemoryResult::Handled;
    };

    // Slot 0: Non-Saul friendly unit (slot 1) on (24, 5)
    if (!Builder.WriteSlot(SavesDir, 0, 1, [&](fd2::Game& Game, FFd2DosStory&, fd2::SourceRuntimeContext& Context, FString& Why) {
        if (!ClearCell24x5AndResetFlag16(Game, Context, 1))
        {
            Why = TEXT("Failed to place ally slot 1 on (24,5)");
            return false;
        }
        return true;
    }, Error))
    {
        AddError(Error);
        return false;
    }

    // Slot 1: Saul (slot 0) with full 8/8 inventory on (24, 5)
    if (!Builder.WriteSlot(SavesDir, 1, 0, [&](fd2::Game& Game, FFd2DosStory&, fd2::SourceRuntimeContext& Context, FString& Why) {
        if (!ClearCell24x5AndResetFlag16(Game, Context, 0))
        {
            Why = TEXT("Failed to place full-bag Saul on (24,5)");
            return false;
        }
        const auto* Saul = Game.FindUnit(fd2::RuntimeSlot(0));
        if (!Saul)
        {
            Why = TEXT("Missing Saul at slot 0");
            return false;
        }
        const uint32 SaulBase = fd2::SourceRuntimeContext::UnitBuffer;
        for (int32 I = 0; I < 8; ++I)
        {
            if (Saul->inventory[I].Empty())
            {
                if (Context.WriteMemory(SaulBase + 0x0a + I * 2, 2, static_cast<uint32>(HerbItemId) << 8) != fd2::VmMemoryResult::Handled)
                {
                    Why = TEXT("Failed filling Saul inventory slot");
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

    // Slot 2: Saul (slot 0) with < 8 items on (24, 5)
    int32 SaulInitialForm = 0;
    if (!Builder.WriteSlot(SavesDir, 2, 0, [&](fd2::Game& Game, FFd2DosStory&, fd2::SourceRuntimeContext& Context, FString& Why) {
        if (!ClearCell24x5AndResetFlag16(Game, Context, 0))
        {
            Why = TEXT("Failed to place Saul on (24,5)");
            return false;
        }
        const auto* Saul = Game.FindUnit(fd2::RuntimeSlot(0));
        if (!Saul)
        {
            Why = TEXT("Missing Saul at slot 0");
            return false;
        }
        SaulInitialForm = Saul->form.value;
        // Guarantee at least one empty bag slot and zero prior Hero Badges
        const uint32 SaulBase = fd2::SourceRuntimeContext::UnitBuffer;
        bool HasEmpty = false;
        for (int32 I = 0; I < 8; ++I)
        {
            if (Saul->inventory[I].item.value == HeroBadgeItemId)
            {
                if (Context.WriteMemory(SaulBase + 0x0a + I * 2, 2, 0x80u) != fd2::VmMemoryResult::Handled)
                {
                    Why = TEXT("Failed clearing prior HeroBadge");
                    return false;
                }
                HasEmpty = true;
            }
            else if (Saul->inventory[I].Empty())
            {
                HasEmpty = true;
            }
        }
        if (!HasEmpty)
        {
            if (Context.WriteMemory(SaulBase + 0x0a + 7 * 2, 2, 0x80u) != fd2::VmMemoryResult::Handled)
            {
                Why = TEXT("Failed freeing slot 7 on Saul");
                return false;
            }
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
    GI->SetSavesDirectoryOverride(SavesDir);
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
        const auto Rep = ParseCh13Json(GI->SubmitCommandJson(Cmd));
        StepTicks(4);
        return Rep.IsValid() && Rep->GetBoolField(TEXT("ok")) && GI->RuntimeError().IsEmpty();
    };
    auto AdvanceUntilDialogueWaitOrIdle = [&]() -> TSharedPtr<FJsonObject>
    {
        for (int32 Step = 0; Step < 600; ++Step)
        {
            FTSTicker::GetCoreTicker().Tick(0.025f);
            auto State = ParseCh13Json(GI->GetDiagnosticsJson());
            if (!State.IsValid()) continue;
            const auto Story = State->GetObjectField(TEXT("story"));
            if (Story->GetBoolField(TEXT("faulted")) || !GI->RuntimeError().IsEmpty())
            {
                return State;
            }
            const bool bPendingAction = State->GetBoolField(TEXT("pending_action"));
            const int32 BoundaryWork = State->GetIntegerField(TEXT("source_boundary_work"));
            if (!bPendingAction && BoundaryWork == 0 && !Story->GetBoolField(TEXT("active")))
            {
                return State;
            }
            if (Story->GetBoolField(TEXT("active")) && Story->GetBoolField(TEXT("awaiting_confirmation")))
            {
                return State;
            }
        }
        return ParseCh13Json(GI->GetDiagnosticsJson());
    };

    // =========================================================================
    // Case 1: Non-Saul ally (slot 1) waiting on (24, 5) skips D_events[8] (0x32875)
    // =========================================================================
    if (!TestTrue(TEXT("Case 1: Load non-Saul ally on (24,5)"), LoadSlot(0))) return false;
    TestTrue(TEXT("Case 1: Ally slot 1 waits on (24,5)"),
        ParseCh13Json(GI->SubmitCommandJson(TEXT("{\"action\":\"wait\",\"actor\":1}")))->GetBoolField(TEXT("ok")));
    auto State = AdvanceUntilDialogueWaitOrIdle();
    TestTrue(TEXT("Case 1: RuntimeError empty"), GI->RuntimeError().IsEmpty());
    TestFalse(TEXT("Case 1: Story did not fault"), State->GetObjectField(TEXT("story"))->GetBoolField(TEXT("faulted")));
    TestFalse(TEXT("Case 1: Story idle without Elder dialogue"), State->GetObjectField(TEXT("story"))->GetBoolField(TEXT("active")));
    TestEqual(TEXT("Case 1: Ally slot 1 did not receive Hero Badge"), CountItemInBag(State, 1, HeroBadgeItemId), 0);
    TestEqual(TEXT("Case 1: Saul slot 0 did not receive Hero Badge"), CountItemInBag(State, 0, HeroBadgeItemId), 0);

    // =========================================================================
    // Case 2: Saul (slot 0) with 8/8 full bag waiting on (24, 5) skips cleanly (0x32885)
    // =========================================================================
    if (!TestTrue(TEXT("Case 2: Load 8/8 full-bag Saul on (24,5)"), LoadSlot(1))) return false;
    TestEqual(TEXT("Case 2: Saul starts with 8 items"), ReadUnitBagIds(ParseCh13Json(GI->GetDiagnosticsJson()), 0).Num(), 8);
    TestTrue(TEXT("Case 2: Full-bag Saul waits on (24,5)"),
        ParseCh13Json(GI->SubmitCommandJson(TEXT("{\"action\":\"wait\",\"actor\":0}")))->GetBoolField(TEXT("ok")));
    State = AdvanceUntilDialogueWaitOrIdle();
    TestTrue(TEXT("Case 2: RuntimeError empty"), GI->RuntimeError().IsEmpty());
    TestFalse(TEXT("Case 2: Story did not fault on full bag"), State->GetObjectField(TEXT("story"))->GetBoolField(TEXT("faulted")));
    TestFalse(TEXT("Case 2: Story returned to tactical idle"), State->GetObjectField(TEXT("story"))->GetBoolField(TEXT("active")));
    TestEqual(TEXT("Case 2: Full-bag Saul did not receive Hero Badge yet"), CountItemInBag(State, 0, HeroBadgeItemId), 0);

    // =========================================================================
    // Case 3: Saul (slot 0) with < 8 items waiting on (24, 5) triggers 0x3286b + 0x138EA
    // =========================================================================
    if (!TestTrue(TEXT("Case 3: Load <8 bag Saul on (24,5)"), LoadSlot(2))) return false;
    TestEqual(TEXT("Case 3: Saul starts with 0 Hero Badges"), CountItemInBag(ParseCh13Json(GI->GetDiagnosticsJson()), 0, HeroBadgeItemId), 0);
    TestTrue(TEXT("Case 3: Saul waits on (24,5)"),
        ParseCh13Json(GI->SubmitCommandJson(TEXT("{\"action\":\"wait\",\"actor\":0}")))->GetBoolField(TEXT("ok")));

    // Page 1: Village Elder (<ffef> 39, before <fffd>)
    State = AdvanceUntilDialogueWaitOrIdle();
    auto Story = State->GetObjectField(TEXT("story"));
    if (!TestFalse(TEXT("Case 3 Page 1: Story did not fault (0x138EA Elder 39)"), Story->GetBoolField(TEXT("faulted"))) ||
        !TestTrue(TEXT("Case 3 Page 1: RuntimeError empty"), GI->RuntimeError().IsEmpty()))
    {
        AddError(FString::Printf(TEXT("Fault details: story='%s' runtime='%s'"),
            *Story->GetStringField(TEXT("error")), *GI->RuntimeError()));
        return false;
    }
    TestTrue(TEXT("Case 3 Page 1: Hero Badge (89) awarded to Saul"), CountItemInBag(State, 0, HeroBadgeItemId) == 1);
    TestTrue(TEXT("Case 3 Page 1: Dialogue visible at top"), Story->GetBoolField(TEXT("dialog_visible")) && Story->GetBoolField(TEXT("dialog_top")));
    TestEqual(TEXT("Case 3 Page 1: FDTXT chunk 13 entry 11"), Story->GetIntegerField(TEXT("text_chunk")), 13);
    TestEqual(TEXT("Case 3 Page 1: FDTXT entry 11"), Story->GetIntegerField(TEXT("text_entry")), 11);
    TestEqual(TEXT("Case 3 Page 1: Village Elder speaker_portrait == 39"), Story->GetIntegerField(TEXT("speaker_portrait")), 39);
    TestEqual(TEXT("Case 3 Page 1: Village Elder speaker_identity == 39"), Story->GetIntegerField(TEXT("speaker_identity")), 39);
    TestTrue(TEXT("Case 3 Page 1: Awaiting confirmation with non-empty Elder text tokens"),
        Story->GetBoolField(TEXT("awaiting_confirmation")) && Story->GetArrayField(TEXT("text_tokens")).Num() >= 25);

    // Page 2: Village Elder second paragraph (after <fffd>)
    GI->HandleKey(EKeys::Enter);
    State = AdvanceUntilDialogueWaitOrIdle();
    Story = State->GetObjectField(TEXT("story"));
    TestFalse(TEXT("Case 3 Page 2: Story did not fault"), Story->GetBoolField(TEXT("faulted")));
    TestEqual(TEXT("Case 3 Page 2: Still Village Elder portrait 39"), Story->GetIntegerField(TEXT("speaker_portrait")), 39);
    TestTrue(TEXT("Case 3 Page 2: Top box with non-empty tokens awaiting confirmation"),
        Story->GetBoolField(TEXT("dialog_top")) && Story->GetBoolField(TEXT("awaiting_confirmation")) && Story->GetArrayField(TEXT("text_tokens")).Num() >= 30);

    // Page 3: Saul (<ffee> 0, bottom box)
    GI->HandleKey(EKeys::Enter);
    State = AdvanceUntilDialogueWaitOrIdle();
    Story = State->GetObjectField(TEXT("story"));
    TestFalse(TEXT("Case 3 Page 3: Story did not fault transitioning 39 -> Saul"), Story->GetBoolField(TEXT("faulted")));
    TestEqual(TEXT("Case 3 Page 3: Saul speaker_identity == 0"), Story->GetIntegerField(TEXT("speaker_identity")), 0);
    TestEqual(TEXT("Case 3 Page 3: Saul speaker_portrait matches Saul form"), Story->GetIntegerField(TEXT("speaker_portrait")), SaulInitialForm);
    TestFalse(TEXT("Case 3 Page 3: Saul dialogue box is at bottom (dialog_top == false)"), Story->GetBoolField(TEXT("dialog_top")));
    TestTrue(TEXT("Case 3 Page 3: Non-empty Saul reply tokens awaiting confirmation"),
        Story->GetBoolField(TEXT("awaiting_confirmation")) && Story->GetArrayField(TEXT("text_tokens")).Num() >= 7);

    // Page 4: Village Elder (<ffef> 39, closing line before <ffff>)
    GI->HandleKey(EKeys::Enter);
    State = AdvanceUntilDialogueWaitOrIdle();
    Story = State->GetObjectField(TEXT("story"));
    TestFalse(TEXT("Case 3 Page 4: Story did not fault reopening Elder 39"), Story->GetBoolField(TEXT("faulted")));
    TestEqual(TEXT("Case 3 Page 4: Village Elder portrait 39"), Story->GetIntegerField(TEXT("speaker_portrait")), 39);
    TestTrue(TEXT("Case 3 Page 4: Top box with non-empty closing tokens awaiting confirmation"),
        Story->GetBoolField(TEXT("dialog_top")) && Story->GetBoolField(TEXT("awaiting_confirmation")) && Story->GetArrayField(TEXT("text_tokens")).Num() >= 20);

    // Final Confirm -> closes Elder box via 0x1428b, sets flags[16]=1, returns tactical control!
    GI->HandleKey(EKeys::Enter);
    State = AdvanceUntilDialogueWaitOrIdle();
    StepTicks(8);
    State = ParseCh13Json(GI->GetDiagnosticsJson());
    Story = State->GetObjectField(TEXT("story"));
    TestTrue(TEXT("Case 3 Complete: RuntimeError empty"), GI->RuntimeError().IsEmpty());
    TestFalse(TEXT("Case 3 Complete: Story not faulted"), Story->GetBoolField(TEXT("faulted")));
    TestFalse(TEXT("Case 3 Complete: Story returned to tactical idle"), Story->GetBoolField(TEXT("active")));
    TestFalse(TEXT("Case 3 Complete: Dialogue hidden"), Story->GetBoolField(TEXT("dialog_visible")));
    TestEqual(TEXT("Case 3 Complete: Saul owns exactly 1 Hero Badge (89)"), CountItemInBag(State, 0, HeroBadgeItemId), 1);

    // =========================================================================
    // Case 4: Repeat visit on (24, 5) after flags[16] == 1 skips cleanly (0x32896)
    // =========================================================================
    TestTrue(TEXT("Case 4: Save post-badge checkpoint to slot 3"),
        ParseCh13Json(GI->SubmitCommandJson(TEXT("{\"action\":\"save\",\"slot\":3,\"pool\":\"field\"}")))->GetBoolField(TEXT("ok")));

    FCh13HeroBadgeFixtureBuilder PostBuilder;
    if (!PostBuilder.LoadBase(SavesDir / TEXT("field-checkpoint-4.fd2"), Error))
    {
        AddError(Error);
        return false;
    }
    if (!PostBuilder.WriteSlot(SavesDir, 3, 0, [&](fd2::Game&, FFd2DosStory&, fd2::SourceRuntimeContext& Context, FString& Why) {
        uint32 Flag16 = 0;
        if (Context.ReadMemory(fd2::SourceRuntimeContext::FlagBuffer + 16, 1, Flag16) != fd2::VmMemoryResult::Handled || Flag16 != 1)
        {
            Why = FString::Printf(TEXT("Expected flags[16]==1 after Hero Badge event, got %u"), Flag16);
            return false;
        }
        uint32 SaulFlags = 0;
        const uint32 SaulBase = fd2::SourceRuntimeContext::UnitBuffer;
        if (Context.ReadMemory(SaulBase + 5, 1, SaulFlags) != fd2::VmMemoryResult::Handled)
        {
            Why = TEXT("Failed reading Saul flags");
            return false;
        }
        SaulFlags &= ~0x80u; // Clear acted bit for next-turn repeat wait test
        return Context.WriteMemory(SaulBase + 5, 1, SaulFlags) == fd2::VmMemoryResult::Handled;
    }, Error))
    {
        AddError(Error);
        return false;
    }

    if (!TestTrue(TEXT("Case 4: Load post-badge unacted Saul on (24,5)"), LoadSlot(3))) return false;
    TestTrue(TEXT("Case 4: Saul waits on (24,5) a second time"),
        ParseCh13Json(GI->SubmitCommandJson(TEXT("{\"action\":\"wait\",\"actor\":0}")))->GetBoolField(TEXT("ok")));
    State = AdvanceUntilDialogueWaitOrIdle();
    Story = State->GetObjectField(TEXT("story"));
    TestTrue(TEXT("Case 4: RuntimeError empty on repeat wait"), GI->RuntimeError().IsEmpty());
    TestFalse(TEXT("Case 4: Story did not fault on repeat wait"), Story->GetBoolField(TEXT("faulted")));
    TestFalse(TEXT("Case 4: Story stays idle on repeat wait"), Story->GetBoolField(TEXT("active")));
    TestEqual(TEXT("Case 4: Saul still owns exactly 1 Hero Badge (no duplicate)"), CountItemInBag(State, 0, HeroBadgeItemId), 1);

    return !HasAnyErrors();
}
#endif
