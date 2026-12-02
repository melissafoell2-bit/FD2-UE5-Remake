#if WITH_DEV_AUTOMATION_TESTS
#include "CoreMinimal.h"
#include "Containers/Ticker.h"
#include "Dom/JsonObject.h"
#include "DragonGameInstance.h"
#include "DragonPhaseBannerUi.h"
#include "DragonResidencySubsystem.h"
#include "DragonUiResources.h"
#include "Engine/StaticMesh.h"
#include "Engine/StaticMeshActor.h"
#include "Engine/World.h"
#include "Fd2DosDatabase.h"
#include "Fd2DosGameInstance.h"
#include "Fd2DosStory.h"
#include "Fd2SourceRuntime.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformTime.h"
#include "InputCoreTypes.h"
#include "Misc/AutomationTest.h"
#include "Misc/Base64.h"
#include "Misc/FileHelper.h"
#include "Misc/Guid.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "Policies/CondensedJsonPrintPolicy.h"
#include "ProceduralMeshComponent.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "StoryDirector.h"
#include "UObject/Package.h"
#include "UObject/UObjectGlobals.h"

namespace
{
void MoveTempDirToTrashSafe(const FString& TempDir)
{
    if (TempDir.IsEmpty() || !IFileManager::Get().DirectoryExists(*TempDir))
    {
        return;
    }
    const FString TrashRoot = FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("Temp/fd2_perf_test_tmp"));
    IFileManager::Get().MakeDirectory(*TrashRoot, true);
    const FString Dest = FPaths::Combine(TrashRoot, FPaths::GetCleanFilename(TempDir) + TEXT("_") + FGuid::NewGuid().ToString());
    IFileManager::Get().Move(*Dest, *TempDir, true, true, true, true);
}

TSharedPtr<FJsonObject> ParsePerfJsonObj(const FString& Raw)
{
    TSharedPtr<FJsonObject> Obj;
    FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Raw), Obj);
    return Obj;
}

double Percentile95(TArray<double> Samples)
{
    if (Samples.IsEmpty()) return 0.0;
    Samples.Sort();
    const int32 Idx = FMath::Clamp(FMath::CeilToInt(Samples.Num() * 0.95) - 1, 0, Samples.Num() - 1);
    return Samples[Idx];
}

void RecordPerfMetricSection(const FString& SectionKey, const TSharedRef<FJsonObject>& SectionObj)
{
    const FString MetricsPath = FPaths::ProjectSavedDir() / TEXT("Logs/BattlefieldSmoothnessPerfMetrics.json");
    TSharedPtr<FJsonObject> Root;
    FString Existing;
    if (FFileHelper::LoadFileToString(Existing, *MetricsPath))
    {
        FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Existing), Root);
    }
    if (!Root.IsValid())
    {
        Root = MakeShared<FJsonObject>();
    }
    Root->SetObjectField(SectionKey, SectionObj);
    FString OutText;
    FJsonSerializer::Serialize(Root.ToSharedRef(), TJsonWriterFactory<>::Create(&OutText));
    IFileManager::Get().MakeDirectory(*FPaths::GetPath(MetricsPath), true);
    FFileHelper::SaveStringToFile(OutText, *MetricsPath, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
}

struct FPerfCheckpointBuilder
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
            OutError = TEXT("Failed to decode base checkpoint core");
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
        int32 LabelChapterOverride,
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
        Doc->SetNumberField(TEXT("chapter"), LabelChapterOverride > 0 ? LabelChapterOverride : Game.State().chapter.value);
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
        FJsonSerializer::Serialize(Doc, TJsonWriterFactory<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>::Create(&JsonText));
        if (!FFileHelper::SaveStringToFile(JsonText, *OutPath, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM))
        {
            OutError = TEXT("Failed to write isolated field checkpoint");
            return false;
        }
        return true;
    }
};
} // namespace

