#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
#include "AssetRegistry/AssetData.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "AssetRegistry/IAssetRegistry.h"
#include "Dom/JsonObject.h"
#include "Engine/StaticMesh.h"
#include "Engine/Texture2D.h"
#include "Engine/World.h"
#include "Materials/Material.h"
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
FString Town03ToObjectPath(const TCHAR* PkgPath)
{
    const FString PathStr(PkgPath);
    return PathStr.Contains(TEXT(".")) ? PathStr : PathStr + TEXT(".") + FPaths::GetBaseFilename(PathStr);
}
} // namespace

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FDragonTown03BigCityVisualTest,
    "DragonSwords.TownScene.Town03BigCityVisualAndAssets",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FDragonTown03BigCityVisualTest::RunTest(const FString&)
{
    IAssetRegistry& AssetRegistry = FModuleManager::LoadModuleChecked<FAssetRegistryModule>(TEXT("AssetRegistry")).Get();
    AssetRegistry.WaitForCompletion();
    AssetRegistry.ScanPathsSynchronous({
        TEXT("/Game/Places/town03-big-city"),
        TEXT("/Game/Shared/StaticMesh"),
        TEXT("/Game/Shared/MaterialInstanceConstant"),
        TEXT("/Game/Shared/Texture2D"),
        TEXT("/Game/Ch01/Materials"),
        TEXT("/Game/Ch02/Materials")}, true);

    const FString Town03MapPkg = TEXT("/Game/Places/town03-big-city/Maps/L_T03_c3m");

    // 1. Validate places.json towns["2"] registration, camera CAM_01_DOS_Match, markers, and UWorld package
    const FString PlacesJsonPath = FPaths::ProjectContentDir() / TEXT("Remake/Data/places.json");
    FString PlacesJsonText;
    TSharedPtr<FJsonObject> PlacesRoot;
    if (!TestTrue(TEXT("places.json loads"), FFileHelper::LoadFileToString(PlacesJsonText, *PlacesJsonPath)) ||
        !TestTrue(TEXT("places.json parses"), FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(PlacesJsonText), PlacesRoot) && PlacesRoot.IsValid()))
    {
        return false;
    }

    const TSharedPtr<FJsonObject> TownsObj = PlacesRoot->GetObjectField(TEXT("towns"));
    const TSharedPtr<FJsonObject> Town2Obj = TownsObj.IsValid() ? TownsObj->GetObjectField(TEXT("2")) : nullptr;
    if (!TestTrue(TEXT("towns['2'] exists in places.json"), Town2Obj.IsValid()))
    {
        return false;
    }

    TestEqual(TEXT("towns['2'] points to L_T03_c3m"), Town2Obj->GetStringField(TEXT("level")), Town03MapPkg);
    const TSharedPtr<FJsonObject> CamObj = Town2Obj->GetObjectField(TEXT("camera"));
    if (!TestTrue(TEXT("towns['2'] camera object valid"), CamObj.IsValid()))
    {
        return false;
    }
    TestEqual(TEXT("towns['2'] camera label is CAM_01_DOS_Match"), CamObj->GetStringField(TEXT("label")), FString(TEXT("CAM_01_DOS_Match")));
    const TArray<TSharedPtr<FJsonValue>>& Markers = Town2Obj->GetArrayField(TEXT("markers"));
    TestEqual(TEXT("towns['2'] defines 6 town markers"), Markers.Num(), 6);

    if (!TestTrue(TEXT("L_T03_c3m package exists on disk"), FPackageName::DoesPackageExist(Town03MapPkg)))
    {
        return false;
    }
    TArray<FAssetData> MapAssets;
    AssetRegistry.GetAssetsByPackageName(FName(*Town03MapPkg), MapAssets, true);
    bool bFoundWorld = false;
    for (const FAssetData& AD : MapAssets)
    {
        if (AD.AssetClassPath == UWorld::StaticClass()->GetClassPathName())
        {
            bFoundWorld = true;
            break;
        }
    }
    TestTrue(TEXT("L_T03_c3m registers UWorld asset"), bFoundWorld);

    // 2. Validate all 26 fixed Town03 StaticMeshes (exclusive referencer closure, MIB_* material binding, Nanite policy)
    struct FTown03MeshSpec
    {
        const TCHAR* MeshPkg;
        const TCHAR* ExpectedMatPkg;
        bool bWantNanite;
        int32 MinLod0Tris;
    };

    const FTown03MeshSpec MeshSpecs[] = {
        // Weapon Shop (5)
        {TEXT("/Game/Shared/StaticMesh/f69deff54030/SM_T03_Weapon_stone"), TEXT("/Game/Shared/MaterialInstanceConstant/989a8054c801/MIB_17_stone"), true, 3000},
        {TEXT("/Game/Shared/StaticMesh/fdb48b182c35/SM_T03_Weapon_joint"), TEXT("/Game/Shared/MaterialInstanceConstant/cdea31bbaac9/MIB_09_joint"), true, 100},
        {TEXT("/Game/Shared/StaticMesh/228db6f403e8/SM_T03_Weapon_mortar"), TEXT("/Game/Shared/MaterialInstanceConstant/63c66cdb42e0/MIB_11_mortar"), true, 16},
        {TEXT("/Game/Shared/StaticMesh/48462d8d4537/SM_T03_Weapon_deck"), TEXT("/Game/Shared/MaterialInstanceConstant/6e232b236f48/MIB_03_deck"), true, 80},
        {TEXT("/Game/Shared/StaticMesh/422ea74dfdc4/SM_T03_Weapon_c2_cobalt_glazed_roof_tile"), TEXT("/Game/Shared/MaterialInstanceConstant/c9a17d4f88a3/MIB_02_ch2CH2cobaltglazedrooftileWeapon3"), true, 3500},
        // Item Shop (9)
        {TEXT("/Game/Shared/StaticMesh/1e19f8f5a1d8/SM_T03_Item_stone"), TEXT("/Game/Shared/MaterialInstanceConstant/d0801a262cc8/MIB_28_stone"), true, 7000},
        {TEXT("/Game/Shared/StaticMesh/1d615e922c82/SM_T03_Item_joint"), TEXT("/Game/Shared/MaterialInstanceConstant/f56814fd9746/MIB_20_joint"), true, 200},
        {TEXT("/Game/Shared/StaticMesh/2a4d713c6460/SM_T03_Item_mortar"), TEXT("/Game/Shared/MaterialInstanceConstant/63c66cdb42e0/MIB_11_mortar"), true, 16},
        {TEXT("/Game/Shared/StaticMesh/78131ed2dc58/SM_T03_Item_deck"), TEXT("/Game/Shared/MaterialInstanceConstant/6e232b236f48/MIB_03_deck"), true, 80},
        {TEXT("/Game/Shared/StaticMesh/6b7fac401c40/SM_T03_Item_tiles"), TEXT("/Game/Shared/MaterialInstanceConstant/486048944c1b/MIB_29_tiles"), true, 3500},
        {TEXT("/Game/Shared/StaticMesh/8db84300957b/SM_T03_Item_wood"), TEXT("/Game/Shared/MaterialInstanceConstant/d3161d718850/MIB_18_wood"), true, 900},
        {TEXT("/Game/Shared/StaticMesh/1308b31c42ea/SM_T03_Item_glass"), TEXT("/Game/Ch01/Materials/M01_Glass"), false, 30},
        {TEXT("/Game/Shared/StaticMesh/7c5b87ccd2dd/SM_T03_Item_interior"), TEXT("/Game/Shared/MaterialInstanceConstant/4b5d3b1360ee/MIB_07_interior"), true, 40},
        {TEXT("/Game/Shared/StaticMesh/9617dfb271d3/SM_T03_Item_lead"), TEXT("/Game/Shared/MaterialInstanceConstant/2e144b17e78f/MIB_21_lead"), true, 1000},
        // East Building (5)
        {TEXT("/Game/Shared/StaticMesh/f259821f745b/SM_T03_East_stone"), TEXT("/Game/Shared/MaterialInstanceConstant/016f75c6d339/MIB_44_stone"), true, 5000},
        {TEXT("/Game/Shared/StaticMesh/3019c7c72fbe/SM_T03_East_joint"), TEXT("/Game/Shared/MaterialInstanceConstant/d94bb97de0ab/MIB_43_joint"), true, 60},
        {TEXT("/Game/Shared/StaticMesh/3addcae93716/SM_T03_East_mortar"), TEXT("/Game/Shared/MaterialInstanceConstant/63c66cdb42e0/MIB_11_mortar"), true, 16},
        {TEXT("/Game/Shared/StaticMesh/2875975b02fe/SM_T03_East_deck"), TEXT("/Game/Shared/MaterialInstanceConstant/6e232b236f48/MIB_03_deck"), true, 4},
        {TEXT("/Game/Shared/StaticMesh/5d76be45dd10/SM_T03_East_tiles"), TEXT("/Game/Shared/MaterialInstanceConstant/486048944c1b/MIB_29_tiles"), true, 3800},
        // Pavilion Striped Tent (7) - thin two-sided cloth canvas MUST stay Nanite=false with high-density C^inf mesh (>= 20,000 tris)
        {TEXT("/Game/Shared/StaticMesh/18141d3d598c/SM_T03_Pavilion_canvas_cream"), TEXT("/Game/Shared/MaterialInstanceConstant/bfbfebc5a8b2/MIB_45_canvas_cream"), false, 20000},
        {TEXT("/Game/Shared/StaticMesh/1b6f83bdce20/SM_T03_Pavilion_canvas_red"), TEXT("/Game/Shared/MaterialInstanceConstant/e8972da161cc/MIB_46_canvas_red"), false, 20000},
        {TEXT("/Game/Shared/StaticMesh/17e1f35815a1/SM_T03_Pavilion_wood"), TEXT("/Game/Shared/MaterialInstanceConstant/d3161d718850/MIB_18_wood"), true, 600},
        {TEXT("/Game/Shared/StaticMesh/4b2d0b08bd07/SM_T03_Pavilion_gold"), TEXT("/Game/Shared/MaterialInstanceConstant/0c301f0b5d5a/MIB_06_gold"), true, 200},
        {TEXT("/Game/Shared/StaticMesh/30026094310d/SM_T03_Pavilion_interior"), TEXT("/Game/Shared/MaterialInstanceConstant/4b5d3b1360ee/MIB_07_interior"), true, 200},
        {TEXT("/Game/Shared/StaticMesh/a0542b328b03/SM_T03_Pavilion_rope"), TEXT("/Game/Shared/MaterialInstanceConstant/88d1433e51b9/MIB_47_rope"), true, 200},
        {TEXT("/Game/Shared/StaticMesh/0f7ebb6d9027/SM_T03_Pavilion_paint_red"), TEXT("/Game/Shared/MaterialInstanceConstant/d5bdb7140b0e/MIB_13_paint_red"), true, 2}
    };

    for (const FTown03MeshSpec& Spec : MeshSpecs)
    {
        auto* Mesh = LoadObject<UStaticMesh>(nullptr, *Town03ToObjectPath(Spec.MeshPkg));
        auto* ExpectedMat = LoadObject<UMaterialInterface>(nullptr, *Town03ToObjectPath(Spec.ExpectedMatPkg));
        if (!TestNotNull(FString::Printf(TEXT("Town03 StaticMesh loads: %s"), Spec.MeshPkg), Mesh) ||
            !TestNotNull(FString::Printf(TEXT("Town03 expected Material loads: %s"), Spec.ExpectedMatPkg), ExpectedMat))
        {
            return false;
        }

        // Verify exclusive referencer closure (never shared with any other chapter/map)
        TArray<FName> DirectRefs;
        AssetRegistry.GetReferencers(FName(Spec.MeshPkg), DirectRefs);
        for (const FName& RefPkg : DirectRefs)
        {
            const FString RefStr = RefPkg.ToString();
            if (RefStr.StartsWith(TEXT("/Game/")) && RefStr.Contains(TEXT("/Maps/")))
            {
                TestEqual(FString::Printf(TEXT("Town03 mesh %s map referencer is exclusively L_T03_c3m"), Spec.MeshPkg), RefStr, Town03MapPkg);
            }
        }

        TestEqual(FString::Printf(TEXT("Town03 mesh %s Nanite policy matches (%d)"), Spec.MeshPkg, Spec.bWantNanite ? 1 : 0),
                  Mesh->IsNaniteEnabled(), Spec.bWantNanite);

        const int32 Lod0Tris = Mesh->GetNumTriangles(0);
        TestTrue(FString::Printf(TEXT("Town03 mesh %s LOD0 tris (%d) >= %d"), Spec.MeshPkg, Lod0Tris, Spec.MinLod0Tris),
                 Lod0Tris >= Spec.MinLod0Tris);

        UMaterialInterface* Slot0Mat = Mesh->GetMaterial(0);
        if (!TestNotNull(FString::Printf(TEXT("Town03 mesh %s slot 0 material non-null"), Spec.MeshPkg), Slot0Mat))
        {
            return false;
        }
        TestEqual(FString::Printf(TEXT("Town03 mesh %s slot 0 bound to %s"), Spec.MeshPkg, Spec.ExpectedMatPkg),
                  Slot0Mat, ExpectedMat);

        const UMaterial* BaseMat = Slot0Mat->GetMaterial();
        if (!TestNotNull(FString::Printf(TEXT("Town03 mesh %s base material resolves"), Spec.MeshPkg), BaseMat))
        {
            return false;
        }
        TestFalse(FString::Printf(TEXT("Town03 mesh %s base material is not DefaultMaterial"), Spec.MeshPkg),
                  BaseMat->IsDefaultMaterial());
    }

    // 3. Geometric Roof-Clearance & Pavilion Tent Smoothness / Apex Sealing Invariants
    auto LoadMeshChecked = [&](const TCHAR* Pkg) -> UStaticMesh*
    {
        return LoadObject<UStaticMesh>(nullptr, *Town03ToObjectPath(Pkg));
    };

    // 3a. Weapon Shop: mortar strictly below cobalt tiles ridge; dark roof deck strictly inset inside full-width tiles XY
    const FBox WeaponTilesBB = LoadMeshChecked(TEXT("/Game/Shared/StaticMesh/422ea74dfdc4/SM_T03_Weapon_c2_cobalt_glazed_roof_tile"))->GetBoundingBox();
    const FBox WeaponDeckBB = LoadMeshChecked(TEXT("/Game/Shared/StaticMesh/48462d8d4537/SM_T03_Weapon_deck"))->GetBoundingBox();
    const FBox WeaponMortarBB = LoadMeshChecked(TEXT("/Game/Shared/StaticMesh/228db6f403e8/SM_T03_Weapon_mortar"))->GetBoundingBox();
    TestTrue(TEXT("Weapon Shop mortar Z-max sits strictly below cobalt roof ridge"),
             WeaponMortarBB.Max.Z <= WeaponTilesBB.Max.Z - 15.0);
    TestTrue(TEXT("Weapon Shop genoise mortar Z-min lowered cleanly below 34-deg eave tiles"),
             WeaponMortarBB.Min.Z < 415.0);
    TestTrue(TEXT("Weapon Shop dark roof deck XY strictly inset inside full-width cobalt tiles"),
             WeaponDeckBB.Min.X >= WeaponTilesBB.Min.X + 5.0 &&
             WeaponDeckBB.Max.X <= WeaponTilesBB.Max.X - 5.0 &&
             WeaponDeckBB.Min.Y >= WeaponTilesBB.Min.Y + 5.0 &&
             WeaponDeckBB.Max.Y <= WeaponTilesBB.Max.Y - 5.0);

    // 3b. Item Shop: mortar strictly below terracotta ridge; deck XY strictly inset inside tiles; dormer window recessed below ridge
    const FBox ItemTilesBB = LoadMeshChecked(TEXT("/Game/Shared/StaticMesh/6b7fac401c40/SM_T03_Item_tiles"))->GetBoundingBox();
    const FBox ItemDeckBB = LoadMeshChecked(TEXT("/Game/Shared/StaticMesh/78131ed2dc58/SM_T03_Item_deck"))->GetBoundingBox();
    const FBox ItemMortarBB = LoadMeshChecked(TEXT("/Game/Shared/StaticMesh/2a4d713c6460/SM_T03_Item_mortar"))->GetBoundingBox();
    const FBox ItemGlassBB = LoadMeshChecked(TEXT("/Game/Shared/StaticMesh/1308b31c42ea/SM_T03_Item_glass"))->GetBoundingBox();
    TestTrue(TEXT("Item Shop mortar Z-max sits strictly below terracotta roof ridge"),
             ItemMortarBB.Max.Z <= ItemTilesBB.Max.Z - 15.0);
    TestTrue(TEXT("Item Shop genoise mortar Z-min lowered cleanly below 40-deg eave tiles"),
             ItemMortarBB.Min.Z < 522.0);
    TestTrue(TEXT("Item Shop dark roof deck XY strictly inset inside full-width terracotta tiles (zero 20cm black verge strips)"),
             ItemDeckBB.Min.X >= ItemTilesBB.Min.X + 5.0 &&
             ItemDeckBB.Max.X <= ItemTilesBB.Max.X - 5.0 &&
             ItemDeckBB.Min.Y >= ItemTilesBB.Min.Y + 5.0 &&
             ItemDeckBB.Max.Y <= ItemTilesBB.Max.Y - 5.0);
    TestTrue(TEXT("Item Shop dormer window glass sits cleanly below dormer/main roof ridge"),
             ItemGlassBB.Max.Z <= ItemTilesBB.Max.Z - 80.0);

    // 3c. East Building: deck strictly inset inside full-width terracotta tiles on X, Y, and Z
    const FBox EastTilesBB = LoadMeshChecked(TEXT("/Game/Shared/StaticMesh/5d76be45dd10/SM_T03_East_tiles"))->GetBoundingBox();
    const FBox EastDeckBB = LoadMeshChecked(TEXT("/Game/Shared/StaticMesh/2875975b02fe/SM_T03_East_deck"))->GetBoundingBox();
    const FBox EastMortarBB = LoadMeshChecked(TEXT("/Game/Shared/StaticMesh/3addcae93716/SM_T03_East_mortar"))->GetBoundingBox();
    TestTrue(TEXT("East Building deck strictly inset inside tiles on X, Y, and Z"),
             EastDeckBB.Min.X >= EastTilesBB.Min.X + 5.0 &&
             EastDeckBB.Max.X <= EastTilesBB.Max.X - 5.0 &&
             EastDeckBB.Min.Y >= EastTilesBB.Min.Y + 5.0 &&
             EastDeckBB.Max.Y <= EastTilesBB.Max.Y - 5.0 &&
             EastDeckBB.Max.Z <= EastTilesBB.Max.Z - 15.0);
    TestTrue(TEXT("East Building mortar Z-max sits strictly below roof ridge"),
             EastMortarBB.Max.Z <= EastTilesBB.Max.Z - 15.0);

    // 3d. Pavilion Striped Tent: TwoSided M01_Sail, aligned red/cream outer rim (zero valance lip), and brass collar sealing apex
    UStaticMesh* PavCream = LoadMeshChecked(TEXT("/Game/Shared/StaticMesh/18141d3d598c/SM_T03_Pavilion_canvas_cream"));
    UStaticMesh* PavRed = LoadMeshChecked(TEXT("/Game/Shared/StaticMesh/1b6f83bdce20/SM_T03_Pavilion_canvas_red"));
    UStaticMesh* PavGold = LoadMeshChecked(TEXT("/Game/Shared/StaticMesh/4b2d0b08bd07/SM_T03_Pavilion_gold"));
    TestTrue(TEXT("Pavilion canvas material is TwoSided"), PavCream->GetMaterial(0)->IsTwoSided() && PavRed->GetMaterial(0)->IsTwoSided());
    const FBox CreamBB = PavCream->GetBoundingBox();
    const FBox RedBB = PavRed->GetBoundingBox();
    const FBox GoldBB = PavGold->GetBoundingBox();
    TestTrue(TEXT("Pavilion red & cream stripe cones share identical eave rim & apex height (zero inverted valance lip)"),
             FMath::IsNearlyEqual(CreamBB.Min.X, RedBB.Min.X, 0.5) &&
             FMath::IsNearlyEqual(CreamBB.Max.X, RedBB.Max.X, 0.5) &&
             FMath::IsNearlyEqual(CreamBB.Min.Y, RedBB.Min.Y, 0.5) &&
             FMath::IsNearlyEqual(CreamBB.Max.Y, RedBB.Max.Y, 0.5) &&
             FMath::IsNearlyEqual(CreamBB.Max.Z, RedBB.Max.Z, 0.5));
    TestTrue(TEXT("Pavilion brass apex collar straddles and seals the tent canvas apex"),
             GoldBB.Min.Z <= CreamBB.Max.Z - 1.5 && GoldBB.Max.Z >= CreamBB.Max.Z + 20.0);

    // 4. Validate NeverStream & compression quality on all 5 Town03-exclusive Canvas & Rune Sign textures
    struct FTown03TexExpectation
    {
        const TCHAR* TexPkg;
        ETextureLossyCompressionAmount ExpectedTlca;
    };

    const FTown03TexExpectation TexSpecs[] = {
        {TEXT("/Game/Shared/Texture2D/772284b5afac/T_TB_wax_basecolor"), TLCA_Low},
        {TEXT("/Game/Shared/Texture2D/f3c8f1205f29/T_TB_wax_normal"), TLCA_Low},
        {TEXT("/Game/Shared/Texture2D/f0446016f203/T_TB_wax_roughness"), TLCA_Low},
        {TEXT("/Game/Shared/Texture2D/64a82c005ebf/T_Sign_item_114162a1"), TLCA_None},
        {TEXT("/Game/Shared/Texture2D/7a61ec747c78/T_Sign_secret_d8ce1a23"), TLCA_None}
    };

    for (const FTown03TexExpectation& TSpec : TexSpecs)
    {
        auto* Tex = LoadObject<UTexture2D>(nullptr, *Town03ToObjectPath(TSpec.TexPkg));
        if (!TestNotNull(FString::Printf(TEXT("Town03 exclusive texture loads: %s"), TSpec.TexPkg), Tex))
        {
            return false;
        }
        TestTrue(FString::Printf(TEXT("Town03 texture %s enables NeverStream"), TSpec.TexPkg), Tex->NeverStream != 0);
        TestEqual(FString::Printf(TEXT("Town03 texture %s LossyCompressionAmount matches"), TSpec.TexPkg),
                  Tex->LossyCompressionAmount.GetValue(), TSpec.ExpectedTlca);
    }

    return true;
}
#endif
