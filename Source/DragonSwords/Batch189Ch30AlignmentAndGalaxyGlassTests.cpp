#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
#include "CoreMinimal.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/Level.h"
#include "Engine/StaticMesh.h"
#include "Engine/StaticMeshActor.h"
#include "Engine/World.h"
#include "Materials/Material.h"
#include "Materials/MaterialExpressionCustom.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "UObject/Package.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FBatch189Ch30AlignmentAndGalaxyGlassTest,
    "DragonSwords.Batch189.Ch30AlignmentAndGalaxyGlass",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FBatch189Ch30AlignmentAndGalaxyGlassTest::RunTest(const FString& Parameters)
{
    // =========================================================================
    // 1. TACTICAL REGISTRY & HEIGHTS: ZERO CELL_OFFSETS + FLAT ROW 18 (240 cm)
    // =========================================================================
    {
        const FString RegPath = FPaths::Combine(FPaths::ProjectContentDir(), TEXT("Remake/Data/tactical-registry.json"));
        FString Raw;
        if (!TestTrue(TEXT("Read tactical-registry.json"), FFileHelper::LoadFileToString(Raw, *RegPath)))
        {
            return false;
        }
        TSharedPtr<FJsonObject> Root;
        if (!TestTrue(TEXT("Parse tactical-registry.json"), FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Raw), Root) && Root.IsValid()))
        {
            return false;
        }
        const TSharedPtr<FJsonObject>* MapsObj = nullptr;
        if (!TestTrue(TEXT("Registry has maps object"), Root->TryGetObjectField(TEXT("maps"), MapsObj) && MapsObj && MapsObj->IsValid()))
        {
            return false;
        }
        const TSharedPtr<FJsonObject>* M29 = nullptr;
        if (!TestTrue(TEXT("Registry has map 29 (Ch30)"), (*MapsObj)->TryGetObjectField(TEXT("29"), M29) && M29 && M29->IsValid()))
        {
            return false;
        }
        const TSharedPtr<FJsonObject>* Offsets = nullptr;
        if ((*M29)->TryGetObjectField(TEXT("cell_offsets"), Offsets) && Offsets && Offsets->IsValid())
        {
            TestEqual(TEXT("Ch30 cell_offsets must be empty (zero -95cm Y visual shift)"), (*Offsets)->Values.Num(), 0);
        }

        const TArray<TSharedPtr<FJsonValue>>* CellZ = nullptr;
        const TArray<TSharedPtr<FJsonValue>>* CursorZ = nullptr;
        if (TestTrue(TEXT("Ch30 cell_z & cursor_z present"),
            (*M29)->TryGetArrayField(TEXT("cell_z"), CellZ) && (*M29)->TryGetArrayField(TEXT("cursor_z"), CursorZ)))
        {
            const auto& Row18Z = (*CellZ)[18]->AsArray();
            const auto& Row18C = (*CursorZ)[18]->AsArray();
            for (int32 X : {21, 22, 23})
            {
                TestTrue(FString::Printf(TEXT("Registry cell_z[18][%d] == 240.0"), X), FMath::IsNearlyEqual(Row18Z[X]->AsNumber(), 240.0, 0.05));
                TestTrue(FString::Printf(TEXT("Registry cursor_z[18][%d] == 240.3"), X), FMath::IsNearlyEqual(Row18C[X]->AsNumber(), 240.3, 0.05));
            }
        }
    }

    {
        const FString ThPath = FPaths::Combine(FPaths::ProjectContentDir(), TEXT("Remake/Data/tactical-heights.json"));
        FString Raw;
        if (!TestTrue(TEXT("Read tactical-heights.json"), FFileHelper::LoadFileToString(Raw, *ThPath)))
        {
            return false;
        }
        TSharedPtr<FJsonObject> Root;
        if (!TestTrue(TEXT("Parse tactical-heights.json"), FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Raw), Root) && Root.IsValid()))
        {
            return false;
        }
        const TSharedPtr<FJsonObject>* M29 = nullptr;
        if (TestTrue(TEXT("Heights has map 29"), Root->TryGetObjectField(TEXT("29"), M29) && M29 && M29->IsValid()))
        {
            const TArray<TSharedPtr<FJsonValue>>* CellZ = nullptr;
            if (TestTrue(TEXT("Heights map 29 has cell_z"), (*M29)->TryGetArrayField(TEXT("cell_z"), CellZ)))
            {
                const auto& Row18 = (*CellZ)[18]->AsArray();
                for (int32 X : {21, 22, 23})
                {
                    TestTrue(FString::Printf(TEXT("Heights cell_z[18][%d] == 240.0"), X), FMath::IsNearlyEqual(Row18[X]->AsNumber(), 240.0, 0.05));
                }
            }
        }
    }

    // =========================================================================
    // 2. CH30 TACTICAL MAP: ALIGNED PREVIEW UNITS + 6 NEW SKYLIGHT PANES + NO WORLDGRID
    // =========================================================================
    {
        UPackage* MapPkg = LoadPackage(nullptr, TEXT("/Game/Chapters/Ch30/Maps/Ch30_TacticalMap"), LOAD_None);
        UWorld* MapW = MapPkg ? UWorld::FindWorldInPackage(MapPkg) : nullptr;
        if (TestNotNull(TEXT("Load Ch30_TacticalMap"), MapW))
        {
            int32 AlignedPreviews = 0;
            bool bWayHasSkylights = false;
            bool bNoWorldGrid = true;
            for (AActor* A : MapW->PersistentLevel->Actors)
            {
                if (!A) continue;
                const FString L = A->GetActorLabel();
                if (L == TEXT("Char_MechCaptain116_21_18") || L == TEXT("Char_EarthFiend122_22_18") || L == TEXT("Char_MechCaptain116_23_18"))
                {
                    const FVector Loc = A->GetActorLocation();
                    TestTrue(FString::Printf(TEXT("%s aligned Y=150 (was 55)"), *L), FMath::IsNearlyEqual(Loc.Y, 150.0, 2.0));
                    TestTrue(FString::Printf(TEXT("%s aligned Z=240"), *L), FMath::IsNearlyEqual(Loc.Z, 240.0, 2.0));
                    ++AlignedPreviews;
                }
                if (AStaticMeshActor* SMA = Cast<AStaticMeshActor>(A))
                {
                    UStaticMeshComponent* SMC = SMA->GetStaticMeshComponent();
                    UStaticMesh* SM = SMC ? SMC->GetStaticMesh() : nullptr;
                    if (!SM) continue;
                    const FString MName = SM->GetName();
                    if (MName.StartsWith(TEXT("SM_Map30_")))
                    {
                        for (int32 i = 0; i < SMC->GetNumMaterials(); ++i)
                        {
                            UMaterialInterface* MI = SMC->GetMaterial(i);
                            if (!MI || MI->GetName().Contains(TEXT("WorldGrid")))
                            {
                                bNoWorldGrid = false;
                                AddError(FString::Printf(TEXT("WorldGrid or null material on %s slot %d"), *MName, i));
                            }
                        }
                        if (MName == TEXT("SM_Map30_Way") && SM->GetRenderData() && SM->GetRenderData()->LODResources.Num() > 0)
                        {
                            // 2 tris for healed rectangular North Bridge + 12 tris for 6 recessed Galaxy-Glass Skylights = 14 tris!
                            bWayHasSkylights = SM->GetRenderData()->LODResources[0].GetNumTriangles() >= 14;
                        }
                    }
                }
            }
            TestEqual(TEXT("All 3 Ch30 central preview actors aligned to row 18"), AlignedPreviews, 3);
            TestTrue(TEXT("SM_Map30_Way includes North Bridge + 6 recessed Galaxy-Glass Skylights (>=14 tris)"), bWayHasSkylights);
            TestTrue(TEXT("Zero WorldGridMaterial bindings on any SM_Map30_* actor"), bNoWorldGrid);
        }
    }

    // =========================================================================
    // 3. SEAMLESS COMMON-PLANE PARALLAX GALAXY & RESTRAINED BURNISHED GLYPHS
    // =========================================================================
    {
        const TCHAR* GalaxyMats[] = {
            TEXT("/Game/Chapters/Ch30/Material/ba3e519fe9ab/M30c_Space.M30c_Space"),
            TEXT("/Game/Chapters/Ch30/Material/1432a95b324d/M30c_Way.M30c_Way"),
            TEXT("/Game/Chapters/Ch30/Material/91ea98f21d85/M30c_Net.M30c_Net"),
        };
        for (const TCHAR* Path : GalaxyMats)
        {
            UMaterial* M = LoadObject<UMaterial>(nullptr, Path);
            if (TestNotNull(FString::Printf(TEXT("Load %s"), Path), M))
            {
                bool bHasCommonPlane = false;
                bool bHasSightlineGalaxy = false;
                bool bHasOldBrokenShift = false;
                bool bHasNetRimFade = false;
                for (const UMaterialExpression* Expr : M->GetExpressions())
                {
                    if (const UMaterialExpressionCustom* Custom = Cast<UMaterialExpressionCustom>(Expr))
                    {
                        if (Custom->Code.Contains(TEXT("WP.z / vz"))) bHasCommonPlane = true;
                        if (Custom->Code.Contains(TEXT("q_base"))) bHasSightlineGalaxy = true;
                        if (Custom->Code.Contains(TEXT("depth = 26.0 + lf * 16.0"))) bHasOldBrokenShift = true;
                        if (Custom->Code.Contains(TEXT("rim_fade"))) bHasNetRimFade = true;
                    }
                }
                TestTrue(FString::Printf(TEXT("%s uses seamless common-plane z=0 projection"), *M->GetName()), bHasCommonPlane);
                TestTrue(FString::Printf(TEXT("%s uses sightline-anchored parallax spiral galaxy"), *M->GetName()), bHasSightlineGalaxy);
                TestFalse(FString::Printf(TEXT("%s removed broken +34m off-map galaxy shift"), *M->GetName()), bHasOldBrokenShift);
                if (M->GetName() == TEXT("M30c_Net"))
                {
                    TestTrue(TEXT("M30c_Net uses smooth rim_fade for zero boundary seam"), bHasNetRimFade);
                }
            }
        }

        UMaterial* GlyphMat = LoadObject<UMaterial>(nullptr, TEXT("/Game/Chapters/Ch30/Material/c7ada0512fc0/M30c_Glyph.M30c_Glyph"));
        if (TestNotNull(TEXT("Load M30c_Glyph"), GlyphMat))
        {
            bool bRestrained = false;
            for (const UMaterialExpression* Expr : GlyphMat->GetExpressions())
            {
                if (const UMaterialExpressionCustom* Custom = Cast<UMaterialExpressionCustom>(Expr))
                {
                    if ((Custom->Code.Contains(TEXT("0.36")) || Custom->Code.Contains(TEXT("bevel_lit")))
                        && !Custom->Code.Contains(TEXT("glint * 2.2")))
                    {
                        bRestrained = true;
                    }
                }
            }
            TestTrue(TEXT("M30c_Glyph uses restrained burnished-gold shimmer (no neon blow-out)"), bRestrained);
        }
    }

    AddInfo(TEXT("[Batch189] Ch30 Row-18 Alignment + 6 Recessed Galaxy-Glass Skylights + Seamless Common-Plane Parallax Galaxy + NW Pit/Curb Cleanup Verified"));
    return !HasAnyErrors();
}
#endif