// ============================================================================
// 1A: 戰場記錄 (SaveSlots Page==6) 4 Occupied Slots x 60 Polls Benchmark
// ============================================================================
IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FBattlefieldSaveSlotsSmoothnessPerfTest,
    "DragonSwords.Perf.BattlefieldSmoothness.SaveSlotsZeroIoPoll",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FBattlefieldSaveSlotsSmoothnessPerfTest::RunTest(const FString&)
{
    FPerfCheckpointBuilder Builder;
    FString Error;
    if (!Builder.LoadBaseCheckpoint(FPaths::ProjectSavedDir() / TEXT("Checks/chapter2-idle-saul.fd2"), Error))
    {
        AddError(Error);
        return false;
    }

    const FString SavesDir = FPaths::Combine(
        FPaths::ProjectIntermediateDir(),
        FString::Printf(TEXT("PerfSaveSlots_%s"), *FGuid::NewGuid().ToString()));
    ON_SCOPE_EXIT { MoveTempDirToTrashSafe(SavesDir); };

    const int32 TestChapters[4] = {2, 5, 10, 18};
    for (int32 SlotIdx = 0; SlotIdx < 4; ++SlotIdx)
    {
        if (!Builder.WriteFieldCheckpoint(
                SavesDir,
                SlotIdx,
                TestChapters[SlotIdx],
                [SlotIdx](fd2::Game&, FFd2DosStory&, fd2::SourceRuntimeContext& Ctx, FString& Why)
                {
                    if (Ctx.BindGlobal(0x3bef, 4, static_cast<uint32>(SlotIdx + 3)).ok)
                    {
                        return true;
                    }
                    Why = TEXT("Failed to bind turn global");
                    return false;
                },
                Error))
        {
            AddError(Error);
            return false;
        }
    }

    auto* GI = NewObject<UFd2DosGameInstance>();
    GI->SetExternalPresentation(true);
    GI->Init();
    GI->SetSavesDirectoryOverride(SavesDir);
    GI->OnStart();
    ON_SCOPE_EXIT { GI->Shutdown(); };

    const auto LoadRep = ParsePerfJsonObj(GI->SubmitCommandJson(TEXT("{\"action\":\"load\",\"slot\":0,\"pool\":\"field\"}")));
    if (!TestTrue(TEXT("Load field slot 1 into battle"), LoadRep.IsValid() && LoadRep->GetBoolField(TEXT("ok"))))
    {
        return false;
    }
    FTSTicker::GetCoreTicker().Tick(0.05f);

    // Park cursor on an empty cell to open Field command ring -> System -> Save -> Confirm YES -> Page 6 (SaveSlots)
    auto InitialState = ParsePerfJsonObj(GI->GetDiagnosticsJson());
    TSet<FIntPoint> OccupiedCells;
    for (const auto& V : InitialState->GetArrayField(TEXT("units")))
    {
        const auto U = V->AsObject();
        if (U->GetBoolField(TEXT("alive")))
        {
            const auto C = U->GetObjectField(TEXT("cell"));
            OccupiedCells.Add(FIntPoint(C->GetIntegerField(TEXT("x")), C->GetIntegerField(TEXT("y"))));
        }
    }
    FIntPoint EmptyCell(0, 0);
    for (int32 Y = 0; Y < InitialState->GetIntegerField(TEXT("map_height")); ++Y)
    {
        bool bFound = false;
        for (int32 X = 0; X < InitialState->GetIntegerField(TEXT("map_width")); ++X)
        {
            if (!OccupiedCells.Contains(FIntPoint(X, Y)))
            {
                EmptyCell = FIntPoint(X, Y);
                bFound = true;
                break;
            }
        }
        if (bFound) break;
    }

    TestTrue(TEXT("Click empty cell opens Field command ring"), GI->HandleGridCell(EmptyCell.X, EmptyCell.Y, true));
    FTSTicker::GetCoreTicker().Tick(0.05f);
    // field group: [0=system, 1=march, 2=config, 3=end_turn]
    TestTrue(TEXT("Select System command (Up -> index 0)"), GI->HandlePresentationChoice(0, true));
    FTSTicker::GetCoreTicker().Tick(0.05f);
    // system group: [0=conditions, 1=save, 2=load, 3=exit]
    TestTrue(TEXT("Select Battle Record Save (Left -> index 1)"), GI->HandlePresentationChoice(1, true));
    FTSTicker::GetCoreTicker().Tick(0.05f);
    // Confirm YES on SID 410 confirmation prompt
    TestTrue(TEXT("Confirm opening SaveSlots Page 6"), GI->HandlePresentationChoice(0, true));
    FTSTicker::GetCoreTicker().Tick(0.05f);

    const auto OpenMenuState = ParsePerfJsonObj(GI->GetDiagnosticsJson());
    const auto SourceMenu = OpenMenuState->GetObjectField(TEXT("source_menu"));
    if (!TestTrue(TEXT("SaveSlots menu (Page 6) is active"), SourceMenu->GetBoolField(TEXT("active")) && SourceMenu->GetIntegerField(TEXT("page")) == 6))
    {
        return false;
    }
    const auto& MenuRows = SourceMenu->GetArrayField(TEXT("rows"));
    TestEqual(TEXT("SaveSlots exposes 4 field slots"), MenuRows.Num(), 4);
    for (int32 I = 0; I < 4 && I < MenuRows.Num(); ++I)
    {
        const auto RowObj = MenuRows[I]->AsObject();
        TestTrue(*FString::Printf(TEXT("Slot %d occupied"), I + 1), RowObj->GetBoolField(TEXT("occupied")));
        TestEqual(*FString::Printf(TEXT("Slot %d chapter matches"), I + 1), RowObj->GetIntegerField(TEXT("chapter")), TestChapters[I]);
    }

    const int64 DiskReadsBefore = static_cast<int64>(OpenMenuState->GetNumberField(TEXT("save_info_disk_reads")));
    const int64 GameCopiesBefore = static_cast<int64>(OpenMenuState->GetNumberField(TEXT("save_info_game_copies")));

    TArray<double> PollMs;
    PollMs.Reserve(60);
    double MaxMs = 0.0;
    double SumMs = 0.0;
    FString LastDiag;
    for (int32 Iter = 0; Iter < 60; ++Iter)
    {
        if (Iter % 15 == 14)
        {
            GI->HandleKey(EKeys::Down);
            FTSTicker::GetCoreTicker().Tick(0.016f);
        }
        const double T0 = FPlatformTime::Seconds();
        LastDiag = GI->GetDiagnosticsJson();
        const double DtMs = (FPlatformTime::Seconds() - T0) * 1000.0;
        PollMs.Add(DtMs);
        SumMs += DtMs;
        MaxMs = FMath::Max(MaxMs, DtMs);
    }

    const double MeanMs = SumMs / 60.0;
    const double P95Ms = Percentile95(PollMs);
    const auto AfterState = ParsePerfJsonObj(LastDiag);
    const int64 DiskReadsAfter = static_cast<int64>(AfterState->GetNumberField(TEXT("save_info_disk_reads")));
    const int64 GameCopiesAfter = static_cast<int64>(AfterState->GetNumberField(TEXT("save_info_game_copies")));
    const int64 DiskReadsDelta = DiskReadsAfter - DiskReadsBefore;
    const int64 GameCopiesDelta = GameCopiesAfter - GameCopiesBefore;

    UE_LOG(LogTemp, Display, TEXT("[Perf154][SaveSlots] 60 polls: mean=%.4f ms, p95=%.4f ms, max=%.4f ms, disk_reads_delta=%lld, game_copies_delta=%lld"),
        MeanMs, P95Ms, MaxMs, static_cast<long long>(DiskReadsDelta), static_cast<long long>(GameCopiesDelta));

    TestEqual(TEXT("Zero disk reads across 60 GetDiagnosticsJson polls while SaveSlots is open"), DiskReadsDelta, int64(0));
    TestEqual(TEXT("Zero fd2::Game deep-copy deserializations across 60 polls while SaveSlots is open"), GameCopiesDelta, int64(0));
    TestTrue(*FString::Printf(TEXT("SaveSlots mean GetDiagnosticsJson %.4f ms < 1.5 ms"), MeanMs), MeanMs < 1.5);
    TestTrue(*FString::Printf(TEXT("SaveSlots p95 GetDiagnosticsJson %.4f ms < 1.5 ms"), P95Ms), P95Ms < 1.5);
    TestTrue(*FString::Printf(TEXT("SaveSlots max GetDiagnosticsJson %.4f ms < 1.5 ms"), MaxMs), MaxMs < 1.5);

    // Verify cache invalidation when saving into slot 2 (0-based index 1): chapter updates from 5 -> 2 immediately on reopen!
    GI->HandlePresentationChoice(1, true);
    for (int32 Step = 0; Step < 12; ++Step) FTSTicker::GetCoreTicker().Tick(0.05f);
    // Dismiss "記錄完畢" message only if still active (MessageDelay=0.2s auto-closes during the ticks above)
    if (ParsePerfJsonObj(GI->GetDiagnosticsJson())->GetObjectField(TEXT("source_menu"))->GetBoolField(TEXT("active")))
    {
        GI->HandleKey(EKeys::Enter);
        FTSTicker::GetCoreTicker().Tick(0.05f);
    }

    TestTrue(TEXT("Re-open Field command ring"), GI->HandleGridCell(EmptyCell.X, EmptyCell.Y, true));
    FTSTicker::GetCoreTicker().Tick(0.05f);
    GI->HandlePresentationChoice(0, true); // System
    FTSTicker::GetCoreTicker().Tick(0.05f);
    GI->HandlePresentationChoice(2, true); // Load
    FTSTicker::GetCoreTicker().Tick(0.05f);
    GI->HandlePresentationChoice(0, true); // Confirm YES
    FTSTicker::GetCoreTicker().Tick(0.05f);

    const auto ReopenMenu = ParsePerfJsonObj(GI->GetDiagnosticsJson())->GetObjectField(TEXT("source_menu"));
    TestEqual(TEXT("SaveSlots reopened on Page 6"), ReopenMenu->GetIntegerField(TEXT("page")), 6);
    TestEqual(TEXT("Slot 2 immediately reflects newly saved Chapter 2"), ReopenMenu->GetArrayField(TEXT("rows"))[1]->AsObject()->GetIntegerField(TEXT("chapter")), 2);

    auto MetricObj = MakeShared<FJsonObject>();
    MetricObj->SetNumberField(TEXT("polls"), 60);
    MetricObj->SetNumberField(TEXT("mean_ms"), MeanMs);
    MetricObj->SetNumberField(TEXT("p95_ms"), P95Ms);
    MetricObj->SetNumberField(TEXT("max_ms"), MaxMs);
    MetricObj->SetNumberField(TEXT("disk_reads_delta"), static_cast<double>(DiskReadsDelta));
    MetricObj->SetNumberField(TEXT("game_copies_delta"), static_cast<double>(GameCopiesDelta));
    MetricObj->SetNumberField(TEXT("json_bytes"), LastDiag.Len());
    RecordPerfMetricSection(TEXT("scenario_1a_save_slots"), MetricObj);

    return !HasAnyErrors();
}

