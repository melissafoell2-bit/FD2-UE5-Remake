#include "DragonBatch216OptimizeCommandlet.h"

#if WITH_EDITOR
#include "Async/ParallelFor.h"
#include "Compression/CompressedBuffer.h"
#include "DragonUiResources.h"
#include "HAL/FileManager.h"
#include "ImageCore.h"
#include "ImageUtils.h"
#include "Interfaces/ITextureFormat.h"
#include "Interfaces/ITextureFormatManagerModule.h"
#include "Memory/SharedBuffer.h"
#include "Misc/Compression.h"
#include "Misc/FileHelper.h"
#include "Misc/PackageName.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "Modules/ModuleManager.h"
#include "PixelFormat.h"
#include "Serialization/EditorBulkData.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/MemoryReader.h"
#include "Serialization/MemoryWriter.h"
#include "Serialization/ObjectAndNameAsStringProxyArchive.h"
#include "SparseVolumeTexture/SparseVolumeTexture.h"
#include "SparseVolumeTexture/SparseVolumeTextureData.h"
#include "TextureCompressorModule.h"
#include "UObject/Package.h"
#include "Misc/PackagePath.h"
#include "UObject/SavePackage.h"
#endif

UDragonBatch216OptimizeCommandlet::UDragonBatch216OptimizeCommandlet()
{
    IsClient = false;
    IsEditor = true;
    IsServer = false;
    LogToConsole = true;
}

#if WITH_EDITOR
namespace
{
// ============================================================================
// PART A: 6 Giant VDB 0.75x 3D Trilinear Resampler (Exact World Bounds Parity)
// ============================================================================
void ReadSvtTextureData(FArchive& Ar, UE::SVT::FTextureData& OutData)
{
    auto& H = OutData.Header;
    Ar << H.VirtualVolumeResolution;
    Ar << H.VirtualVolumeAABBMin;
    Ar << H.VirtualVolumeAABBMax;
    Ar << H.PageTableVolumeResolution;
    Ar << H.PageTableVolumeAABBMin;
    Ar << H.PageTableVolumeAABBMax;
    uint8 FmtA = 0, FmtB = 0;
    Ar << FmtA;
    Ar << FmtB;
    H.AttributesFormats[0] = EPixelFormat(FmtA);
    H.AttributesFormats[1] = EPixelFormat(FmtB);
    Ar << H.FallbackValues[0];
    Ar << H.FallbackValues[1];

    Ar << OutData.FallbackValuesQuantized;

    int32 MipCount = 0;
    Ar << MipCount;
    if (MipCount < 0 || MipCount > 32)
    {
        Ar.SetError();
        return;
    }
    OutData.MipMaps.SetNum(MipCount);
    for (int32 M = 0; M < MipCount; ++M)
    {
        Ar << OutData.MipMaps[M].PageTable;
        Ar << OutData.MipMaps[M].PhysicalTileDataA;
        Ar << OutData.MipMaps[M].PhysicalTileDataB;
        Ar << OutData.MipMaps[M].NumPhysicalTiles;
    }
}

bool ExtractFrameSourceTextureData(USparseVolumeTextureFrame* Frame, UE::SVT::FTextureData& OutData, FString& OutError)
{
    if (!Frame)
    {
        OutError = TEXT("Null SVT frame");
        return false;
    }

    // Measure exact UObject/Super::Serialize prefix length under Transacting archive
    TArray<uint8> PrefixBytes;
    {
        FMemoryWriter MemWriter(PrefixBytes);
        FObjectAndNameAsStringProxyArchive PrefixWriter(MemWriter, false);
        PrefixWriter.SetIsTransacting(true);
        Frame->USparseVolumeTexture::Serialize(PrefixWriter);
    }

    TArray<uint8> FullBytes;
    {
        FMemoryWriter MemWriter(FullBytes);
        FObjectAndNameAsStringProxyArchive FullWriter(MemWriter, false);
        FullWriter.SetIsTransacting(true);
        Frame->Serialize(FullWriter);
    }

    if (FullBytes.Num() <= PrefixBytes.Num() + 4)
    {
        OutError = TEXT("Frame serialized without SourceData bulk payload");
        return false;
    }

    FMemoryReader MemReader(FullBytes);
    FObjectAndNameAsStringProxyArchive Reader(MemReader, false);
    Reader.SetIsTransacting(true);
    Reader.Seek(PrefixBytes.Num());

    // Read FEditorBulkData::Serialize transacting wire format (UE 5.8 EditorBulkData.cpp:884-942)
    bool bNeedsTx = false;
    Reader << bNeedsTx;
    if (!bNeedsTx)
    {
        OutError = TEXT("FEditorBulkData bNeedsTransaction was false");
        return false;
    }

    uint32 Flags = 0;
    FIoHash PayloadContentId;
    int64 PayloadSize = 0;
    FPackagePath PackagePath;
    int64 OffsetInFile = 0;
    uint32 Tag1 = 0;
    Reader << Flags;
    Reader << PayloadContentId;
    Reader << PayloadSize;
    Reader << PackagePath;
    Reader << OffsetInFile;
    Reader << Tag1;
    if (Tag1 != 0x12345678u)
    {
        OutError = FString::Printf(TEXT("FEditorBulkData tag mismatch: 0x%08x (prefix=%d full=%d)"),
            Tag1, PrefixBytes.Num(), FullBytes.Num());
        return false;
    }

    if (PayloadSize <= 0)
    {
        // Empty frame -> construct default
        OutData.CreateDefault();
        return true;
    }

    bool bIsCompressed = false;
    Reader << bIsCompressed;
    FSharedBuffer RawPayload;
    if (bIsCompressed)
    {
        FCompressedBuffer CompBuf;
        Reader << CompBuf;
        RawPayload = CompBuf.Decompress();
    }
    else
    {
        Reader << RawPayload;
    }

    if (RawPayload.IsNull() || RawPayload.GetSize() == 0)
    {
        OutError = TEXT("Failed to decompress FEditorBulkData payload");
        return false;
    }

    FMemoryReaderView TexReader(RawPayload.GetView());
    ReadSvtTextureData(TexReader, OutData);
    if (TexReader.IsError())
    {
        OutError = TEXT("FTextureData deserialization error");
        return false;
    }
    return true;
}

struct FResampledVoxel
{
    FIntVector3 Coord;
    FVector4f ValA;
    FVector4f ValB;
};

class FResampledSvtProvider final : public UE::SVT::ITextureDataProvider
{
public:
    UE::SVT::FTextureDataCreateInfo Info;
    TArray<FResampledVoxel> Voxels;
    int32 NumCompA = 0;
    int32 NumCompB = 0;

    virtual UE::SVT::FTextureDataCreateInfo GetCreateInfo() const override { return Info; }

