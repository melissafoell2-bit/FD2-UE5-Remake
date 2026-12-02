#include "Fd2DosField.h"
#include "Fd2DosNumbers.h"
#include "Fd2DosAssets.h"
#include "Fd2SourceRuntime.h"

void FFd2DosField::Initialize(const TSharedPtr<FJsonObject>& Data)
{
    Maps.Empty(); if(!Data) return;
    LookupTables.Empty(); HighlightPhases.Empty(); CycleColors.Empty();
    TerrainAttackPercent.Reset();TerrainDefensePercent.Reset();
    for(const auto& V:Data->GetArrayField(TEXT("terrain_ap_pct")))TerrainAttackPercent.Add(V->AsNumber());
    for(const auto& V:Data->GetArrayField(TEXT("terrain_dp_pct")))TerrainDefensePercent.Add(V->AsNumber());
    const TSharedPtr<FJsonObject>* Compositor=nullptr;
    if(Data->TryGetObjectField(TEXT("field_compositor"),Compositor))
    {
        for(const auto& Value:(*Compositor)->GetArrayField(TEXT("lookup_tables")))
        {
            const auto O=Value->AsObject(); const int32 Id=O->GetIntegerField(TEXT("id"));
            if(Id<0 || Id>=23) continue;
            if(LookupTables.Num()<=Id) LookupTables.SetNum(Id+1);
            for(const auto& V:O->GetArrayField(TEXT("indices"))) LookupTables[Id].Add(static_cast<uint8>(V->AsNumber()));
        }
        for(const auto& V:(*Compositor)->GetObjectField(TEXT("highlight"))->GetArrayField(TEXT("phase_lookup_ids"))) HighlightPhases.Add(V->AsNumber());
        for(const auto& V:(*Compositor)->GetObjectField(TEXT("palette_cycle"))->GetArrayField(TEXT("colors_rgb6")))
        {
            const auto& RGB=V->AsArray();
            if(RGB.Num()==3) CycleColors.Emplace(static_cast<uint8>(RGB[0]->AsNumber())<<2,static_cast<uint8>(RGB[1]->AsNumber())<<2,static_cast<uint8>(RGB[2]->AsNumber())<<2,255);
        }
    }
    const TArray<TSharedPtr<FJsonValue>>* Rows=nullptr;
    if(!Data->TryGetArrayField(TEXT("maps"),Rows)) return;
    for(const auto& Value:*Rows)
    {
        const auto O=Value->AsObject(); if(!O) continue;
        FMap M; M.Width=O->GetIntegerField(TEXT("width")); M.Height=O->GetIntegerField(TEXT("height"));
        for(const auto& Row:O->GetArrayField(TEXT("tiles"))) for(const auto& Tile:Row->AsArray()) M.Tiles.Add(static_cast<int32>(Tile->AsNumber()));
        for(const auto& Shape:O->GetArrayField(TEXT("shape_controls")))
        {M.Flags.Add(Shape->AsObject()->GetIntegerField(TEXT("flags")));M.MovementTypes.Add(Shape->AsObject()->GetIntegerField(TEXT("movement_type")));}
        const TSharedPtr<FJsonObject>* Background=nullptr;
        if(O->TryGetObjectField(TEXT("background"),Background))
        {
            (*Background)->TryGetStringField(TEXT("image_key"),M.Background);
            M.BackgroundRaster=M.Background;
            (*Background)->TryGetStringField(TEXT("kind"),M.BackgroundKind);
            const TArray<TSharedPtr<FJsonValue>>* Images=nullptr;
            if((*Background)->TryGetArrayField(TEXT("image_keys"),Images) && Images->Num()==2)
            { M.Background=(*Images)[0]->AsString(); M.SecondBackground=(*Images)[1]->AsString(); }
            const TArray<TSharedPtr<FJsonValue>>* Size=nullptr;
            if((*Background)->TryGetArrayField(TEXT("canvas_size"),Size) && Size->Num()==2)M.BackgroundStride=(*Size)[0]->AsNumber();
            const TArray<TSharedPtr<FJsonValue>>* Offsets=nullptr;
            if((*Background)->TryGetArrayField(TEXT("row_offsets"),Offsets))
                for(const auto& Offset:*Offsets) M.WaveOffsets.Add(static_cast<int32>(Offset->AsNumber()));
        }
        Maps.Add(O->GetIntegerField(TEXT("id")),MoveTemp(M));
    }
}

