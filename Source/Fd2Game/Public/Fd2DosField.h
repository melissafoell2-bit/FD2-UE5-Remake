#pragma once
#include "CoreMinimal.h"
#include "Dom/JsonObject.h"

class FFd2DosAssets;
class FFd2IndexedCanvas;
namespace fd2 { struct SourceRuntimeState; struct Unit; class SourceRuntimeContext; class Game; }

// The Story VM owns both the physical bytes and their initialization mask.
// CopyWords is the original forward REP MOVSD, including overlapping aliases.
// Rotate runs2246A(0), including its actual temporary allocation and free.
struct FFd2SourceBackgroundHost
{
    TFunction<bool(uint32,int64,int32,TArray<uint8>&,TArray<uint8>&,FString&)> ReadMasked;
    TFunction<bool(uint32,int64,uint32,int64,int32,FString&)> CopyWords;
    TFunction<bool(FString&)> Rotate;
};

// Values belong to one original F636 call. BackgroundStep is DS3B07/3B0B,
// never CameraPixelOffset. TileCount includes the original extra row/column.
struct FFd2SourceFieldCoordinates
{
    FIntPoint TileCamera=FIntPoint::ZeroValue;
    FIntPoint BackgroundStep=FIntPoint::ZeroValue;
    FIntPoint TileCount=FIntPoint(13,8);
};