    virtual void IteratePhysicalSource(
        TFunctionRef<void(const FIntVector3& Coord, int32 AttributesIdx, int32 ComponentIdx, float VoxelValue)> OnVisit) const override
    {
        for (const FResampledVoxel& V : Voxels)
        {
            for (int32 C = 0; C < NumCompA; ++C)
            {
                OnVisit(V.Coord, 0, C, V.ValA[C]);
            }
            for (int32 C = 0; C < NumCompB; ++C)
            {
                OnVisit(V.Coord, 1, C, V.ValB[C]);
            }
        }
    }
};

int32 GetFormatNumComponents(EPixelFormat Fmt)
{
    switch (Fmt)
    {
    case PF_R8:
    case PF_R16F:
    case PF_R32_FLOAT:
        return 1;
    case PF_R8G8:
    case PF_G16R16F:
    case PF_G32R32F:
        return 2;
    case PF_R8G8B8A8:
    case PF_B8G8R8A8:
    case PF_FloatRGBA:
    case PF_A32B32G32R32F:
        return 4;
    default:
        return 0;
    }
}

bool ResampleFrameTextureData(
    const UE::SVT::FTextureData& Orig,
    const FIntVector& OldGlobalRes,
    const FIntVector& NewGlobalRes,
    const UE::SVT::FTextureDataAddressingInfo& OrigAddrInfo,
    UE::SVT::FTextureData& OutResampled)
{
    const EPixelFormat FmtA = Orig.Header.AttributesFormats[0];
    const EPixelFormat FmtB = Orig.Header.AttributesFormats[1];
    const FVector4f FbA = Orig.Header.FallbackValues[0];
    const FVector4f FbB = Orig.Header.FallbackValues[1];
    const int32 NumCompA = GetFormatNumComponents(FmtA);
    const int32 NumCompB = GetFormatNumComponents(FmtB);

    const FIntVector3 OldMin = Orig.Header.VirtualVolumeAABBMin;
    const FIntVector3 OldMax = Orig.Header.VirtualVolumeAABBMax;

    // Handle empty / degenerate frame cleanly
    if (Orig.MipMaps.IsEmpty() || Orig.MipMaps[0].NumPhysicalTiles == 0 ||
        OldMin.X >= OldMax.X || OldMin.Y >= OldMax.Y || OldMin.Z >= OldMax.Z)
    {
        FResampledSvtProvider EmptyProv;
        EmptyProv.Info.VirtualVolumeAABBMin = FIntVector3(0, 0, 0);
        EmptyProv.Info.VirtualVolumeAABBMax = FIntVector3(1, 1, 1);
        EmptyProv.Info.AttributesFormats[0] = FmtA;
        EmptyProv.Info.AttributesFormats[1] = FmtB;
        EmptyProv.Info.FallbackValues[0] = FbA;
        EmptyProv.Info.FallbackValues[1] = FbB;
        EmptyProv.NumCompA = NumCompA;
        EmptyProv.NumCompB = NumCompB;
        return OutResampled.Create(EmptyProv);
    }

    const double ScaleX = double(NewGlobalRes.X) / double(OldGlobalRes.X);
    const double ScaleY = double(NewGlobalRes.Y) / double(OldGlobalRes.Y);
    const double ScaleZ = double(NewGlobalRes.Z) / double(OldGlobalRes.Z);
    const double InvScaleX = double(OldGlobalRes.X) / double(NewGlobalRes.X);
    const double InvScaleY = double(OldGlobalRes.Y) / double(NewGlobalRes.Y);
    const double InvScaleZ = double(OldGlobalRes.Z) / double(NewGlobalRes.Z);

    const FIntVector3 NewMin(
        FMath::Clamp(FMath::FloorToInt(OldMin.X * ScaleX), 0, NewGlobalRes.X - 1),
        FMath::Clamp(FMath::FloorToInt(OldMin.Y * ScaleY), 0, NewGlobalRes.Y - 1),
        FMath::Clamp(FMath::FloorToInt(OldMin.Z * ScaleZ), 0, NewGlobalRes.Z - 1));
    const FIntVector3 NewMax(
        FMath::Clamp(FMath::CeilToInt(OldMax.X * ScaleX), NewMin.X + 1, NewGlobalRes.X),
        FMath::Clamp(FMath::CeilToInt(OldMax.Y * ScaleY), NewMin.Y + 1, NewGlobalRes.Y),
        FMath::Clamp(FMath::CeilToInt(OldMax.Z * ScaleZ), NewMin.Z + 1, NewGlobalRes.Z));

    const FIntVector3 PtMin = Orig.Header.PageTableVolumeAABBMin;
    const FIntVector3 PtRes = Orig.Header.PageTableVolumeResolution;
    const TArray<uint32>& PageTable = Orig.MipMaps[0].PageTable;

    auto HasAnySourceTileInRange = [&](int32 sx0, int32 sy0, int32 sz0, int32 sx1, int32 sy1, int32 sz1) -> bool
    {
        const int32 px0 = FMath::Max(0, (sx0 / SPARSE_VOLUME_TILE_RES) - PtMin.X);
        const int32 py0 = FMath::Max(0, (sy0 / SPARSE_VOLUME_TILE_RES) - PtMin.Y);
        const int32 pz0 = FMath::Max(0, (sz0 / SPARSE_VOLUME_TILE_RES) - PtMin.Z);
        const int32 px1 = FMath::Min(PtRes.X - 1, (sx1 / SPARSE_VOLUME_TILE_RES) - PtMin.X);
        const int32 py1 = FMath::Min(PtRes.Y - 1, (sy1 / SPARSE_VOLUME_TILE_RES) - PtMin.Y);
        const int32 pz1 = FMath::Min(PtRes.Z - 1, (sz1 / SPARSE_VOLUME_TILE_RES) - PtMin.Z);
        if (px0 > px1 || py0 > py1 || pz0 > pz1)
        {
            return false;
        }
        for (int32 pz = pz0; pz <= pz1; ++pz)
        {
            const int32 zOff = pz * PtRes.Y * PtRes.X;
            for (int32 py = py0; py <= py1; ++py)
            {
                const int32 yOff = zOff + py * PtRes.X;
                for (int32 px = px0; px <= px1; ++px)
                {
                    if (PageTable[yOff + px] > 0)
                    {
                        return true;
                    }
                }
            }
        }
        return false;
    };

    auto TrilinearSample = [&](double sx, double sy, double sz, int32 AttrIdx) -> FVector4f
    {
        const int32 x0 = FMath::FloorToInt(sx);
        const int32 y0 = FMath::FloorToInt(sy);
        const int32 z0 = FMath::FloorToInt(sz);
        const int32 x1 = x0 + 1;
        const int32 y1 = y0 + 1;
        const int32 z1 = z0 + 1;
        const float fx = float(sx - x0);
        const float fy = float(sy - y0);
        const float fz = float(sz - z0);

        auto LoadClamped = [&](int32 x, int32 y, int32 z) -> FVector4f
        {
            if (x < 0 || y < 0 || z < 0 || x >= OldGlobalRes.X || y >= OldGlobalRes.Y || z >= OldGlobalRes.Z)
            {
                return AttrIdx == 0 ? Orig.FallbackValuesQuantized[0] : Orig.FallbackValuesQuantized[1];
            }
            return Orig.Load(FIntVector3(x, y, z), 0, AttrIdx, OrigAddrInfo);
        };

        const FVector4f c000 = LoadClamped(x0, y0, z0);
        const FVector4f c100 = LoadClamped(x1, y0, z0);
        const FVector4f c010 = LoadClamped(x0, y1, z0);
        const FVector4f c110 = LoadClamped(x1, y1, z0);
        const FVector4f c001 = LoadClamped(x0, y0, z1);
        const FVector4f c101 = LoadClamped(x1, y0, z1);
        const FVector4f c011 = LoadClamped(x0, y1, z1);
        const FVector4f c111 = LoadClamped(x1, y1, z1);

        const FVector4f c00 = c000 + (c100 - c000) * fx;
        const FVector4f c10 = c010 + (c110 - c010) * fx;
        const FVector4f c01 = c001 + (c101 - c001) * fx;
        const FVector4f c11 = c011 + (c111 - c011) * fx;
        const FVector4f c0 = c00 + (c10 - c00) * fy;
        const FVector4f c1 = c01 + (c11 - c01) * fy;
        return c0 + (c1 - c0) * fz;
    };

    const int32 Block = 8;
    const int32 BX = (NewMax.X - NewMin.X + Block - 1) / Block;
    const int32 BY = (NewMax.Y - NewMin.Y + Block - 1) / Block;
    const int32 BZ = (NewMax.Z - NewMin.Z + Block - 1) / Block;

    FResampledSvtProvider Provider;
    Provider.Info.VirtualVolumeAABBMin = NewMin;
    Provider.Info.VirtualVolumeAABBMax = NewMax;
    Provider.Info.AttributesFormats[0] = FmtA;
    Provider.Info.AttributesFormats[1] = FmtB;
    Provider.Info.FallbackValues[0] = FbA;
    Provider.Info.FallbackValues[1] = FbB;
    Provider.NumCompA = NumCompA;
    Provider.NumCompB = NumCompB;
    Provider.Voxels.Reserve(Orig.MipMaps[0].NumPhysicalTiles * 1200);

    const float EpsA = (FmtA == PF_R8 || FmtA == PF_R8G8 || FmtA == PF_R8G8B8A8) ? (0.5f / 255.0f) : 1e-4f;
    const float EpsB = 1e-4f;

    for (int32 bz = 0; bz < BZ; ++bz)
    {
        const int32 zStart = NewMin.Z + bz * Block;
        const int32 zEnd = FMath::Min(NewMax.Z, zStart + Block);
        const int32 szMin = FMath::Max(0, FMath::FloorToInt((zStart + 0.5) * InvScaleZ - 0.5));
        const int32 szMax = FMath::Min(OldGlobalRes.Z - 1, FMath::CeilToInt((zEnd - 0.5) * InvScaleZ - 0.5));
        for (int32 by = 0; by < BY; ++by)
        {
            const int32 yStart = NewMin.Y + by * Block;
            const int32 yEnd = FMath::Min(NewMax.Y, yStart + Block);
            const int32 syMin = FMath::Max(0, FMath::FloorToInt((yStart + 0.5) * InvScaleY - 0.5));
            const int32 syMax = FMath::Min(OldGlobalRes.Y - 1, FMath::CeilToInt((yEnd - 0.5) * InvScaleY - 0.5));
            for (int32 bx = 0; bx < BX; ++bx)
            {
                const int32 xStart = NewMin.X + bx * Block;
                const int32 xEnd = FMath::Min(NewMax.X, xStart + Block);
                const int32 sxMin = FMath::Max(0, FMath::FloorToInt((xStart + 0.5) * InvScaleX - 0.5));
                const int32 sxMax = FMath::Min(OldGlobalRes.X - 1, FMath::CeilToInt((xEnd - 0.5) * InvScaleX - 0.5));

                if (!HasAnySourceTileInRange(sxMin, syMin, szMin, sxMax, syMax, szMax))
                {
                    continue;
                }

                for (int32 nz = zStart; nz < zEnd; ++nz)
                {
                    const double sz = (nz + 0.5) * InvScaleZ - 0.5;
                    for (int32 ny = yStart; ny < yEnd; ++ny)
                    {
                        const double sy = (ny + 0.5) * InvScaleY - 0.5;
                        for (int32 nx = xStart; nx < xEnd; ++nx)
                        {
                            const double sx = (nx + 0.5) * InvScaleX - 0.5;
                            bool bActive = false;
                            FVector4f VA = FbA;
                            FVector4f VB = FbB;
                            if (NumCompA > 0)
                            {
                                VA = TrilinearSample(sx, sy, sz, 0);
                                for (int32 C = 0; C < NumCompA; ++C)
                                {
                                    if (FMath::Abs(VA[C] - FbA[C]) > EpsA) { bActive = true; break; }
                                }
                            }
                            if (NumCompB > 0)
                            {
                                VB = TrilinearSample(sx, sy, sz, 1);
                                if (!bActive)
                                {
                                    for (int32 C = 0; C < NumCompB; ++C)
                                    {
                                        if (FMath::Abs(VB[C] - FbB[C]) > EpsB) { bActive = true; break; }
                                    }
                                }
                            }
                            if (bActive)
                            {
                                Provider.Voxels.Add({ FIntVector3(nx, ny, nz), VA, VB });
                            }
                        }
                    }
                }
            }
        }
    }

    if (Provider.Voxels.IsEmpty())
    {
        Provider.Info.VirtualVolumeAABBMin = FIntVector3(0, 0, 0);
        Provider.Info.VirtualVolumeAABBMax = FIntVector3(1, 1, 1);
    }
    return OutResampled.Create(Provider);
}

int32 RunVdbDownsample(float ScaleFactor, const FString& ReportPath)
{
    const TArray<FString> Targets = {
        TEXT("/Game/Shared/AnimatedSparseVolumeTexture/22be812ff7c8/fire.fire"),
        TEXT("/Game/Shared/AnimatedSparseVolumeTexture/a806218db247/VDB_19.VDB_19"),
        TEXT("/Game/Shared/AnimatedSparseVolumeTexture/3b26807846f8/VDB_FlameTrower_02.VDB_FlameTrower_02"),
        TEXT("/Game/Shared/AnimatedSparseVolumeTexture/15bb13d13f5d/fire.fire"),
        TEXT("/Game/Shared/AnimatedSparseVolumeTexture/a23a4438ddff/VDB_FlameTrower_01.VDB_FlameTrower_01"),
        TEXT("/Game/Shared/AnimatedSparseVolumeTexture/0f07b6684606/VDB_Ring_01.VDB_Ring_01"),
    };

    TArray<TSharedPtr<FJsonValue>> ReportEntries;

    for (const FString& AssetPath : Targets)
    {
        const double TStart = FPlatformTime::Seconds();
        UAnimatedSparseVolumeTexture* Svt = LoadObject<UAnimatedSparseVolumeTexture>(nullptr, *AssetPath);
        if (!Svt)
        {
            UE_LOG(LogTemp, Error, TEXT("[B216-VDB] Failed to load %s"), *AssetPath);
            return 1;
        }

        const FString PackageName = Svt->GetPackage()->GetName();
        const FString PkgFile = FPackageName::LongPackageNameToFilename(PackageName, FPackageName::GetAssetPackageExtension());
        const int64 OldFileBytes = IFileManager::Get().FileSize(*PkgFile);
        const FIntVector OldRes = Svt->GetVolumeResolution();
        const int32 NumFrames = Svt->GetNumFrames();

        // Idempotency guard: skip if already resampled (check expected target scale or custom tag?)
        // We always resample relative to current asset ONLY if not already flagged via -force;
        // caller runs this once on original backups.
        const FIntVector NewRes(
            FMath::Max(1, FMath::RoundToInt(OldRes.X * ScaleFactor)),
            FMath::Max(1, FMath::RoundToInt(OldRes.Y * ScaleFactor)),
            FMath::Max(1, FMath::RoundToInt(OldRes.Z * ScaleFactor)));

        const TEnumAsByte<TextureAddress> SavedAddressX = Svt->AddressX;
        const TEnumAsByte<TextureAddress> SavedAddressY = Svt->AddressY;
        const TEnumAsByte<TextureAddress> SavedAddressZ = Svt->AddressZ;

        UE::SVT::FTextureDataAddressingInfo OrigAddrInfo{};
        OrigAddrInfo.VolumeResolution = OldRes;
        OrigAddrInfo.AddressX = SavedAddressX;
        OrigAddrInfo.AddressY = SavedAddressY;
        OrigAddrInfo.AddressZ = SavedAddressZ;

        UE_LOG(LogTemp, Display, TEXT("[B216-VDB] Resampling %s (%d frames, %dx%dx%d -> %dx%dx%d, %.1f MiB)..."),
            *AssetPath, NumFrames, OldRes.X, OldRes.Y, OldRes.Z, NewRes.X, NewRes.Y, NewRes.Z, OldFileBytes / 1048576.0);

        // Step 1: Extract original FTextureData and FrameTransform on GameThread (UObject serialization is GT-only)
        TArray<UE::SVT::FTextureData> OrigFrames;
        TArray<FTransform> OldTransforms;
        OrigFrames.SetNum(NumFrames);
        OldTransforms.SetNum(NumFrames);
        int64 OldTotalTiles = 0;

        for (int32 F = 0; F < NumFrames; ++F)
        {
            USparseVolumeTextureFrame* Frame = Svt->GetFrame(F);
            FString Err;
            if (!ExtractFrameSourceTextureData(Frame, OrigFrames[F], Err))
            {
                UE_LOG(LogTemp, Error, TEXT("[B216-VDB] Extract failed %s frame %d: %s"), *AssetPath, F, *Err);
                return 2;
            }
            if (!OrigFrames[F].MipMaps.IsEmpty())
            {
                OldTotalTiles += OrigFrames[F].MipMaps[0].NumPhysicalTiles;
            }
            OldTransforms[F] = Frame->GetFrameTransform();
        }

        // Step 2: Parallel 3D trilinear resampling across all CPU cores!
        TArray<UE::SVT::FTextureData> NewFrames;
        NewFrames.SetNum(NumFrames);
        TAtomic<bool> bAllOk{ true };
        TAtomic<int64> NewTotalTiles{ 0 };

        ParallelFor(NumFrames, [&](int32 F)
        {
            if (!ResampleFrameTextureData(OrigFrames[F], OldRes, NewRes, OrigAddrInfo, NewFrames[F]))
            {
                bAllOk.Store(false);
                return;
            }
            if (!NewFrames[F].MipMaps.IsEmpty())
            {
                NewTotalTiles.AddExchange(NewFrames[F].MipMaps[0].NumPhysicalTiles);
            }
            // Free original frame memory immediately as we go
            OrigFrames[F].MipMaps.Empty();
        });

        OrigFrames.Empty();
        if (!bAllOk.Load())
        {
            UE_LOG(LogTemp, Error, TEXT("[B216-VDB] Parallel resample failed for %s"), *AssetPath);
            return 3;
        }

        // Compute exact resulting VolumeResolution (= union of VirtualVolumeAABBMax across all frames)
        // so that ScalePrefix * OldFrameTransform matches original world bounds bit-for-bit even if
        // any axis union is slightly tighter than NewRes.
        FIntVector3 FinalUnionMax(1, 1, 1);
        for (int32 F = 0; F < NumFrames; ++F)
        {
            FinalUnionMax.X = FMath::Max(FinalUnionMax.X, NewFrames[F].Header.VirtualVolumeAABBMax.X);
            FinalUnionMax.Y = FMath::Max(FinalUnionMax.Y, NewFrames[F].Header.VirtualVolumeAABBMax.Y);
            FinalUnionMax.Z = FMath::Max(FinalUnionMax.Z, NewFrames[F].Header.VirtualVolumeAABBMax.Z);
        }
        const FVector ExactInvScale(
            double(OldRes.X) / double(FinalUnionMax.X),
            double(OldRes.Y) / double(FinalUnionMax.Y),
            double(OldRes.Z) / double(FinalUnionMax.Z));
        const FTransform ExactScalePrefix(FQuat::Identity, FVector::ZeroVector, ExactInvScale);

        // Step 3: Re-create SVT asset in the exact same UPackage & Name (clean Uninitialized state)
        // preserving all streaming/addressing/import metadata and every UObject package reference!
        UPackage* Pkg = Svt->GetPackage();
        const FName AssetName = Svt->GetFName();
        const bool SavedLocalDDC = Svt->bLocalDDCOnly;
        const float SavedPoolFactor = Svt->StreamingPoolSizeFactor;
        const int32 SavedPrefetchFrames = Svt->NumberOfPrefetchFrames;
        const float SavedPrefetchStep = Svt->PrefetchPercentageStepSize;
        const float SavedPrefetchBias = Svt->PrefetchPercentageBias;

        Svt->ClearFlags(RF_Public | RF_Standalone);
        Svt->Rename(nullptr, GetTransientPackage(), REN_DontCreateRedirectors | REN_NonTransactional | REN_DoNotDirty);

        UAnimatedSparseVolumeTexture* NewSvt = NewObject<UAnimatedSparseVolumeTexture>(
            Pkg, AssetName, RF_Public | RF_Standalone);
        if (!NewSvt || !NewSvt->BeginInitialize(NumFrames))
        {
            UE_LOG(LogTemp, Error, TEXT("[B216-VDB] BeginInitialize failed for %s"), *AssetPath);
            return 4;
        }
        NewSvt->AddressX = SavedAddressX;
        NewSvt->AddressY = SavedAddressY;
        NewSvt->AddressZ = SavedAddressZ;
        NewSvt->bLocalDDCOnly = SavedLocalDDC;
        NewSvt->StreamingPoolSizeFactor = SavedPoolFactor;
        NewSvt->NumberOfPrefetchFrames = SavedPrefetchFrames;
        NewSvt->PrefetchPercentageStepSize = SavedPrefetchStep;
        NewSvt->PrefetchPercentageBias = SavedPrefetchBias;

        for (int32 F = 0; F < NumFrames; ++F)
        {
            const FTransform NewTransform = ExactScalePrefix * OldTransforms[F];
            if (!NewSvt->AppendFrame(NewFrames[F], NewTransform))
            {
                UE_LOG(LogTemp, Error, TEXT("[B216-VDB] AppendFrame %d failed for %s"), F, *AssetPath);
                return 5;
            }
            NewFrames[F].MipMaps.Empty();
        }
        if (!NewSvt->EndInitialize())
        {
            UE_LOG(LogTemp, Error, TEXT("[B216-VDB] EndInitialize failed for %s"), *AssetPath);
            return 6;
        }
        NewSvt->MarkPackageDirty();

        FSavePackageArgs SaveArgs;
        SaveArgs.TopLevelFlags = RF_Public | RF_Standalone;
        SaveArgs.SaveFlags = SAVE_NoError;
        const bool bSaved = UPackage::SavePackage(Pkg, NewSvt, *PkgFile, SaveArgs);
        if (!bSaved)
        {
            UE_LOG(LogTemp, Error, TEXT("[B216-VDB] SavePackage failed for %s -> %s"), *AssetPath, *PkgFile);
            return 7;
        }

        const int64 NewFileBytes = IFileManager::Get().FileSize(*PkgFile);
        const double Elapsed = FPlatformTime::Seconds() - TStart;
        const FIntVector FinalRes = NewSvt->GetVolumeResolution();
        UE_LOG(LogTemp, Display, TEXT("[B216-VDB] DONE %s in %.1fs: res %dx%dx%d -> %dx%dx%d | tiles %lld -> %lld (%.1f%%) | uasset %.1f -> %.1f MiB (%.1f%%)"),
            *AssetPath, Elapsed,
            OldRes.X, OldRes.Y, OldRes.Z, FinalRes.X, FinalRes.Y, FinalRes.Z,
            OldTotalTiles, NewTotalTiles.Load(),
            OldTotalTiles > 0 ? (100.0 * double(NewTotalTiles.Load()) / double(OldTotalTiles)) : 0.0,
            OldFileBytes / 1048576.0, NewFileBytes / 1048576.0,
            OldFileBytes > 0 ? (100.0 * double(NewFileBytes) / double(OldFileBytes)) : 0.0);

        auto Row = MakeShared<FJsonObject>();
        Row->SetStringField(TEXT("asset"), AssetPath);
        Row->SetNumberField(TEXT("num_frames"), NumFrames);
        Row->SetStringField(TEXT("old_res"), FString::Printf(TEXT("%dx%dx%d"), OldRes.X, OldRes.Y, OldRes.Z));
        Row->SetStringField(TEXT("new_res"), FString::Printf(TEXT("%dx%dx%d"), FinalRes.X, FinalRes.Y, FinalRes.Z));
        Row->SetNumberField(TEXT("old_tiles"), double(OldTotalTiles));
        Row->SetNumberField(TEXT("new_tiles"), double(NewTotalTiles.Load()));
        Row->SetNumberField(TEXT("old_uasset_bytes"), double(OldFileBytes));
        Row->SetNumberField(TEXT("new_uasset_bytes"), double(NewFileBytes));
        Row->SetNumberField(TEXT("elapsed_sec"), Elapsed);
        ReportEntries.Add(MakeShared<FJsonValueObject>(Row));

        CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS);
    }

