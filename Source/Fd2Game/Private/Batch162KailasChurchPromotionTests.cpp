#if WITH_DEV_AUTOMATION_TESTS
#include "CoreMinimal.h"
#include "Fd2DosAssets.h"
#include "Fd2DosDatabase.h"
#include "Fd2DosStory.h"
#include "Fd2DosTown.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FBatch162KailasChurchPromotionFixTest,
    "DragonSwords.Batch162.KailasChurchPromotionExclusionAndAudit",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FBatch162KailasChurchPromotionFixTest::RunTest(const FString&)
{
    FFd2DosAssets Assets;
    fd2::Database Database;
    FString Error;
    if (!TestTrue(TEXT("Load Dos assets"), Assets.Load(FPaths::ProjectContentDir() / TEXT("Dos"), Error)) ||
        !TestTrue(TEXT("Build Fd2Core database"), FFd2DosDatabase::Build(Assets.Data(), Database, Error)))
    {
        AddError(Error);
        return false;
    }

    // Load Town UI manifest to verify every promotable pair also has complete UI bust assets.
    FString ManifestText;
    TSharedPtr<FJsonObject> ManifestObj;
    if (!TestTrue(TEXT("Load Town manifest.json"), FFileHelper::LoadFileToString(ManifestText, *(FPaths::ProjectContentDir() / TEXT("Remake/UI/Town/manifest.json")))) ||
        !TestTrue(TEXT("Parse Town manifest.json"), FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(ManifestText), ManifestObj) && ManifestObj.IsValid()))
    {
        return false;
    }
    const TSharedPtr<FJsonObject> ManifestEntries = ManifestObj->GetObjectField(TEXT("entries"));

    // Build an isolated post-Ch1 town runtime state (identical clean setup to OriginalTownPromotionFlow).
    const auto ComponentData = MakeShared<FJsonObject>(*Assets.Data());
    ComponentData->RemoveField(TEXT("source_startup"));
    fd2::Game Seed;
    FFd2DosStory SeedStory;
    if (!TestTrue(TEXT("Seed database"), Seed.LoadDatabase(Database).ok) ||
        !TestTrue(TEXT("Seed new game"), Seed.NewGame(0x4321).ok) ||
        !TestTrue(TEXT("Seed story init"), SeedStory.Initialize(ComponentData, Seed, Error)) ||
        !TestTrue(TEXT("Seed intro"), SeedStory.BeginIntro(1, Error)))
    {
        AddError(Error);
        return false;
    }
    for (int32 Step = 0; Step < 30000 && SeedStory.Presentation().Active; ++Step)
    {
        SeedStory.Advance(0.0625, (Step + 1) * 0.0625);
        if (SeedStory.Presentation().AwaitingConfirmation)
        {
            SeedStory.Confirm();
        }
        if (SeedStory.Presentation().Faulted)
        {
            AddError(SeedStory.Presentation().Error);
            return false;
        }
    }
    FString SeedContext, SeedMachine;
    if (!TestFalse(TEXT("Seed intro completed"), SeedStory.Presentation().Active) ||
        !TestTrue(TEXT("Save seed runtime state"), SeedStory.SaveRuntimeState(SeedContext, SeedMachine, Error)))
    {
        AddError(Error);
        return false;
    }
    const auto SeedState = Seed.Serialize();

    auto MakeTownSession = [&](fd2::Game& Game, FFd2DosStory& Story, FFd2DosTown& Town, TArray<FColor>& Current, double& Clock) -> bool
    {
        if (!Game.LoadDatabase(Database).ok || !Game.Deserialize(SeedState).ok ||
            !Story.Initialize(ComponentData, Game, Error) ||
            !Story.RestoreRuntimeState(SeedContext, SeedMachine, Error))
        {
            AddError(Error);
            return false;
        }
        auto* Context = Story.SourceRuntime();
        fd2::SourceDispatch Dispatch;
        fd2::SourceDispatchCompletion Completion;
        fd2::VmState Returned;
        if (!Context ||
            !Context->BeginDispatch({fd2::SourceDispatchKind::Outro, fd2::ChapterId(1)}, Dispatch).ok ||
            !Context->BindGlobal(0x3c03, 4, 1).ok ||
            !Context->CompleteDispatch(Returned, Completion).ok)
        {
            AddError(TEXT("Failed to enter interchapter town boundary"));
            return false;
        }
        const auto* Master = Assets.Palette(TEXT("master"));
        if (!Master)
        {
            AddError(TEXT("Missing master palette"));
            return false;
        }
        Current = *Master;
        Clock = 3000.37;
        FFd2TownCallbacks Callbacks;
        Callbacks.RequestMusic = [](int32, int32, double, FString&) { return true; };
        Callbacks.DrawTokens = [](FFd2IndexedCanvas&, const TArray<int32>&, int32, int32, int32, uint8, int32, bool) {};
        Callbacks.ReadSourcePaletteBase = [Master](TArray<FColor>& Out, FString&) { Out = *Master; return true; };
        Callbacks.ReadCurrentPalette = [&Current](TArray<FColor>& Out) { Out = Current; };
        Callbacks.WriteSourcePalette = [&Current](const TArray<FColor>& Colors) { Current = Colors; };
        Callbacks.SourceSeconds = [&Clock]() { return Clock; };
        FFd2IndexedCanvas Frame;
        Frame.SetPalette(Current);
        if (!Town.Initialize(Assets, Game, Story, MoveTemp(Callbacks), Error) || !Town.Begin(Frame, Error))
        {
            AddError(Error);
            return false;
        }
        return true;
    };

    // -------------------------------------------------------------------------
    // Scenario 1: Kailas ONLY (form=16, id8=16, job=15 Dragon Swordsman, lv=203)
    //             in party alongside already-promoted Saul (form=50, job=17 Hero, lv=230).
    //             Church -> Promote must exclude Kailas, speak empty SID 591,
    //             and return cleanly to Church Interior with ZERO freeze/error.
    // -------------------------------------------------------------------------
    {
        fd2::Game Game;
        FFd2DosStory Story;
        FFd2DosTown Town;
        TArray<FColor> Current;
        double Clock = 0.0;
        if (!MakeTownSession(Game, Story, Town, Current, Clock))
        {
            return false;
        }
        auto* Context = Story.SourceRuntime();
        // Member 0 -> already-promoted Hero Saul (form=50, job=17, lv=230)
        // Member 1 -> Kailas (form=16, id8=16, job=15 Dragon Swordsman, lv=203)
        // Other members -> lv=1
        const uint32 At0 = fd2::SourceRuntimeContext::PartyBuffer + 0 * 80;
        const uint32 At1 = fd2::SourceRuntimeContext::PartyBuffer + 1 * 80;
        TestTrue(TEXT("Set Member 0 already promoted"),
                 Context->WriteMemory(At0 + 7, 1, 50) == fd2::VmMemoryResult::Handled &&
                 Context->WriteMemory(At0 + 0x20, 1, 17) == fd2::VmMemoryResult::Handled &&
                 Context->WriteMemory(At0 + 0x21, 1, 230) == fd2::VmMemoryResult::Handled);
        TestTrue(TEXT("Set Member 1 as Kailas (form=16, id8=16, job=15 Dragon Swordsman, lv=203)"),
                 Context->WriteMemory(At1 + 7, 1, 16) == fd2::VmMemoryResult::Handled &&
                 Context->WriteMemory(At1 + 8, 1, 16) == fd2::VmMemoryResult::Handled &&
                 Context->WriteMemory(At1 + 0x20, 1, 15) == fd2::VmMemoryResult::Handled &&
                 Context->WriteMemory(At1 + 0x21, 1, 203) == fd2::VmMemoryResult::Handled);

        fd2::ResourceIndex RawCoreTarget;
        TestTrue(TEXT("Raw Fd2Core PartyPromotionTarget still matches original FD2.EXE 0x28556 (zero-drift)"),
                 Context->PartyPromotionTarget(fd2::PartyIndex(1), RawCoreTarget).ok && RawCoreTarget.value == 48);

        fd2::ResourceIndex TownTarget;
        TestFalse(TEXT("FFd2DosTown::ResolvePromotionTarget rejects already-2nd-tier Kailas (form=16, job=15)"),
                  Town.ResolvePromotionTarget(1, TownTarget));

        Town.OpenInterior(4); // Church
        for (int32 I = 0; I < 3; ++I) Town.HandleKey(EKeys::Right);
        Town.HandleKey(EKeys::Enter); // Promote

        for (int32 Step = 0; Step < 2000 && Town.PromotionFlow != FFd2DosTown::EPromotionFlow::GreetingWait; ++Step)
        {
            Clock += 0.025;
            Town.Advance(0.025);
            if (!TestTrue(TEXT("No error during empty promotion greeting"), Town.LastError().IsEmpty())) return false;
        }
        TestEqual(TEXT("Empty promotion greeting uses SID 591 (no eligible members)"), Town.PromotionString, 591);
        TestEqual(TEXT("Kailas is NOT in promotion candidate Choices"), Town.Choices.Num(), 0);

        Town.HandleKey(EKeys::Enter);
        Clock += 0.025;
        Town.Advance(0.025);
        TestEqual(TEXT("Returns cleanly to Church Interior"), static_cast<int32>(Town.Page), static_cast<int32>(FFd2DosTown::EPage::Interior));
        TestFalse(TEXT("No active presentation or lock"), Town.PresentationActive());
        TestTrue(TEXT("Zero fatal error text"), Town.LastError().IsEmpty());

        // Defensive check: even if Execute(EAction::Promote) were ever forced on Kailas, it must NOT fault/freeze!
        Town.Member = 1;
        Town.Execute(FFd2DosTown::EAction::Promote);
        TestTrue(TEXT("Defensive Execute(Promote) on Kailas never sets fatal ErrorText"), Town.LastError().IsEmpty());
        TestFalse(TEXT("Defensive Execute(Promote) on Kailas never starts visual"), Town.PromotionActive);
    }

    // -------------------------------------------------------------------------
    // Scenario 2: Mixed Party — 1st-tier Saul (form=0, job=1, lv=20) AND
    //             2nd-tier Kailas (form=16, job=15, lv=203).
    //             Only Saul appears in Church Promotion, promotes cleanly to 32,
    //             and post-promotion refresh returns cleanly to Interior (excluding Kailas).
    // -------------------------------------------------------------------------
    {
        fd2::Game Game;
        FFd2DosStory Story;
        FFd2DosTown Town;
        TArray<FColor> Current;
        double Clock = 0.0;
        if (!MakeTownSession(Game, Story, Town, Current, Clock))
        {
            return false;
        }
        auto* Context = Story.SourceRuntime();
        const uint32 At0 = fd2::SourceRuntimeContext::PartyBuffer + 0 * 80;
        const uint32 At1 = fd2::SourceRuntimeContext::PartyBuffer + 1 * 80;
        // Member 0: 1st-tier Saul (form=0, job=1, lv=20, empty inventory so ordinary target 32)
        Context->WriteMemory(At0 + 7, 1, 0);
        Context->WriteMemory(At0 + 0x20, 1, 1);
        Context->WriteMemory(At0 + 0x21, 1, 20);
        for (int32 Slot = 0; Slot < 8; ++Slot) Context->WriteMemory(At0 + 0x0a + Slot * 2, 2, 0x0080);
        // Member 1: 2nd-tier Kailas (form=16, id8=16, job=15, lv=203)
        Context->WriteMemory(At1 + 7, 1, 16);
        Context->WriteMemory(At1 + 8, 1, 16);
        Context->WriteMemory(At1 + 0x20, 1, 15);
        Context->WriteMemory(At1 + 0x21, 1, 203);

        Town.OpenInterior(4);
        for (int32 I = 0; I < 3; ++I) Town.HandleKey(EKeys::Right);
        Town.HandleKey(EKeys::Enter);

        for (int32 Step = 0; Step < 2000 && Town.PromotionFlow != FFd2DosTown::EPromotionFlow::GreetingWait; ++Step)
        {
            Clock += 0.025;
            Town.Advance(0.025);
        }
        TestEqual(TEXT("Mixed party opens SID 592 choose greeting"), Town.PromotionString, 592);
        Town.HandleKey(EKeys::Enter);
        Clock += 0.025;
        Town.Advance(0.025);
        TestEqual(TEXT("Mixed party opens EPage::Promote"), static_cast<int32>(Town.Page), static_cast<int32>(FFd2DosTown::EPage::Promote));
        TestEqual(TEXT("Only 1st-tier Saul appears (Kailas excluded)"), Town.Choices.Num(), 1);
        if (Town.Choices.Num() == 1)
        {
            TestEqual(TEXT("Sole eligible choice is member 0 (Saul)"), Town.Choices[0], 0);
        }

        // Complete Saul's promotion and verify post-promotion re-scan finds 0 eligible (still excluding Kailas)
        Town.HandleKey(EKeys::Enter); // Select Saul
        for (int32 Step = 0; Step < 2000 && Town.Page != FFd2DosTown::EPage::Confirm; ++Step)
        {
            Clock += 0.025;
            Town.Advance(0.025);
        }
        TestEqual(TEXT("Reached promotion confirm page for Saul"), static_cast<int32>(Town.Page), static_cast<int32>(FFd2DosTown::EPage::Confirm));
        Town.HandleKey(EKeys::Enter); // Confirm Yes
        TestTrue(TEXT("Saul promotion ceremony started"), Town.PromotionActive);
        for (int32 Step = 0; Step < 5000 && (Town.PresentationActive() || Context->State().pendingPartyPromotion.has_value()); ++Step)
        {
            if (Story.Presentation().AwaitingConfirmation) Town.HandleKey(EKeys::Enter);
            Clock += 0.05;
            Town.Advance(0.05);
            if (!TestTrue(TEXT("Zero error throughout Saul promotion + post-scan"), Town.LastError().IsEmpty())) return false;
        }
        TestEqual(TEXT("Saul promoted to Sword Saint form 32"), Game.State().party[0].form.value, 32);
        TestEqual(TEXT("Kailas untouched at form 16 job 15"), Game.State().party[1].form.value, 16);
        TestEqual(TEXT("Kailas job untouched at 15 (Dragon Swordsman)"), Game.State().party[1].job, 15);
        TestEqual(TEXT("Returned cleanly to Church Interior after all valid promotions"), static_cast<int32>(Town.Page), static_cast<int32>(FFd2DosTown::EPage::Interior));
    }

    // -------------------------------------------------------------------------
    // Scenario 3: Exhaustive Audit across ALL 32 Playable Characters (id 0..31)
    // -------------------------------------------------------------------------
    {
        fd2::Game Game;
        FFd2DosStory Story;
        FFd2DosTown Town;
        TArray<FColor> Current;
        double Clock = 0.0;
        if (!MakeTownSession(Game, Story, Town, Current, Clock))
        {
            return false;
        }
        auto* Context = Story.SourceRuntime();
        const uint32 At0 = fd2::SourceRuntimeContext::PartyBuffer + 0 * 80;
        const auto& PartyDb = Assets.Data()->GetArrayField(TEXT("party"));
        const auto& SpecItems = Assets.Data()->GetObjectField(TEXT("ui"))
            ->GetObjectField(TEXT("interiors"))
            ->GetObjectField(TEXT("church"))
            ->GetObjectField(TEXT("promotion"))
            ->GetArrayField(TEXT("special_items_by_form"));

        int32 ValidPromotionsVerified = 0;
        int32 PrePromotedExcluded = 0;
        for (int32 Id = 0; Id < PartyDb.Num(); ++Id)
        {
            const auto P = PartyDb[Id]->AsObject();
            const int32 Job = P->GetIntegerField(TEXT("job_code"));
            const bool ExpectedPromotable = (Id < 18 && Id != 7 && Id != 16 && Job >= 1 && Job <= 8);

            // Clear inventory & set member 0 to (form=Id, id8=Id, job=Job, lv=25)
            Context->WriteMemory(At0 + 7, 1, static_cast<uint32>(Id));
            Context->WriteMemory(At0 + 8, 1, static_cast<uint32>(Id));
            Context->WriteMemory(At0 + 0x20, 1, static_cast<uint32>(Job));
            Context->WriteMemory(At0 + 0x21, 1, 25);
            for (int32 Slot = 0; Slot < 8; ++Slot) Context->WriteMemory(At0 + 0x0a + Slot * 2, 2, 0x0080);

            fd2::ResourceIndex Target;
            const bool CanPromote = Town.ResolvePromotionTarget(0, Target);
            TestEqual(FString::Printf(TEXT("Char %d (job=%d) ordinary promotion eligibility"), Id, Job), CanPromote, ExpectedPromotable);
            if (!ExpectedPromotable)
            {
                ++PrePromotedExcluded;
                continue;
            }
            TestEqual(FString::Printf(TEXT("Char %d ordinary target == %d"), Id, Id + 32), Target.value, Id + 32);
            TestTrue(FString::Printf(TEXT("Char %d -> %d UI busts exist"), Id, Target.value),
                     ManifestEntries->HasField(FString::Printf(TEXT("promotion/bust/%d/0"), Id)) &&
                     ManifestEntries->HasField(FString::Printf(TEXT("promotion/bust/%d/1"), Id)) &&
                     ManifestEntries->HasField(FString::Printf(TEXT("promotion/bust/%d/0"), Target.value)) &&
                     ManifestEntries->HasField(FString::Printf(TEXT("promotion/bust/%d/1"), Target.value)));
            ++ValidPromotionsVerified;

            // Check special-item promotion path if character has one
            const int32 SpecItem = static_cast<int32>(SpecItems[Id]->AsNumber());
            if (SpecItem != 255)
            {
                Context->WriteMemory(At0 + 0x0a, 2, static_cast<uint32>(SpecItem) << 8);
                fd2::ResourceIndex SpecTarget;
                TestTrue(FString::Printf(TEXT("Char %d special item %d eligible"), Id, SpecItem),
                         Town.ResolvePromotionTarget(0, SpecTarget) && SpecTarget.value == Id + 50);
                TestTrue(FString::Printf(TEXT("Char %d -> %d special UI busts exist"), Id, SpecTarget.value),
                         ManifestEntries->HasField(FString::Printf(TEXT("promotion/bust/%d/0"), SpecTarget.value)) &&
                         ManifestEntries->HasField(FString::Printf(TEXT("promotion/bust/%d/1"), SpecTarget.value)));
                ++ValidPromotionsVerified;
            }
            // Yuni (form=9) Spirit Tear (item 90) -> Summoner (form=52)
            if (Id == 9)
            {
                Context->WriteMemory(At0 + 0x0a, 2, static_cast<uint32>(90) << 8);
                fd2::ResourceIndex YuniTarget;
                TestTrue(TEXT("Yuni (form=9) + item 90 -> Summoner (52)"),
                         Town.ResolvePromotionTarget(0, YuniTarget) && YuniTarget.value == 52);
                TestTrue(TEXT("Yuni -> 52 UI busts exist"),
                         ManifestEntries->HasField(TEXT("promotion/bust/52/0")) &&
                         ManifestEntries->HasField(TEXT("promotion/bust/52/1")));
                ++ValidPromotionsVerified;
            }
        }
        TestEqual(TEXT("All 31 valid 1st->2nd tier promotion routes verified"), ValidPromotionsVerified, 31);
        TestEqual(TEXT("All 16 already-2nd-tier/special characters (Lancelot 7, Kailas 16, 18..31) excluded"), PrePromotedExcluded, 16);
    }

    return true;
}
#endif