int32 FFd2DosField::ReadClock(uint32 Address,int32 Fallback,int32 Width) const
{
    uint32 Value=0;
    if(SourceContext && SourceContext->ReadGlobal(Address,Width,Value).ok)return static_cast<int32>(Value);
    return Fallback;
}
void FFd2DosField::WriteClock(uint32 Address,int32 Value,int32 Width) const
{
    if(SourceContext)SourceContext->WriteMemory(Address,Width,static_cast<uint32>(Value));
}
int32 FFd2DosField::IconForm(const fd2::Unit& Unit) const
{
    // E761 returns a map-local cache slot; the host resolves it through3B17.
    // Standalone raster fixtures have no runtime cache and provide a resolver
    // when testing an appearance different from the unit's combat form.
    return IconResourceResolver ? IconResourceResolver(Unit.slot.value) : (SourceContext ? -1 : Unit.form.value);
}
int32 FFd2DosField::IconFrame(const fd2::Unit& Unit,int32 Facing,int32 Frame) const
{
    if(IconFrameResolver)return IconFrameResolver(Unit.slot.value,Facing,Frame);
    const int32 Form=IconForm(Unit);return Form<0||Facing<0||Facing>3||Frame<0||Frame>2?-1:Form*12+Facing*3+Frame;
}
void FFd2DosField::AdvanceFieldAnimationClock(double Seconds) const
{
    // 100C5 is the FIRST call in F3F4. F636 and FEF1 alone do not run it.
    const int32 Tick=static_cast<int16>(static_cast<uint16>(static_cast<int64>(Seconds*(1193182.0/65536.0))));
    LastIdleTick=ReadClock(0x3c0f,LastIdleTick);SlowPhase=ReadClock(0x3c0b,SlowPhase);
    FastPhase=ReadClock(0x3c07,FastPhase);
    if(Tick-LastIdleTick>4 || Tick-LastIdleTick<0)
    {LastIdleTick=Tick;SlowPhase=(SlowPhase+1)%4;}
    FastPhase=(FastPhase+1)%4;
    WriteClock(0x3c0f,LastIdleTick);WriteClock(0x3c0b,SlowPhase);WriteClock(0x3c07,FastPhase);
}
void FFd2DosField::AdvanceSpriteClock(double Seconds) const
{
    // FF28 updates3A04 even if its individual actor is clipped offscreen.
    // Original151F1 resumes exactly on a BIOS boundary. Keep the same
    // float-to-tick conversion as that wait and100C5 before narrowing.
    const int32 Tick=static_cast<int16>(static_cast<uint16>(FMath::FloorToInt64(Seconds/(65536./1193182.)+1.e-9)));
    LastSpriteTick=ReadClock(0x3a08,LastSpriteTick);ParalyzeJitter=ReadClock(0x3a04,ParalyzeJitter,1);
    if(Tick!=LastSpriteTick){LastSpriteTick=Tick;ParalyzeJitter^=1;}
    WriteClock(0x3a08,LastSpriteTick);WriteClock(0x3a04,ParalyzeJitter,1);
}
void FFd2DosField::RotateBackground(int32 Rows) const
{
    // 2246A changes3AFF in place. A later parallax consumer must see those bytes.
    constexpr int32 Size=312*192;
    if(BackgroundPixels.Num()<Size || Rows<=0 || Rows>192)return;
    const int32 Count=Rows*312;TArray<uint8> Tail;Tail.Append(BackgroundPixels.GetData()+Size-Count,Count);
    FMemory::Memmove(BackgroundPixels.GetData()+Count,BackgroundPixels.GetData(),Size-Count);
    FMemory::Memcpy(BackgroundPixels.GetData(),Tail.GetData(),Count);
}

bool FFd2DosField::DrawSourceBackground(const FMap& Algorithm,const FFd2SourceFieldCoordinates& Coordinates,int32 Tick,FFd2IndexedCanvas& Canvas,FString& Error) const
{
    const bool Wave=Algorithm.WaveOffsets.Num()!=0;
    const bool Vertical=Algorithm.BackgroundKind==TEXT("special_2246a");
    const bool Parallax=Algorithm.BackgroundKind==TEXT("parallax_pair");
    if(!Wave && !Vertical && !Parallax)return true;
    if(!SourceContext || !BackgroundHost.ReadMasked || !BackgroundHost.CopyWords || !BackgroundHost.Rotate)
    {Error=TEXT("Original F636 shared background host is incomplete");return false;}
    uint32 Last=0,Phase=0;
    // The parallax branch does not consume these clocks. Vertical rotation
    // reads39F8 alone; only the wave generator consumes39FC.
    if(((Wave || Vertical) && !SourceContext->ReadGlobal(0x39f8,4,Last).ok) ||
       (Wave && !SourceContext->ReadGlobal(0x39fc,4,Phase).ok))
    {Error=TEXT("Original F636 background clocks are unbound");return false;}
    if(Wave || Vertical)LastBackgroundTick=static_cast<int32>(Last);
    if(Wave)NextWavePhase=static_cast<int32>(Phase);
    if(Tick!=LastBackgroundTick && Wave)
    {
        if(Algorithm.WaveOffsets.Num()!=16 || Phase>=16)
        {Error=TEXT("Original 4C628 wave phase/table is outside its source range");return false;}
        //4C651 copies78DWORDs, then advances destination by8. No writes to
        //the right8columns or bottom8rows, and no replacement of malloc bytes.
        for(int32 Y=0;Y<192;++Y)
            if(!BackgroundHost.CopyWords(0x3aff,4+Y*320+Algorithm.WaveOffsets[(Y+Phase)%16],
                                          0x3b03,Y*320,78,Error))return false;
        WavePhase=Phase;NextWavePhase=(Phase+1)%16;LastBackgroundTick=Tick;
        WriteClock(0x39f8,LastBackgroundTick);WriteClock(0x39fc,NextWavePhase);
    }
    else if(Tick!=LastBackgroundTick && Vertical)
    {
        //DD9A already did its initial2246A call. Only this original F7F9
        //new-tick boundary requests another rotation of the live allocation.
        if(!BackgroundHost.Rotate(Error))return false;
        LastBackgroundTick=Tick;WriteClock(0x39f8,LastBackgroundTick);
    }
    const int64 Start=Parallax ? static_cast<int64>(Coordinates.TileCamera.X)*3+Coordinates.BackgroundStep.X/2+
        (static_cast<int64>(Coordinates.TileCamera.Y)*2+Coordinates.BackgroundStep.Y/3)*Algorithm.BackgroundStride : 0;
    const int32 Stride=Wave?320:(Parallax?Algorithm.BackgroundStride:312);
    if(Stride<=0){Error=TEXT("Original F636 background stride is invalid");return false;}
    TArray<uint8> Bytes,Known;
    for(int32 Y=0;Y<192;++Y)
    {
        //Resolve the current pointer for every source row. Map identity and
        //revision cannot stand in for arena contents changed through an alias.
        if(!BackgroundHost.ReadMasked(Wave?0x3b03:0x3aff,Start+static_cast<int64>(Y)*Stride,312,Bytes,Known,Error))return false;
        if(Bytes.Num()!=312 || Known.Num()!=312)
        {Error=TEXT("Original F636 background span/mask has the wrong length");return false;}
        for(int32 X=0;X<312;++X)
        {
            if(Known[X]>1){Error=TEXT("Original F636 background mask is not binary");return false;}
            Canvas.SourcePixel(X+4,Y+4,Bytes[X],Known[X]!=0);
        }
    }
    return true;
}