    auto Root = MakeShared<FJsonObject>();
    Root->SetNumberField(TEXT("scale_factor"), ScaleFactor);
    Root->SetArrayField(TEXT("vdbs"), ReportEntries);
    FString OutJson;
    FJsonSerializer::Serialize(Root, TJsonWriterFactory<>::Create(&OutJson));
    FFileHelper::SaveStringToFile(OutJson, *ReportPath);
    UE_LOG(LogTemp, Display, TEXT("[B216-VDB] ALL 6 GIANT VDBS RESAMPLED -> %s"), *ReportPath);
    return 0;
}

// ============================================================================
// PART B: .cmip v2 (4px-aligned Oodle RDO BC7) Offline Transcoder + QA Dumper
// ============================================================================
void AppendLE16(TArray<uint8>& Buf, uint16 V) { Buf.Add(uint8(V & 0xFF)); Buf.Add(uint8((V >> 8) & 0xFF)); }
void AppendLE32(TArray<uint8>& Buf, uint32 V) { AppendLE16(Buf, uint16(V & 0xFFFF)); AppendLE16(Buf, uint16((V >> 16) & 0xFFFF)); }

void BuildCrispMipsBGRA8(const TArray64<uint8>& Mip0BGRA, int32 W0, int32 H0, TArray<FDragonCrispUiMipData>& OutMips)
{
    OutMips.Reset();
    OutMips.Add({ W0, H0, W0, H0, PF_B8G8R8A8, Mip0BGRA });
    TArray64<uint8> CurMip = Mip0BGRA;
    int32 CurW = W0, CurH = H0;
    while (CurW > 1 || CurH > 1)
    {
        const int32 NextW = FMath::Max(1, CurW >> 1);
        const int32 NextH = FMath::Max(1, CurH >> 1);
        TArray64<uint8> NextMip;
        NextMip.SetNumUninitialized(int64(NextW) * int64(NextH) * 4);
        const uint8* Src = CurMip.GetData();
        uint8* Dst = NextMip.GetData();
        for (int32 NY = 0; NY < NextH; ++NY)
        {
            const int32 Y0 = (CurH > 1) ? (NY * 2) : 0;
            const int32 Y1 = (CurH > 1) ? ((NY == NextH - 1) ? CurH : (NY * 2 + 2)) : 1;
            for (int32 NX = 0; NX < NextW; ++NX)
            {
                const int32 X0 = (CurW > 1) ? (NX * 2) : 0;
                const int32 X1 = (CurW > 1) ? ((NX == NextW - 1) ? CurW : (NX * 2 + 2)) : 1;
                uint32 SumA = 0, SumBA = 0, SumGA = 0, SumRA = 0, SumB = 0, SumG = 0, SumR = 0, Count = 0;
                for (int32 SY = Y0; SY < Y1; ++SY)
                {
                    for (int32 SX = X0; SX < X1; ++SX)
                    {
                        const int64 SIdx = (int64(SY) * CurW + SX) * 4;
                        const uint32 B = Src[SIdx + 0], G = Src[SIdx + 1], R = Src[SIdx + 2], A = Src[SIdx + 3];
                        SumA += A; SumBA += B * A; SumGA += G * A; SumRA += R * A;
                        SumB += B; SumG += G; SumR += R; ++Count;
                    }
                }
                const int64 DIdx = (int64(NY) * NextW + NX) * 4;
                Dst[DIdx + 3] = uint8((SumA + Count / 2) / Count);
                if (SumA > 0)
                {
                    Dst[DIdx + 0] = uint8((SumBA + SumA / 2) / SumA);
                    Dst[DIdx + 1] = uint8((SumGA + SumA / 2) / SumA);
                    Dst[DIdx + 2] = uint8((SumRA + SumA / 2) / SumA);
                }
                else
                {
                    Dst[DIdx + 0] = uint8((SumB + Count / 2) / Count);
                    Dst[DIdx + 1] = uint8((SumG + Count / 2) / Count);
                    Dst[DIdx + 2] = uint8((SumR + Count / 2) / Count);
                }
            }
        }
        if (NextW >= 64 && NextH >= 64)
        {
            TArray64<uint8> SharpMip = NextMip;
            const uint8* MSrc = NextMip.GetData();
            uint8* MDst = SharpMip.GetData();
            for (int32 Y = 0; Y < NextH; ++Y)
            {
                const int32 YM = FMath::Max(0, Y - 1), YP = FMath::Min(NextH - 1, Y + 1);
                for (int32 X = 0; X < NextW; ++X)
                {
                    const int64 CIdx = (int64(Y) * NextW + X) * 4;
                    if (MSrc[CIdx + 3] == 0) continue;
                    const int32 XM = FMath::Max(0, X - 1), XP = FMath::Min(NextW - 1, X + 1);
                    for (int32 Ch = 0; Ch < 3; ++Ch)
                    {
                        int32 Sum = 0, WSum = 0, Lo = 255, Hi = 0;
                        for (int32 NY = YM; NY <= YP; ++NY)
                        {
                            for (int32 NX = XM; NX <= XP; ++NX)
                            {
                                const int64 NIdx = (int64(NY) * NextW + NX) * 4;
                                const int32 NA = MSrc[NIdx + 3];
                                if (NA == 0) continue;
                                const int32 V = MSrc[NIdx + Ch];
                                Sum += V * NA; WSum += NA; Lo = FMath::Min(Lo, V); Hi = FMath::Max(Hi, V);
                            }
                        }
                        if (WSum > 0)
                        {
                            const float Avg = float(Sum) / float(WSum);
                            const float C = float(MSrc[CIdx + Ch]);
                            MDst[CIdx + Ch] = uint8(FMath::Clamp(FMath::RoundToInt(C + 0.50f * (C - Avg)), Lo, Hi));
                        }
                    }
                }
            }
            NextMip = MoveTemp(SharpMip);
        }
        OutMips.Add({ NextW, NextH, NextW, NextH, PF_B8G8R8A8, NextMip });
        CurMip = MoveTemp(NextMip);
        CurW = NextW; CurH = NextH;
    }
}

