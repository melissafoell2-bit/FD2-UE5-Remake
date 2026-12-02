#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
#include "CoreMinimal.h"
#include "CineCameraActor.h"
#include "CineCameraComponent.h"
#include "Components/RectLightComponent.h"
#include "Components/SpotLightComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/Level.h"
#include "Engine/PostProcessVolume.h"
#include "Engine/RectLight.h"
#include "Engine/SpotLight.h"
#include "Engine/StaticMeshActor.h"
#include "Engine/World.h"
#include "Fd2Core.h"
#include "Fd2DosDatabase.h"
#include "Fd2SourceRuntime.h"
#include "Materials/Material.h"
#include "Materials/MaterialExpressionCustom.h"
#include "Materials/MaterialExpressionTime.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "UObject/Package.h"

namespace
{
bool LoadB188Database(fd2::Database& OutDb, FString& OutError)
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

bool BuildAiScenario(
    const fd2::Database& BaseDb,
    const fd2::Unit& EnemyProto,
    const std::vector<fd2::Unit>& PartyProtos,
    std::uint8_t EnemyAiMode,
    fd2::Game& OutGame,
    fd2::SourceRuntimeContext& OutCtx,
    fd2::RuntimeSlot& OutEnemySlot,
    FString& OutErr)
{
    fd2::Database Synth = BaseDb;
    int WalkableTerrain = 0;
    for (int T = 0; T < 16; ++T)
    {
        if (BaseDb.moveCosts[1][T] > 0 && BaseDb.moveCosts[1][T] <= 2)
        {
            WalkableTerrain = T;
            break;
        }
    }
    fd2::Map TestMap;
    TestMap.id = fd2::MapId(98);
    TestMap.width = 16;
    TestMap.height = 16;
    TestMap.terrain.assign(16 * 16, WalkableTerrain);
    Synth.maps.push_back(TestMap);

    fd2::Chapter Ch;
    Ch.id = fd2::ChapterId(98);
    Ch.map = fd2::MapId(98);
    for (const auto& P : PartyProtos)
    {
        Ch.playerStarts.push_back(P.cell);
    }
    fd2::Spawn Sp;
    Sp.unit = EnemyProto;
    Sp.startsActive = true;
    Ch.spawns.push_back(Sp);

    Synth.chapters.push_back(Ch);
    Synth.initialParty = PartyProtos;

    auto R = OutGame.LoadDatabase(Synth);
    if (!R.ok) { OutErr = UTF8_TO_TCHAR(R.message.c_str()); return false; }

    fd2::SourceRuntimeData SData;
    SData.introEntries.fill(1u);
    SData.outroEntries.fill(1u);
    SData.gateEntries.fill(1u);
    SData.eventEntries.fill(1u);
    fd2::SourceFieldData SField;
    SField.map = fd2::MapId(98);
    SField.width = 16;
    SField.height = 16;
    SField.control.assign(0x90, 0);
    SField.control[1] = static_cast<std::uint8_t>(PartyProtos.size());
    SData.fields.push_back(std::move(SField));

    R = OutCtx.Configure(OutGame, std::move(SData));
    if (!R.ok) { OutErr = UTF8_TO_TCHAR(R.message.c_str()); return false; }

    R = OutGame.NewGame(188, fd2::ChapterId(98));
    if (!R.ok) { OutErr = UTF8_TO_TCHAR(R.message.c_str()); return false; }

    R = OutCtx.ReloadField(fd2::MapId(98), true);
    if (!R.ok) { OutErr = UTF8_TO_TCHAR(R.message.c_str()); return false; }

    // Advance phase: Friend -> Npc -> Enemy
    R = OutGame.EndPhase();
    if (!R.ok) { OutErr = UTF8_TO_TCHAR(R.message.c_str()); return false; }
    R = OutGame.EndPhase();
    if (!R.ok) { OutErr = UTF8_TO_TCHAR(R.message.c_str()); return false; }

    OutEnemySlot = {};
    std::size_t PartyIdx = 0;
    for (const auto& U : OutGame.State().units)
    {
        const std::uint32_t Base = fd2::SourceRuntimeContext::UnitBuffer + static_cast<std::uint32_t>(U.slot.value) * 80;
        if (U.camp == fd2::Camp::Enemy)
        {
            OutEnemySlot = U.slot;
            OutCtx.WriteMemory(Base + 0x00, 1, static_cast<std::uint32_t>(EnemyProto.cell.x));
            OutCtx.WriteMemory(Base + 0x01, 1, static_cast<std::uint32_t>(EnemyProto.cell.y));
            OutCtx.WriteMemory(Base + 0x05, 1, 0);
            OutCtx.WriteMemory(Base + 0x08, 1, static_cast<std::uint32_t>(EnemyProto.sourceIdentityByte8));
            OutCtx.WriteMemory(Base + 0x34, 1, EnemyAiMode);
            OutCtx.WriteMemory(Base + 0x3b, 1, static_cast<std::uint32_t>(EnemyProto.move));
            OutCtx.WriteMemory(Base + 0x40, 2, static_cast<std::uint32_t>(EnemyProto.hp));
            OutCtx.WriteMemory(Base + 0x42, 2, static_cast<std::uint32_t>(EnemyProto.maxHp));
            OutCtx.WriteMemory(Base + 0x48, 2, static_cast<std::uint32_t>(EnemyProto.attack));
            OutCtx.WriteMemory(Base + 0x4a, 2, static_cast<std::uint32_t>(EnemyProto.defense));
        }
        else if (PartyIdx < PartyProtos.size())
        {
            const auto& P = PartyProtos[PartyIdx++];
            OutCtx.WriteMemory(Base + 0x00, 1, static_cast<std::uint32_t>(P.cell.x));
            OutCtx.WriteMemory(Base + 0x01, 1, static_cast<std::uint32_t>(P.cell.y));
            OutCtx.WriteMemory(Base + 0x05, 1, 0);
            OutCtx.WriteMemory(Base + 0x08, 1, static_cast<std::uint32_t>(P.sourceIdentityByte8));
            OutCtx.WriteMemory(Base + 0x34, 1, 0);
            OutCtx.WriteMemory(Base + 0x3b, 1, static_cast<std::uint32_t>(P.move));
            OutCtx.WriteMemory(Base + 0x40, 2, static_cast<std::uint32_t>(P.hp));
            OutCtx.WriteMemory(Base + 0x42, 2, static_cast<std::uint32_t>(P.maxHp));
            OutCtx.WriteMemory(Base + 0x48, 2, static_cast<std::uint32_t>(P.attack));
            OutCtx.WriteMemory(Base + 0x4a, 2, static_cast<std::uint32_t>(P.defense));
        }
    }
    if (!OutEnemySlot.Valid())
    {
        OutErr = TEXT("Enemy slot not found");
        return false;
    }
    return true;
}

fd2::Unit MakeTestUnit(
    fd2::Camp Camp,
    int Identity,
    fd2::Cell Cell,
    int Level,
    int Attack,
    int Defense,
    int Hp,
    fd2::ItemId WeaponId)
{
    fd2::Unit U;
    U.camp = Camp;
    U.character = fd2::CharacterId(Identity);
    U.sourceIdentityByte8 = Identity;
    U.form = fd2::ResourceIndex(Camp == fd2::Camp::Enemy ? 116 : 50);
    U.job = 1;
    U.level = Level;
    U.hp = U.maxHp = Hp;
    U.attack = Attack;
    U.defense = Defense;
    U.move = 5;
    U.cell = Cell;
    U.sourceRecord = fd2::RosterRecordIndex(Identity);
    if (WeaponId.value >= 0)
    {
        U.inventory[0] = {0x40, WeaponId}; // equipped weapon
    }
    return U;
}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FBatch188Ch30AndAiAggressionTest,
    "DragonSwords.Batch188.Ch30AndAiAggression",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FBatch188Ch30AndAiAggressionTest::RunTest(const FString&)
{
    // =========================================================================
    // 1. GLOBAL ENEMY AI AGGRESSION REGRESSION TESTS (OVERLEVELED PLAYER)
    // =========================================================================
    fd2::Database BaseDb;
    FString Err;
    if (!TestTrue(TEXT("Load Content/Dos/db.json"), LoadB188Database(BaseDb, Err)))
    {
        AddError(Err);
        return false;
    }

    // Pick a real melee weapon (rangeMin == 1, rangeMax == 1) from DOS DB
    fd2::ItemId MeleeWeapon(-1);
    for (const auto& It : BaseDb.items)
    {
        if (It.rangeMin == 1 && It.rangeMax == 1 && It.attack > 0)
        {
            MeleeWeapon = It.id;
            break;
        }
    }
    if (!TestTrue(TEXT("Found melee weapon in DOS DB"), MeleeWeapon.value >= 0))
    {
        return false;
    }

    // Case 1A: Low-level enemy (ATK 40) facing Lv.99 God-DEF Saul (DEF 500, HP 5000) -> MUST actively attack (score == 7)!
    {
        fd2::Unit Enemy = MakeTestUnit(fd2::Camp::Enemy, 40, {6, 6}, 5, 40, 20, 200, MeleeWeapon);
        fd2::Unit SaulGod = MakeTestUnit(fd2::Camp::Friend, 0, {6, 8}, 99, 600, 500, 5000, MeleeWeapon);

        fd2::Game G;
        fd2::SourceRuntimeContext Ctx;
        fd2::RuntimeSlot ESlot;
        if (!TestTrue(TEXT("Build Case 1A (overleveled Saul)"), BuildAiScenario(BaseDb, Enemy, {SaulGod}, 0, G, Ctx, ESlot, Err)))
        {
            AddError(Err);
            return false;
        }

        fd2::SourceAiEvaluation Eval;
        TestTrue(TEXT("EvaluateAi succeeds"), Ctx.EvaluateAi(ESlot, Eval).ok);
        TestEqual(TEXT("Low-damage physical attack scores 7 (>= 6 active threshold)"), Eval.physical.score, 7);
        TestEqual(TEXT("Physical command is Attack"), static_cast<int>(Eval.physical.command), static_cast<int>(fd2::CommandKind::Attack));

        // StepAi twice (pass 0 priority pass skips non-spell/item, pass 1 commits physical attack)
        bool bQueuedPhysicalAttack = false;
        for (int Step = 0; Step < 8; ++Step)
        {
            const auto SR = Ctx.StepAi();
            if (!TestTrue(FString::Printf(TEXT("StepAi step %d ok (%s)"), Step, UTF8_TO_TCHAR(SR.message.c_str())), SR.ok))
            {
                break;
            }
            if (Ctx.State().pendingSourceMove.has_value()
                && Ctx.State().pendingSourceMove->caller == fd2::SourceMoveCaller::AiPhysical)
            {
                bQueuedPhysicalAttack = true;
                break;
            }
        }
        TestTrue(TEXT("Mode 0 enemy actively queues AiPhysical attack against DEF 500 Saul"), bQueuedPhysicalAttack);
    }

    // Case 1B: Stationary Guard (mode == 2) adjacent to DEF 500 Saul -> MUST swing instead of Wait!
    {
        fd2::Unit Guard = MakeTestUnit(fd2::Camp::Enemy, 41, {6, 6}, 5, 40, 20, 200, MeleeWeapon);
        fd2::Unit SaulGod = MakeTestUnit(fd2::Camp::Friend, 0, {6, 7}, 99, 600, 500, 5000, MeleeWeapon);

        fd2::Game G;
        fd2::SourceRuntimeContext Ctx;
        fd2::RuntimeSlot ESlot;
        if (!TestTrue(TEXT("Build Case 1B (stationary guard)"), BuildAiScenario(BaseDb, Guard, {SaulGod}, 2, G, Ctx, ESlot, Err)))
        {
            AddError(Err);
            return false;
        }

        bool bGuardAttacked = false;
        for (int Step = 0; Step < 8; ++Step)
        {
            if (!Ctx.StepAi().ok) break;
            if (Ctx.State().pendingSourceMove.has_value()
                && Ctx.State().pendingSourceMove->caller == fd2::SourceMoveCaller::AiPhysical)
            {
                bGuardAttacked = true;
                break;
            }
        }
        TestTrue(TEXT("Mode 2 stationary guard actively attacks adjacent DEF 500 Saul"), bGuardAttacked);
    }

    // Case 1C: Target priority preservation — softer ally (DEF 10 -> score 8) MUST still beat DEF 500 tank (score 7)!
    {
        fd2::Unit Enemy = MakeTestUnit(fd2::Camp::Enemy, 42, {6, 6}, 10, 45, 20, 200, MeleeWeapon);
        fd2::Unit SaulGod = MakeTestUnit(fd2::Camp::Friend, 0, {6, 7}, 99, 600, 500, 5000, MeleeWeapon);
        fd2::Unit SoftMage = MakeTestUnit(fd2::Camp::Friend, 2, {7, 6}, 10, 25, 10, 300, MeleeWeapon);

        fd2::Game G;
        fd2::SourceRuntimeContext Ctx;
        fd2::RuntimeSlot ESlot;
        if (!TestTrue(TEXT("Build Case 1C (soft vs tank)"), BuildAiScenario(BaseDb, Enemy, {SaulGod, SoftMage}, 0, G, Ctx, ESlot, Err)))
        {
            AddError(Err);
            return false;
        }
        fd2::SourceAiEvaluation Eval;
        TestTrue(TEXT("EvaluateAi Case 1C ok"), Ctx.EvaluateAi(ESlot, Eval).ok);
        TestEqual(TEXT("Softer reachable target scores 8 > 7"), Eval.physical.score, 8);
        const auto* Chosen = G.FindUnit(Eval.physical.target);
        TestTrue(TEXT("AI smartly selects softer target (id=2) over DEF 500 tank"), Chosen && Chosen->sourceIdentityByte8 == 2);
    }

    // Case 1D: Sign-safe Saul tie-break — between two equal DEF 500 tanks, Saul (id=0) is still prioritized!
    {
        fd2::Unit Enemy = MakeTestUnit(fd2::Camp::Enemy, 43, {6, 6}, 10, 40, 20, 200, MeleeWeapon);
        fd2::Unit TankOther = MakeTestUnit(fd2::Camp::Friend, 3, {5, 6}, 99, 500, 500, 5000, MeleeWeapon);
        fd2::Unit SaulGod = MakeTestUnit(fd2::Camp::Friend, 0, {7, 6}, 99, 500, 500, 5000, MeleeWeapon);

        fd2::Game G;
        fd2::SourceRuntimeContext Ctx;
        fd2::RuntimeSlot ESlot;
        if (!TestTrue(TEXT("Build Case 1D (Saul tie-break)"), BuildAiScenario(BaseDb, Enemy, {TankOther, SaulGod}, 0, G, Ctx, ESlot, Err)))
        {
            AddError(Err);
            return false;
        }
        fd2::SourceAiEvaluation Eval;
        TestTrue(TEXT("EvaluateAi Case 1D ok"), Ctx.EvaluateAi(ESlot, Eval).ok);
        TestEqual(TEXT("Equal-DEF tie-break score is 7"), Eval.physical.score, 7);
        const auto* Chosen = G.FindUnit(Eval.physical.target);
        TestTrue(TEXT("Sign-safe Saul tie-break prioritizes Saul (id=0)"), Chosen && Chosen->sourceIdentityByte8 == 0);
    }

    // =========================================================================
    // 2. CH30 TACTICAL MAP REACTOR DISPLAY MATERIAL & BINDING
    // =========================================================================
    {
        UMaterial* ReactorMat = LoadObject<UMaterial>(nullptr, TEXT("/Game/Chapters/Ch30/Material/b188/M30c_ReactorScreen.M30c_ReactorScreen"));
        if (TestNotNull(TEXT("Load M30c_ReactorScreen"), ReactorMat))
        {
            bool bHasTime = false;
            bool bHasReactorCode = false;
            for (const UMaterialExpression* Expr : ReactorMat->GetExpressions())
            {
                if (Cast<UMaterialExpressionTime>(Expr)) bHasTime = true;
                if (const UMaterialExpressionCustom* Custom = Cast<UMaterialExpressionCustom>(Expr))
                {
                    if (Custom->Code.Contains(TEXT("RegionMap")) || Custom->Code.Contains(TEXT("osc")))
                    {
                        bHasReactorCode = true;
                    }
                }
            }
            TestTrue(TEXT("M30c_ReactorScreen driven by real-time Time node"), bHasTime);
            TestTrue(TEXT("M30c_ReactorScreen contains dynamic reactor parameter animation shader"), bHasReactorCode);
        }

        UPackage* MapPkg = LoadPackage(nullptr, TEXT("/Game/Chapters/Ch30/Maps/Ch30_TacticalMap"), LOAD_None);
        UWorld* MapW = MapPkg ? UWorld::FindWorldInPackage(MapPkg) : nullptr;
        if (TestNotNull(TEXT("Load Ch30_TacticalMap world"), MapW))
        {
            bool bFoundScreenSlot = false;
            for (AActor* A : MapW->PersistentLevel->Actors)
            {
                if (A && A->GetActorLabel() == TEXT("M30_Liquid"))
                {
                    if (AStaticMeshActor* SMA = Cast<AStaticMeshActor>(A))
                    {
                        UMaterialInterface* Mat1 = SMA->GetStaticMeshComponent()->GetMaterial(1);
                        bFoundScreenSlot = Mat1 && Mat1->GetPathName().Contains(TEXT("M30c_ReactorScreen"));
                    }
                }
            }
            TestTrue(TEXT("Ch30_TacticalMap M30_Liquid slot 1 bound to M30c_ReactorScreen"), bFoundScreenSlot);
        }
    }

    // =========================================================================
    // 3. CH30 BATTLE SCENE (DOF DISABLED + SOFT LIGHTING + VOLUMETRIC GALAXY)
    // =========================================================================
    {
        UMaterial* SpaceMat = LoadObject<UMaterial>(nullptr, TEXT("/Game/Shared/Material/1ed6bf8a0dcf/M30_SpaceFloor.M30_SpaceFloor"));
        if (TestNotNull(TEXT("Load M30_SpaceFloor"), SpaceMat))
        {
            bool bHasVolumetric = false;
            bool bHasLegacyCrossfade = false;
            bool bHasTime = false;
            for (const UMaterialExpression* Expr : SpaceMat->GetExpressions())
            {
                if (Cast<UMaterialExpressionTime>(Expr)) bHasTime = true;
                if (const UMaterialExpressionCustom* Custom = Cast<UMaterialExpressionCustom>(Expr))
                {
                    if (Custom->Code.Contains(TEXT("SliceDZ")) && Custom->Code.Contains(TEXT("OmegaCore")))
                    {
                        bHasVolumetric = true;
                    }
                    if (Custom->Code.Contains(TEXT("phA * wA + phB * wB")))
                    {
                        bHasLegacyCrossfade = true;
                    }
                }
            }
            TestTrue(TEXT("M30_SpaceFloor uses native Time expression"), bHasTime);
            TestTrue(TEXT("M30_SpaceFloor uses 3-slice volumetric differential-rotation parallax"), bHasVolumetric);
            TestFalse(TEXT("M30_SpaceFloor removed legacy 2-phase turntable crossfade ghosting"), bHasLegacyCrossfade);
        }

        UPackage* BattlePkg = LoadPackage(nullptr, TEXT("/Game/Chapters/Ch30/Battle/Maps/Ch30_GalaxyHall"), LOAD_None);
        UWorld* BattleW = BattlePkg ? UWorld::FindWorldInPackage(BattlePkg) : nullptr;
        if (TestNotNull(TEXT("Load Ch30_GalaxyHall world"), BattleW))
        {
            bool bCamSharp = false;
            bool bPpvSharpAndBalanced = false;
            bool bSoftKeys = true;
            bool bSoftDragon = false;
            for (AActor* A : BattleW->PersistentLevel->Actors)
            {
                if (!A) continue;
                const FString L = A->GetActorLabel();
                if (L == TEXT("CAM_Game"))
                {
                    if (ACineCameraActor* Cam = Cast<ACineCameraActor>(A))
                    {
                        UCineCameraComponent* CC = Cam->GetCineCameraComponent();
                        bCamSharp = CC && CC->FocusSettings.FocusMethod == ECameraFocusMethod::Disable
                            && CC->CurrentAperture >= 20.0f;
                    }
                }
                else if (L == TEXT("PPV"))
                {
                    if (APostProcessVolume* PPV = Cast<APostProcessVolume>(A))
                    {
                        const auto& S = PPV->Settings;
                        bPpvSharpAndBalanced = S.bOverride_DepthOfFieldFstop && S.DepthOfFieldFstop >= 22.0f
                            && S.bOverride_DepthOfFieldFocalDistance && S.DepthOfFieldFocalDistance == 0.0f
                            && S.AutoExposureBias <= 1.35f && S.BloomIntensity <= 0.50f;
                    }
                }
                else if (L == TEXT("L5_KeyL") || L == TEXT("L5_KeyR"))
                {
                    if (ASpotLight* SL = Cast<ASpotLight>(A))
                    {
                        if (SL->SpotLightComponent->Intensity > 90.0f || SL->SpotLightComponent->SpecularScale > 0.35f)
                        {
                            bSoftKeys = false;
                        }
                    }
                }
                else if (L == TEXT("L5_DragonRim"))
                {
                    if (ARectLight* RL = Cast<ARectLight>(A))
                    {
                        bSoftDragon = RL->RectLightComponent->Intensity <= 90.0f;
                    }
                }
            }
            TestTrue(TEXT("CAM_Game disabled Aperture/DOF blur (FocusMethod=Disable, f>=20)"), bCamSharp);
            TestTrue(TEXT("PPV disabled DOF blur & lowered EV/Bloom headroom"), bPpvSharpAndBalanced);
            TestTrue(TEXT("Channel-1 character key lights softened (<=90cd, SpecularScale<=0.35)"), bSoftKeys);
            TestTrue(TEXT("Channel-2 dragon rim light softened (<=90cd vs old 150cd)"), bSoftDragon);
        }
    }

    AddInfo(TEXT("[Batch188] Global Overleveled Enemy AI Aggression + Ch30 Reactor HUD + Ch30 Battle DOF/Lighting/VolumetricGalaxy Verified"));
    return !HasAnyErrors();
}
#endif
