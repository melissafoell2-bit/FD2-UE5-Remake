#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
#include "AssetRegistry/AssetData.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "AssetRegistry/IAssetRegistry.h"
#include "Dom/JsonObject.h"
#include "Engine/StaticMesh.h"
#include "Engine/Texture2D.h"
#include "Engine/World.h"
#include "Materials/Material.h"
#include "Materials/MaterialInstance.h"
#include "Materials/MaterialInstanceConstant.h"
#include "Materials/MaterialInterface.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "Modules/ModuleManager.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "UObject/UObjectGlobals.h"

namespace
{
FString Ch09ToObjectPath(const FString& PkgPath)
{
    return PkgPath.Contains(TEXT(".")) ? PkgPath : PkgPath + TEXT(".") + FPaths::GetBaseFilename(PkgPath);
}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FDragonCh09BattleSceneMaterialsAndGrassTest,
    "DragonSwords.BattleScene.Ch09KnightsChoiceMaterialsAndGrass",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FDragonCh09BattleSceneMaterialsAndGrassTest::RunTest(const FString&)
{
    IAssetRegistry& AssetRegistry = FModuleManager::LoadModuleChecked<FAssetRegistryModule>(TEXT("AssetRegistry")).Get();
    AssetRegistry.WaitForCompletion();
    AssetRegistry.ScanPathsSynchronous({
        TEXT("/Game/Chapters/Ch09"),
        TEXT("/Game/DZ_Assets"),
        TEXT("/Game/Shared/LevelSequence/980e2a3ac3ed"),
        TEXT("/Game/Shared/LevelSequence/8004b8f3dc51"),
        TEXT("/Game/Shared/StaticMesh/e9805013e66f"),
        TEXT("/Game/Shared/StaticMesh/148b9e0ea85e"),
        TEXT("/Game/Shared/StaticMesh/4a9ed803c2e3"),
        TEXT("/Game/Shared/StaticMesh/5890f4eb9b3a"),
        TEXT("/Game/Shared/StaticMesh/26dc72065940"),
        TEXT("/Game/Shared/StaticMesh/b001b6102689"),
        TEXT("/Game/Shared/StaticMesh/2b067786e686"),
        TEXT("/Game/Shared/StaticMesh/824056d032f6"),
        TEXT("/Game/Shared/MaterialInstanceConstant/2f030e22728b"),
        TEXT("/Game/Shared/MaterialInstanceConstant/675dd1c85fb5"),
        TEXT("/Game/Shared/MaterialInstanceConstant/da98fbe07f07"),
        TEXT("/Game/Shared/MaterialInstanceConstant/6e3b74e3dfe6"),
        TEXT("/Game/Shared/MaterialInstanceConstant/c771dbe99923"),
        TEXT("/Game/Shared/MaterialInstanceConstant/4c326a7ae70c"),
        TEXT("/Game/Shared/MaterialInstanceConstant/75013261322b"),
        TEXT("/Game/Shared/MaterialInstanceConstant/20bcb3868df3"),
        TEXT("/Game/Shared/MaterialInstanceConstant/4a877a3bd0e1"),
        TEXT("/Game/Shared/MaterialInstanceConstant/86424933057a"),
        TEXT("/Game/Shared/MaterialInstanceConstant/b2442f7aa379"),
        TEXT("/Game/Shared/MaterialInstanceConstant/1f428716e320"),
        TEXT("/Game/Shared/MaterialInstanceConstant/86a3197a2dcd")}, true);

    // 1. Validate Chapter 9 entry in Content/Remake/Data/battle-environments.json and world package
    const FString EnvJsonPath = FPaths::ProjectContentDir() / TEXT("Remake/Data/battle-environments.json");
    FString EnvJsonText;
    TSharedPtr<FJsonObject> EnvRoot;
    if (!TestTrue(TEXT("battle-environments.json loads"), FFileHelper::LoadFileToString(EnvJsonText, *EnvJsonPath)) ||
        !TestTrue(TEXT("battle-environments.json parses"), FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(EnvJsonText), EnvRoot) && EnvRoot.IsValid()))
    {
        return false;
    }