int32 RunCmipToBc7(const FString& ReportPath, const FString& QaOutDir)
{
    ITextureFormatManagerModule& TFM = FModuleManager::LoadModuleChecked<ITextureFormatManagerModule>(TEXT("TextureFormat"));
    const ITextureFormat* Bc7Format = TFM.FindTextureFormat(TEXT("BC7"));
    if (!Bc7Format)
    {
        UE_LOG(LogTemp, Error, TEXT("[B216-CMIP] BC7 ITextureFormat unavailable!"));
        return 1;
    }

    const FString UiRoot = FPaths::ProjectContentDir() / TEXT("Remake/UI");
    const TArray<FString> SubDirs = { TEXT("DialoguePortraits"), TEXT("InfoPortraits"), TEXT("Town") };

    TArray<FString> AllFiles;
    for (const FString& Sub : SubDirs)
    {
        TArray<FString> Found;
        IFileManager::Get().FindFiles(Found, *(UiRoot / Sub / TEXT("*.cmip")), true, false);
        Found.Sort();
        for (const FString& Name : Found)
        {
            AllFiles.Add(UiRoot / Sub / Name);
        }
    }

    UE_LOG(LogTemp, Display, TEXT("[B216-CMIP] Transcoding %d .cmip files to 4px-aligned Oodle RDO BC7 v2..."), AllFiles.Num());
    const double TStart = FPlatformTime::Seconds();

    IFileManager::Get().MakeDirectory(*QaOutDir, true);

    FTextureBuildSettings Settings;
    Settings.TextureFormatName = TEXT("BC7");
    Settings.bSRGB = true;
    Settings.bOodlePreserveExtremes = true;
    Settings.bOodleUsesRDO = true;
    Settings.OodleRDO = 20;        // High visual fidelity + crisp RDO compressibility
    Settings.OodleEncodeEffort = 20; // Normal effort

    TAtomic<int64> TotalOldBytes{ 0 };
    TAtomic<int64> TotalNewBytes{ 0 };
    TAtomic<int32> ConvertedCount{ 0 };
    TAtomic<int32> SkippedAlreadyV2{ 0 };
    TAtomic<int32> PaddedCount{ 0 };
    TAtomic<int32> ErrorCount{ 0 };

    // Pick 6 representative files for lossless vs BC7 round-trip PSNR + visual QA dump
    TSet<int32> SampleIndices;
    if (AllFiles.Num() > 0)
    {
        SampleIndices.Add(0);
        SampleIndices.Add(FMath::Min(10, AllFiles.Num() - 1));
        SampleIndices.Add(FMath::Min(878, AllFiles.Num() - 1));   // First InfoPortrait (560x1000)
        SampleIndices.Add(FMath::Min(888, AllFiles.Num() - 1));
        SampleIndices.Add(FMath::Min(1120, AllFiles.Num() - 1));  // First Town
        SampleIndices.Add(FMath::Min(1130, AllFiles.Num() - 1));
    }

    FCriticalSection QaMutex;
    TArray<TSharedPtr<FJsonValue>> QaSamples;

    ParallelFor(AllFiles.Num(), [&](int32 Idx)
    {
        const FString& Path = AllFiles[Idx];
        TArray<uint8> OldBytes;
        if (!FFileHelper::LoadFileToArray(OldBytes, *Path))
        {
            UE_LOG(LogTemp, Error, TEXT("[B216-CMIP] Read failed: %s"), *Path);
            ++ErrorCount;
            return;
        }
        TotalOldBytes.AddExchange(OldBytes.Num());

        TArray<FDragonCrispUiMipData> Decoded;
        FString Err;
        if (!DragonDecodeCrispUiContainerBytes(OldBytes, Decoded, Err) || Decoded.IsEmpty())
        {
            UE_LOG(LogTemp, Error, TEXT("[B216-CMIP] Decode failed %s: %s"), *Path, *Err);
            ++ErrorCount;
            return;
        }

        if (Decoded[0].PixelFormat == PF_BC7)
        {
            TotalNewBytes.AddExchange(OldBytes.Num());
            ++SkippedAlreadyV2;
            return;
        }

        const int32 OrigW = Decoded[0].Width;
        const int32 OrigH = Decoded[0].Height;
        const int32 W0 = (OrigW + 3) & ~3;
        const int32 H0 = (OrigH + 3) & ~3;
        const bool bNeedsPad = (W0 != OrigW || H0 != OrigH);

        TArray<FDragonCrispUiMipData> SourceMips;
        if (!bNeedsPad)
        {
            SourceMips = MoveTemp(Decoded);
        }
        else
        {
            ++PaddedCount;
            TArray64<uint8> PaddedMip0;
            PaddedMip0.SetNumUninitialized(int64(W0) * int64(H0) * 4);
            const uint8* Src = Decoded[0].BGRA.GetData();
            uint8* Dst = PaddedMip0.GetData();
            for (int32 Y = 0; Y < H0; ++Y)
            {
                const int32 SY = FMath::Min(Y, OrigH - 1);
                for (int32 X = 0; X < W0; ++X)
                {
                    const int32 SX = FMath::Min(X, OrigW - 1);
                    const int64 SOff = (int64(SY) * OrigW + SX) * 4;
                    const int64 DOff = (int64(Y) * W0 + X) * 4;
                    Dst[DOff + 0] = Src[SOff + 0];
                    Dst[DOff + 1] = Src[SOff + 1];
                    Dst[DOff + 2] = Src[SOff + 2];
                    Dst[DOff + 3] = Src[SOff + 3];
                }
            }
            BuildCrispMipsBGRA8(PaddedMip0, W0, H0, SourceMips);
        }

        const int32 MipCount = SourceMips.Num();
        bool bHasAlpha = false;
        {
            const uint8* P0 = SourceMips[0].BGRA.GetData();
            const int64 PixCount = int64(W0) * int64(H0);
            for (int64 P = 0; P < PixCount; ++P)
            {
                if (P0[P * 4 + 3] != 255) { bHasAlpha = true; break; }
            }
        }

        TArray<TArray<uint8>> CompressedMipsZlib;
        TArray<int32> RawBc7Sizes;
        CompressedMipsZlib.SetNum(MipCount);
        RawBc7Sizes.SetNum(MipCount);

        TArray64<uint8> Mip0Bc7RawForQa;
        for (int32 M = 0; M < MipCount; ++M)
        {
            const int32 MW = SourceMips[M].Width;
            const int32 MH = SourceMips[M].Height;
            FImage Img(MW, MH, ERawImageFormat::BGRA8, EGammaSpace::sRGB);
            FMemory::Memcpy(Img.RawData.GetData(), SourceMips[M].BGRA.GetData(), int64(MW) * int64(MH) * 4);

            FCompressedImage2D Comp;
            const bool bCompOk = Bc7Format->CompressImage(
                Img, Settings, FIntVector3(W0, H0, 1), 1, M, MipCount, Path, bHasAlpha, Comp);
            const int64 ExpectedBc7Bytes = int64(FMath::Max(1, (MW + 3) / 4)) * int64(FMath::Max(1, (MH + 3) / 4)) * 16;
            if (!bCompOk || Comp.RawData.Num() != ExpectedBc7Bytes)
            {
                UE_LOG(LogTemp, Error, TEXT("[B216-CMIP] BC7 compress failed %s mip %d (%dx%d): ok=%d got=%lld exp=%lld"),
                    *Path, M, MW, MH, bCompOk ? 1 : 0, Comp.RawData.Num(), ExpectedBc7Bytes);
                ++ErrorCount;
                return;
            }
            RawBc7Sizes[M] = int32(Comp.RawData.Num());
            if (M == 0 && SampleIndices.Contains(Idx))
            {
                Mip0Bc7RawForQa = Comp.RawData;
            }

            int32 Bound = FCompression::CompressMemoryBound(NAME_Zlib, int32(Comp.RawData.Num()));
            TArray<uint8> ZBuf;
            ZBuf.SetNumUninitialized(Bound);
            int32 CompLen = Bound;
            if (!FCompression::CompressMemory(NAME_Zlib, ZBuf.GetData(), CompLen, Comp.RawData.GetData(), int32(Comp.RawData.Num())))
            {
                UE_LOG(LogTemp, Error, TEXT("[B216-CMIP] Zlib compress failed %s mip %d"), *Path, M);
                ++ErrorCount;
                return;
            }
            ZBuf.SetNum(CompLen, EAllowShrinking::No);
            CompressedMipsZlib[M] = MoveTemp(ZBuf);
        }

        // Write CMIP v2 container:
        // [0..3]="CMIP", [4..5]=2 (version), [6]=2 (PF_BC7), [7]=0 (flags),
        // [8..9]=W0, [10..11]=H0, [12..13]=MipCount, [14..15]=0,
        // [16..17]=OrigW (LogicalW), [18..19]=OrigH (LogicalH),
        // [20..20+16*MipCount): directory (W, H, RawBc7Bytes, CompOffset, CompBytes)
        TArray<uint8> OutFile;
        const int32 HeaderAndDir = 20 + MipCount * 16;
        int32 TotalPayload = 0;
        for (int32 M = 0; M < MipCount; ++M) TotalPayload += CompressedMipsZlib[M].Num();
        OutFile.Reserve(HeaderAndDir + TotalPayload);

        OutFile.Add('C'); OutFile.Add('M'); OutFile.Add('I'); OutFile.Add('P');
        AppendLE16(OutFile, 2);
        OutFile.Add(2);
        OutFile.Add(0);
        AppendLE16(OutFile, uint16(W0));
        AppendLE16(OutFile, uint16(H0));
        AppendLE16(OutFile, uint16(MipCount));
        AppendLE16(OutFile, 0);
        AppendLE16(OutFile, uint16(OrigW));
        AppendLE16(OutFile, uint16(OrigH));

        int32 Cursor = HeaderAndDir;
        for (int32 M = 0; M < MipCount; ++M)
        {
            AppendLE16(OutFile, uint16(SourceMips[M].Width));
            AppendLE16(OutFile, uint16(SourceMips[M].Height));
            AppendLE32(OutFile, uint32(RawBc7Sizes[M]));
            AppendLE32(OutFile, uint32(Cursor));
            AppendLE32(OutFile, uint32(CompressedMipsZlib[M].Num()));
            Cursor += CompressedMipsZlib[M].Num();
        }
        for (int32 M = 0; M < MipCount; ++M)
        {
            OutFile.Append(CompressedMipsZlib[M]);
        }

        // Self-verify decode parity before writing to disk!
        TArray<FDragonCrispUiMipData> VerifyMips;
        FString VerifyErr;
        if (!DragonDecodeCrispUiContainerBytes(OutFile, VerifyMips, VerifyErr) ||
            VerifyMips.Num() != MipCount || VerifyMips[0].PixelFormat != PF_BC7 ||
            VerifyMips[0].LogicalWidth != OrigW || VerifyMips[0].LogicalHeight != OrigH)
        {
            UE_LOG(LogTemp, Error, TEXT("[B216-CMIP] Roundtrip self-verify failed %s: %s"), *Path, *VerifyErr);
            ++ErrorCount;
            return;
        }

        if (!FFileHelper::SaveArrayToFile(OutFile, *Path))
        {
            UE_LOG(LogTemp, Error, TEXT("[B216-CMIP] Save failed: %s"), *Path);
            ++ErrorCount;
            return;
        }

        TotalNewBytes.AddExchange(OutFile.Num());
        ++ConvertedCount;

        // Round-trip decode QA + PSNR measurement on representative samples
        if (SampleIndices.Contains(Idx) && Bc7Format->CanDecodeFormat(PF_BC7))
        {
            FImage DecImg;
            FSharedBuffer SharedBc7 = FSharedBuffer::Clone(Mip0Bc7RawForQa.GetData(), Mip0Bc7RawForQa.Num());
            if (Bc7Format->DecodeImage(W0, H0, 1, PF_BC7, true, TEXT("BC7"), SharedBc7, DecImg, Path))
            {
                DecImg.ChangeFormat(ERawImageFormat::BGRA8, EGammaSpace::sRGB);
                double SumSq = 0.0;
                const uint8* Ref = SourceMips[0].BGRA.GetData();
                const uint8* Got = DecImg.RawData.GetData();
                const int64 PixN = int64(OrigW) * int64(OrigH);
                int32 AlphaExactMismatch = 0;
                for (int32 Y = 0; Y < OrigH; ++Y)
                {
                    for (int32 X = 0; X < OrigW; ++X)
                    {
                        const int64 Off = (int64(Y) * W0 + X) * 4;
                        for (int32 C = 0; C < 4; ++C)
                        {
                            const double D = double(Ref[Off + C]) - double(Got[Off + C]);
                            SumSq += D * D;
                        }
                        if ((Ref[Off + 3] == 0 && Got[Off + 3] != 0) || (Ref[Off + 3] == 255 && Got[Off + 3] != 255))
                        {
                            ++AlphaExactMismatch;
                        }
                    }
                }
                const double Mse = SumSq / double(PixN * 4);
                const double Psnr = (Mse > 0.0) ? (10.0 * FMath::LogX(10.0, (255.0 * 255.0) / Mse)) : 99.0;

                const FString Tag = FString::Printf(TEXT("sample_%04d_%s"), Idx, *FPaths::GetBaseFilename(Path));
                FImage RefImg(W0, H0, ERawImageFormat::BGRA8, EGammaSpace::sRGB);
                FMemory::Memcpy(RefImg.RawData.GetData(), SourceMips[0].BGRA.GetData(), int64(W0) * int64(H0) * 4);
                FImageUtils::SaveImageByExtension(*(QaOutDir / (Tag + TEXT("_v1.png"))), RefImg);
                FImageUtils::SaveImageByExtension(*(QaOutDir / (Tag + TEXT("_bc7.png"))), DecImg);

                FScopeLock Lock(&QaMutex);
                auto SObj = MakeShared<FJsonObject>();
                SObj->SetStringField(TEXT("file"), Path);
                SObj->SetStringField(TEXT("orig_dim"), FString::Printf(TEXT("%dx%d"), OrigW, OrigH));
                SObj->SetStringField(TEXT("bc7_dim"), FString::Printf(TEXT("%dx%d"), W0, H0));
                SObj->SetNumberField(TEXT("old_bytes"), OldBytes.Num());
                SObj->SetNumberField(TEXT("new_bytes"), OutFile.Num());
                SObj->SetNumberField(TEXT("psnr_db"), Psnr);
                SObj->SetNumberField(TEXT("alpha_extreme_mismatch"), AlphaExactMismatch);
                QaSamples.Add(MakeShared<FJsonValueObject>(SObj));
            }
        }
    });

    const double Elapsed = FPlatformTime::Seconds() - TStart;
    UE_LOG(LogTemp, Display, TEXT("[B216-CMIP] DONE in %.1fs: converted=%d skipped_v2=%d padded=%d errors=%d | %.2f MiB -> %.2f MiB (saved %.2f MiB, %.1f%%)"),
        Elapsed, ConvertedCount.Load(), SkippedAlreadyV2.Load(), PaddedCount.Load(), ErrorCount.Load(),
        TotalOldBytes.Load() / 1048576.0, TotalNewBytes.Load() / 1048576.0,
        (TotalOldBytes.Load() - TotalNewBytes.Load()) / 1048576.0,
        TotalOldBytes.Load() > 0 ? (100.0 * double(TotalNewBytes.Load()) / double(TotalOldBytes.Load())) : 0.0);

    auto Root = MakeShared<FJsonObject>();
    Root->SetNumberField(TEXT("total_files"), AllFiles.Num());
    Root->SetNumberField(TEXT("converted"), ConvertedCount.Load());
    Root->SetNumberField(TEXT("skipped_v2"), SkippedAlreadyV2.Load());
    Root->SetNumberField(TEXT("padded_non4"), PaddedCount.Load());
    Root->SetNumberField(TEXT("errors"), ErrorCount.Load());
    Root->SetNumberField(TEXT("old_bytes"), double(TotalOldBytes.Load()));
    Root->SetNumberField(TEXT("new_bytes"), double(TotalNewBytes.Load()));
    Root->SetNumberField(TEXT("elapsed_sec"), Elapsed);
    Root->SetArrayField(TEXT("qa_samples"), QaSamples);
    FString OutJson;
    FJsonSerializer::Serialize(Root, TJsonWriterFactory<>::Create(&OutJson));
    FFileHelper::SaveStringToFile(OutJson, *ReportPath);

    return ErrorCount.Load() == 0 ? 0 : 10;
}
}
#endif

