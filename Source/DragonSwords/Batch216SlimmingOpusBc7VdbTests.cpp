#if WITH_DEV_AUTOMATION_TESTS
#include "CoreMinimal.h"
#include "DragonMusic.h"
#include "DragonUiResources.h"
#include "Dom/JsonObject.h"
#include "HAL/FileManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Serialization/JsonSerializer.h"
#include "SparseVolumeTexture/SparseVolumeTexture.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FBatch216Opus320kBgmAll37Test,
    "DragonSwords.Batch216.Opus320kBgmAll37Parity",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FBatch216Opus320kBgmAll37Test::RunTest(const FString&)
{
    const FString MusicDir = FPaths::ProjectContentDir() / TEXT("Remake/Audio/Music");
    TArray<FString> LeftoverFlacs;
    IFileManager::Get().FindFiles(LeftoverFlacs, *(MusicDir / TEXT("*.flac")), true, false);
    TestEqual(TEXT("Zero legacy .flac files remain in Remake/Audio/Music"), LeftoverFlacs.Num(), 0);

    FString JsonText;
    TestTrue(TEXT("music.json loads"), FFileHelper::LoadFileToString(JsonText, *(FPaths::ProjectContentDir() / TEXT("Remake/Data/music.json"))));
    TSharedPtr<FJsonObject> Manifest;
    TestTrue(TEXT("music.json parses"), FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(JsonText), Manifest) && Manifest.IsValid());
    if (!Manifest) return false;

    TMap<FString, int32> UniqueTracks;
    for (const auto& Pair : Manifest->GetObjectField(TEXT("tracks"))->Values)
    {
        const TSharedPtr<FJsonObject> Track = Pair.Value->AsObject();
        for (const TCHAR* PartKey : { TEXT("intro"), TEXT("loop"), TEXT("full") })
        {
            const TSharedPtr<FJsonObject>* Part = nullptr;
            if (Track->TryGetObjectField(PartKey, Part) && Part && (*Part).IsValid())
            {
                UniqueTracks.Add((*Part)->GetStringField(TEXT("path")), (*Part)->GetIntegerField(TEXT("frames")));
            }
        }
    }
    TestEqual(TEXT("37 unique BGM tracks registered"), UniqueTracks.Num(), 37);

    int64 TotalOpusBytes = 0;
    for (const auto& Item : UniqueTracks)
    {
        const FString OpusPath = FPaths::ChangeExtension(FPaths::ProjectContentDir() / Item.Key, TEXT("opus"));
        const int64 Size = IFileManager::Get().FileSize(*OpusPath);
        TestTrue(*FString::Printf(TEXT("320k Opus track exists and non-empty: %s"), *Item.Key), Size > 1024);
        TotalOpusBytes += FMath::Max<int64>(0, Size);

        TArray<int16> Pcm;
        FString Err;
        const bool bOk = DragonReadMusicPcm(FPaths::ProjectContentDir() / Item.Key, Pcm, Err);
        TestTrue(*FString::Printf(TEXT("Official libOpus decodes %s cleanly (%s)"), *Item.Key, *Err), bOk && Err.IsEmpty());
        TestEqual(*FString::Printf(TEXT("Zero-sample-drift stereo PCM count for %s"), *Item.Key), Pcm.Num(), Item.Value * 2);
    }

    const double TotalMiB = double(TotalOpusBytes) / 1048576.0;
    TestTrue(*FString::Printf(TEXT("Total 320 kbps VBR Opus BGM footprint in [200, 320] MiB (actual=%.2f MiB)"), TotalMiB),
        TotalMiB >= 200.0 && TotalMiB <= 320.0);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FBatch216CmipV2Bc7Test,
    "DragonSwords.Batch216.CmipV2Bc7AlignmentAndFallback",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FBatch216CmipV2Bc7Test::RunTest(const FString&)
{
    const FString UiRoot = FPaths::ProjectContentDir() / TEXT("Remake/UI");
    struct FDirExpect { const TCHAR* Sub; int32 Count; bool bExpectBc7; };
    const FDirExpect Dirs[] = {
        { TEXT("DialoguePortraits"), 878, true },
        { TEXT("InfoPortraits"), 242, true },
        { TEXT("Town"), 964, true },
        { TEXT("Theme"), 134, false },
    };

    for (const FDirExpect& D : Dirs)
    {
        TArray<FString> Files;
        IFileManager::Get().FindFiles(Files, *(UiRoot / D.Sub / TEXT("*.cmip")), true, false);
        Files.Sort();
        TestEqual(*FString::Printf(TEXT("%s .cmip count matches"), D.Sub), Files.Num(), D.Count);

        // Verify header of every single file in directory (fast 20-byte check) + full decode on first/mid/last
        for (int32 I = 0; I < Files.Num(); ++I)
        {
            const FString FullPath = UiRoot / D.Sub / Files[I];
            TArray<uint8> Bytes;
            if (!FFileHelper::LoadFileToArray(Bytes, *FullPath) || Bytes.Num() < 20)
            {
                AddError(FString::Printf(TEXT("Failed to read %s"), *FullPath));
                return false;
            }
            const uint16 Ver = uint16(Bytes[4]) | (uint16(Bytes[5]) << 8);
            const uint8 FmtTag = Bytes[6];
            const int32 W0 = int32(uint16(Bytes[8]) | (uint16(Bytes[9]) << 8));
            const int32 H0 = int32(uint16(Bytes[10]) | (uint16(Bytes[11]) << 8));
            if (D.bExpectBc7)
            {
                if (Ver != 2 || FmtTag != 2 || (W0 % 4) != 0 || (H0 % 4) != 0)
                {
                    AddError(FString::Printf(TEXT("Expected 4px-aligned CMIP v2 BC7 for %s (ver=%u fmt=%u %dx%d)"),
                        *FullPath, Ver, FmtTag, W0, H0));
                    return false;
                }
                const int32 LW = int32(uint16(Bytes[16]) | (uint16(Bytes[17]) << 8));
                const int32 LH = int32(uint16(Bytes[18]) | (uint16(Bytes[19]) << 8));
                if (LW <= 0 || LW > W0 || LH <= 0 || LH > H0)
                {
                    AddError(FString::Printf(TEXT("Invalid CMIP v2 logical size %dx%d vs %dx%d in %s"), LW, LH, W0, H0, *FullPath));
                    return false;
                }
            }
            else
            {
                if (Ver != 1 || FmtTag != 1)
                {
                    AddError(FString::Printf(TEXT("Expected lossless CMIP v1 BGRA8 for Theme asset %s"), *FullPath));
                    return false;
                }
            }

            if (I == 0 || I == Files.Num() / 2 || I == Files.Num() - 1)
            {
                TArray<FDragonCrispUiMipData> Mips;
                FString Err;
                TestTrue(*FString::Printf(TEXT("Full CMIP decode succeeds for %s/%s (%s)"), D.Sub, *Files[I], *Err),
                    DragonDecodeCrispUiContainerBytes(Bytes, Mips, Err) && !Mips.IsEmpty());
                if (!Mips.IsEmpty())
                {
                    TestEqual(*FString::Printf(TEXT("PixelFormat matches for %s/%s"), D.Sub, *Files[I]),
                        Mips[0].PixelFormat, D.bExpectBc7 ? PF_BC7 : PF_B8G8R8A8);
                    TestEqual(*FString::Printf(TEXT("Tail mip reaches 1x1 for %s/%s"), D.Sub, *Files[I]),
                        FIntPoint(Mips.Last().Width, Mips.Last().Height), FIntPoint(1, 1));
                }
            }
        }
    }
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FBatch216SixGiantVdbsTest,
    "DragonSwords.Batch216.SixGiantVdbsDownsampled075x",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FBatch216SixGiantVdbsTest::RunTest(const FString&)
{
    struct FVdbExpect
    {
        const TCHAR* AssetPath;
        int32 Frames;
        FIntVector Res;
    };
    const FVdbExpect Expected[] = {
        { TEXT("/Game/Shared/AnimatedSparseVolumeTexture/22be812ff7c8/fire.fire"), 134, FIntVector(259, 229, 181) },
        { TEXT("/Game/Shared/AnimatedSparseVolumeTexture/15bb13d13f5d/fire.fire"), 145, FIntVector(157, 184, 176) },
        { TEXT("/Game/Shared/AnimatedSparseVolumeTexture/a806218db247/VDB_19.VDB_19"), 100, FIntVector(322, 668, 306) },
        { TEXT("/Game/Shared/AnimatedSparseVolumeTexture/3b26807846f8/VDB_FlameTrower_02.VDB_FlameTrower_02"), 120, FIntVector(537, 177, 167) },
        { TEXT("/Game/Shared/AnimatedSparseVolumeTexture/a23a4438ddff/VDB_FlameTrower_01.VDB_FlameTrower_01"), 120, FIntVector(431, 154, 126) },
        { TEXT("/Game/Shared/AnimatedSparseVolumeTexture/0f07b6684606/VDB_Ring_01.VDB_Ring_01"), 120, FIntVector(160, 197, 104) },
    };

    for (const FVdbExpect& E : Expected)
    {
        UAnimatedSparseVolumeTexture* Svt = LoadObject<UAnimatedSparseVolumeTexture>(nullptr, E.AssetPath);
        if (!TestNotNull(*FString::Printf(TEXT("Downsampled SVT loads: %s"), E.AssetPath), Svt))
        {
            return false;
        }
        TestEqual(*FString::Printf(TEXT("Preserved NumFrames for %s"), E.AssetPath), Svt->GetNumFrames(), E.Frames);
        TestEqual(*FString::Printf(TEXT("0.75x VolumeResolution for %s"), E.AssetPath), Svt->GetVolumeResolution(), E.Res);
        USparseVolumeTextureFrame* MidFrame = Svt->GetFrame(E.Frames / 2);
        if (TestNotNull(*FString::Printf(TEXT("Mid frame valid for %s"), E.AssetPath), MidFrame))
        {
            const FVector Scale = MidFrame->GetFrameTransform().GetScale3D();
            TestTrue(*FString::Printf(TEXT("Compensated FrameTransform scale positive for %s"), E.AssetPath),
                Scale.X > 0.0 && Scale.Y > 0.0 && Scale.Z > 0.0);
        }
    }
    return true;
}
#endif