    const TSharedPtr<FJsonObject> ChaptersObj = EnvRoot->GetObjectField(TEXT("chapters"));
    const TSharedPtr<FJsonObject> Ch09Obj = ChaptersObj.IsValid() ? ChaptersObj->GetObjectField(TEXT("9")) : nullptr;
    if (!TestTrue(TEXT("Chapter 9 exists in battle-environments.json"), Ch09Obj.IsValid()))
    {
        return false;
    }

    const FString Ch09MapPkg = TEXT("/Game/Chapters/Ch09/Battle/Maps/Ch09_KnightsChoice");
    if (!TestTrue(TEXT("Ch09_KnightsChoice package exists on disk"), FPackageName::DoesPackageExist(Ch09MapPkg)))
    {
        return false;
    }
    TArray<FAssetData> MapAssets;
    AssetRegistry.GetAssetsByPackageName(FName(*Ch09MapPkg), MapAssets, true);
    bool bFoundWorld = false;
    for (const FAssetData& AD : MapAssets)
    {
        if (AD.AssetClassPath == UWorld::StaticClass()->GetClassPathName())
        {
            bFoundWorld = true;
            break;
        }
    }
    TestTrue(TEXT("Ch09_KnightsChoice registers UWorld asset"), bFoundWorld);

    const TSharedPtr<FJsonObject> VariantDataObj = Ch09Obj->GetObjectField(TEXT("variant_data"));
    const TSharedPtr<FJsonObject> Ch09VarObj = VariantDataObj.IsValid() ? VariantDataObj->GetObjectField(Ch09MapPkg) : nullptr;
    if (!TestTrue(TEXT("Ch09_KnightsChoice variant_data exists"), Ch09VarObj.IsValid()))
    {
        return false;
    }

    const TArray<TSharedPtr<FJsonValue>>& SeqValues = Ch09VarObj->GetArrayField(TEXT("sequences"));
    TestEqual(TEXT("Ch09_KnightsChoice registers 2 battle sequences"), SeqValues.Num(), 2);
    for (const TSharedPtr<FJsonValue>& SeqVal : SeqValues)
    {
        const FString SeqPkg = SeqVal->AsString();
        TestTrue(FString::Printf(TEXT("Ch09 sequence exists: %s"), *SeqPkg), FPackageName::DoesPackageExist(SeqPkg));
        TestNotNull(FString::Printf(TEXT("Ch09 sequence loads: %s"), *SeqPkg), LoadObject<UObject>(nullptr, *Ch09ToObjectPath(SeqPkg)));
    }

    // 2. Validate root grass master material M_Grass (TwoSidedFoliage + TwoSided + Nanite + ISM + non-default)
    auto* MGrass = LoadObject<UMaterial>(nullptr, TEXT("/Game/DZ_Assets/DZ_Grasses/Master_Materials_and_Instances/M_Grass.M_Grass"));
    auto* MSoil = LoadObject<UMaterialInterface>(nullptr, TEXT("/Game/Shared/Material/4f5a6b8fdd68/M09_Soil.M09_Soil"));
    if (!TestNotNull(TEXT("M_Grass master material loads"), MGrass) ||
        !TestNotNull(TEXT("M09_Soil material loads"), MSoil))
    {
        return false;
    }
    TestFalse(TEXT("M_Grass is not fallback DefaultMaterial"), MGrass->IsDefaultMaterial());
    TestTrue(TEXT("M_Grass enables bUsedWithNanite"), MGrass->bUsedWithNanite != 0);
    TestTrue(TEXT("M_Grass enables bUsedWithInstancedStaticMeshes"), MGrass->bUsedWithInstancedStaticMeshes != 0);
    TestTrue(TEXT("M_Grass is TwoSided"), MGrass->IsTwoSided());
    TestTrue(TEXT("M_Grass uses MSM_TwoSidedFoliage shading model"), MGrass->GetShadingModels().HasShadingModel(MSM_TwoSidedFoliage));