int32 UDragonBatch216OptimizeCommandlet::Main(const FString& Params)
{
#if WITH_EDITOR
    const bool bDoVdb = FParse::Param(*Params, TEXT("vdb"));
    const bool bDoCmip = FParse::Param(*Params, TEXT("cmip"));
    if (!bDoVdb && !bDoCmip)
    {
        UE_LOG(LogTemp, Error, TEXT("Usage: -run=DragonBatch216Optimize [-vdb] [-cmip] [-scale=0.75] [-report=...]"));
        return 1;
    }

    if (bDoVdb)
    {
        float Scale = 0.75f;
        FParse::Value(*Params, TEXT("scale="), Scale);
        FString ReportPath = FPaths::ProjectDir() / TEXT("work/b216_vdb_report.json");
        FParse::Value(*Params, TEXT("vdbreport="), ReportPath);
        const int32 Rc = RunVdbDownsample(Scale, ReportPath);
        if (Rc != 0) return Rc;
    }
    if (bDoCmip)
    {
        FString ReportPath = FPaths::ProjectDir() / TEXT("work/b216_cmip_report.json");
        FParse::Value(*Params, TEXT("cmipreport="), ReportPath);
        FString QaDir = FPaths::ProjectDir() / TEXT("work/b216_cmip_qa");
        FParse::Value(*Params, TEXT("qadir="), QaDir);
        const int32 Rc = RunCmipToBc7(ReportPath, QaDir);
        if (Rc != 0) return Rc;
    }
    return 0;
#else
    return 0;
#endif
}
