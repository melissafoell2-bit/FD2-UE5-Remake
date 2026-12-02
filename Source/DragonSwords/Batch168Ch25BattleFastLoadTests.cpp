#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
#include "CoreMinimal.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "Engine/Level.h"
#include "Engine/Texture2D.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "UObject/Package.h"
#include "UObject/UObjectGlobals.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FBatch168Ch25BattleTextureCompressionAndStreamingAuditTest,
    "DragonSwords.Batch168.Ch25BattleTextureCompressionAndStreamingAudit",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FBatch168Ch25BattleTextureCompressionAndStreamingAuditTest::RunTest(const FString&)
{
    IAssetRegistry& AssetRegistry = FModuleManager::LoadModuleChecked<FAssetRegistryModule>(TEXT("AssetRegistry")).Get();
    AssetRegistry.WaitForCompletion();

    const FString MapPkg = TEXT("/Game/Chapters/Ch25/Battle/Maps/Ch25_Battle");
    UPackage* LoadedPkg = LoadPackage(nullptr, *MapPkg, LOAD_None);
    UWorld* World = LoadedPkg ? UWorld::FindWorldInPackage(LoadedPkg) : nullptr;
    if (!TestNotNull(TEXT("Ch25_Battle UWorld loads cleanly"), World) ||
        !TestNotNull(TEXT("Ch25_Battle PersistentLevel is valid"), World->PersistentLevel.Get()))
    {
        return false;
    }

    // Collect full transitive /Game/ dependency graph of Ch25_Battle
    TSet<FName> Visited;
    TArray<FName> Stack;
    Stack.Add(FName(*MapPkg));
    while (Stack.Num() > 0)
    {
        const FName Cur = Stack.Pop(EAllowShrinking::No);
        if (Visited.Contains(Cur))
        {
            continue;
        }
        const FString CurStr = Cur.ToString();
        if (!CurStr.StartsWith(TEXT("/Game/")))
        {
            continue;
        }
        Visited.Add(Cur);

        TArray<FName> Deps;
        AssetRegistry.GetDependencies(Cur, Deps, UE::AssetRegistry::EDependencyCategory::Package);
        for (const FName Dep : Deps)
        {
            if (!Visited.Contains(Dep) && Dep.ToString().StartsWith(TEXT("/Game/")))
            {
                Stack.Add(Dep);
            }
        }
    }

    const FTopLevelAssetPath Tex2DClassPath = UTexture2D::StaticClass()->GetClassPathName();
    int32 Uv2PotCount = 0;
    int32 Uv3BaseNormalPotCount = 0;
    int32 Uv3OrmPotCount = 0;
    int32 CustomM8aPotCount = 0;
    int32 UncompressedHdrPotNeverStreamCount = 0;
    int32 NpotCount = 0;
    int32 NpotNearestCount = 0;
    bool bVerifiedLaneBaseBc6h = false;
    double TotalNeverStreamPotGpuMB = 0.0;
    double TotalStreamablePotGpuMB = 0.0;

    auto EstimateGpuMB = [](int32 W, int32 H, TextureCompressionSettings Comp, TextureMipGenSettings MipGen) -> double
    {
        double BytesPerPx = 1.0; // BC6H / BC7 / DXT5
        if (Comp == TC_HDR || Comp == TC_HDR_F32)
        {
            BytesPerPx = 8.0; // 64-bit PF_FloatRGBA
        }
        else if (Comp == TC_VectorDisplacementmap || Comp == TC_EditorIcon)
        {
            BytesPerPx = 4.0;
        }
        const double MipMul = (MipGen == TMGS_NoMipmaps) ? 1.0 : 1.333333;
        return (static_cast<double>(W) * static_cast<double>(H) * BytesPerPx * MipMul) / (1024.0 * 1024.0);
    };

    for (const FName PkgName : Visited)
    {
        TArray<FAssetData> Assets;
        AssetRegistry.GetAssetsByPackageName(PkgName, Assets);
        for (const FAssetData& Asset : Assets)
        {
            if (Asset.AssetClassPath != Tex2DClassPath)
            {
                continue;
            }
            UTexture2D* Tex = Cast<UTexture2D>(Asset.GetAsset());
            if (!Tex)
            {
                continue;
            }

            const int32 W = Tex->Source.IsValid() ? Tex->Source.GetSizeX() : Tex->GetSizeX();
            const int32 H = Tex->Source.IsValid() ? Tex->Source.GetSizeY() : Tex->GetSizeY();
            if (W <= 0 || H <= 0)
            {
                continue;
            }

            const bool bScenePot2D = FMath::IsPowerOfTwo(W) && FMath::IsPowerOfTwo(H) && W >= 512 && H >= 512;
            const FString Name = Tex->GetName();
            const double GpuMB = EstimateGpuMB(W, H, Tex->CompressionSettings, Tex->MipGenSettings);

            if (!bScenePot2D)
            {
                ++NpotCount;
                if (Tex->Filter == TF_Nearest)
                {
                    ++NpotNearestCount;
                }
                continue;
            }

            if (Tex->NeverStream)
            {
                TotalNeverStreamPotGpuMB += GpuMB;
                if (Tex->CompressionSettings == TC_HDR)
                {
                    ++UncompressedHdrPotNeverStreamCount;
                    AddError(FString::Printf(
                        TEXT("Ch25_Battle POT texture still uncompressed TC_HDR + NeverStream: %s (%dx%d)"),
                        *PkgName.ToString(), W, H));
                }
            }
            else
            {
                TotalStreamablePotGpuMB += GpuMB;
            }

            if (Name.Contains(TEXT("_UV2_")))
            {
                ++Uv2PotCount;
                TestEqual(FString::Printf(TEXT("%s uses BC6H (TC_HDR_Compressed)"), *Name),
                          static_cast<int32>(Tex->CompressionSettings),
                          static_cast<int32>(TC_HDR_Compressed));
                TestFalse(FString::Printf(TEXT("%s is streamable (NeverStream=false)"), *Name),
                          static_cast<bool>(Tex->NeverStream));
                TestFalse(FString::Printf(TEXT("%s stays linear (SRGB=false)"), *Name),
                          static_cast<bool>(Tex->SRGB));
                TestNotEqual(FString::Printf(TEXT("%s generates mip chain"), *Name),
                             static_cast<int32>(Tex->MipGenSettings),
                             static_cast<int32>(TMGS_NoMipmaps));
            }
            else if (Name.Contains(TEXT("_UV3_")))
            {
                TestFalse(FString::Printf(TEXT("%s is streamable (NeverStream=false)"), *Name),
                          static_cast<bool>(Tex->NeverStream));
                TestFalse(FString::Printf(TEXT("%s stays linear (SRGB=false)"), *Name),
                          static_cast<bool>(Tex->SRGB));
                TestNotEqual(FString::Printf(TEXT("%s generates mip chain"), *Name),
                             static_cast<int32>(Tex->MipGenSettings),
                             static_cast<int32>(TMGS_NoMipmaps));

                if (Name.EndsWith(TEXT("_orm")))
                {
                    ++Uv3OrmPotCount;
                    TestEqual(FString::Printf(TEXT("%s preserves Alpha coverage via BC7 RGBA (TC_Default)"), *Name),
                              static_cast<int32>(Tex->CompressionSettings),
                              static_cast<int32>(TC_Default));
                }
                else if (Name.EndsWith(TEXT("_base")) || Name.EndsWith(TEXT("_normal")))
                {
                    ++Uv3BaseNormalPotCount;
                    TestEqual(FString::Printf(TEXT("%s preserves ultra-dark linear precision via BC6H (TC_HDR_Compressed)"), *Name),
                              static_cast<int32>(Tex->CompressionSettings),
                              static_cast<int32>(TC_HDR_Compressed));
                    if (Name == TEXT("SM_e7310b283b5b_UV3_base"))
                    {
                        bVerifiedLaneBaseBc6h = (Tex->CompressionSettings == TC_HDR_Compressed) && !Tex->NeverStream;
                    }
                }
            }
            else if (Name.StartsWith(TEXT("M_8a2a51478489_")))
            {
                ++CustomM8aPotCount;
                TestEqual(FString::Printf(TEXT("%s uses BC6H (TC_HDR_Compressed)"), *Name),
                          static_cast<int32>(Tex->CompressionSettings),
                          static_cast<int32>(TC_HDR_Compressed));
                TestTrue(FString::Printf(TEXT("%s keeps NeverStream=true for custom TextureObjectParameter sampler"), *Name),
                         static_cast<bool>(Tex->NeverStream));
            }
        }
    }

    TestEqual(TEXT("Ch25_Battle UV2 BC6H+Stream texture count"), Uv2PotCount, 102);
    TestEqual(TEXT("Ch25_Battle UV3 base+normal BC6H+Stream texture count"), Uv3BaseNormalPotCount, 20);
    TestEqual(TEXT("Ch25_Battle UV3 orm BC7-RGBA+Stream texture count"), Uv3OrmPotCount, 10);
    TestEqual(TEXT("Ch25_Battle M_8a2a51478489 custom-sampler BC6H count"), CustomM8aPotCount, 3);
    TestTrue(TEXT("Ch25_Battle dark basalt lane SM_e7310b283b5b_UV3_base verified BC6H+Stream"), bVerifiedLaneBaseBc6h);
    TestEqual(TEXT("Zero remaining uncompressed TC_HDR + NeverStream POT textures in Ch25_Battle"),
              UncompressedHdrPotNeverStreamCount, 0);
    TestTrue(FString::Printf(TEXT("Ch25_Battle total NeverStream POT GPU footprint <= 120 MB (was 9,673 MB; actual=%.2f MB)"),
                             TotalNeverStreamPotGpuMB),
             TotalNeverStreamPotGpuMB <= 120.0);
    TestTrue(FString::Printf(TEXT("Ch25_Battle vertex-LUT / NPOT textures preserved intact (%d total, %d TF_Nearest)"),
                             NpotCount, NpotNearestCount),
             NpotCount >= 150 && NpotNearestCount >= 140);

    UE_LOG(LogTemp, Display,
           TEXT("[Batch168] Ch25_Battle Texture Audit PASS: UV2=%d(BC6H+Stream), UV3_BN=%d(BC6H+Stream), UV3_ORM=%d(BC7+Stream), M8a=%d(BC6H+NS), NPOT_preserved=%d(Nearest=%d), NeverStream_POT_MB=%.2f (was 9673.1 MB), Streamable_POT_MB=%.2f"),
           Uv2PotCount, Uv3BaseNormalPotCount, Uv3OrmPotCount, CustomM8aPotCount,
           NpotCount, NpotNearestCount, TotalNeverStreamPotGpuMB, TotalStreamablePotGpuMB);

    return !HasAnyErrors();
}
#endif