bool FFd2DosField::DrawBase(int32 MapId,FIntPoint Camera,double Seconds,FFd2DosAssets& Assets,FFd2IndexedCanvas& Canvas,FIntPoint ScrollOffset,int32 ViewHeight,FString* Error,const FFd2SourceFieldCoordinates* SourceCoordinates) const
{
    // Legacy no-source raster fixtures supply their explicit camera/step in
    // the old arguments. Live walking supplies the actual F636 call instead.
    const FFd2SourceFieldCoordinates Coordinates=SourceCoordinates?*SourceCoordinates:
        FFd2SourceFieldCoordinates{(Camera-ScrollOffset)/24,ScrollOffset,FIntPoint(13,8)};
    const auto Terrain=[&](const FMap& Map)
    {
        if(!SourceCoordinates){DrawTiles(Map,MapId,Camera,Seconds,false,Assets,Canvas,ViewHeight);return true;}
        FString Why;
        for(int32 Y=0;Y<Coordinates.TileCount.Y;++Y)for(int32 X=0;X<Coordinates.TileCount.X;++X)
            if(!DrawSourceTile(MapId,Coordinates.TileCamera+FIntPoint(X,Y),Camera,false,Assets,Canvas,Why))
            {if(Error)*Error=Why;return false;}
        return true;
    };
    ViewHeight=FMath::Clamp(ViewHeight,192,193); // 22295 reads one extra row from the original13x9 tile preparation.
    const auto* FieldMap=Maps.Find(MapId);if(!FieldMap){if(Error)*Error=TEXT("Source field map is absent");return false;}
    const auto* Map=Maps.Find(BackgroundResourceMap>=0?BackgroundResourceMap:MapId);if(!Map){if(Error)*Error=TEXT("Source background resource map is absent");return false;}
    const auto* Algorithm=Maps.Find(BackgroundAlgorithmMap>=0?BackgroundAlgorithmMap:MapId);if(!Algorithm){if(Error)*Error=TEXT("Source background algorithm map is absent");return false;}
    // Original10BA8/151F1 resumes at an integral BIOS tick; reciprocal multiplication can fall one ulp below it.
    const int32 Tick=static_cast<int16>(static_cast<uint16>(FMath::FloorToInt64(Seconds/(65536./1193182.)+1.e-9)));
    SlowPhase=ReadClock(0x3c0b,SlowPhase);
    LastHighlightTick=ReadClock(0x39f4,LastHighlightTick);HighlightPhase=ReadClock(0x3c1f,HighlightPhase);
    if(HighlightOverride>=0 && HighlightPhases.IsValidIndex(HighlightOverride)) HighlightPhase=HighlightOverride;
    else if(Tick-LastHighlightTick>2 || Tick<LastHighlightTick)
    {LastHighlightTick=Tick;HighlightPhase=(HighlightPhase+1)%20;}
    WriteClock(0x39f4,LastHighlightTick);WriteClock(0x3c1f,HighlightPhase);
    LastFieldTick=ReadClock(0x3a00,LastFieldTick);TileToggle=ReadClock(0x3a40,TileToggle,1);
    if(Tick!=LastFieldTick){LastFieldTick=Tick;TileToggle^=1;}
    WriteClock(0x3a00,LastFieldTick);WriteClock(0x3a40,TileToggle,1);
    if(BackgroundHost.ReadMasked || BackgroundHost.CopyWords || BackgroundHost.Rotate)
    {
        FString Why;
        if(!DrawSourceBackground(*Algorithm,Coordinates,Tick,Canvas,Why))
        {if(Error)*Error=Why;return false;}
        return Terrain(*FieldMap);
    }
    //No-host fixtures retain their explicitly decoded input planes. A bound
    //source heap never enters this independent asset reconstruction path.
    const int32 ResourceId=BackgroundResourceMap>=0?BackgroundResourceMap:MapId;
    if(ResourceId!=LoadedBackgroundResource || BackgroundRevision!=AppliedBackgroundRevision)
    {
        LoadedBackgroundResource=ResourceId;AppliedBackgroundRevision=BackgroundRevision;
        BackgroundPixels.Reset();WavePixels.Reset();
        if(!Map->BackgroundRaster.IsEmpty())if(const auto* Im=Assets.Image(Map->BackgroundRaster))
        {
            // Wave DD9A retains the E902 image header; paired/vertical DD9A
            // decodes into a raw allocation instead. Keep the actual3AFF layout.
            if(Map->WaveOffsets.Num())BackgroundPixels={static_cast<uint8>(Im->Width),static_cast<uint8>(Im->Width>>8),static_cast<uint8>(Im->Height),static_cast<uint8>(Im->Height>>8)};
            BackgroundPixels.Append(Im->Indices);
        }
        if(Map->BackgroundKind==TEXT("special_2246a"))RotateBackground(BackgroundScrollSpeed); // DD9A itself calls2246A(0).
        if(Map->WaveOffsets.Num())WavePixels.SetNumZeroed(320*200);
    }
    LastBackgroundTick=ReadClock(0x39f8,LastBackgroundTick);NextWavePhase=ReadClock(0x39fc,NextWavePhase);
    if(Tick!=LastBackgroundTick && Algorithm->WaveOffsets.Num())
    {
        LastBackgroundTick=Tick;WavePhase=NextWavePhase;NextWavePhase=(NextWavePhase+1)%16;
        WavePixels.SetNumZeroed(320*200);
        for(int32 Y=0;Y<192;++Y)for(int32 X=0;X<312;++X)
        {
            const int32 Source=4+Y*320+Algorithm->WaveOffsets[(Y+WavePhase)%Algorithm->WaveOffsets.Num()]+X;
            if(BackgroundPixels.IsValidIndex(Source))WavePixels[Y*320+X]=BackgroundPixels[Source];
        }
    }
    else if(Tick!=LastBackgroundTick && Algorithm->BackgroundKind==TEXT("special_2246a"))
    {LastBackgroundTick=Tick;RotateBackground(BackgroundScrollSpeed);}
    WriteClock(0x39f8,LastBackgroundTick);WriteClock(0x39fc,NextWavePhase);
    if(Algorithm->WaveOffsets.Num())
    {
        for(int32 Y=0;Y<192;++Y)for(int32 X=0;X<312;++X)
            if(WavePixels.IsValidIndex(Y*320+X))Canvas.Pixel(X+4,Y+4,WavePixels[Y*320+X]);
    }
    else if(Algorithm->BackgroundKind==TEXT("parallax_pair"))
    {
        const int32 SourceX=Coordinates.TileCamera.X*3+Coordinates.BackgroundStep.X/2,
            SourceY=Coordinates.TileCamera.Y*2+Coordinates.BackgroundStep.Y/3;
        const int32 Stride=Algorithm->BackgroundStride;
        for(int32 Y=0;Y<192;++Y)for(int32 X=0;X<312;++X)
        {
            const int32 Source=(SourceY+Y)*Stride+SourceX+X;
            if(Stride>0 && BackgroundPixels.IsValidIndex(Source))Canvas.Pixel(X+4,Y+4,BackgroundPixels[Source]);
        }
    }
    else if(Algorithm->BackgroundKind==TEXT("special_2246a"))
    {
        for(int32 Y=0;Y<192;++Y)for(int32 X=0;X<312;++X)
            if(BackgroundPixels.IsValidIndex(Y*312+X))Canvas.Pixel(X+4,Y+4,BackgroundPixels[Y*312+X]);
    }
    return Terrain(*FieldMap);
}
bool FFd2DosField::ReadSourceScalar(uint32 Address,unsigned Width,uint32& Value,FString& Error) const
{
    if(SourceMemoryReader)return SourceMemoryReader(Address,Width,Value,Error);
    if(SourceContext && SourceContext->ReadMemory(Address,Width,Value)==fd2::VmMemoryResult::Handled)return true;
    Error=FString::Printf(TEXT("Original field read at0x%x/%u is unbound"),Address,Width);return false;
}
bool FFd2DosField::DrawSourceTile(int32 MapId,FIntPoint Cell,FIntPoint Camera,bool Foreground,FFd2DosAssets& Assets,FFd2IndexedCanvas& Canvas,FString& Error) const
{
    uint32 Width=0,Cells=0,Controls=0,Value=0,Flags=0;
    if(!ReadSourceScalar(0x3ac1,4,Width,Error)||!ReadSourceScalar(0x3a51,4,Cells,Error)||
       !ReadSourceScalar(0x3a69,4,Controls,Error))return false;
    const int64 Address=static_cast<int64>(Cells)+4+(static_cast<int64>(Cell.Y)*Width+Cell.X)*4;
    if(Address<0 || Address>MAX_uint32-3){Error=TEXT("Original field cell address overflow");return false;}
    if(!ReadSourceScalar(static_cast<uint32>(Address),2,Value,Error))return false;
    uint32 Tile=Value&1023;
    if(!ReadSourceScalar(Controls+Tile*4,1,Flags,Error))return false;
    //1020E only tests bit8 for animation. F636 additionally tests16 then4.
    if(Flags&8){if(!ReadSourceScalar(0x3a40,4,Value,Error))return false;Tile+=2*Value;}
    else if(!Foreground && (Flags&16)){if(!ReadSourceScalar(0x3c0b,4,Value,Error))return false;Tile+=static_cast<int32>(Value)/2;}
    else if(!Foreground && (Flags&4)){if(!ReadSourceScalar(0x3a40,4,Value,Error))return false;Tile+=Value;}
    if(Foreground){if(!(Flags&0x80))return true;++Tile;}
    if(!ReadSourceScalar(static_cast<uint32>(Address)+3,1,Value,Error))return false;
    const bool Selected=bOverrideSourceSelection?HighlightCells.Contains(Cell):Value!=255;
    TArray<uint8> Lookup;
    if(Selected)
    {
        uint32 Phase=0;
        if(!ReadSourceScalar(0x3c1f,4,Phase,Error))return false;
        //1A97's20-byte phase table and the FDOTHER3 palettes are immutable
        //source assets, shared with the ordinary terrain pass. A saved game
        //owns the current phase and selection bytes, not another table copy.
        if(Phase>=static_cast<uint32>(HighlightPhases.Num()))
        {Error=TEXT("Original foreground selection phase is outside its source table");return false;}
        const int32 LookupId=HighlightPhases[Phase];
        if(!LookupTables.IsValidIndex(LookupId)||LookupTables[LookupId].Num()!=256)
        {Error=TEXT("Original foreground selection lookup is absent");return false;}
        Lookup=LookupTables[LookupId];
    }
    const int32 ShapeMap=SourceState && SourceState->field.value==MapId?SourceState->shapeResourceMap.value:MapId;
    const FString Key=FString::Printf(TEXT("tiles/%02d/%03u"),ShapeMap,Tile);
    const auto* Image=Assets.Image(Key);
    if(!Image){Error=TEXT("Original field shape is absent: ")+Key;return false;}
    Canvas.BlitSource(*Image,4+Cell.X*24-Camera.X,4+Cell.Y*24-Camera.Y,
        Selected?(Foreground?EFd2SourceBlit::FieldForeground:EFd2SourceBlit::FieldBase):EFd2SourceBlit::Ordinary,Selected?&Lookup:nullptr);
    return true;
}
bool FFd2DosField::DrawForeground(int32 MapId,FIntPoint Camera,double Seconds,FFd2DosAssets& Assets,FFd2IndexedCanvas& Canvas,int32 ViewHeight,FString* Error) const
{
    FString Why;uint32 Count=0;
    if(!ReadSourceScalar(0x3beb,4,Count,Why)){if(Error)*Error=Why;return false;}
    //10178 returns immediately for an empty active buffer. It does not scan
    //all visible flags80 tiles, even if their decoded foreground is nonempty.
    if(static_cast<int32>(Count)<=0)return true;
    uint32 Units=0,CameraX=0,CameraY=0,VisibleX=0,VisibleY=0;
    if(!ReadSourceScalar(0x3a45,4,Units,Why)||!ReadSourceScalar(0x3aa9,4,CameraX,Why)||
       !ReadSourceScalar(0x3aad,4,CameraY,Why)||!ReadSourceScalar(0x1a87,4,VisibleX,Why)||
       !ReadSourceScalar(0x1a8b,4,VisibleY,Why)){if(Error)*Error=Why;return false;}
    const auto Stamp=[&](int32 X,int32 Y)
    {
        //1020E clips against source cell camera, not the interpolated pixel
        //camera. Canvas's source surface retains writes outside the VGA crop.
        if(X<static_cast<int32>(CameraX)-1 || X>static_cast<int32>(CameraX+VisibleX)||
           Y<static_cast<int32>(CameraY)-1 || Y>static_cast<int32>(CameraY+VisibleY)+1 || Y<0)return true;
        return DrawSourceTile(MapId,FIntPoint(X,Y),Camera,true,Assets,Canvas,Why);
    };
    for(uint32 Slot=0;Slot<Count;++Slot)
    {
        const uint64 Address=static_cast<uint64>(Units)+Slot*80ull;
        if(Address>MAX_uint32-0x20){Why=TEXT("Original10134 actor address overflow");break;}
        const uint32 Base=static_cast<uint32>(Address);uint32 Form=0,Job=0,Race=0,Flags=0,X=0,Y=0,Facing=0,Phase=0;
        if(!ReadSourceScalar(Base+7,1,Form,Why))break;
        if(Form!=28)
        {
            if(!ReadSourceScalar(Base+0x20,1,Job,Why))break;
            if(Job==19)continue;
            if(!ReadSourceScalar(Base+0x1f,1,Race,Why))break;
            if(Race==4 || Race==5)continue;
        }
        if(!ReadSourceScalar(Base+5,1,Flags,Why))break;
        if(Flags&1)continue;
        if(!ReadSourceScalar(Base,1,X,Why)||!ReadSourceScalar(Base+1,1,Y,Why)||
           !ReadSourceScalar(Base+3,1,Facing,Why)||!ReadSourceScalar(Base+4,1,Phase,Why))break;
        if(!Stamp(X,Y)||!Stamp(X,static_cast<int32>(Y)-1))break;
        if(!Phase)continue;
        //Original call order includes duplicate cells. Do not deduplicate.
        if(Facing==0){if(!Stamp(X,Y+1))break;}
        else if(Facing==2){if(!Stamp(X,static_cast<int32>(Y)-2))break;}
        else
        {
            const int32 Adjacent=static_cast<int32>(X)+(Facing==1?-1:1);
            if(!Stamp(Adjacent,Y)||!Stamp(Adjacent,static_cast<int32>(Y)-1))break;
        }
    }
    if(!Why.IsEmpty()){if(Error)*Error=Why;return false;}
    return true;
}
bool FFd2DosField::DrawCursor(FIntPoint CameraCell,FIntPoint CursorCell,int32 Mode,FFd2DosAssets& Assets,FFd2IndexedCanvas& Canvas,FString& Error) const
{
    if(Mode==6)
    {
        // FE21..FE39 runs after the current terrain pass. It does not draw an
        // image: the changed scratch byte affects the next F636 invocation.
        uint32 Cells=0,Width=0;
        if(!SourceContext || !SourceContext->ReadGlobal(0x3a51,4,Cells).ok ||
           !SourceContext->ReadGlobal(0x3ac1,4,Width).ok)
        {Error=TEXT("Original cursor mode6 requires its live source cells");return false;}
        const uint32 Index=static_cast<uint32>(CursorCell.Y)*Width+static_cast<uint32>(CursorCell.X);
        if(SourceContext->WriteMemory(Cells+Index*4+7,1,0)!=fd2::VmMemoryResult::Handled)
        {Error=TEXT("Original cursor mode6 selection byte is unbound");return false;}
        return true;
    }
    if(Mode<1 || Mode>5)return true; // FA24 has no other drawing branch.
    int32 Width=13,Height=8;
    if(SourceContext)
    {
        uint32 W=0,H=0;
        if(!SourceContext->ReadGlobal(0x1a87,4,W).ok || !SourceContext->ReadGlobal(0x1a8b,4,H).ok)
        {Error=TEXT("Original cursor viewport dimensions are unbound");return false;}
        Width=static_cast<int32>(W);Height=static_cast<int32>(H);
    }
    const auto Stamp=[&](int32 X,int32 Y,int32 Image)
    {
        const FIntPoint Relative=CursorCell+FIntPoint(X,Y)-CameraCell;
        // FE3F rejects an entire logical cell before calling the blitter.
        if(Relative.X<0 || Relative.Y<0 || Relative.X>=Width || Relative.Y>=Height)return true;
        const FString Key=FString::Printf(TEXT("ui/001/%03d"),Image);
        const auto* Resource=Assets.Image(Key);
        if(!Resource){Error=TEXT("Original cursor image is absent: ")+Key;return false;}
        Canvas.BlitSource(*Resource,4+Relative.X*24,4+Relative.Y*24,EFd2SourceBlit::Ordinary);
        return true;
    };
    if(Mode<=2)return Stamp(0,0,Mode-1);
    struct FStamp{int32 X,Y,Image;};
    static constexpr FStamp Radius1[]={{0,0,14},{0,-1,2},{-1,0,3},{1,0,4},{0,1,5}};
    static constexpr FStamp Radius2[]={{0,0,1},{0,-2,2},{-2,0,3},{2,0,4},{0,2,5},
        {-1,-1,6},{1,-1,7},{-1,1,8},{1,1,9},{0,-1,10},{-1,0,11},{1,0,12},{0,1,13}};
    static constexpr FStamp Radius3[]={{0,0,1},{0,-3,2},{-3,0,3},{3,0,4},{0,3,5},
        {-1,-2,6},{-2,-1,6},{1,-2,7},{2,-1,7},{-1,2,8},{-2,1,8},{1,2,9},{2,1,9},
        {0,-2,10},{-2,0,11},{2,0,12},{0,2,13},{-1,-1,15},{1,-1,16},{-1,1,17},{1,1,18}};
    const FStamp* Stamps=Mode==3?Radius1:(Mode==4?Radius2:Radius3);
    const int32 Count=Mode==3?UE_ARRAY_COUNT(Radius1):(Mode==4?UE_ARRAY_COUNT(Radius2):UE_ARRAY_COUNT(Radius3));
    for(int32 I=0;I<Count;++I)if(!Stamp(Stamps[I].X,Stamps[I].Y,Stamps[I].Image))return false;
    return true;
}
void FFd2DosField::DrawHud(int32 MapId,FIntPoint Camera,FIntPoint Cursor,const fd2::Game& Game,FFd2DosAssets& Assets,FFd2IndexedCanvas& Canvas,bool Enabled) const
{
    // Original1843B. This small field panel is a separate consumer from163B5's battle HUD.
    if(!Enabled || !ReadClock(0x1aab,1,1) || !ReadClock(0x1aac,1,1))return;
    const auto* Map=Maps.Find(MapId);if(!Map)return;
    const bool Live=SourceState && SourceState->field.value==MapId;
    const auto* Cells=Live?Maps.Find(SourceState->cellResourceMap.value):Map;
    if(!Cells || Cursor.X<0 || Cursor.Y<0 || Cursor.X>=Cells->Width || Cursor.Y>=Cells->Height)return;
    const int32 Offset=Cursor.Y*Cells->Width+Cursor.X;
    if(!Cells->Tiles.IsValidIndex(Offset))return;
    int32 Tile=Cells->Tiles[Offset],ShapeMap=MapId;
    if(Live)
    {
        if(SourceState->cells.size()<=static_cast<size_t>(5+Offset*4))return;
        Tile=SourceState->cells[4+Offset*4]|((SourceState->cells[5+Offset*4]&3)<<8);ShapeMap=SourceState->shapeResourceMap.value;
    }
    const auto* Shapes=Maps.Find(ShapeMap);if(!Shapes || !Shapes->MovementTypes.IsValidIndex(Tile))return;
    int32 Terrain=Shapes->MovementTypes[Tile];
    if(Live && SourceState->shapeControls.size()>static_cast<size_t>(Tile*4+1))Terrain=SourceState->shapeControls[Tile*4+1];
    if(!TerrainAttackPercent.IsValidIndex(Terrain) || !TerrainDefensePercent.IsValidIndex(Terrain))return;
    HudLeft=ReadClock(0x1a0c,HudLeft);
    const FIntPoint Relative=Cursor-Camera/24;
    if(Relative.Y>5 && Relative.X<3)HudLeft=242;
    else if(Relative.Y>5 && Relative.X>9)HudLeft=1;
    WriteClock(0x1a0c,HudLeft);
    const FIntPoint Origin(4+HudLeft,4+157);
    auto Image=[&](int32 Id,int32 X,int32 Y)
    {if(const auto* Im=Assets.Image(FString::Printf(TEXT("ui/005/%03d"),Id)))Canvas.Blit(*Im,Origin.X+X,Origin.Y+Y);};
    auto Number=[&](int32 Value,int32 X,int32 Y,int32 Bank,int32 Digits)
    {
        if((Digits==3 && Value>999)||(Digits==2 && Value>99)){Image(Digits==2?93:Bank+10,X,Y);return;}
        for(TCHAR C:FString::Printf(TEXT("%0*d"),Digits,Value))
        {if(C>=TEXT('0') && C<=TEXT('9'))Image(Bank+C-TEXT('0'),X,Y);X+=6;}
    };
    Image(130,0,0);
    if(const auto* Im=Assets.Image(FString::Printf(TEXT("tiles/%02d/%03d"),ShapeMap,Tile)))Canvas.Blit(*Im,Origin.X+6,Origin.Y+5);
    for(int32 Row=0;Row<2;++Row)
    {
        const int32 Percent=Row?TerrainDefensePercent[Terrain]:TerrainAttackPercent[Terrain],Y=Row?19:8;
        Image(Percent<0?132:131,43,Y);Number(FMath::Abs(Percent),51,Y,31,2);
    }
    const fd2::Unit* Unit=nullptr;
    for(const auto& U:Game.State().units)if(!U.dead && U.cell.x==Cursor.X && U.cell.y==Cursor.Y)
        if(!Unit || U.slot.value<Unit->slot.value)Unit=&U;
    if(!Unit || Unit->form.value==121 || (Unit->race==10 && Unit->camp==fd2::Camp::Npc))return;
    const int32 Phase=ReadClock(0x3c0b,SlowPhase);
    if(const auto* Im=Assets.Image(FString::Printf(TEXT("icons/%04d"),IconForm(*Unit)*12+(Phase==3?1:Phase))))Canvas.Blit(*Im,Origin.X+6,Origin.Y+5);
    if(Game.IsEasy())Fd2DosNumbers::FieldHp(Canvas,Assets,Unit->hp,Unit->maxHp,Origin);
    else {const int32 Hp=static_cast<uint16>(Unit->hp),Max=static_cast<uint16>(Unit->maxHp);Number(Hp,9,21,Hp==Max?31:42,3);}
}

