#pragma once
#include "CoreMinimal.h"
#include "Dom/JsonObject.h"

struct FFd2IndexedImage
{
    int32 Width = 0, Height = 0;
    FString Palette;
    TArray<uint8> Indices, Coverage, BlitOps;
};

// The original compressed stream distinguishes skip runs from dither gaps.
// Some consumers transform the destination for a skip, despite zero coverage.
enum class EFd2SourceBlit : uint8 { Ordinary, FieldBase, FieldForeground, Town };

class FFd2DosAssets
{
public:
    bool Load(const FString& RootPath, FString& Error);
    const FFd2IndexedImage* Image(const FString& Key);
    const TArray<FColor>* Palette(const FString& Key) const;
    FString FirstImage(const FString& Prefix) const;
    const TSharedPtr<FJsonObject>& Data() const { return Database; }
    const TSharedPtr<FJsonObject>& Manifest() const { return Catalog; }
    const FString& Root() const { return RootDirectory; }
    int32 ImageCount() const { return ImageEntries.Num(); }
    int32 LoadedImageCount() const { return Images.Num(); }
private:
    FString RootDirectory;
    TSharedPtr<FJsonObject> Catalog, Database;
    TMap<FString,TSharedPtr<FJsonObject>> ImageEntries;
    TMap<FString,TUniquePtr<FFd2IndexedImage>> Images;
    TMap<FString,TArray<FColor>> Palettes;
};

class FFd2IndexedCanvas
{
public:
    static constexpr int32 Width=320, Height=200;
    FFd2IndexedCanvas();
    void Clear(uint8 Index=0);
    void SetPalette(const TArray<FColor>& Values);
    void Blit(const FFd2IndexedImage& Image, int32 X, int32 Y, bool bActed=false, bool bMirror=false, int32 OverrideIndex=-1);
    void BlitLinear(const FFd2IndexedImage& Image,int32 DestinationOffset,int32 BufferStride,int32 PackedColor=-1);
    void BlitSource(const FFd2IndexedImage& Image,int32 X,int32 Y,EFd2SourceBlit Mode,const TArray<uint8>* Lookup=nullptr);
    void Rect(int32 X,int32 Y,int32 W,int32 H,uint8 Color,bool bFilled=false);
    void Line(int32 X0,int32 Y0,int32 X1,int32 Y1,uint8 Color);
    void Pixel(int32 X,int32 Y,uint8 Index);
    void SourcePixel(int32 X,int32 Y,uint8 Index,bool Known);
    bool ReadPixel(int32 X,int32 Y,uint8& Index,bool& Known) const;
    void ToColors(TArray<FColor>& Out) const;
    void FlashPaletteEntry(uint8 Index, FColor Color);
    // Optional provenance for source-backed drawing. Starting a fresh scope
    // makes every pixel unknown; only actual independent writes make it known.
    void BeginSourceTracking();
    bool BeginSourceSurface(const TArray<uint8>& Bytes,const TArray<uint8>& Known,int32 Stride,int32 Rows,int64 LogicalOrigin);
    bool SourceSurfaceActive() const { return SourceStride>0; }
    void EndSourceSurface();
    const TArray<uint8>& SourceKnownMask() const { return SourceKnown; }
    const TArray<uint8>& Pixels() const { return Indices; }
    const TArray<FColor>& PaletteColors() const { return Colors; }
private:
    int32 DrawingAddress(int64 X,int64 Y) const;
    TArray<uint8> Indices, SourceKnown, DisplayIndices, DisplayKnown;
    int32 SourceStride=0;
    int64 SourceOrigin=0;
    TArray<FColor> Colors;
};
