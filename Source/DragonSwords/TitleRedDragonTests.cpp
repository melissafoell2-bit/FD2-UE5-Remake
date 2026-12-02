#if WITH_DEV_AUTOMATION_TESTS
#include "AssetRegistry/AssetData.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "AssetRegistry/IAssetRegistry.h"
#include "Engine/StaticMesh.h"
#include "Engine/Texture2D.h"
#include "Engine/World.h"
#include "Materials/MaterialInstance.h"
#include "Materials/MaterialInterface.h"
#include "Materials/MaterialParameterCollection.h"
#include "Misc/AutomationTest.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "Modules/ModuleManager.h"
#include "Sound/SoundBase.h"
#include "UObject/UObjectGlobals.h"

namespace
{
FString ToObjectPath(const FString& PkgPath)
{
    return PkgPath.Contains(TEXT(".")) ? PkgPath : PkgPath + TEXT(".") + FPaths::GetBaseFilename(PkgPath);
}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FDragonTitleRedDragonPyroAssetsTest,
    "DragonSwords.Title.RedDragonPyroAssetsAndDependencies",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FDragonTitleRedDragonPyroAssetsTest::RunTest(const FString&)
{
    IAssetRegistry& AssetRegistry = FModuleManager::LoadModuleChecked<FAssetRegistryModule>(TEXT("AssetRegistry")).Get();
    AssetRegistry.WaitForCompletion();
    AssetRegistry.ScanPathsSynchronous({
        TEXT("/Game/Title"),
        TEXT("/Game/MegaMagicVFXBundle"),
        TEXT("/Game/ThrusterVFX"),
        TEXT("/Game/UltraFXWarrior"),
        TEXT("/Game/Medieval_Weapons_VOL2")}, true);

    // 1. Validate L_Title world & LS_TitleRender sequence
    const FString TitleMapPkg = TEXT("/Game/Title/L_Title");
    if (!TestTrue(TEXT("L_Title package exists on disk"), FPackageName::DoesPackageExist(TitleMapPkg)))
    {
        return false;
    }
    TArray<FAssetData> MapAssets;
    AssetRegistry.GetAssetsByPackageName(FName(*TitleMapPkg), MapAssets, true);
    if (!TestTrue(TEXT("L_Title registered in AssetRegistry"), MapAssets.Num() > 0))
    {
        return false;
    }
    bool bFoundWorld = false;
    for (const FAssetData& AD : MapAssets)
    {
        if (AD.AssetClassPath == UWorld::StaticClass()->GetClassPathName())
        {
            bFoundWorld = true;
            break;
        }
    }
    TestTrue(TEXT("L_Title contains UWorld primary asset"), bFoundWorld);

    const FString SeqPkg = TEXT("/Game/Title/LS_TitleRender");
    TestTrue(TEXT("LS_TitleRender package exists"), FPackageName::DoesPackageExist(SeqPkg));
    TestNotNull(TEXT("LS_TitleRender loads cleanly"), LoadObject<UObject>(nullptr, *ToObjectPath(SeqPkg)));

    // 2. Validate MPC_Title scalar parameters (Heat & Clock)
    auto* Mpc = LoadObject<UMaterialParameterCollection>(nullptr, TEXT("/Game/Title/MPC_Title.MPC_Title"));
    if (!TestNotNull(TEXT("MPC_Title loads cleanly"), Mpc))
    {
        return false;
    }
    const TArray<FName> ScalarNames = Mpc->GetScalarParameterNames();
    TestTrue(TEXT("MPC_Title exposes Heat parameter"), ScalarNames.Contains(FName(TEXT("Heat"))));
    TestTrue(TEXT("MPC_Title exposes Clock parameter"), ScalarNames.Contains(FName(TEXT("Clock"))));

    // 3. Validate core Red Dragon & Pyro master materials
    auto* MatPlate = LoadObject<UMaterialInterface>(nullptr, TEXT("/Game/Title/Mat/M_DS_Plate.M_DS_Plate"));
    auto* MatBody = LoadObject<UMaterialInterface>(nullptr, TEXT("/Game/Title/Mat/M_DS_Body.M_DS_Body"));
    auto* MatSword = LoadObject<UMaterialInterface>(nullptr, TEXT("/Game/Title/Mat/M_DS_Sword.M_DS_Sword"));
    auto* MatFire = LoadObject<UMaterialInterface>(nullptr, TEXT("/Game/Title/Mat/M_DS_VFX_Fire.M_DS_VFX_Fire"));
    if (!TestNotNull(TEXT("M_DS_Plate loads"), MatPlate) ||
        !TestNotNull(TEXT("M_DS_Body loads"), MatBody) ||
        !TestNotNull(TEXT("M_DS_Sword loads"), MatSword) ||
        !TestNotNull(TEXT("M_DS_VFX_Fire loads"), MatFire))
    {
        return false;
    }
    TestEqual(TEXT("M_DS_VFX_Fire uses Additive blend mode"), MatFire->GetBlendMode(), EBlendMode::BLEND_Additive);

    // 4. Validate 4 cross-package Pyro fluid SubUV/flow textures
    const TArray<FString> PyroTexPackages = {
        TEXT("/Game/MegaMagicVFXBundle/VFX/MagicalExplosionsVFX/Essentials/Textures/T_TiledFire"),
        TEXT("/Game/ThrusterVFX/Resource/Texture/T_oilFire_01_4k"),
        TEXT("/Game/UltraFXWarrior/FX/Resource/Textures/T_Fire_SubUV_01"),
        TEXT("/Game/UltraFXWarrior/FX/Resource/Textures/T_Fire_SubUV_02")
    };
    TSet<UTexture*> LoadedPyroTextures;
    for (const FString& TexPkg : PyroTexPackages)
    {
        if (!TestTrue(FString::Printf(TEXT("Pyro VFX texture package exists: %s"), *TexPkg), FPackageName::DoesPackageExist(TexPkg)))
        {
            return false;
        }
        auto* Tex = LoadObject<UTexture2D>(nullptr, *ToObjectPath(TexPkg));
        if (!TestNotNull(FString::Printf(TEXT("Pyro VFX texture loads: %s"), *TexPkg), Tex))
        {
            return false;
        }
        const FIntPoint Size = Tex->GetImportedSize();
        TestTrue(FString::Printf(TEXT("Pyro VFX texture has valid dimensions (%dx%d): %s"), Size.X, Size.Y, *TexPkg), Size.X >= 512 && Size.Y >= 512);
        LoadedPyroTextures.Add(Tex);
    }

    // 5. Validate all 21 Pyro flame MaterialInstances (10 sword + 11 dragon spine)
    TArray<FString> FireInstancePkgs;
    for (int32 I = 0; I < 10; ++I)
    {
        FireInstancePkgs.Add(FString::Printf(TEXT("/Game/Title/Mat/MI_DS_SwordFire_%d"), I));
    }
    for (int32 I = 0; I < 11; ++I)
    {
        FireInstancePkgs.Add(FString::Printf(TEXT("/Game/Title/Mat/MI_DS_DragonFire_%d"), I));
    }
    TestEqual(TEXT("21 Pyro flame MaterialInstance packages enumerated"), FireInstancePkgs.Num(), 21);

    for (const FString& MiPkg : FireInstancePkgs)
    {
        if (!TestTrue(FString::Printf(TEXT("Pyro MI package exists: %s"), *MiPkg), FPackageName::DoesPackageExist(MiPkg)))
        {
            return false;
        }
        auto* MI = LoadObject<UMaterialInstance>(nullptr, *ToObjectPath(MiPkg));
        if (!TestNotNull(FString::Printf(TEXT("Pyro MI loads cleanly: %s"), *MiPkg), MI))
        {
            return false;
        }
        TestEqual(FString::Printf(TEXT("Pyro MI parent is M_DS_VFX_Fire: %s"), *MiPkg), MI->Parent.Get(), MatFire);
        for (const TCHAR* PyroParam : {
            TEXT("Pyro_TiledFire1"),
            TEXT("Pyro_Oil_C_S0"),
            TEXT("Pyro_W_C_S0"),
            TEXT("Pyro_P_C_S0")})
        {
            UTexture* PyroTex = nullptr;
            TestTrue(FString::Printf(TEXT("Pyro MI %s resolves %s texture"), *MiPkg, PyroParam),
                     MI->GetTextureParameterValue(FHashedMaterialParameterInfo(FName(PyroParam)), PyroTex) && PyroTex != nullptr);
            TestTrue(FString::Printf(TEXT("Pyro MI %s %s belongs to synced Pyro library"), *MiPkg, PyroParam),
                     LoadedPyroTextures.Contains(PyroTex));
        }
    }

    // 6. Validate 8K Red Dragon scale plate BaseColor (8192x8192), 4K Normal/ORM (4096x4096) & body/noise textures
    struct FPlateTexExpectation { const TCHAR* Pkg; int32 ExpectedSize; };
    for (const FPlateTexExpectation& Spec : {
        FPlateTexExpectation{TEXT("/Game/Title/Tex/T_DS_Plates_C"), 8192},
        FPlateTexExpectation{TEXT("/Game/Title/Tex/T_DS_Plates_N"), 4096},
        FPlateTexExpectation{TEXT("/Game/Title/Tex/T_DS_Plates_ORM"), 4096}})
    {
        auto* Tex = LoadObject<UTexture2D>(nullptr, *ToObjectPath(Spec.Pkg));
        if (!TestNotNull(FString::Printf(TEXT("Dragon plate texture loads: %s"), Spec.Pkg), Tex))
        {
            return false;
        }
        const FIntPoint ImpSize = Tex->GetImportedSize();
        TestEqual(FString::Printf(TEXT("Dragon plate texture width is %d: %s"), Spec.ExpectedSize, Spec.Pkg), ImpSize.X, Spec.ExpectedSize);
        TestEqual(FString::Printf(TEXT("Dragon plate texture height is %d: %s"), Spec.ExpectedSize, Spec.Pkg), ImpSize.Y, Spec.ExpectedSize);
    }
    for (const TCHAR* BodyTexPkg : {
        TEXT("/Game/Title/Tex/T_DS_Body_C"),
        TEXT("/Game/Title/Tex/T_DS_Body_N"),
        TEXT("/Game/Title/Tex/T_DS_Noise")})
    {
        TestNotNull(FString::Printf(TEXT("Title body/noise texture loads: %s"), BodyTexPkg),
                    LoadObject<UTexture2D>(nullptr, *ToObjectPath(BodyTexPkg)));
    }

    // 7. Validate Remake's 9 preserved 4K Retina UI menu textures (TF_Trilinear + TA_Clamp)
    for (const TCHAR* UiTexPkg : {
        TEXT("/Game/Title/UI/T_Menu_start"),
        TEXT("/Game/Title/UI/T_Menu_start_hi"),
        TEXT("/Game/Title/UI/T_Menu_load"),
        TEXT("/Game/Title/UI/T_Menu_load_hi"),
        TEXT("/Game/Title/UI/T_Menu_continue"),
        TEXT("/Game/Title/UI/T_Menu_continue_hi"),
        TEXT("/Game/Title/UI/T_Menu_settings"),
        TEXT("/Game/Title/UI/T_Menu_settings_hi"),
        TEXT("/Game/Title/UI/T_Menu_mark")})
    {
        auto* UiTex = LoadObject<UTexture2D>(nullptr, *ToObjectPath(UiTexPkg));
        if (!TestNotNull(FString::Printf(TEXT("Preserved 4K Retina UI texture loads: %s"), UiTexPkg), UiTex))
        {
            return false;
        }
        TestEqual(FString::Printf(TEXT("Retina UI texture preserves TF_Trilinear: %s"), UiTexPkg),
                  int32(UiTex->Filter.GetValue()), int32(TF_Trilinear));
        TestEqual(FString::Printf(TEXT("Retina UI texture preserves AddressX TA_Clamp: %s"), UiTexPkg),
                  int32(UiTex->AddressX.GetValue()), int32(TA_Clamp));
        TestEqual(FString::Printf(TEXT("Retina UI texture preserves AddressY TA_Clamp: %s"), UiTexPkg),
                  int32(UiTex->AddressY.GetValue()), int32(TA_Clamp));
    }

    // 8. Recursive AssetRegistry transitive dependency closure audit from /Game/Title
    TArray<FAssetData> AllTitleAssets;
    AssetRegistry.GetAssetsByPath(FName(TEXT("/Game/Title")), AllTitleAssets, true, true);
    TSet<FName> SeedPackages;
    for (const FAssetData& AD : AllTitleAssets)
    {
        SeedPackages.Add(AD.PackageName);
    }
    TestEqual(TEXT("All 70 /Game/Title packages indexed in AssetRegistry"), SeedPackages.Num(), 70);

    auto ComputeGameClosure = [&](const TSet<FName>& Seeds, TSet<FName>& OutVisited, TArray<FString>& OutBroken)
    {
        TArray<FName> Queue = Seeds.Array();
        for (FName S : Queue)
        {
            OutVisited.Add(S);
        }
        int32 Head = 0;
        while (Head < Queue.Num())
        {
            const FName CurPkg = Queue[Head++];
            TArray<FName> Deps;
            AssetRegistry.GetDependencies(CurPkg, Deps, UE::AssetRegistry::EDependencyCategory::Package);
            for (const FName& Dep : Deps)
            {
                const FString DepStr = Dep.ToString();
                if (!DepStr.StartsWith(TEXT("/Game/")))
                {
                    continue;
                }
                if (!FPackageName::DoesPackageExist(DepStr))
                {
                    OutBroken.Add(FString::Printf(TEXT("%s -> missing %s"), *CurPkg.ToString(), *DepStr));
                    continue;
                }
                if (!OutVisited.Contains(Dep))
                {
                    OutVisited.Add(Dep);
                    Queue.Add(Dep);
                }
            }
        }
    };

    TSet<FName> FullTitleClosure;
    TArray<FString> BrokenLinks;
    ComputeGameClosure(SeedPackages, FullTitleClosure, BrokenLinks);
    if (!TestEqual(TEXT("Zero broken /Game/ package links across entire /Game/Title transitive closure"), BrokenLinks.Num(), 0))
    {
        for (const FString& Err : BrokenLinks)
        {
            AddError(Err);
        }
        return false;
    }
    TestEqual(TEXT("Exact 88-package transitive /Game/ closure (70 Title + 14 Medieval_Weapons_VOL2 + 4 Pyro VFX)"),
              FullTitleClosure.Num(), 88);

    TSet<FName> MapClosure;
    TArray<FString> MapBroken;
    ComputeGameClosure({FName(*TitleMapPkg)}, MapClosure, MapBroken);
    TestEqual(TEXT("Zero broken links from L_Title"), MapBroken.Num(), 0);
    TestTrue(TEXT("L_Title closure reaches 8K T_DS_Plates_C"), MapClosure.Contains(FName(TEXT("/Game/Title/Tex/T_DS_Plates_C"))));
    TestTrue(TEXT("L_Title closure reaches M_DS_VFX_Fire"), MapClosure.Contains(FName(TEXT("/Game/Title/Mat/M_DS_VFX_Fire"))));
    for (const FString& MiPkg : FireInstancePkgs)
    {
        TestTrue(FString::Printf(TEXT("L_Title closure reaches %s"), *MiPkg), MapClosure.Contains(FName(*MiPkg)));
    }
    for (const FString& TexPkg : PyroTexPackages)
    {
        TestTrue(FString::Printf(TEXT("L_Title closure reaches cross-package Pyro texture %s"), *TexPkg), MapClosure.Contains(FName(*TexPkg)));
    }

    return true;
}
#endif
