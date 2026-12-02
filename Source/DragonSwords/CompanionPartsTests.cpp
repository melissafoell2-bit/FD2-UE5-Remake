#if WITH_DEV_AUTOMATION_TESTS
#include "BattleBodyAnchors.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "UObject/SoftObjectPath.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FDragonCompanionPartsTest,
    "DragonSwords.Battle.CompanionParts",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FDragonCompanionPartsTest::RunTest(const FString&)
{
    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
    if (!TestNotNull(TEXT("Create transient test world"), World))
    {
        return false;
    }

    ASkeletalMeshActor* Actor = World->SpawnActor<ASkeletalMeshActor>();
    if (!TestNotNull(TEXT("Spawn ASkeletalMeshActor"), Actor))
    {
        World->DestroyWorld(false);
        return false;
    }

    USkeletalMesh* RiderMesh = Cast<USkeletalMesh>(
        FSoftObjectPath(TEXT("/Game/Shared/BattleCharacters/Form001/SK_Form001.SK_Form001")).TryLoad());
    USkeletalMesh* DragonMesh = Cast<USkeletalMesh>(
        FSoftObjectPath(TEXT("/Game/Shared/BattleCharacters/Dragons104105127/SK_Dragon.SK_Dragon")).TryLoad());
    if (!TestNotNull(TEXT("Load primary test skeletal mesh"), RiderMesh) ||
        !TestNotNull(TEXT("Load companion test skeletal mesh"), DragonMesh))
    {
        World->DestroyWorld(false);
        return false;
    }

    USkeletalMeshComponent* Primary = Actor->GetSkeletalMeshComponent();
    Primary->SetSkeletalMeshAsset(RiderMesh);

    USkeletalMeshComponent* Companion = NewObject<USkeletalMeshComponent>(Actor);
    Companion->SetSkeletalMeshAsset(DragonMesh);
    Actor->AddInstanceComponent(Companion);
    Companion->SetupAttachment(Primary);
    Companion->RegisterComponent();

    USkeletalMeshComponent* DepthProxy = NewObject<USkeletalMeshComponent>(Actor);
    DepthProxy->SetSkeletalMeshAsset(RiderMesh);
    DepthProxy->SetLeaderPoseComponent(Primary, true, false);
    Actor->AddInstanceComponent(DepthProxy);
    DepthProxy->SetupAttachment(Primary);
    DepthProxy->RegisterComponent();

    int32 BodyMeshCount = 0;
    DragonForEachBodyMesh(Actor, [&](const USkeletalMeshComponent*) { ++BodyMeshCount; });
    TestEqual(TEXT("DragonForEachBodyMesh includes primary + companion and skips leader-pose depth proxy"), BodyMeshCount, 2);

    const FName CompanionOnlySocket(TEXT("s_fire01"));
    TestFalse(TEXT("Primary rider mesh does not have dragon mouth socket"), Primary->DoesSocketExist(CompanionOnlySocket));
    TestTrue(TEXT("Companion dragon mesh has dragon mouth socket"), Companion->DoesSocketExist(CompanionOnlySocket));
    TestEqual(
        TEXT("DragonResolveBodySocketMesh resolves socket on companion mesh"),
        DragonResolveBodySocketMesh(Actor, CompanionOnlySocket),
        Companion);

    const FName MissingSocket(TEXT("non_existent_socket_xyz"));
    TestEqual(
        TEXT("DragonResolveBodySocketMesh falls back to primary mesh when socket is absent"),
        DragonResolveBodySocketMesh(Actor, MissingSocket),
        Primary);

    World->DestroyWorld(false);
    return true;
}
#endif