    // 3. Validate SM09_TurfLawnCut & SM09_TurfGardenCut slot bindings (must NEVER fall back to M09_Soil or DefaultMaterial)
    struct FTurfSlotExpectation
    {
        const TCHAR* MeshPkg;
        int32 SlotIndex;
        const TCHAR* ExpectedSlotName;
        const TCHAR* ExpectedMiPkg;
    };

    const FTurfSlotExpectation TurfExpectations[] = {
        {TEXT("/Game/Shared/StaticMesh/e9805013e66f/SM09_TurfLawnCut"), 0, TEXT("DZ_MI_Grass_10cm_1_graded"), TEXT("/Game/Shared/MaterialInstanceConstant/2f030e22728b/MI09_lawn_MI_Grass_10cm_1")},
        {TEXT("/Game/Shared/StaticMesh/e9805013e66f/SM09_TurfLawnCut"), 1, TEXT("DZ_MI_Grass_10cm_2_graded"), TEXT("/Game/Shared/MaterialInstanceConstant/675dd1c85fb5/MI09_lawn_MI_Grass_10cm_2")},
        {TEXT("/Game/Shared/StaticMesh/148b9e0ea85e/SM09_TurfGardenCut"), 0, TEXT("DZ_MI_Grass_10cm_Rough_1_graded"), TEXT("/Game/Shared/MaterialInstanceConstant/c771dbe99923/MI09_lawn_MI_Grass_10cm_Rough_1")},
        {TEXT("/Game/Shared/StaticMesh/148b9e0ea85e/SM09_TurfGardenCut"), 1, TEXT("DZ_MI_Grass_10cm_Rough_2_graded"), TEXT("/Game/Shared/MaterialInstanceConstant/4c326a7ae70c/MI09_lawn_MI_Grass_10cm_Rough_2")}
    };

