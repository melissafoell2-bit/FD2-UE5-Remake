#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
#include "CoreMinimal.h"
#include "Components/RectLightComponent.h"
#include "Components/SpotLightComponent.h"
#include "Engine/DirectionalLight.h"
#include "Engine/Level.h"
#include "Engine/RectLight.h"
#include "Engine/SpotLight.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "UObject/Package.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FBatch179Ch27To30BattleAlignmentTest,
    "DragonSwords.Batch179.Ch27To30BattleAlignment",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FBatch179Ch27To30BattleAlignmentTest::RunTest(const FString&)
{
    // 1. Verify battle-environments.json canonical ~700.1cm formation alignment across Ch27, Ch28, Ch29, Ch30
    const FString EnvPath = FPaths::ProjectContentDir() / TEXT("Remake/Data/battle-environments.json");
    FString EnvText;
    if (!TestTrue(TEXT("Read battle-environments.json"), FFileHelper::LoadFileToString(EnvText, *EnvPath)))
    {
        return false;
    }
    TSharedPtr<FJsonObject> Root;
    if (!TestTrue(TEXT("Parse battle-environments.json"),
            FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(EnvText), Root) && Root.IsValid()))
    {
        return false;
    }
    const TSharedPtr<FJsonObject> Chapters = Root->GetObjectField(TEXT("chapters"));

    auto CheckFormationBlock = [&](const TSharedPtr<FJsonObject>& Obj, const FString& Ctx)
    {
        const auto& Form = Obj->GetArrayField(TEXT("formation"));
        TestEqual(FString::Printf(TEXT("%s has 2 formation anchors"), *Ctx), Form.Num(), 2);
        if (Form.Num() == 2)
        {
            auto Loc = [](const TSharedPtr<FJsonObject>& Item)
            {
                const auto& A = Item->GetArrayField(TEXT("location"));
                return FVector(A[0]->AsNumber(), A[1]->AsNumber(), A[2]->AsNumber());
            };
            const FVector P0 = Loc(Form[0]->AsObject());
            const FVector P1 = Loc(Form[1]->AsObject());
            const double Span = FVector::Dist2D(P0, P1);
            TestTrue(FString::Printf(TEXT("%s span aligned to Ch06-Ch26 (680..720cm, got %.1f)"), *Ctx, Span),
                Span >= 680.0 && Span <= 720.0);
            TestTrue(FString::Printf(TEXT("%s left anchor at X=370 (got %.1f)"), *Ctx, P0.X), FMath::IsNearlyEqual(P0.X, 370.0, 5.0));
            TestTrue(FString::Printf(TEXT("%s right anchor at X=-330 (got %.1f)"), *Ctx, P1.X), FMath::IsNearlyEqual(P1.X, -330.0, 5.0));
        }
    };

    const TPair<const TCHAR*, const TCHAR*> ChList[] = {
        { TEXT("27"), TEXT("/Game/Chapters/Ch27/Battle/Maps/Ch27_FateCrossing") },
        { TEXT("28"), TEXT("/Game/Chapters/Ch28/Battle/Maps/Ch28_Explorer") },
        { TEXT("29"), TEXT("/Game/Chapters/Ch29/Battle/Maps/Ch29_Darkness") },
        { TEXT("30"), TEXT("/Game/Chapters/Ch30/Battle/Maps/Ch30_GalaxyHall") },
    };

    for (const auto& Pair : ChList)
    {
        const TSharedPtr<FJsonObject> ChObj = Chapters->GetObjectField(Pair.Key);
        CheckFormationBlock(ChObj, FString::Printf(TEXT("Ch%s top-level"), Pair.Key));
        const TSharedPtr<FJsonObject> VarObj = ChObj->GetObjectField(TEXT("variant_data"))->GetObjectField(Pair.Value);
        CheckFormationBlock(VarObj, FString::Printf(TEXT("Ch%s variant_data"), Pair.Key));
        if (FCString::Strcmp(Pair.Key, TEXT("30")) == 0)
        {
            for (const auto& AuxV : ChObj->GetArrayField(TEXT("auxiliary_preview")))
            {
                const auto AuxO = AuxV->AsObject();
                if (AuxO->GetStringField(TEXT("label")) == TEXT("FT_V126Depth"))
                {
                    const double AuxX = AuxO->GetArrayField(TEXT("location"))[0]->AsNumber();
                    TestTrue(FString::Printf(TEXT("Ch30 FT_V126Depth synced to X=-330 (got %.1f)"), AuxX),
                        FMath::IsNearlyEqual(AuxX, -330.0, 5.0));
                }
            }
        }
    }

    // 2. Verify tracked Channel-1 fighter lights across Ch27, Ch28, Ch29, Ch30 battle umaps
    auto LoadWorld = [&](const TCHAR* MapPath) -> UWorld*
    {
        UPackage* Pkg = LoadPackage(nullptr, MapPath, LOAD_None);
        if (!TestNotNull(FString::Printf(TEXT("Load %s"), MapPath), Pkg)) return nullptr;
        UWorld* W = UWorld::FindWorldInPackage(Pkg);
        if (!TestNotNull(FString::Printf(TEXT("World %s"), MapPath), W) || !TestNotNull(TEXT("PersistentLevel"), W->PersistentLevel.Get())) return nullptr;
        return W;
    };

    if (UWorld* W27 = LoadWorld(TEXT("/Game/Chapters/Ch27/Battle/Maps/Ch27_FateCrossing")))
    {
        int32 DirCount = 0;
        bool bRimL = false, bRimR = false, bTop = false;
        for (AActor* A : W27->PersistentLevel->Actors)
        {
            if (!A) continue;
            if (Cast<ADirectionalLight>(A)) ++DirCount;
            const FString L = A->GetActorLabel();
            if (L == TEXT("RIM_Saul")) bRimL = FMath::IsNearlyEqual(A->GetActorLocation().X, 284.4, 5.0);
            else if (L == TEXT("RIM_Enemy")) bRimR = FMath::IsNearlyEqual(A->GetActorLocation().X, -241.6, 5.0);
            else if (L == TEXT("TOP_Fighters"))
            {
                if (ARectLight* RL = Cast<ARectLight>(A)) bTop = RL->RectLightComponent->SourceWidth >= 1000.0f;
            }
        }
        TestEqual(TEXT("Ch27_FateCrossing preserves 0 DirectionalLights"), DirCount, 0);
        TestTrue(TEXT("Ch27 RIM_Saul tracked to X=284.4"), bRimL);
        TestTrue(TEXT("Ch27 RIM_Enemy tracked to X=-241.6"), bRimR);
        TestTrue(TEXT("Ch27 TOP_Fighters widened >=1000cm"), bTop);
    }

    for (const TCHAR* Path2829 : {
             TEXT("/Game/Chapters/Ch28/Battle/Maps/Ch28_Explorer"),
             TEXT("/Game/Chapters/Ch29/Battle/Maps/Ch29_Darkness"),
         })
    {
        if (UWorld* W = LoadWorld(Path2829))
        {
            bool bK0 = false, bK1 = false;
            for (AActor* A : W->PersistentLevel->Actors)
            {
                if (!A) continue;
                const FString L = A->GetActorLabel();
                if (L == TEXT("CHAR_KEY_0")) bK0 = FMath::IsNearlyEqual(A->GetActorLocation().X, 820.0, 5.0);
                else if (L == TEXT("CHAR_KEY_1")) bK1 = FMath::IsNearlyEqual(A->GetActorLocation().X, 120.0, 5.0);
            }
            TestTrue(FString::Printf(TEXT("%s CHAR_KEY_0 tracked to X=820"), Path2829), bK0);
            TestTrue(FString::Printf(TEXT("%s CHAR_KEY_1 tracked to X=120"), Path2829), bK1);
        }
    }

    if (UWorld* W30 = LoadWorld(TEXT("/Game/Chapters/Ch30/Battle/Maps/Ch30_GalaxyHall")))
    {
        bool bKeyL = false, bKeyR = false, bFill = false, bTop = false;
        for (AActor* A : W30->PersistentLevel->Actors)
        {
            if (!A) continue;
            const FString L = A->GetActorLabel();
            if (L == TEXT("L5_KeyL")) bKeyL = FMath::IsNearlyEqual(A->GetActorLocation().X, -144.0, 5.0);
            else if (L == TEXT("L5_KeyR")) bKeyR = FMath::IsNearlyEqual(A->GetActorLocation().X, 231.0, 5.0);
            else if (L == TEXT("L5_StageFill"))
            {
                if (ARectLight* RL = Cast<ARectLight>(A)) bFill = RL->RectLightComponent->SourceWidth >= 900.0f;
            }
            else if (L == TEXT("L5_StageTop"))
            {
                if (ASpotLight* SL = Cast<ASpotLight>(A)) bTop = SL->SpotLightComponent->OuterConeAngle >= 44.0f;
            }
        }
        TestTrue(TEXT("Ch30 L5_KeyL tracked to X=-144"), bKeyL);
        TestTrue(TEXT("Ch30 L5_KeyR tracked to X=231"), bKeyR);
        TestTrue(TEXT("Ch30 L5_StageFill widened >=900cm"), bFill);
        TestTrue(TEXT("Ch30 L5_StageTop outer cone widened >=44 deg"), bTop);
    }

    AddInfo(TEXT("[Batch179] Ch27-Ch30 Battle Formation (700.1cm, [370,-21,0]/[-330,-34,0]) & Fighter Lights Verified"));
    return !HasAnyErrors();
}
#endif