// ============================================================================
// 1B: Defeating Enemy Item Drop (StoryReward + Full-Party Portraits + Death Pool)
// ============================================================================
IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FBattlefieldEnemyDropSmoothnessPerfTest,
    "DragonSwords.Perf.BattlefieldSmoothness.EnemyDropRewardPortraitsAndDeathPool",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FBattlefieldEnemyDropSmoothnessPerfTest::RunTest(const FString&)
{
    FPerfCheckpointBuilder Builder;
    FString Error;
    if (!Builder.LoadBaseCheckpoint(FPaths::ProjectDir() / TEXT("Tests/Core/Fixtures/chapter2-spell0-precast.fd2"), Error))
    {
        AddError(Error);
        return false;
    }

    const FString SavesDir = FPaths::Combine(
        FPaths::ProjectIntermediateDir(),
        FString::Printf(TEXT("PerfDropReward_%s"), *FGuid::NewGuid().ToString()));
    ON_SCOPE_EXIT { MoveTempDirToTrashSafe(SavesDir); };

    int32 EnemySlot = 16;
    if (!Builder.WriteFieldCheckpoint(
            SavesDir,
            0,
            2,
            [&](fd2::Game& Game, FFd2DosStory&, fd2::SourceRuntimeContext& Ctx, FString& Why)
            {
                const auto* Saul = Game.FindUnit(fd2::RuntimeSlot(0));
                const auto* Enemy = Game.FindUnit(fd2::RuntimeSlot(EnemySlot));
                if (!Saul || !Enemy || !Enemy->Alive()) { Why = TEXT("Missing live Saul or Enemy 16"); return false; }
                auto WriteUnit = [&](int32 Slot, uint32 Off, unsigned W, uint32 Val)
                {
                    return Ctx.WriteMemory(fd2::SourceRuntimeContext::UnitBuffer + Slot * 80 + Off, W, Val) == fd2::VmMemoryResult::Handled;
                };
                if (!WriteUnit(EnemySlot, 0x40, 2, 1) ||
                    !WriteUnit(EnemySlot, 0x4e, 2, 0) ||
                    !WriteUnit(EnemySlot, 0x31, 1, 0) || !WriteUnit(EnemySlot, 0x32, 2, 198))
                {
                    Why = TEXT("Failed to configure Enemy 16 1-HP item drop");
                    return false;
                }
                const int32 FillPool[] = {56, 192, 193, 206, 196, 194, 195, 45};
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
                        while (PoolIdx < UE_ARRAY_COUNT(FillPool) && Used.Contains(FillPool[PoolIdx])) ++PoolIdx;
                        const int32 ItemId = FillPool[PoolIdx++];
                        Used.Add(ItemId);
                        if (!WriteUnit(0, 0x0au + I * 2, 2, static_cast<uint32>(ItemId) << 8))
                        {
                            Why = TEXT("Failed to fill Saul 8/8 inventory");
                            return false;
                        }
                    }
                }
                return true;
            },
            Error))
    {
        AddError(Error);
        return false;
    }

    auto* RulesGI = NewObject<UFd2DosGameInstance>();
    RulesGI->SetExternalPresentation(true);
    RulesGI->Init();
    RulesGI->SetSavesDirectoryOverride(SavesDir);
    RulesGI->OnStart();
    ON_SCOPE_EXIT { RulesGI->Shutdown(); };

    auto* GI = NewObject<UDragonGameInstance>();
    GI->SetExternalPresentation(true);
    GI->Init();
    ON_SCOPE_EXIT { GI->Shutdown(); };

    const auto LoadRep = ParsePerfJsonObj(RulesGI->SubmitCommandJson(TEXT("{\"action\":\"load\",\"slot\":0,\"pool\":\"field\"}")));
    if (!TestTrue(TEXT("Load drop-reward fixture"), LoadRep.IsValid() && LoadRep->GetBoolField(TEXT("ok"))))
    {
        return false;
    }
    FTSTicker::GetCoreTicker().Tick(0.05f);

    // Prewarm a 12-character party spanning both "package" UTexture2D portraits and ".cmip" portraits (> 24 old cap!)
    auto* UI = GI->GetSubsystem<UDragonUiResources>();
    auto* Residency = GI->GetSubsystem<UDragonResidencySubsystem>();
    const TArray<int32> PartyForms = {0, 1, 2, 3, 4, 6, 8, 11, 13, 32, 35, 50};
    TArray<FSoftObjectPath> PortraitPkgs;
    UI->CollectDialoguePortraitPackagesForForms(PartyForms, PortraitPkgs);
    Residency->Request(TEXT("PerfPortraitPackages"), PortraitPkgs, EDragonResidencyTier::Chapter, 80);
    FlushAsyncLoading();
    UI->PrewarmDialoguePortraitsForForms(PartyForms);
    TestTrue(TEXT("WarmCachedPortraitTextures finishes background predecode & texture creation"), UI->WarmCachedPortraitTextures(256, true));

    UI->ResetPortraitPerfCounters();

    // Trigger real enemy kill -> StoryReward Stage 1 -> Stage 2 -> Stage 3 (8/8 full bag)
    const FString AttackCmd = FString::Printf(TEXT("{\"action\":\"attack\",\"actor\":0,\"target\":%d}"), EnemySlot);
    TestTrue(TEXT("Attack adjacent enemy"), ParsePerfJsonObj(RulesGI->SubmitCommandJson(AttackCmd))->GetBoolField(TEXT("ok")));

    bool bReachedRewardStage1 = false;
    for (int32 Step = 0; Step < 280; ++Step)
    {
        FTSTicker::GetCoreTicker().Tick(0.05f);
        const auto D = ParsePerfJsonObj(RulesGI->GetDiagnosticsJson());
        const auto R = D->GetObjectField(TEXT("story_reward"));
        if (R->GetBoolField(TEXT("active")) && R->GetIntegerField(TEXT("stage")) == 1 && R->GetBoolField(TEXT("awaiting_confirmation")))
        {
            bReachedRewardStage1 = true;
            break;
        }
        const auto S = D->GetObjectField(TEXT("story"));
        if (!R->GetBoolField(TEXT("active")) && S->GetBoolField(TEXT("awaiting_confirmation")))
        {
            RulesGI->HandleKey(EKeys::Enter);
        }
    }
    if (!TestTrue(TEXT("Enemy defeat reaches StoryReward Stage 1"), bReachedRewardStage1))
    {
        return false;
    }

    // Measure PrepareDialoguePortrait + PrepareInformationPortrait across ALL 12 party forms (including switches)
    double MaxPortraitPairMs = 0.0;
    double SumPortraitPairMs = 0.0;
    for (int32 Pass = 0; Pass < 2; ++Pass)
    {
        for (int32 Form : PartyForms)
        {
            const double T0 = FPlatformTime::Seconds();
            UI->PrepareItemKindIcons();
            UI->PrepareDialoguePortrait(Form, false);
            UI->PrepareInformationPortrait(Form);
            const double DtMs = (FPlatformTime::Seconds() - T0) * 1000.0;
            MaxPortraitPairMs = FMath::Max(MaxPortraitPairMs, DtMs);
            SumPortraitPairMs += DtMs;
            TestNotNull(*FString::Printf(TEXT("Form %d dialogue portrait ready"), Form), UI->DialoguePortrait(0));
            TestNotNull(*FString::Printf(TEXT("Form %d info portrait ready"), Form), UI->InformationPortrait(false));
        }
    }
    const double MeanPortraitPairMs = SumPortraitPairMs / double(PartyForms.Num() * 2);

    // Also measure 60Hz fast-poll GetDiagnosticsJson + Deserialize during active StoryReward modal
    double MaxRewardPollMs = 0.0;
    double SumRewardPollMs = 0.0;
    for (int32 Iter = 0; Iter < 30; ++Iter)
    {
        const double T0 = FPlatformTime::Seconds();
        const FString Raw = RulesGI->GetDiagnosticsJson();
        TSharedPtr<FJsonObject> Parsed;
        FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Raw), Parsed);
        const double DtMs = (FPlatformTime::Seconds() - T0) * 1000.0;
        MaxRewardPollMs = FMath::Max(MaxRewardPollMs, DtMs);
        SumRewardPollMs += DtMs;
    }
    const double MeanRewardPollMs = SumRewardPollMs / 30.0;

    // Also verify BeginUnitDeath pooled FX actors (0 runtime SpawnActor on kill)
    UWorld* TestWorld = UWorld::CreateWorld(EWorldType::Game, false);
    if (!TestNotNull(TEXT("Create transient world for BeginUnitDeath pool benchmark"), TestWorld))
    {
        return false;
    }
    FWorldContext& TempWorldCtx = GEngine->CreateNewWorldContext(EWorldType::Game);
    TempWorldCtx.SetCurrentWorld(TestWorld);
    ON_SCOPE_EXIT
    {
        GEngine->DestroyWorldContext(TestWorld);
        TestWorld->DestroyWorld(false);
    };
    TestWorld->SetGameInstance(GI);
    AStoryDirector* Director = TestWorld->SpawnActor<AStoryDirector>();
    Director->WarmUnitDeathAssets();
    Director->ResetSmoothnessPerfCounters();
    FStoryUnit DummyEnemy;
    DummyEnemy.Form = 96;
    DummyEnemy.Cell = FIntPoint(8, 13);
    const double DeathT0 = FPlatformTime::Seconds();
    Director->BeginUnitDeath(EnemySlot, DummyEnemy);
    const double DeathMs = (FPlatformTime::Seconds() - DeathT0) * 1000.0;
    const int64 RuntimeDeathSpawns = Director->GetUnitDeathRuntimeSpawnCount();
    Director->CleanupStoryActors();

    UE_LOG(LogTemp, Display, TEXT("[Perf154][EnemyDrop] 12 forms x2 PrepareDialogue+Info: mean=%.4f ms, max=%.4f ms, sync_load_obj=%lld, sync_cmip_decode=%lld, reward_poll_mean=%.4f ms, death_begin=%.4f ms (spawns=%lld)"),
        MeanPortraitPairMs, MaxPortraitPairMs,
        static_cast<long long>(UI->GetSyncPortraitLoadObjectCount()),
        static_cast<long long>(UI->GetSyncPortraitCmipDecodeCount()),
        MeanRewardPollMs, DeathMs, static_cast<long long>(RuntimeDeathSpawns));

    TestEqual(TEXT("Zero synchronous LoadObject<UTexture2D> calls during drop reward portraits"), UI->GetSyncPortraitLoadObjectCount(), int64(0));
    TestEqual(TEXT("Zero synchronous .cmip disk reads/decompressions on main thread"), UI->GetSyncPortraitCmipDecodeCount(), int64(0));
    TestTrue(*FString::Printf(TEXT("Max PrepareDialoguePortrait + PrepareInformationPortrait %.4f ms < 1.0 ms"), MaxPortraitPairMs), MaxPortraitPairMs < 1.0);
    TestEqual(TEXT("Zero runtime SpawnActor sets during BeginUnitDeath (hit prewarmed pool)"), RuntimeDeathSpawns, int64(0));

    auto MetricObj = MakeShared<FJsonObject>();
    MetricObj->SetNumberField(TEXT("party_forms_tested"), PartyForms.Num());
    MetricObj->SetNumberField(TEXT("portrait_pair_mean_ms"), MeanPortraitPairMs);
    MetricObj->SetNumberField(TEXT("portrait_pair_max_ms"), MaxPortraitPairMs);
    MetricObj->SetNumberField(TEXT("sync_load_object_count"), static_cast<double>(UI->GetSyncPortraitLoadObjectCount()));
    MetricObj->SetNumberField(TEXT("sync_cmip_decode_count"), static_cast<double>(UI->GetSyncPortraitCmipDecodeCount()));
    MetricObj->SetNumberField(TEXT("reward_poll_mean_ms"), MeanRewardPollMs);
    MetricObj->SetNumberField(TEXT("reward_poll_max_ms"), MaxRewardPollMs);
    MetricObj->SetNumberField(TEXT("begin_unit_death_ms"), DeathMs);
    MetricObj->SetNumberField(TEXT("unit_death_runtime_spawns"), static_cast<double>(RuntimeDeathSpawns));
    RecordPerfMetricSection(TEXT("scenario_1b_enemy_drop_reward"), MetricObj);

    return !HasAnyErrors();
}