    for (const FTurfSlotExpectation& Exp : TurfExpectations)
    {
        auto* Mesh = LoadObject<UStaticMesh>(nullptr, *Ch09ToObjectPath(Exp.MeshPkg));
        auto* ExpectedMI = LoadObject<UMaterialInstanceConstant>(nullptr, *Ch09ToObjectPath(Exp.ExpectedMiPkg));
        if (!TestNotNull(FString::Printf(TEXT("Turf cut mesh loads: %s"), Exp.MeshPkg), Mesh) ||
            !TestNotNull(FString::Printf(TEXT("Expected lawn MI loads: %s"), Exp.ExpectedMiPkg), ExpectedMI))
        {
            return false;
        }

#if WITH_EDITORONLY_DATA
        TestTrue(FString::Printf(TEXT("Turf cut mesh has Nanite enabled: %s"), Exp.MeshPkg), Mesh->IsNaniteEnabled());
        TestEqual(FString::Printf(TEXT("Turf cut mesh preserves blade area: %s"), Exp.MeshPkg),
                  Mesh->GetNaniteSettings().ShapePreservation, ENaniteShapePreservation::PreserveArea);
#else
        TestTrue(FString::Printf(TEXT("Turf cut mesh has valid Nanite data: %s"), Exp.MeshPkg), Mesh->HasValidNaniteData());
#endif
        const TArray<FStaticMaterial>& StaticMats = Mesh->GetStaticMaterials();
        if (!TestTrue(FString::Printf(TEXT("Turf cut mesh %s has slot %d"), Exp.MeshPkg, Exp.SlotIndex), StaticMats.IsValidIndex(Exp.SlotIndex)))
        {
            return false;
        }

        TestEqual(FString::Printf(TEXT("Turf cut mesh %s slot %d name matches"), Exp.MeshPkg, Exp.SlotIndex),
                  StaticMats[Exp.SlotIndex].MaterialSlotName, FName(Exp.ExpectedSlotName));

        UMaterialInterface* BoundMat = Mesh->GetMaterial(Exp.SlotIndex);
        if (!TestNotNull(FString::Printf(TEXT("Turf cut mesh %s slot %d material non-null"), Exp.MeshPkg, Exp.SlotIndex), BoundMat))
        {
            return false;
        }

        TestNotEqual(FString::Printf(TEXT("Turf cut mesh %s slot %d must NOT be bound to M09_Soil"), Exp.MeshPkg, Exp.SlotIndex),
                     BoundMat, MSoil);
        TestEqual(FString::Printf(TEXT("Turf cut mesh %s slot %d bound to %s"), Exp.MeshPkg, Exp.SlotIndex, Exp.ExpectedMiPkg),
                  BoundMat, static_cast<UMaterialInterface*>(ExpectedMI));

        const UMaterial* RootMat = BoundMat->GetMaterial();
        if (!TestNotNull(FString::Printf(TEXT("Turf cut mesh %s slot %d resolves base UMaterial"), Exp.MeshPkg, Exp.SlotIndex), RootMat))
        {
            return false;
        }
        TestEqual(FString::Printf(TEXT("Turf cut mesh %s slot %d base material is M_Grass"), Exp.MeshPkg, Exp.SlotIndex),
                  RootMat, static_cast<const UMaterial*>(MGrass));

        for (const TCHAR* GrassTexParam : {TEXT("Color"), TEXT("Normal"), TEXT("Macro / Micro Variation Texture")})
        {
            UTexture* ResolvedTex = nullptr;
            const bool bHasTex = ExpectedMI->GetTextureParameterValue(FHashedMaterialParameterInfo(FName(GrassTexParam)), ResolvedTex);
            if (!TestTrue(FString::Printf(TEXT("Lawn MI %s resolves texture param '%s'"), Exp.ExpectedMiPkg, GrassTexParam),
                          bHasTex && ResolvedTex != nullptr))
            {
                return false;
            }
            if (const auto* Tex2D = Cast<UTexture2D>(ResolvedTex))
            {
                TestFalse(FString::Printf(TEXT("Grass texture '%s' is standard non-SVT Texture2D"), *Tex2D->GetPathName()),
                          Tex2D->VirtualTextureStreaming != 0);
                const FIntPoint Size = Tex2D->GetImportedSize();
                TestTrue(FString::Printf(TEXT("Grass texture '%s' has valid resolution (%dx%d)"), *Tex2D->GetPathName(), Size.X, Size.Y),
                         Size.X >= 256 && Size.Y >= 256);
            }
        }
    }

    // 3b. Validate all 6 Ch09 lawn MIs (10cm_1/2, 15cm_1/2, Rough_1/2) are calibrated for TwoSidedFoliageBackfaceDiffuse=1
    //     with Macro Variation Power = 0.60 and Delete Original Grass Color = 0.0 to match ch09-knights-choice-v4-still.png,
    //     that all 12 Ch09-battle-exclusive SM09B_Grass_* enable PreserveArea + bind MI09_lawn_*, and shared meshes remain untouched.
    struct FLawnMiTintExpectation
    {
        const TCHAR* MiPkg;
        float ExpectedR;
        float ExpectedG;
        float ExpectedB;
        float ExpectedMacroPower;
    };