void FFd2DosField::DrawTiles(const FMap& Map,int32 MapId,FIntPoint Camera,double Seconds,bool Foreground,FFd2DosAssets& Assets,FFd2IndexedCanvas& Canvas,int32 ViewHeight) const
{
    const bool Live=SourceState && SourceState->field.value==MapId;
    const FMap* Cells=Live ? Maps.Find(SourceState->cellResourceMap.value) : &Map;
    if(!Cells) return;
    const int32 ShapeMap=Live ? SourceState->shapeResourceMap.value : MapId;
    const int32 BeginX=FMath::Max(0,Camera.X/24),BeginY=FMath::Max(0,Camera.Y/24);
    const int32 EndX=FMath::Min(Cells->Width,(Camera.X+311)/24+1),EndY=FMath::Min(Cells->Height,(Camera.Y+ViewHeight-1)/24+1);
    for(int32 Y=BeginY;Y<EndY;++Y) for(int32 X=BeginX;X<EndX;++X)
    {
        const int32 Offset=Y*Cells->Width+X; if(!Cells->Tiles.IsValidIndex(Offset)) continue;
        int32 Tile=Cells->Tiles[Offset];
        if(SourceState && SourceState->field.value==MapId && SourceState->cells.size()>static_cast<size_t>(4+Offset*4+1))
            Tile=SourceState->cells[4+Offset*4] | ((SourceState->cells[4+Offset*4+1]&3)<<8);
        int32 Flags=Map.Flags.IsValidIndex(Tile) ? Map.Flags[Tile] : 0;
        if(SourceState && SourceState->field.value==MapId && SourceState->shapeControls.size()>static_cast<size_t>(Tile*4)) Flags=SourceState->shapeControls[Tile*4];
        if(Foreground && !(Flags&0x80)) continue;
        if(Flags&8) Tile+=2*TileToggle; else if(Flags&16) Tile+=SlowPhase/2; else if(Flags&4) Tile+=TileToggle;
        if(Foreground) ++Tile;
        bool Selected=bOverrideSourceSelection ? HighlightCells.Contains(FIntPoint(X,Y)) :
            SourceState && SourceState->field.value==MapId && SourceState->cells.size()>static_cast<size_t>(7+Offset*4) && SourceState->cells[7+Offset*4]!=0xff;
        const int32 LookupId=HighlightLookupId();
        const TArray<uint8>* Lookup=LookupTables.IsValidIndex(LookupId) ? &LookupTables[LookupId] : nullptr;
        if(const auto* Im=Assets.Image(FString::Printf(TEXT("tiles/%02d/%03d"),ShapeMap,Tile)))
            Canvas.BlitSource(*Im,4+X*24-Camera.X,4+Y*24-Camera.Y,Selected ? (Foreground?EFd2SourceBlit::FieldForeground:EFd2SourceBlit::FieldBase) : EFd2SourceBlit::Ordinary,Lookup);
    }
}
void FFd2DosField::ApplyPaletteCycle(double Seconds,FFd2IndexedCanvas& Canvas,bool AdvanceClock) const
{
    const int64 Tick=static_cast<int64>(Seconds*(1193182.0/65536.0));
    if(AdvanceClock)
    {
        if(LastPaletteTick<0) LastPaletteTick=Tick;
        else if(static_cast<uint16>(static_cast<uint16>(Tick)-static_cast<uint16>(LastPaletteTick))>=2)
        { PalettePhase=(PalettePhase+1)%16;LastPaletteTick=Tick;PaletteCycleStarted=true; }
    }
    // Skipping the source routine freezes the DAC values; it does not restore
    // the master palette or reset the shared phase when a menu opens.
    if(PaletteCycleStarted && CycleColors.Num()==31) for(int32 J=0;J<16;++J) Canvas.FlashPaletteEntry(224+J,CycleColors[PalettePhase+J]);
}
void FFd2DosField::ApplyPaletteCycleCalls(double LastCallSeconds,uint64 Count,double Interval,FFd2IndexedCanvas& Canvas) const
{
    for(uint64 I=0;I<Count;++I)
        ApplyPaletteCycle(LastCallSeconds-static_cast<double>(Count-1-I)*Interval,Canvas,true);
}
void FFd2DosField::ClipViewport(FFd2IndexedCanvas& C)
{ if(C.SourceSurfaceActive())return; C.Rect(0,0,320,4,0,true); C.Rect(0,196,320,4,0,true); C.Rect(0,4,4,192,0,true); C.Rect(316,4,4,192,0,true); }

