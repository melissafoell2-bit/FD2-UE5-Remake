#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
#include "CoreMinimal.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "BattleCameraPolicy.h"
#include "BattleDirector.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/Level.h"
#include "Engine/StaticMeshActor.h"
#include "Engine/World.h"
#include "LevelSequence.h"
#include "Materials/MaterialInterface.h"
#include "Misc/AutomationTest.h"
#include "MovieScene.h"
#include "UObject/Package.h"
#include "UObject/UnrealType.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FBatch170Ch25SceneAlignmentTest,
    "DragonSwords.Batch170.Ch25BattleSceneAlignmentAndParallaxMath",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FBatch170Ch25SceneAlignmentTest::RunTest(const FString&)
{
    // 1. Exact homothety parallax compensation math verification
    const FVector Cam0(-60.0, -960.0, 195.0);
    const FVector StatueCardLoc(197.946, 979.976, 391.583);
    const FVector StatueCardScale(2.2838, 3.5243, 1.0);
    const FVector SwordCardLoc(-613.569, 991.714, 531.367);
    const FVector SwordCardScale(1.3564, 2.5505, 1.0);
    const FRotator CardRot(0.0, 180.0, 85.2);

    // 1a. Identity at authored CAM_Game_UE
    {
        FVector OutLoc, OutScale;
        TestTrue(TEXT("ComputeParallaxCardTransform identity succeeds"),
            ABattleDirector::ComputeParallaxCardTransform(Cam0, Cam0, StatueCardLoc, StatueCardScale, 2604.0, OutLoc, OutScale));
        TestTrue(TEXT("Identity location matches authored within 1e-4 cm"), OutLoc.Equals(StatueCardLoc, 1e-4));
        TestTrue(TEXT("Identity scale matches authored within 1e-5"), OutScale.Equals(StatueCardScale, 1e-5));
    }

    // 1b. Zero-pixel ray invariance across lifted/pulled-back and orbited cameras for all 4 quad corners
    const TArray<FDragonCameraPose> TestPoses = {
        { FVector(-60.0, -1260.0, 325.0), FRotator(-4.8, 90.0, 0.0), 31.0f },  // Lifted + pulled back (Form 069 / Form 106)
        { FVector(90.0, -1120.0, 265.0),  FRotator(-6.2, 84.0, 0.0), 34.5f },  // Group B/C dynamic orbit + zoom
    };
    struct FTestCard { const TCHAR* Name; FVector Loc; FVector Scale; double AnchorY; };
    const FTestCard Cards[] = {
        { TEXT("Statue"), StatueCardLoc, StatueCardScale, 2604.0 },
        { TEXT("Sword"),  SwordCardLoc,  SwordCardScale,  3598.0 },
    };

    const FVector LocalCorners[] = {
        FVector(-50.0, -50.0, 0.0),
        FVector( 50.0, -50.0, 0.0),
        FVector(-50.0,  50.0, 0.0),
        FVector( 50.0,  50.0, 0.0),
    };

    for (const FTestCard& Card : Cards)
    {
        const double TVirt = (Card.AnchorY - Cam0.Y) / (Card.Loc.Y - Cam0.Y);
        const FVector VirtCenter = Cam0 + (Card.Loc - Cam0) * TVirt;
        const FTransform VirtXf(CardRot, VirtCenter, FVector(Card.Scale.X * TVirt, Card.Scale.Y * TVirt, Card.Scale.Z));

        for (const FDragonCameraPose& Pose : TestPoses)
        {
            FVector OutLoc, OutScale;
            TestTrue(FString::Printf(TEXT("%s transform succeeds under shifted camera"), Card.Name),
                ABattleDirector::ComputeParallaxCardTransform(Cam0, Pose.Location, Card.Loc, Card.Scale, Card.AnchorY, OutLoc, OutScale));
            TestTrue(FString::Printf(TEXT("%s stays on safe front depth plane"), Card.Name),
                FMath::IsNearlyEqual(OutLoc.Y, Card.Loc.Y, 1e-4));

            const FTransform LiveXf(CardRot, OutLoc, OutScale);
            for (const FVector& LocalPt : LocalCorners)
            {
                const FVector VirtWorld = VirtXf.TransformPosition(LocalPt);
                const FVector LiveWorld = LiveXf.TransformPosition(LocalPt);
                const float Vx = FDragonBattleCameraPolicy::ScreenX(VirtWorld, Pose, 36.0f);
                const float Vy = FDragonBattleCameraPolicy::ScreenY(VirtWorld, Pose, 20.25f);
                const float Lx = FDragonBattleCameraPolicy::ScreenX(LiveWorld, Pose, 36.0f);
                const float Ly = FDragonBattleCameraPolicy::ScreenY(LiveWorld, Pose, 20.25f);
                TestTrue(FString::Printf(TEXT("%s corner ScreenX zero parallax (err=%.6f)"), Card.Name, FMath::Abs(Vx - Lx)),
                    FMath::Abs(Vx - Lx) < 1e-4f);
                TestTrue(FString::Printf(TEXT("%s corner ScreenY zero parallax (err=%.6f)"), Card.Name, FMath::Abs(Vy - Ly)),
                    FMath::Abs(Vy - Ly) < 1e-4f);
            }
        }
    }

    // 1c. Past-plane camera safety guard
    {
        FVector OutLoc, OutScale;
        TestFalse(TEXT("Camera past card front plane safely rejects and restores authored transform"),
            ABattleDirector::ComputeParallaxCardTransform(Cam0, FVector(0.0, 1200.0, 200.0), StatueCardLoc, StatueCardScale, 2604.0, OutLoc, OutScale));
        TestTrue(TEXT("Fallback preserves authored location"), OutLoc.Equals(StatueCardLoc, 1e-4));
    }

    // 2. Asset audit: Ch25_Battle GeometryCaches (15/15 running & looping) + CARD25 (7/7 Movable)
    UPackage* MapPkg = LoadPackage(nullptr, TEXT("/Game/Chapters/Ch25/Battle/Maps/Ch25_Battle"), LOAD_None);
    if (!TestNotNull(TEXT("Ch25_Battle map package loads"), MapPkg))
    {
        return false;
    }
    UWorld* MapWorld = FindObject<UWorld>(MapPkg, TEXT("Ch25_Battle"));
    if (!TestNotNull(TEXT("Ch25_Battle UWorld found"), MapWorld) || !TestNotNull(TEXT("PersistentLevel valid"), MapWorld->PersistentLevel.Get()))
    {
        return false;
    }

    int32 GcCount = 0;
    int32 GcRunningCount = 0;
    int32 GcLoopingCount = 0;
    int32 CardCount = 0;
    int32 CardMovableCount = 0;

    for (AActor* Actor : MapWorld->PersistentLevel->Actors)
    {
        if (!Actor)
        {
            continue;
        }
        if (Actor->GetClass()->GetName() == TEXT("GeometryCacheActor"))
        {
            ++GcCount;
            for (UActorComponent* Comp : Actor->GetComponents())
            {
                if (Comp && Comp->GetClass()->GetName() == TEXT("GeometryCacheComponent"))
                {
                    if (FBoolProperty* RunProp = FindFProperty<FBoolProperty>(Comp->GetClass(), TEXT("bRunning")))
                    {
                        if (RunProp->GetPropertyValue_InContainer(Comp))
                        {
                            ++GcRunningCount;
                        }
                    }
                    if (FBoolProperty* LoopProp = FindFProperty<FBoolProperty>(Comp->GetClass(), TEXT("bLooping")))
                    {
                        if (LoopProp->GetPropertyValue_InContainer(Comp))
                        {
                            ++GcLoopingCount;
                        }
                    }
                }
            }
        }
        if (AStaticMeshActor* SmActor = Cast<AStaticMeshActor>(Actor))
        {
            if (UStaticMeshComponent* Smc = SmActor->GetStaticMeshComponent())
            {
                UMaterialInterface* Mat0 = Smc->GetNumMaterials() > 0 ? Smc->GetMaterial(0) : nullptr;
                if (Mat0 && Mat0->GetName().Contains(TEXT("T25_Vol_")))
                {
                    ++CardCount;
                    if (Smc->Mobility == EComponentMobility::Movable)
                    {
                        ++CardMovableCount;
                    }
                }
            }
        }
    }

    AddInfo(FString::Printf(TEXT("[Batch170] Ch25_Battle GeometryCaches=%d (running=%d, looping=%d), CARD25=%d (movable=%d)"),
        GcCount, GcRunningCount, GcLoopingCount, CardCount, CardMovableCount));
    TestEqual(TEXT("Ch25_Battle has exactly 15 GeometryCacheActors"), GcCount, 15);
    TestEqual(TEXT("All 15 Ch25_Battle GeometryCaches have bRunning=true"), GcRunningCount, 15);
    TestEqual(TEXT("All 15 Ch25_Battle GeometryCaches have bLooping=true"), GcLoopingCount, 15);
    TestEqual(TEXT("Ch25_Battle has all 7 CARD25_T25_Vol_* actors"), CardCount, 7);
    TestEqual(TEXT("All 7 CARD25 actors have Mobility=Movable"), CardMovableCount, 7);

    // 3. Asset audit: M_AE_12f53710b694_F2 and M_AE_9fbfdfe37f83_F2 wired to MPC25_Time
    IAssetRegistry& AssetRegistry = FModuleManager::LoadModuleChecked<FAssetRegistryModule>(TEXT("AssetRegistry")).Get();
    AssetRegistry.WaitForCompletion();
    const FName MpcPkg(TEXT("/Game/Shared/MaterialParameterCollection/3478287cea28/MPC25_Time"));
    for (const TCHAR* MatPkgStr : {
        TEXT("/Game/Shared/Material/0fec33abc0ed/M_AE_12f53710b694_F2"),
        TEXT("/Game/Shared/Material/fff8ff8fd50c/M_AE_9fbfdfe37f83_F2"),
    })
    {
        TArray<FName> Deps;
        AssetRegistry.GetDependencies(FName(MatPkgStr), Deps, UE::AssetRegistry::EDependencyCategory::Package);
        TestTrue(FString::Printf(TEXT("%s depends on MPC25_Time"), MatPkgStr), Deps.Contains(MpcPkg));
    }

    // 4. Asset audit: SEQ_Ch25 has no orphaned deleted-jet GeometryCache dependencies
    {
        TArray<FName> SeqDeps;
        AssetRegistry.GetDependencies(FName(TEXT("/Game/Shared/LevelSequence/5216b1f8bcfc/SEQ_Ch25")), SeqDeps, UE::AssetRegistry::EDependencyCategory::Package);
        TestTrue(TEXT("SEQ_Ch25 depends on MPC25_Time"), SeqDeps.Contains(MpcPkg));
        for (const TCHAR* DeletedJet : { TEXT("GC_9367f8854bfa"), TEXT("GC_28afe685963b"), TEXT("GC_94ced15d3138") })
        {
            const bool bHasOrphan = SeqDeps.ContainsByPredicate([&](const FName& D) { return D.ToString().Contains(DeletedJet); });
            TestFalse(FString::Printf(TEXT("SEQ_Ch25 no longer references deleted jet %s"), DeletedJet), bHasOrphan);
        }
    }

    return true;
}
#endif