    const FLawnMiTintExpectation LawnTintExpectations[] = {
        {TEXT("/Game/Shared/MaterialInstanceConstant/2f030e22728b/MI09_lawn_MI_Grass_10cm_1"), 0.585000f, 0.710000f, 0.330000f, 0.60f},
        {TEXT("/Game/Shared/MaterialInstanceConstant/675dd1c85fb5/MI09_lawn_MI_Grass_10cm_2"), 0.585000f, 0.710000f, 0.330000f, 0.60f},
        {TEXT("/Game/Shared/MaterialInstanceConstant/da98fbe07f07/MI09_lawn_MI_Grass_15cm_1"), 0.598000f, 0.728000f, 0.336000f, 0.60f},
        {TEXT("/Game/Shared/MaterialInstanceConstant/6e3b74e3dfe6/MI09_lawn_MI_Grass_15cm_2"), 0.598000f, 0.728000f, 0.336000f, 0.60f},
        {TEXT("/Game/Shared/MaterialInstanceConstant/c771dbe99923/MI09_lawn_MI_Grass_10cm_Rough_1"), 0.515000f, 0.840000f, 0.285000f, 0.60f},
        {TEXT("/Game/Shared/MaterialInstanceConstant/4c326a7ae70c/MI09_lawn_MI_Grass_10cm_Rough_2"), 0.515000f, 0.840000f, 0.285000f, 0.60f}
    };

    for (const FLawnMiTintExpectation& TintSpec : LawnTintExpectations)
    {
        auto* LawnMI = LoadObject<UMaterialInstanceConstant>(nullptr, *Ch09ToObjectPath(TintSpec.MiPkg));
        if (!TestNotNull(FString::Printf(TEXT("Ch09 lawn MI loads: %s"), TintSpec.MiPkg), LawnMI))
        {
            return false;
        }
        TestEqual(FString::Printf(TEXT("Ch09 lawn MI %s root material is M_Grass"), TintSpec.MiPkg),
                  static_cast<const UMaterial*>(LawnMI->GetMaterial()), static_cast<const UMaterial*>(MGrass));

        for (const TCHAR* GrassTexParam : {TEXT("Color"), TEXT("Normal"), TEXT("Macro / Micro Variation Texture")})
        {
            UTexture* ResolvedTex = nullptr;
            const bool bHasTex = LawnMI->GetTextureParameterValue(FHashedMaterialParameterInfo(FName(GrassTexParam)), ResolvedTex);
            if (!TestTrue(FString::Printf(TEXT("Lawn MI %s resolves texture '%s'"), TintSpec.MiPkg, GrassTexParam),
                          bHasTex && ResolvedTex != nullptr))
            {
                return false;
            }
        }

        FLinearColor ActualTint = FLinearColor::Black;
        const bool bGotTint = LawnMI->GetVectorParameterValue(FHashedMaterialParameterInfo(FName(TEXT("Base Color Tint"))), ActualTint);
        if (!TestTrue(FString::Printf(TEXT("Ch09 lawn MI %s resolves 'Base Color Tint'"), TintSpec.MiPkg), bGotTint))
        {
            return false;
        }
        TestTrue(FString::Printf(TEXT("Lawn MI %s Base Color Tint is v4-calibrated non-neon (R=%.4f, G=%.4f, B=%.4f)"),
                                 TintSpec.MiPkg, ActualTint.R, ActualTint.G, ActualTint.B),
                 ActualTint.R >= 0.45f && ActualTint.R <= 0.95f &&
                 ActualTint.G >= 0.60f && ActualTint.G <= 1.25f &&
                 ActualTint.B >= 0.22f && ActualTint.B <= 0.50f);
        TestTrue(FString::Printf(TEXT("Lawn MI %s Base Color Tint matches calibrated v4 target"), TintSpec.MiPkg),
                 FMath::IsNearlyEqual(ActualTint.R, TintSpec.ExpectedR, 0.02f) &&
                 FMath::IsNearlyEqual(ActualTint.G, TintSpec.ExpectedG, 0.02f) &&
                 FMath::IsNearlyEqual(ActualTint.B, TintSpec.ExpectedB, 0.02f));

        float ActualMacroPower = -1.0f;
        const bool bGotMacro = LawnMI->GetScalarParameterValue(FHashedMaterialParameterInfo(FName(TEXT("Macro Variation Power"))), ActualMacroPower);
        if (!TestTrue(FString::Printf(TEXT("Lawn MI %s resolves 'Macro Variation Power'"), TintSpec.MiPkg), bGotMacro))
        {
            return false;
        }
        TestTrue(FString::Printf(TEXT("Lawn MI %s Macro Variation Power matches %.2f (got %.3f)"),
                                 TintSpec.MiPkg, TintSpec.ExpectedMacroPower, ActualMacroPower),
                 FMath::IsNearlyEqual(ActualMacroPower, TintSpec.ExpectedMacroPower, 0.02f));

        float ActualDeleteOrig = 1.0f;
        const bool bGotDel = LawnMI->GetScalarParameterValue(FHashedMaterialParameterInfo(FName(TEXT("Delete Original Grass Color"))), ActualDeleteOrig);
        if (!TestTrue(FString::Printf(TEXT("Lawn MI %s resolves 'Delete Original Grass Color'"), TintSpec.MiPkg), bGotDel))
        {
            return false;
        }
        TestTrue(FString::Printf(TEXT("Lawn MI %s preserves natural root shading (Delete Original Grass Color=%.3f <= 0.05)"),
                                 TintSpec.MiPkg, ActualDeleteOrig),
                 ActualDeleteOrig <= 0.05f);
    }

