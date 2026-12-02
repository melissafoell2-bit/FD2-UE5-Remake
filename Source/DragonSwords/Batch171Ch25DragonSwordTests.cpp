#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
#include "CoreMinimal.h"
#include "BattleDirector.h"
#include "Components/PointLightComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/Level.h"
#include "Engine/PointLight.h"
#include "Engine/StaticMesh.h"
#include "Engine/StaticMeshActor.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "UObject/Package.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FBatch171Ch25DragonSwordTest,
    "DragonSwords.Batch171.Ch25DragonSwordGuardianBattleAndMapProps",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FBatch171Ch25DragonSwordTest::RunTest(const FString&)
{
    // 1. Verify ABattleDirector::ResolveBattleSide across all camp pairings,
    //    specifically Ch25 D55 Fire Dragon (slot 17, camp 1 NPC) vs Sol (slot 0, camp 0 Friend).
    auto CheckPair = [&](const TCHAR* Label,
        bool bSupport, bool bSingle,
        int32 ActorSlot, int32 ActorCamp,
        int32 PartnerSlot, int32 PartnerCamp,
        int32 ExpActorSide, int32 ExpActorScreen,
        int32 ExpPartnerSide, int32 ExpPartnerScreen)
    {
        int32 ActorSide = -1, ActorScreen = -1, PartnerSide = -1, PartnerScreen = -1;
        ABattleDirector::ResolveBattleSide(bSupport, bSingle, ActorSlot, ActorSlot, PartnerSlot, ActorCamp, ActorCamp, PartnerCamp, ActorSide, ActorScreen);
        ABattleDirector::ResolveBattleSide(bSupport, bSingle, PartnerSlot, ActorSlot, PartnerSlot, PartnerCamp, ActorCamp, PartnerCamp, PartnerSide, PartnerScreen);
        TestEqual(FString::Printf(TEXT("%s actor side"), Label), ActorSide, ExpActorSide);
        TestEqual(FString::Printf(TEXT("%s actor screen_side"), Label), ActorScreen, ExpActorScreen);
        TestEqual(FString::Printf(TEXT("%s partner side"), Label), PartnerSide, ExpPartnerSide);
        TestEqual(FString::Printf(TEXT("%s partner screen_side"), Label), PartnerScreen, ExpPartnerScreen);
        if (!bSingle)
        {
            TestNotEqual(FString::Printf(TEXT("%s sides never collide"), Label), ActorSide, PartnerSide);
            TestNotEqual(FString::Printf(TEXT("%s screen sides never collide"), Label), ActorScreen, PartnerScreen);
        }
    };

    // Standard Friend vs Enemy (both directions)
    CheckPair(TEXT("Friend attacks Enemy"), false, false, 0, 0, 20, 2, 0, 0, 1, 1);
    CheckPair(TEXT("Enemy attacks Friend"), false, false, 20, 2, 0, 0, 1, 1, 0, 0);
    // Allied NPC vs Enemy (both directions)
    CheckPair(TEXT("NPC attacks Enemy"), false, false, 18, 1, 20, 2, 0, 0, 1, 1);
    CheckPair(TEXT("Enemy attacks NPC"), false, false, 20, 2, 18, 1, 1, 1, 0, 0);
    // Ch25 D55 Fire Dragon (slot 17, camp 1 NPC) attacks Sol (slot 0, camp 0 Friend):
    // Sol (our side) stays on Left (0, 0), Fire Dragon guardian takes Right (1, 1).
    CheckPair(TEXT("Ch25 D55 Fire Dragon vs Sol"), false, false, 17, 1, 0, 0, 1, 1, 0, 0);
    CheckPair(TEXT("Sol vs NPC challenger"), false, false, 0, 0, 17, 1, 0, 0, 1, 1);
    // Same-camp hostile scripted fallback never collides
    CheckPair(TEXT("Same-camp fallback (NPC vs NPC)"), false, false, 17, 1, 18, 1, 1, 1, 0, 0);
    // Support cast duets & self-casts retain original behavior
    CheckPair(TEXT("Support duet Friend->Friend"), true, false, 1, 0, 0, 0, 0, 0, 1, 1);
    CheckPair(TEXT("Support duet Enemy->Enemy"), true, false, 20, 2, 21, 2, 0, 1, 1, 0);
    CheckPair(TEXT("Support self-cast Friend"), true, true, 0, 0, 0, 0, 0, 0, 0, 0);
    CheckPair(TEXT("Support self-cast Enemy"), true, true, 20, 2, 20, 2, 0, 1, 0, 1);

    // 2. Verify Ch25_TacticalMap contains cooked-safe Dragon Sword props & sword light near (10, 0)
    //    CellToWorld(10, 0) for Map 24: Origin (1200, 2600) + 10 * (-100, 0) + 0 * (0, -100) = (200, 2600).
    UPackage* MapPkg = LoadPackage(nullptr, TEXT("/Game/Chapters/Ch25/Maps/Ch25_TacticalMap"), LOAD_None);
    if (!TestNotNull(TEXT("Ch25_TacticalMap loads"), MapPkg))
    {
        return false;
    }
    UWorld* MapWorld = FindObject<UWorld>(MapPkg, TEXT("Ch25_TacticalMap"));
    if (!TestNotNull(TEXT("Ch25_TacticalMap UWorld valid"), MapWorld) ||
        !TestNotNull(TEXT("Ch25_TacticalMap PersistentLevel valid"), MapWorld->PersistentLevel.Get()))
    {
        return false;
    }

    int32 SwordMeshCount = 0;
    int32 SwordFireMeshCount = 0;
    int32 SwordStoneMeshCount = 0;
    int32 SwordLightCount = 0;
    const FVector2D SwordCell2D(200.0, 2600.0);

    for (AActor* Actor : MapWorld->PersistentLevel->Actors)
    {
        if (!Actor) continue;
        TInlineComponentArray<UStaticMeshComponent*> Smcs(Actor);
        for (UStaticMeshComponent* SMC : Smcs)
        {
            if (!SMC) continue;
            UStaticMesh* Mesh = SMC->GetStaticMesh();
            if (!Mesh) continue;
            const FString Name = Mesh->GetName();
            if (Name.Equals(TEXT("SM_Map25_Sword"))) ++SwordMeshCount;
            else if (Name.Equals(TEXT("SM_Map25_SwordFire"))) ++SwordFireMeshCount;
            else if (Name.Equals(TEXT("SM_Map25_SwordStone"))) ++SwordStoneMeshCount;
        }
        if (APointLight* PL = Cast<APointLight>(Actor))
        {
            if (PL->PointLightComponent &&
                (PL->GetName().Contains(TEXT("LampSword")) ||
                 FVector2D::Distance(FVector2D(PL->GetActorLocation()), SwordCell2D) <= 65.f))
            {
                ++SwordLightCount;
            }
        }
    }

    TestEqual(TEXT("Ch25_TacticalMap has SM_Map25_Sword"), SwordMeshCount, 1);
    TestEqual(TEXT("Ch25_TacticalMap has SM_Map25_SwordFire"), SwordFireMeshCount, 1);
    TestEqual(TEXT("Ch25_TacticalMap has SM_Map25_SwordStone"), SwordStoneMeshCount, 1);
    TestEqual(TEXT("Ch25_TacticalMap has 1 sword point light near (10,0)"), SwordLightCount, 1);

    UE_LOG(LogTemp, Display,
        TEXT("[Batch171] Ch25DragonSwordGuardianBattleAndMapProps PASS: sword=%d fire=%d stone=%d light=%d"),
        SwordMeshCount, SwordFireMeshCount, SwordStoneMeshCount, SwordLightCount);
    return !HasAnyErrors();
}
#endif