// ============================================================================
// 1C: Ch10_TacticalMap Dragon Knight >= 150-Cell Flight Range & Zero Rebuild
// ============================================================================
IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FBattlefieldDragonKnightRangeSmoothnessPerfTest,
    "DragonSwords.Perf.BattlefieldSmoothness.DragonKnightLargeRangeSelection",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FBattlefieldDragonKnightRangeSmoothnessPerfTest::RunTest(const FString&)
{
    const FString Ch10PkgName = TEXT("/Game/Chapters/Ch10/Maps/Ch10_TacticalMap");
    if (!TestTrue(TEXT("Ch10_TacticalMap package exists on disk"), FPackageName::DoesPackageExist(Ch10PkgName)))
    {
        return false;
    }
    UPackage* Ch10Pkg = LoadPackage(nullptr, *Ch10PkgName, LOAD_None);
    TestNotNull(TEXT("Ch10_TacticalMap package loads cleanly"), Ch10Pkg);

    auto* GI = NewObject<UDragonGameInstance>();
    GI->SetExternalPresentation(true);
    GI->Init();
    GI->OnStart();
    ON_SCOPE_EXIT { GI->Shutdown(); };

    // 1. Start real Chapter 10 (MapId = 9, 31x45 = 1,395 lava/cliff cells) in fd2::Game and compute authentic Dragon Knight flight range
    FString DbRaw, DbErr;
    TSharedPtr<FJsonObject> DbJson;
    if (!FFileHelper::LoadFileToString(DbRaw, *(FPaths::ProjectContentDir() / TEXT("Dos/db.json"))) ||
        !FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(DbRaw), DbJson) || !DbJson.IsValid())
    {
        AddError(TEXT("Failed to load Content/Dos/db.json"));
        return false;
    }
    fd2::Database CoreDb;
    if (!FFd2DosDatabase::Build(DbJson, CoreDb, DbErr))
    {
        AddError(DbErr);
        return false;
    }
    fd2::Game Ch10Game;
    TestTrue(TEXT("LoadDatabase & NewGame Chapter 10"), Ch10Game.LoadDatabase(CoreDb).ok && Ch10Game.NewGame(0, fd2::ChapterId(10), fd2::Difficulty::Easy).ok);
    const fd2::Map* Ch10Map = Ch10Game.CurrentMap();
    if (!TestNotNull(TEXT("Ch10 CurrentMap valid"), Ch10Map)) return false;
    TestEqual(TEXT("Ch10 map id is 9"), Ch10Map->id.value, 9);

    // Promote slot 0 to Dragon Knight (Job 19, Form 35, Move 12) centered on Ch10 lava/cliff board (15, 22)
    auto& UnitsMut = const_cast<std::vector<fd2::Unit>&>(Ch10Game.State().units);
    if (!TestTrue(TEXT("Ch10 has units"), !UnitsMut.empty())) return false;
    UnitsMut[0].job = 19;
    UnitsMut[0].form = fd2::ResourceIndex(35);
    UnitsMut[0].move = 12;
    UnitsMut[0].cell = fd2::Cell{15, 22};
    UnitsMut[0].acted = false;

    const auto MovePaths = Ch10Game.Movement(UnitsMut[0].slot);
    TArray<TSharedPtr<FJsonValue>> SelectedCellsJson;
    for (const auto& P : MovePaths)
    {
        if (P.canStop)
        {
            auto C = MakeShared<FJsonObject>();
            C->SetNumberField(TEXT("x"), P.cell.x);
            C->SetNumberField(TEXT("y"), P.cell.y);
            SelectedCellsJson.Add(MakeShared<FJsonValueObject>(C));
        }
    }
    const int32 RangeCellCount = SelectedCellsJson.Num();
    TestTrue(*FString::Printf(TEXT("Dragon Knight stoppable flight range (%d cells) >= 150 cells on Ch10_TacticalMap"), RangeCellCount), RangeCellCount >= 150);

    // Start GI on Chapter 10 so GetDiagnosticsJson() has authentic Ch10 map dimensions, units & terrain_cells
    TestTrue(TEXT("GI new_game chapter 10"), ParsePerfJsonObj(GI->SubmitCommandJson(TEXT("{\"action\":\"new_game\",\"chapter\":10,\"difficulty\":\"easy\",\"seed\":0}")))->GetBoolField(TEXT("ok")));
    auto Ch10State = ParsePerfJsonObj(GI->GetDiagnosticsJson());
    Ch10State->GetObjectField(TEXT("field_presentation"))->SetArrayField(TEXT("selected_cells"), SelectedCellsJson);
    Ch10State->GetObjectField(TEXT("player_target_selection"))->SetNumberField(TEXT("source_cursor_mode"), 1);
    Ch10State->GetObjectField(TEXT("cursor"))->SetNumberField(TEXT("x"), 15);
    Ch10State->GetObjectField(TEXT("cursor"))->SetNumberField(TEXT("y"), 22);

    // 2. Spawn AStoryDirector in a live Game UWorld with physics scene & Ch10_TacticalMap geometry/shard
    UWorld* World = UWorld::CreateWorld(EWorldType::Game, true);
    if (!TestNotNull(TEXT("Create Game UWorld for Ch10 MapSelection benchmark"), World))
    {
        return false;
    }
    FWorldContext& Ch10WorldCtx = GEngine->CreateNewWorldContext(EWorldType::Game);
    Ch10WorldCtx.SetCurrentWorld(World);
    ON_SCOPE_EXIT
    {
        GEngine->DestroyWorldContext(World);
        World->DestroyWorld(true);
    };
    World->SetGameInstance(GI);

    AStoryDirector* Director = World->SpawnActor<AStoryDirector>();
    if (!TestNotNull(TEXT("Spawn AStoryDirector"), Director)) return false;
    Director->bTactical = true;
    World->InitializeActorsForPlay(FURL());
    if (AWorldSettings* WS = World->GetWorldSettings())
    {
        WS->NotifyBeginPlay();
        WS->NotifyMatchStarted();
    }
    Director->TacticalState = Ch10State;
    Director->ForceInitMapSelectionForTest();
    TestFalse(TEXT("SelectionMesh initial Bounds contain zero NaNs"), Director->SelectionMesh->Bounds.ContainsNaN());

    // Ensure baseline empty-range state is settled before clicking Dragon Knight movement
    Ch10State->GetObjectField(TEXT("field_presentation"))->SetArrayField(TEXT("selected_cells"), {});
    Director->ForceUpdateMapSelectionForTest();
    TestFalse(TEXT("SelectionMesh empty-range Bounds contain zero NaNs"), Director->SelectionMesh->Bounds.ContainsNaN());

    // Now expand the >= 150-cell Dragon Knight flight range!
    Ch10State->GetObjectField(TEXT("field_presentation"))->SetArrayField(TEXT("selected_cells"), SelectedCellsJson);
    Director->ResetSmoothnessPerfCounters();

    const double FirstT0 = FPlatformTime::Seconds();
    Director->ForceUpdateMapSelectionForTest();
    const double FirstFrameMs = (FPlatformTime::Seconds() - FirstT0) * 1000.0;
    TestFalse(TEXT("SelectionMesh expanded-range Bounds contain zero NaNs"), Director->SelectionMesh->Bounds.ContainsNaN());

    const int64 FirstFrameTraces = Director->GetGroundLineTraceCount();
    const int64 FirstFrameProxyRebuilds = Director->GetSelectionSceneProxyRebuildCount();
    const int64 Sec0UpdatesAfterFirst = Director->GetSelectionSection0UpdateCount();

    TestEqual(TEXT("Zero LineTraceSingleByChannel calls on first frame of Dragon Knight movement expansion"), FirstFrameTraces, int64(0));
    TestEqual(TEXT("Zero FProceduralMeshSceneProxy rebuilds on first frame of Dragon Knight movement expansion"), FirstFrameProxyRebuilds, int64(0));
    TestEqual(TEXT("Section 0 updated in-place exactly once on range expansion"), Sec0UpdatesAfterFirst, int64(1));
    TestTrue(*FString::Printf(TEXT("Dragon Knight %d-cell first-frame UpdateMapSelection %.4f ms < 1.5 ms"), RangeCellCount, FirstFrameMs), FirstFrameMs < 1.5);

    // 3. Steady-State 60-Frame Benchmark while 200+ cell range & breathing cursor remain active
    TArray<double> SteadyMs;
    SteadyMs.Reserve(60);
    double SteadySumMs = 0.0;
    double SteadyMaxMs = 0.0;
    for (int32 Frame = 0; Frame < 60; ++Frame)
    {
        const double T0 = FPlatformTime::Seconds();
        Director->ForceUpdateMapSelectionForTest();
        const double DtMs = (FPlatformTime::Seconds() - T0) * 1000.0;
        SteadyMs.Add(DtMs);
        SteadySumMs += DtMs;
        SteadyMaxMs = FMath::Max(SteadyMaxMs, DtMs);
    }
    const double SteadyMeanMs = SteadySumMs / 60.0;
    const double SteadyP95Ms = Percentile95(SteadyMs);

    TestEqual(TEXT("Section 0 cache hit 60/60 steady frames (0 redundant Section 0 updates)"), Director->GetSelectionSection0UpdateCount(), Sec0UpdatesAfterFirst);
    TestEqual(TEXT("Zero SceneProxy rebuilds across 60 steady frames"), Director->GetSelectionSceneProxyRebuildCount(), int64(0));
    TestEqual(TEXT("Zero raycasts across 60 steady frames"), Director->GetGroundLineTraceCount(), int64(0));
    TestTrue(*FString::Printf(TEXT("Dragon Knight steady-state mean UpdateMapSelection %.4f ms < 0.15 ms"), SteadyMeanMs), SteadyMeanMs < 0.15);
    TestTrue(*FString::Printf(TEXT("Dragon Knight steady-state p95 UpdateMapSelection %.4f ms < 0.15 ms"), SteadyP95Ms), SteadyP95Ms < 0.15);

    // 4. Cursor hover across 20 distinct Dragon Knight tiles: Section 0 stays cached, 0 proxy rebuilds
    for (int32 HoverIdx = 0; HoverIdx < FMath::Min(20, SelectedCellsJson.Num()); ++HoverIdx)
    {
        const auto CellObj = SelectedCellsJson[HoverIdx]->AsObject();
        Ch10State->GetObjectField(TEXT("cursor"))->SetNumberField(TEXT("x"), CellObj->GetIntegerField(TEXT("x")));
        Ch10State->GetObjectField(TEXT("cursor"))->SetNumberField(TEXT("y"), CellObj->GetIntegerField(TEXT("y")));
        Director->ForceUpdateMapSelectionForTest();
    }
    TestEqual(TEXT("Cursor hovering across 20 Dragon Knight cells triggers 0 Section 0 updates"), Director->GetSelectionSection0UpdateCount(), Sec0UpdatesAfterFirst);
    TestEqual(TEXT("Cursor hovering across 20 Dragon Knight cells triggers 0 SceneProxy rebuilds"), Director->GetSelectionSceneProxyRebuildCount(), int64(0));

    // 5. Fallback non-CellZ raycast-prewarm verification: clear authored CellZ, spawn collision plane, prewarm once, verify 0 runtime traces!
    if (UStaticMesh* PlaneMesh = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Plane.Plane")))
    {
        if (AStaticMeshActor* GroundActor = World->SpawnActor<AStaticMeshActor>(FVector(0.f, 0.f, 0.f), FRotator::ZeroRotator))
        {
            GroundActor->SetActorScale3D(FVector(500.f, 500.f, 1.f));
            GroundActor->GetStaticMeshComponent()->SetStaticMesh(PlaneMesh);
            GroundActor->GetStaticMeshComponent()->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
            GroundActor->GetStaticMeshComponent()->SetCollisionResponseToAllChannels(ECR_Block);
        }
    }
    Director->ClearAuthoredCellZForFallbackTest();
    Director->PrewarmGroundGrid(Ch10Map->width, Ch10Map->height);
    Director->ResetSmoothnessPerfCounters();
    Ch10State->GetObjectField(TEXT("field_presentation"))->SetArrayField(TEXT("selected_cells"), {});
    Director->ForceUpdateMapSelectionForTest();
    Ch10State->GetObjectField(TEXT("field_presentation"))->SetArrayField(TEXT("selected_cells"), SelectedCellsJson);
    Director->ForceUpdateMapSelectionForTest();
    TestEqual(TEXT("Even without authored cell_z, PrewarmGroundGrid ensures 0 runtime LineTraceSingleByChannel calls"), Director->GetGroundLineTraceCount(), int64(0));

    UE_LOG(LogTemp, Display, TEXT("[Perf154][DragonKnightCh10] cells=%d, first_frame=%.4f ms, steady_mean=%.4f ms, steady_p95=%.4f ms, steady_max=%.4f ms, traces=%lld, proxy_rebuilds=%lld"),
        RangeCellCount, FirstFrameMs, SteadyMeanMs, SteadyP95Ms, SteadyMaxMs,
        static_cast<long long>(Director->GetGroundLineTraceCount()),
        static_cast<long long>(Director->GetSelectionSceneProxyRebuildCount()));

    auto MetricObj = MakeShared<FJsonObject>();
    MetricObj->SetStringField(TEXT("map"), Ch10PkgName);
    MetricObj->SetNumberField(TEXT("map_width"), Ch10Map->width);
    MetricObj->SetNumberField(TEXT("map_height"), Ch10Map->height);
    MetricObj->SetNumberField(TEXT("dragon_knight_range_cells"), RangeCellCount);
    MetricObj->SetNumberField(TEXT("first_frame_ms"), FirstFrameMs);
    MetricObj->SetNumberField(TEXT("steady_mean_ms"), SteadyMeanMs);
    MetricObj->SetNumberField(TEXT("steady_p95_ms"), SteadyP95Ms);
    MetricObj->SetNumberField(TEXT("steady_max_ms"), SteadyMaxMs);
    MetricObj->SetNumberField(TEXT("runtime_line_traces"), static_cast<double>(Director->GetGroundLineTraceCount()));
    MetricObj->SetNumberField(TEXT("scene_proxy_rebuilds"), static_cast<double>(Director->GetSelectionSceneProxyRebuildCount()));
    RecordPerfMetricSection(TEXT("scenario_1c_dragon_knight_ch10"), MetricObj);

    Director->CleanupStoryActors();
    return !HasAnyErrors();
}
#endif