// Source F3F4 viewport and F636/10134 layer composition. Indexed coverage is
// kept independently of palette color, including original black index 254.
class FFd2DosField
{
public:
    void Initialize(const TSharedPtr<FJsonObject>& Data);
    void SetSourceState(const fd2::SourceRuntimeState* State) { SourceState=State; }
    void SetSourceContext(fd2::SourceRuntimeContext* Context) { SourceContext=Context; }
    void SetSourceMemoryReader(TFunction<bool(uint32,unsigned,uint32&,FString&)> Reader) { SourceMemoryReader=MoveTemp(Reader); }
    void SetSourceBackgroundHost(FFd2SourceBackgroundHost Host) { BackgroundHost=MoveTemp(Host); }
    void SetBackgroundScrollSpeed(int32 Speed) { BackgroundScrollSpeed=Speed; }
    void SetBackgroundResource(int32 MapId,uint64 Revision) { BackgroundResourceMap=MapId;BackgroundRevision=Revision; }
    void SetBackgroundAlgorithmMap(int32 MapId) { BackgroundAlgorithmMap=MapId; }
    void SetHighlightCells(TSet<FIntPoint> Cells,bool OverrideSource) { HighlightCells=MoveTemp(Cells);bOverrideSourceSelection=OverrideSource; }
    void SetHighlightPhaseOverride(int32 Phase) { HighlightOverride=Phase; }
    void ApplyPaletteCycle(double Seconds,FFd2IndexedCanvas& Canvas,bool AdvanceClock) const;
    void ApplyPaletteCycleCalls(double LastCallSeconds,uint64 Count,double Interval,FFd2IndexedCanvas& Canvas) const;
    void ClearAppliedPaletteCycle() const { PaletteCycleStarted=false; }
    int32 HighlightLookupId() const { return HighlightPhases.IsValidIndex(HighlightPhase) ? HighlightPhases[HighlightPhase] : -1; }
    int32 PaletteCyclePhase() const { return PalettePhase; }
    TSharedPtr<FJsonObject> PresentationState(int32 MapId,FIntPoint Cursor) const;
    bool DrawBase(int32 MapId,FIntPoint Camera,double Seconds,FFd2DosAssets& Assets,FFd2IndexedCanvas& Canvas,FIntPoint ScrollOffset=FIntPoint::ZeroValue,int32 ViewHeight=192,FString* Error=nullptr,const FFd2SourceFieldCoordinates* SourceCoordinates=nullptr) const;
    bool DrawForeground(int32 MapId,FIntPoint Camera,double Seconds,FFd2DosAssets& Assets,FFd2IndexedCanvas& Canvas,int32 ViewHeight=192,FString* Error=nullptr) const;
    // Original FA24/FE3F, after terrain and before units. Coordinates are cells.
    // Modes1..5 draw FDOTHER1 composites; mode6 writes the source selection
    // byte for the next F636 pass. This call advances no animation clock.
    bool DrawCursor(FIntPoint CameraCell,FIntPoint CursorCell,int32 Mode,FFd2DosAssets& Assets,FFd2IndexedCanvas& Canvas,FString& Error) const;
    void DrawHud(int32 MapId,FIntPoint Camera,FIntPoint Cursor,const fd2::Game& Game,FFd2DosAssets& Assets,FFd2IndexedCanvas& Canvas,bool Enabled) const;
    static void ClipViewport(FFd2IndexedCanvas& Canvas);
    int32 IdleIconFrame() const { return SlowPhase==3 ? 1 : SlowPhase; }
    int32 RawIdlePhase() const { return SlowPhase; }
    int32 IconForm(const fd2::Unit& Unit) const;
    int32 IconFrame(const fd2::Unit& Unit,int32 Facing,int32 Frame) const;
    void SetIconFrameResolver(TFunction<int32(int32,int32,int32)> Resolver) { IconFrameResolver=MoveTemp(Resolver); }
    void SetIconResourceResolver(TFunction<int32(int32)> Resolver) { IconResourceResolver=MoveTemp(Resolver); }
    void AdvanceFieldAnimationClock(double Seconds) const;
    void AdvanceSpriteClock(double Seconds) const;
    int32 ParalyzeOffset() const { return ParalyzeJitter; }
private:
    struct FMap
    {
        int32 Width=0,Height=0;
        TArray<int32> Tiles,Flags,MovementTypes;
        FString Background,BackgroundKind,SecondBackground,BackgroundRaster;
        int32 BackgroundStride=0;
        TArray<int32> WaveOffsets;
    };
    TMap<int32,FMap> Maps;
    TArray<TArray<uint8>> LookupTables;
    TArray<int32> HighlightPhases;
    TArray<FColor> CycleColors;
    TArray<int32> TerrainAttackPercent,TerrainDefensePercent;
    TSet<FIntPoint> HighlightCells;
    bool bOverrideSourceSelection=false;
    int32 HighlightOverride=-1;
    const fd2::SourceRuntimeState* SourceState=nullptr;
    fd2::SourceRuntimeContext* SourceContext=nullptr;
    TFunction<int32(int32)> IconResourceResolver;
    TFunction<int32(int32,int32,int32)> IconFrameResolver;
    FFd2SourceBackgroundHost BackgroundHost;
    TFunction<bool(uint32,unsigned,uint32&,FString&)> SourceMemoryReader;
    int32 BackgroundScrollSpeed=1; // original startup DS1A10 byte
    int32 BackgroundResourceMap=-1;
    int32 BackgroundAlgorithmMap=-1;
    uint64 BackgroundRevision=0;
    mutable uint64 AppliedBackgroundRevision=0;
    mutable int32 LastFieldTick=0,LastIdleTick=0,LastSpriteTick=0;
    mutable int32 LastBackgroundTick=0,LastHighlightTick=0;
    mutable int64 LastPaletteTick=-1;
    mutable int32 HighlightPhase=0,PalettePhase=0;
    mutable bool PaletteCycleStarted=false;
    mutable int32 TileToggle=0,WavePhase=0,NextWavePhase=0,SlowPhase=0,FastPhase=0;
    mutable int32 ParalyzeJitter=0;
    mutable int32 LoadedBackgroundResource=-2;
    mutable int32 HudLeft=1;
    mutable TArray<uint8> BackgroundPixels,WavePixels;
    int32 ReadClock(uint32 Address,int32 Fallback,int32 Width=4) const;
    void WriteClock(uint32 Address,int32 Value,int32 Width=4) const;
    void RotateBackground(int32 Rows) const;
    bool ReadSourceScalar(uint32 Address,unsigned Width,uint32& Value,FString& Error) const;
    bool DrawSourceTile(int32 MapId,FIntPoint Cell,FIntPoint Camera,bool Foreground,FFd2DosAssets& Assets,FFd2IndexedCanvas& Canvas,FString& Error) const;
    bool DrawSourceBackground(const FMap& Algorithm,const FFd2SourceFieldCoordinates& Coordinates,int32 Tick,FFd2IndexedCanvas& Canvas,FString& Error) const;
    void DrawTiles(const FMap& Map,int32 MapId,FIntPoint Camera,double Seconds,bool Foreground,FFd2DosAssets& Assets,FFd2IndexedCanvas& Canvas,int32 ViewHeight) const;
};
