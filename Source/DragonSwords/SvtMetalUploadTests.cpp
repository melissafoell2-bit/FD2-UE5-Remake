#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
#include "Misc/AutomationTest.h"
#include "HAL/IConsoleManager.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Serialization/JsonSerializer.h"
#include "SparseVolumeTexture/SparseVolumeTexture.h"
#include "PixelFormat.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSvtMetalUploadBoundsTest,"DragonSwords.Presentation.SvtMetalUploadBounds",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FSvtMetalUploadBoundsTest::RunTest(const FString&)
{
    const auto* Size=IConsoleManager::Get().FindConsoleVariable(TEXT("r.SparseVolumeTexture.Streaming.RequestSize"));
    const auto* Slots=IConsoleManager::Get().FindConsoleVariable(TEXT("r.SparseVolumeTexture.Streaming.MaxPendingRequests"));
    if(!Size||!Slots){AddError(TEXT("Native SVT upload controls unavailable"));return false;}
    const auto* DDC=IConsoleManager::Get().FindConsoleVariable(TEXT("r.SparseVolumeTexture.Streaming.DDCChunkSize"));
    if(!DDC){AddError(TEXT("Native SVT DDC control unavailable"));return false;}
    TestEqual(TEXT("Mac request target inKiB"),Size->GetInt(),-1);
    TestEqual(TEXT("Native pending installation count"),Slots->GetInt(),8);
    TestEqual(TEXT("Editor DDC chunk target inMiB"),DDC->GetInt(),256);
    constexpr int64 PaddedTileVoxels=18*18*18,NativeBatchLimit=1LL<<27;
    // Every stored voxel has at least one byte. TileDataOffsets describe
    // compacted native voxels plus occupancy, before DDC compression.
    const int64 RequestBytes=Size->GetInt()>0?int64(Size->GetInt())*1024:int64(MAX_uint32);
    uint64 UploadVoxelBound=0,MaximumNativeFrameBytes=0; // Native channel densities, not bytes.
    FString PlanText;TSharedPtr<FJsonObject> Plan;
    if(!FFileHelper::LoadFileToString(PlanText,*(FPaths::ProjectDir()/TEXT("work/shared-asset-plan.json")))||
       !FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(PlanText),Plan)||!Plan.IsValid())
    {AddError(TEXT("Canonical native asset plan unavailable"));return false;}
    TArray<FString> Assets;
    for(const auto& Entry:Plan->GetArrayField(TEXT("classes")))
    {
        const auto Row=Entry->AsObject();
        if(Row->GetStringField(TEXT("asset_class"))==TEXT("AnimatedSparseVolumeTexture")||Row->GetStringField(TEXT("asset_class"))==TEXT("StaticSparseVolumeTexture"))Assets.Add(Row->GetStringField(TEXT("target")));
    }
    TestTrue(TEXT("Canonical SVT set is nonempty"),!Assets.IsEmpty());
    auto Root=MakeShared<FJsonObject>();TArray<TSharedPtr<FJsonValue>> Textures;
    for(const FString& Path:Assets)
    {
        auto* Texture=LoadObject<UStreamableSparseVolumeTexture>(nullptr,*Path);
        if(!Texture){AddError(FString(TEXT("Missing native SVT: "))+Path);return false;}
        uint64 MaximumTileBytes=0,MaximumFrameBytes=0,WholeA=0,WholeB=0;int64 Tiles=0,Roots=0;int32 MaximumDDCChunks=0;
        const int64 Targets[]={1LL<<20,2LL<<20,4LL<<20,8LL<<20};uint64 MaximumVoxelsA[4]={},MaximumVoxelsB[4]={};
        for(int32 Frame=0;Frame<Texture->GetNumFrames();++Frame)
        {
            const auto* Resource=Texture->GetFrame(Frame)->GetResources();
            const auto& Metadata=Resource->StreamingMetaData;
            TArray<uint64> PrefixA,PrefixB;PrefixA.Add(0);PrefixB.Add(0);
            for(uint32 Tile=0;Tile<Metadata.GetNumTiles();++Tile)
            {
                const uint64 Bytes=uint64(Metadata.TileDataOffsets[Tile+1])-Metadata.TileDataOffsets[Tile];
                MaximumTileBytes=FMath::Max(MaximumTileBytes,Bytes);++Tiles;
                // Native metadata is public, but GetTileInfo has no exported
                // symbol in this installed Engine. Read its stored counts.
                const uint64 ABytes=GPixelFormats[Texture->FormatA].BlockBytes,BBytes=GPixelFormats[Texture->FormatB].BlockBytes;
                const uint64 OccupancyBytes=((PaddedTileVoxels+31)/32)*4*((ABytes>0)+(BBytes>0));
                const uint64 VoxelsA=Metadata.NumVoxelsA[Tile];
                const uint64 VoxelsB=BBytes?(Bytes-OccupancyBytes-VoxelsA*ABytes)/BBytes:0;
                PrefixA.Add(PrefixA.Last()+VoxelsA);PrefixB.Add(PrefixB.Last()+VoxelsB);
            }
            WholeA=FMath::Max(WholeA,PrefixA.Last());WholeB=FMath::Max(WholeB,PrefixB.Last());
            for(int32 SizeIndex=0;SizeIndex<4;++SizeIndex)
            {
                uint32 First=0;
                for(uint32 Last=0;Last<Metadata.GetNumTiles();++Last)
                {
                    while(First<Last&&uint64(Metadata.TileDataOffsets[Last+1])-Metadata.TileDataOffsets[First]>uint64(Targets[SizeIndex]))++First;
                    MaximumVoxelsA[SizeIndex]=FMath::Max(MaximumVoxelsA[SizeIndex],PrefixA[Last+1]-PrefixA[First]);
                    MaximumVoxelsB[SizeIndex]=FMath::Max(MaximumVoxelsB[SizeIndex],PrefixB[Last+1]-PrefixB[First]);
                }
            }
            if(!Metadata.TileDataOffsets.IsEmpty())MaximumFrameBytes=FMath::Max(MaximumFrameBytes,uint64(Metadata.TileDataOffsets.Last()));
            MaximumDDCChunks=FMath::Max(MaximumDDCChunks,Resource->DDCChunkMaxTileIndices.Num());
            if(!Resource->Topology.MipInfo.IsEmpty())Roots+=Resource->Topology.MipInfo.Last().PageCount;
        }
        TestTrue(TEXT("Native metadata contains tiles"),Tiles>0);
        TestTrue(TEXT("A first tile cannot exceed the native request target"),MaximumTileBytes<uint64(RequestBytes));
        TestTrue(TEXT("Every native frame fits one configured DDC chunk"),MaximumFrameBytes<uint64(DDC->GetInt())*1024*1024);
        TestTrue(TEXT("Actual derived metadata has no DDC split per frame"),MaximumDDCChunks<=1);
        TestTrue(TEXT("Root tiles also fit one native upload batch"),Roots*PaddedTileVoxels<NativeBatchLimit);
        // StreamingTiles/RequestedTiles de-duplicate each frame's tiles.
        // A static one-frame texture cannot upload eight copies of itself.
        const uint64 SelectedVoxelBound=FMath::Max(WholeA,WholeB)*uint64(FMath::Min(Slots->GetInt(),Texture->GetNumFrames()));
        MaximumNativeFrameBytes=FMath::Max(MaximumNativeFrameBytes,MaximumFrameBytes);
        TestTrue(TEXT("Every pending native range together fits one typed-buffer upload batch"),SelectedVoxelBound<uint64(NativeBatchLimit));
        UploadVoxelBound=FMath::Max(UploadVoxelBound,SelectedVoxelBound);

        auto Row=MakeShared<FJsonObject>();Row->SetStringField(TEXT("asset"),Path);Row->SetNumberField(TEXT("frame_count"),Texture->GetNumFrames());
        Row->SetNumberField(TEXT("tiles_checked"),double(Tiles));
        Row->SetNumberField(TEXT("maximum_tile_bytes"),double(MaximumTileBytes));
        Row->SetNumberField(TEXT("maximum_frame_bytes"),double(MaximumFrameBytes));
        Row->SetNumberField(TEXT("whole_frame_voxels_a"),double(WholeA));Row->SetNumberField(TEXT("whole_frame_voxels_b"),double(WholeB));
        Row->SetNumberField(TEXT("whole_frame_safe_pending"),double((NativeBatchLimit-1)/FMath::Max<uint64>(1,FMath::Max(WholeA,WholeB))));
        Row->SetNumberField(TEXT("maximum_ddc_chunks_per_frame"),MaximumDDCChunks);
        Row->SetNumberField(TEXT("root_voxel_upper_bound"),double(Roots*PaddedTileVoxels));
        Row->SetNumberField(TEXT("format_a_bytes"),GPixelFormats[Texture->FormatA].BlockBytes);
        Row->SetNumberField(TEXT("format_b_bytes"),GPixelFormats[Texture->FormatB].BlockBytes);
        TArray<TSharedPtr<FJsonValue>> Ranges;
        for(int32 I=0;I<4;++I)
        {
            auto R=MakeShared<FJsonObject>();R->SetNumberField(TEXT("request_bytes"),double(Targets[I]));
            R->SetNumberField(TEXT("maximum_voxels_a"),double(MaximumVoxelsA[I]));R->SetNumberField(TEXT("maximum_voxels_b"),double(MaximumVoxelsB[I]));
            R->SetNumberField(TEXT("maximum_safe_pending_ranges"),double((NativeBatchLimit-1)/FMath::Max<uint64>(1,FMath::Max(MaximumVoxelsA[I],MaximumVoxelsB[I]))));
            Ranges.Add(MakeShared<FJsonValueObject>(R));
        }
        Row->SetArrayField(TEXT("request_bounds"),Ranges);
        Textures.Add(MakeShared<FJsonValueObject>(Row));
    }
    Root->SetNumberField(TEXT("pending_byte_upper_bound"),double(uint64(Slots->GetInt())*MaximumNativeFrameBytes));
    Root->SetNumberField(TEXT("upload_voxel_upper_bound_per_channel"),double(UploadVoxelBound));
    Root->SetNumberField(TEXT("native_batch_limit_voxels"),double(NativeBatchLimit));
    Root->SetArrayField(TEXT("native_textures"),Textures);Root->SetBoolField(TEXT("passed"),!HasAnyErrors());
    FString Text;FJsonSerializer::Serialize(Root,TJsonWriterFactory<>::Create(&Text));
    TestTrue(TEXT("Native upload bound evidence saved"),FFileHelper::SaveStringToFile(Text,*(FPaths::ProjectDir()/TEXT("work/dragon-spell117/whole-frame117u2/actual-metadata.json"))));
    return !HasAnyErrors();
}
#endif
