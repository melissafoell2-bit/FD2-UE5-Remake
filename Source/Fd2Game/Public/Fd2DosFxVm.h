#pragma once
#include "CoreMinimal.h"
#include "Dom/JsonObject.h"
#include "Fd2ScriptVm.h"
#include "Fd2SourceRuntime.h"
#include "Fd2DosAssets.h"

struct FFd2SourceAudioCue
{
    FString Key;
    int32 Chunk=-1,Sub=0,Channel=0;
    int32 LoopCount=1;
    bool Stop=false;
};
struct FFd2FxDraw
{
    FString Image;
    int32 BufferOffset=0,BufferStride=640;
    int32 Tint=-1;
};

// Executes the original integer/FPU effect handler CFG. Rendering records are
// emitted once per source mode call; repainting a viewport never advances RNG.
class FFd2DosFxVm final : private fd2::VmHost
{
public:
    bool Initialize(const TSharedPtr<FJsonObject>& Data,FString& Error);
    bool Begin(FFd2DosAssets& Assets,fd2::SourceRuntimeContext& Context,int32 Caster,
               int32 Handler,int32 ImageChunk,int32 AudioChunk,FString& Error);
    bool RunMode(int32 Mode,int32& Result,FString& Error);
    const TArray<FFd2FxDraw>& Draws() const { return DrawCommands; }
    TArray<FFd2SourceAudioCue> DrainAudio();
    bool NextRandom(int32& Value,FString& Error);
    void Draw(FFd2DosAssets& Assets,FFd2IndexedCanvas& Canvas,const TArray<FFd2FxDraw>& Commands) const;
    TSharedRef<FJsonObject> Diagnostics() const;
private:
    friend class FFd2OriginalAudioGatesTest;
    struct FFrame { FString Image;int32 X=0,Y=0; };
    fd2::ScriptVm Vm;
    fd2::SourceRuntimeContext* Context=nullptr;
    TSharedPtr<FJsonObject> Data;
    TArray<uint32> Entries;
    TArray<FFrame> Frames;
    TArray<FFd2FxDraw> DrawCommands;
    TArray<FFd2SourceAudioCue> Audio;
    int32 Caster=-1,Handler=-1,ImageChunk=-1,AudioChunk=-1,LastMode=-1;
    uint64 Calls=0,RandomCalls=0,Executed=0;
    bool HasPayload=false;
    static constexpr uint32 Payload=0x60000000u,Sound=0x61000000u;
    static constexpr uint32 Allocation=0x50000000u,Stride=640,Viewport=Allocation+30*Stride;
    uint32 CallBuffer=Viewport,CallStride=Stride;
    fd2::VmMemoryResult ReadMemory(uint32 Address,unsigned Width,uint32& Value) override;
    fd2::VmMemoryResult WriteMemory(uint32 Address,unsigned Width,uint32 Value) override;
    bool OwnsCall(uint32 Address) const override;
    fd2::VmCallResult Call(fd2::ScriptVm& Machine,const fd2::VmCall& Call) override;
};