// Read-only projection of the same source terrain and selection used by F636.
TSharedPtr<FJsonObject> FFd2DosField::PresentationState(int32 MapId,FIntPoint Cursor) const
{
    auto O=MakeShared<FJsonObject>();O->SetBoolField(TEXT("hud_visible"),ReadClock(0x1aab,1,1) && ReadClock(0x1aac,1,1));
    TArray<TSharedPtr<FJsonValue>> Selected;
    const auto* Map=Maps.Find(MapId);if(!Map){O->SetArrayField(TEXT("selected_cells"),Selected);return O;}
    const bool Live=SourceState && SourceState->field.value==MapId;
    const auto* Cells=Live?Maps.Find(SourceState->cellResourceMap.value):Map;
    if(!Cells){O->SetArrayField(TEXT("selected_cells"),Selected);return O;}
    const auto* Shapes=Live?Maps.Find(SourceState->shapeResourceMap.value):Map;
    const int32 TotalCells=FMath::Max(0,Cells->Width*Cells->Height);

    static const TArray<TSharedPtr<FJsonValue>>& SmallIntPool=[]()->const TArray<TSharedPtr<FJsonValue>>&
    {
        static TArray<TSharedPtr<FJsonValue>> Pool;
        Pool.Reserve(256);
        for(int32 V=0;V<256;++V)Pool.Add(MakeShared<FJsonValueNumber>(V));
        return Pool;
    }();

    struct FTerrainCellCache
    {
        const FFd2DosField* Owner=nullptr;
        int32 Width=0;
        int32 Height=0;
        TArray<int32> RawTerrains;
        TArray<TSharedPtr<FJsonValue>> JsonValues;
    };
    static FTerrainCellCache Cache;
    static TArray<int32> ScratchTerrains;
    ScratchTerrains.SetNumUninitialized(TotalCells,EAllowShrinking::No);

    if(bOverrideSourceSelection)
    {
        if(!HighlightCells.IsEmpty())
        {
            TArray<FIntPoint> SortedPts;
            SortedPts.Reserve(HighlightCells.Num());
            for(const FIntPoint& Pt:HighlightCells)
                if(Pt.X>=0 && Pt.X<Cells->Width && Pt.Y>=0 && Pt.Y<Cells->Height)
                    SortedPts.Add(Pt);
            SortedPts.Sort([](const FIntPoint& A,const FIntPoint& B){return A.Y!=B.Y?A.Y<B.Y:A.X<B.X;});
            Selected.Reserve(SortedPts.Num());
            for(const FIntPoint& Pt:SortedPts)
            {
                auto C=MakeShared<FJsonObject>();C->SetNumberField(TEXT("x"),Pt.X);C->SetNumberField(TEXT("y"),Pt.Y);
                Selected.Add(MakeShared<FJsonValueObject>(C));
            }
        }
    }

    const size_t SourceCellsSize=Live?SourceState->cells.size():0;
    const uint8* SourceCellsData=(Live && SourceCellsSize>0)?SourceState->cells.data():nullptr;
    const size_t ShapeCtrlSize=Live?SourceState->shapeControls.size():0;
    const uint8* ShapeCtrlData=(Live && ShapeCtrlSize>0)?SourceState->shapeControls.data():nullptr;
    const int32 NumCellTiles=Cells->Tiles.Num();
    const int32* CellTilesData=Cells->Tiles.GetData();
    const int32 NumMoveTypes=Shapes?Shapes->MovementTypes.Num():0;
    const int32* MoveTypesData=Shapes?Shapes->MovementTypes.GetData():nullptr;
    int32* ScratchData=ScratchTerrains.GetData();

    for(int32 Y=0;Y<Cells->Height;++Y)
    {
        const int32 RowBase=Y*Cells->Width;
        for(int32 X=0;X<Cells->Width;++X)
        {
            const int32 I=RowBase+X;
            if(!bOverrideSourceSelection && Live)
            {
                const size_t At=static_cast<size_t>(7+I*4);
                if(At<SourceCellsSize && SourceCellsData[At]!=255)
                {
                    auto C=MakeShared<FJsonObject>();C->SetNumberField(TEXT("x"),X);C->SetNumberField(TEXT("y"),Y);
                    Selected.Add(MakeShared<FJsonValueObject>(C));
                }
            }
            int32 Tile=(I<NumCellTiles)?CellTilesData[I]:0;
            const size_t TileAt=static_cast<size_t>(5+I*4);
            if(Live && TileAt<SourceCellsSize)Tile=SourceCellsData[4+I*4]|((SourceCellsData[TileAt]&3)<<8);
            int32 Terrain=(Shapes && Tile>=0 && Tile<NumMoveTypes)?MoveTypesData[Tile]:1;
            const size_t CtrlAt=static_cast<size_t>(Tile*4+1);
            if(Live && Tile>=0 && CtrlAt<ShapeCtrlSize)Terrain=ShapeCtrlData[CtrlAt];
            ScratchData[I]=Terrain;
        }
    }

    if(Cache.Owner!=this || Cache.Width!=Cells->Width || Cache.Height!=Cells->Height ||
       Cache.RawTerrains.Num()!=TotalCells ||
       (TotalCells>0 && FMemory::Memcmp(Cache.RawTerrains.GetData(),ScratchData,static_cast<SIZE_T>(TotalCells)*sizeof(int32))!=0))
    {
        Cache.Owner=this;
        Cache.Width=Cells->Width;
        Cache.Height=Cells->Height;
        Cache.RawTerrains=ScratchTerrains;
        Cache.JsonValues.Reset(TotalCells);
        for(int32 I=0;I<TotalCells;++I)
        {
            const int32 T=ScratchData[I];
            Cache.JsonValues.Add((T>=0 && T<SmallIntPool.Num())?SmallIntPool[T]:MakeShared<FJsonValueNumber>(T));
        }
    }

    O->SetArrayField(TEXT("selected_cells"),Selected);
    O->SetArrayField(TEXT("terrain_cells"),Cache.JsonValues);
    if(Cursor.X<0 || Cursor.Y<0 || Cursor.X>=Cells->Width || Cursor.Y>=Cells->Height)return O;
    const int32 I=Cursor.Y*Cells->Width+Cursor.X;
    if(!Cells->Tiles.IsValidIndex(I))return O;
    int32 Tile=Cells->Tiles[I],ShapeMap=MapId;
    if(Live && SourceState->cells.size()>static_cast<size_t>(5+I*4))
    {Tile=SourceState->cells[4+I*4]|((SourceState->cells[5+I*4]&3)<<8);ShapeMap=SourceState->shapeResourceMap.value;}
    const auto* CursorShapes=Maps.Find(ShapeMap);if(!CursorShapes || !CursorShapes->MovementTypes.IsValidIndex(Tile))return O;
    int32 Terrain=CursorShapes->MovementTypes[Tile];
    if(Live && SourceState->shapeControls.size()>static_cast<size_t>(Tile*4+1))Terrain=SourceState->shapeControls[Tile*4+1];
    if(TerrainAttackPercent.IsValidIndex(Terrain) && TerrainDefensePercent.IsValidIndex(Terrain))
    {O->SetNumberField(TEXT("terrain"),Terrain);O->SetNumberField(TEXT("attack_percent"),TerrainAttackPercent[Terrain]);O->SetNumberField(TEXT("defense_percent"),TerrainDefensePercent[Terrain]);}
    return O;
}