    for (const TCHAR* ExclusiveGrassMeshPkg : {
             TEXT("/Game/Chapters/Ch09/Battle/StaticMesh/SM09B_Grass_10cm_Dense_Dry_1"),
             TEXT("/Game/Chapters/Ch09/Battle/StaticMesh/SM09B_Grass_10cm_Dense_Dry_2"),
             TEXT("/Game/Chapters/Ch09/Battle/StaticMesh/SM09B_Grass_10cm_Dense_Green_1"),
             TEXT("/Game/Chapters/Ch09/Battle/StaticMesh/SM09B_Grass_10cm_Dense_Green_2"),
             TEXT("/Game/Chapters/Ch09/Battle/StaticMesh/SM09B_Grass_10cm_Dense_Medium_1"),
             TEXT("/Game/Chapters/Ch09/Battle/StaticMesh/SM09B_Grass_10cm_Dense_Medium_2"),
             TEXT("/Game/Chapters/Ch09/Battle/StaticMesh/SM09B_Grass_10cm_Dense_Green_Rough_1"),
             TEXT("/Game/Chapters/Ch09/Battle/StaticMesh/SM09B_Grass_10cm_Dense_Green_Rough_2"),
             TEXT("/Game/Chapters/Ch09/Battle/StaticMesh/SM09B_Grass_15cm_Dense_Medium_1"),
             TEXT("/Game/Chapters/Ch09/Battle/StaticMesh/SM09B_Grass_15cm_Dense_Medium_2"),
             TEXT("/Game/Chapters/Ch09/Battle/StaticMesh/SM09B_Grass_15cm_Sparse_Medium_1"),
             TEXT("/Game/Chapters/Ch09/Battle/StaticMesh/SM09B_Grass_15cm_Sparse_Medium_2")})
    {
        auto* Ch09GrassMesh = LoadObject<UStaticMesh>(nullptr, *Ch09ToObjectPath(ExclusiveGrassMeshPkg));
        if (!TestNotNull(FString::Printf(TEXT("Ch09 battle-exclusive Nanite grass mesh loads: %s"), ExclusiveGrassMeshPkg), Ch09GrassMesh))
        {
            return false;
        }
#if WITH_EDITORONLY_DATA
        TestTrue(FString::Printf(TEXT("Ch09 battle grass mesh enables Nanite: %s"), ExclusiveGrassMeshPkg), Ch09GrassMesh->IsNaniteEnabled());
        TestEqual(FString::Printf(TEXT("Ch09 battle grass mesh enables PreserveArea: %s"), ExclusiveGrassMeshPkg),
                  Ch09GrassMesh->GetNaniteSettings().ShapePreservation, ENaniteShapePreservation::PreserveArea);
#endif
        const int32 NumSlots = Ch09GrassMesh->GetStaticMaterials().Num();
        TestTrue(FString::Printf(TEXT("Ch09 battle grass mesh has material slots: %s"), ExclusiveGrassMeshPkg), NumSlots >= 1);
        for (int32 SlotIdx = 0; SlotIdx < NumSlots; ++SlotIdx)
        {
            UMaterialInterface* SlotMat = Ch09GrassMesh->GetMaterial(SlotIdx);
            if (!TestNotNull(FString::Printf(TEXT("Ch09 battle grass mesh %s slot %d material non-null"), ExclusiveGrassMeshPkg, SlotIdx), SlotMat))
            {
                return false;
            }
            TestTrue(FString::Printf(TEXT("Ch09 battle grass mesh %s slot %d binds calibrated MI09_lawn_* (%s)"),
                                     ExclusiveGrassMeshPkg, SlotIdx, *SlotMat->GetPathName()),
                     SlotMat->GetPathName().Contains(TEXT("MI09_lawn_")));
        }
    }

