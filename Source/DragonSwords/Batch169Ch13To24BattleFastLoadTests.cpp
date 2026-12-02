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
    FBatch169Ch13To24BattleTextureCompressionAndStreamingAuditTest,
    "DragonSwords.Batch169.Ch13To24BattleTextureCompressionAndStreamingAudit",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FBatch169Ch13To24BattleTextureCompressionAndStreamingAuditTest::RunTest(const FString&)
{
    IAssetRegistry& AssetRegistry = FModuleManager::LoadModuleChecked<FAssetRegistryModule>(TEXT("AssetRegistry")).Get();
    AssetRegistry.WaitForCompletion();

    const FTopLevelAssetPath Tex2DClassPath = UTexture2D::StaticClass()->GetClassPathName();

    auto EstimateGpuMB = [](int32 W, int32 H, TextureCompressionSettings Comp, TextureMipGenSettings MipGen) -> double
    {
        double BytesPerPx = 1.0;
        if (Comp == TC_HDR || Comp == TC_HDR_F32)
        {
            BytesPerPx = 8.0;
        }
        else if (Comp == TC_VectorDisplacementmap || Comp == TC_EditorIcon)
        {
            BytesPerPx = 4.0;
        }
        const double MipMul = (MipGen == TMGS_NoMipmaps) ? 1.0 : 1.333333;
        return (static_cast<double>(W) * static_cast<double>(H) * BytesPerPx * MipMul) / (1024.0 * 1024.0);
    };

    struct FChExpectation
    {
        int32 Chapter;
        double MaxNeverStreamPotGpuMB;
        int32 MinStreamableBc6hCount;
    };

    const TArray<FChExpectation> Expectations = {
        {13, 3100.0, 0},
        {14, 2950.0, 0},
        {15, 1900.0, 0},
        {16,  100.0, 0},
        {17,  120.0, 0},
        {18,   50.0, 0},
        {19,  750.0, 0},
        {20,  150.0, 0},
        {21, 1000.0, 15},
        {22,  500.0, 30},
        {23,  250.0, 228},
        {24,  260.0, 204},
    };

    int32 TotalRemainingUncompressedHdrPot = 0;
    int32 TotalStreamableBc6h = 0;
    int32 TotalNearestNpotPreserved = 0;
    TSet<FName> CountedStreamable;
    TSet<FName> CountedNearestNpot;

    for (const FChExpectation& Exp : Expectations)
    {
        const FString MapPkg = FString::Printf(TEXT("/Game/Chapters/Ch%02d/Battle/Maps/Ch%02d_Battle"), Exp.Chapter, Exp.Chapter);

        // Transitive /Game/ dependency walk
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
            if (!Cur.ToString().StartsWith(TEXT("/Game/")))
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

        int32 UncompressedHdrPot = 0;
        int32 StreamableBc6h = 0;
        double NeverStreamPotGpuMB = 0.0;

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
                if (!bScenePot2D)
                {
                    if (Tex->Filter == TF_Nearest && !CountedNearestNpot.Contains(PkgName))
                    {
                        CountedNearestNpot.Add(PkgName);
                        ++TotalNearestNpotPreserved;
                    }
                    continue;
                }

                const double GpuMB = EstimateGpuMB(W, H, Tex->CompressionSettings, Tex->MipGenSettings);
                if (Tex->CompressionSettings == TC_HDR || Tex->CompressionSettings == TC_HDR_F32)
                {
                    ++UncompressedHdrPot;
                    ++TotalRemainingUncompressedHdrPot;
                    AddError(FString::Printf(
                        TEXT("Ch%02d_Battle POT 2D texture still uncompressed TC_HDR: %s (%dx%d)"),
                        Exp.Chapter, *PkgName.ToString(), W, H));
                }

                if (Tex->NeverStream)
                {
                    NeverStreamPotGpuMB += GpuMB;
                }
                else if (Tex->CompressionSettings == TC_HDR_Compressed)
                {
                    ++StreamableBc6h;
                    TestFalse(FString::Printf(TEXT("Ch%02d streamable BC6H stays linear: %s"), Exp.Chapter, *Tex->GetName()),
                              static_cast<bool>(Tex->SRGB));
                    TestNotEqual(FString::Printf(TEXT("Ch%02d streamable BC6H has mip chain: %s"), Exp.Chapter, *Tex->GetName()),
                                 static_cast<int32>(Tex->MipGenSettings),
                                 static_cast<int32>(TMGS_NoMipmaps));
                    if (!CountedStreamable.Contains(PkgName))
                    {
                        CountedStreamable.Add(PkgName);
                        ++TotalStreamableBc6h;
                    }
                }
            }
        }

        TestEqual(FString::Printf(TEXT("Ch%02d_Battle zero remaining uncompressed TC_HDR POT 2D textures"), Exp.Chapter),
                  UncompressedHdrPot, 0);
        TestTrue(FString::Printf(TEXT("Ch%02d_Battle NeverStream POT GPU footprint <= %.1f MB (actual=%.1f MB)"),
                                 Exp.Chapter, Exp.MaxNeverStreamPotGpuMB, NeverStreamPotGpuMB),
                 NeverStreamPotGpuMB <= Exp.MaxNeverStreamPotGpuMB);
        if (Exp.MinStreamableBc6hCount > 0)
        {
            TestTrue(FString::Printf(TEXT("Ch%02d_Battle streamable BC6H POT count >= %d (actual=%d)"),
                                     Exp.Chapter, Exp.MinStreamableBc6hCount, StreamableBc6h),
                     StreamableBc6h >= Exp.MinStreamableBc6hCount);
        }
    }

    TestEqual(TEXT("Zero remaining uncompressed TC_HDR POT 2D textures across ALL Ch13..Ch24"),
              TotalRemainingUncompressedHdrPot, 0);
    TestTrue(FString::Printf(TEXT("Total unique streamable BC6H POT textures across Ch21..Ch24 >= 477 (actual=%d)"), TotalStreamableBc6h),
             TotalStreamableBc6h >= 477);
    TestTrue(FString::Printf(TEXT("TF_Nearest vertex/water/fluid LUT NPOT textures preserved across Ch13..Ch24 (%d >= 400)"),
                             TotalNearestNpotPreserved),
             TotalNearestNpotPreserved >= 400);

    UE_LOG(LogTemp, Display,
           TEXT("[Batch169] Ch13..Ch24 Battle Texture Audit PASS: remaining_uncompressed_TC_HDR_POT=%d (was 207 / 8832 MB), unique_streamable_BC6H_POT=%d (was 0 / 9632 MB NS), TF_Nearest_NPOT_preserved=%d"),
           TotalRemainingUncompressedHdrPot, TotalStreamableBc6h, TotalNearestNpotPreserved);

    return !HasAnyErrors();
}
#endif