    // Verify shared tactical/cross-chapter grass meshes remain 100% untouched (bound to native DZ MIs, never MI09_lawn_*)
    for (const TCHAR* SharedGrassMeshPkg : {
             TEXT("/Game/Shared/StaticMesh/4a9ed803c2e3/SM_Grass_10cm_Dense_Dry_1"),
             TEXT("/Game/Shared/StaticMesh/5890f4eb9b3a/SM_Grass_10cm_Dense_Dry_2"),
             TEXT("/Game/Shared/StaticMesh/26dc72065940/SM_Grass_10cm_Dense_Green_1"),
             TEXT("/Game/Shared/StaticMesh/b001b6102689/SM_Grass_10cm_Dense_Green_2"),
             TEXT("/Game/Shared/StaticMesh/2b067786e686/SM_Grass_10cm_Dense_Medium_1"),
             TEXT("/Game/Shared/StaticMesh/824056d032f6/SM_Grass_10cm_Dense_Medium_2"),
             TEXT("/Game/Chapters/Ch09/StaticMesh/cb266f96abfa/SM_Grass_15cm_Dense_Medium_1"),
             TEXT("/Game/Chapters/Ch09/StaticMesh/6bec75d0f46c/SM_Grass_15cm_Dense_Medium_2"),
             TEXT("/Game/Chapters/Ch09/StaticMesh/353adddc74bb/SM_Grass_15cm_Sparse_Medium_1"),
             TEXT("/Game/Chapters/Ch09/StaticMesh/eb98c083a5b5/SM_Grass_15cm_Sparse_Medium_2"),
             TEXT("/Game/Chapters/Ch09/StaticMesh/9dc3d64afecb/SM_Grass_10cm_Dense_Green_Rough_1"),
             TEXT("/Game/Chapters/Ch09/StaticMesh/0d1a70bfd31f/SM_Grass_10cm_Dense_Green_Rough_2")})
    {
        auto* SharedMesh = LoadObject<UStaticMesh>(nullptr, *Ch09ToObjectPath(SharedGrassMeshPkg));
        if (!TestNotNull(FString::Printf(TEXT("Shared grass mesh loads: %s"), SharedGrassMeshPkg), SharedMesh))
        {
            return false;
        }
        for (int32 SlotIdx = 0; SlotIdx < SharedMesh->GetStaticMaterials().Num(); ++SlotIdx)
        {
            UMaterialInterface* SlotMat = SharedMesh->GetMaterial(SlotIdx);
            TestFalse(FString::Printf(TEXT("Shared grass mesh %s slot %d is NOT polluted by MI09_lawn_*"), SharedGrassMeshPkg, SlotIdx),
                      SlotMat != nullptr && SlotMat->GetPathName().Contains(TEXT("MI09_lawn_")));
        }
    }

    // 4. Validate Ch09 baked ground, stone plaza/garden/curb/pedestal, monument, statue, and skyboard materials & textures
    struct FCh09MiTexExpectation
    {
        const TCHAR* MiPkg;
        TArray<const TCHAR*> RequiredTexParams;
    };

    const TArray<FCh09MiTexExpectation> Ch09MaterialSpecs = {
        {TEXT("/Game/Shared/MaterialInstanceConstant/75013261322b/MI09_GroundNear_0"), {TEXT("BaseTex"), TEXT("NormalTex"), TEXT("RoughTex")}},
        {TEXT("/Game/Shared/MaterialInstanceConstant/20bcb3868df3/MI09_GroundFar_0"), {TEXT("BaseTex"), TEXT("NormalTex"), TEXT("RoughTex")}},
        {TEXT("/Game/Shared/MaterialInstanceConstant/4a877a3bd0e1/MI09_flags"), {TEXT("Base0"), TEXT("Normal0"), TEXT("Rough0"), TEXT("Base4"), TEXT("Normal4"), TEXT("Rough4")}},
        {TEXT("/Game/Shared/MaterialInstanceConstant/86424933057a/MI09_limestone_curb"), {TEXT("Base0"), TEXT("Normal0"), TEXT("Rough0"), TEXT("Base3"), TEXT("Normal3"), TEXT("Rough3")}},
        {TEXT("/Game/Shared/MaterialInstanceConstant/b2442f7aa379/MI09_limestone_garden"), {TEXT("Base0"), TEXT("Normal0"), TEXT("Rough0"), TEXT("Base3"), TEXT("Normal3"), TEXT("Rough3")}},
        {TEXT("/Game/Shared/MaterialInstanceConstant/1f428716e320/MI09_limestone_pedestal"), {TEXT("Base0"), TEXT("Normal0"), TEXT("Rough0"), TEXT("Base3"), TEXT("Normal3"), TEXT("Rough3")}},
        {TEXT("/Game/Shared/MaterialInstanceConstant/86a3197a2dcd/MI09_SkyBoard"), {TEXT("SkyTex")}},
        {TEXT("/Game/Chapters/Ch09/MaterialInstanceConstant/380ee7c1a4c5/MI09_Monument"), {}},
        {TEXT("/Game/Chapters/Ch09/MaterialInstanceConstant/77363d4d9596/MI09_Statue"), {}}
    };

    for (const FCh09MiTexExpectation& Spec : Ch09MaterialSpecs)
    {
        auto* MI = LoadObject<UMaterialInstance>(nullptr, *Ch09ToObjectPath(Spec.MiPkg));
        if (!TestNotNull(FString::Printf(TEXT("Ch09 MI loads: %s"), Spec.MiPkg), MI))
        {
            return false;
        }
        const UMaterial* BaseMat = MI->GetMaterial();
        if (!TestNotNull(FString::Printf(TEXT("Ch09 MI base material resolves: %s"), Spec.MiPkg), BaseMat))
        {
            return false;
        }
        TestFalse(FString::Printf(TEXT("Ch09 MI base material is not fallback DefaultMaterial: %s"), Spec.MiPkg),
                  BaseMat->IsDefaultMaterial());

        for (const TCHAR* ParamName : Spec.RequiredTexParams)
        {
            UTexture* Tex = nullptr;
            const bool bOk = MI->GetTextureParameterValue(FHashedMaterialParameterInfo(FName(ParamName)), Tex);
            if (!TestTrue(FString::Printf(TEXT("Ch09 MI %s resolves texture '%s'"), Spec.MiPkg, ParamName), bOk && Tex != nullptr))
            {
                return false;
            }
            if (const auto* Tex2D = Cast<UTexture2D>(Tex))
            {
                TestFalse(FString::Printf(TEXT("Ch09 texture '%s' is non-SVT"), *Tex2D->GetPathName()),
                          Tex2D->VirtualTextureStreaming != 0);
                const FIntPoint Dim = Tex2D->GetImportedSize();
                TestTrue(FString::Printf(TEXT("Ch09 texture '%s' dimensions valid (%dx%d)"), *Tex2D->GetPathName(), Dim.X, Dim.Y),
                         Dim.X >= 256 && Dim.Y >= 256);
            }
        }
    }

    return true;
}
#endif
