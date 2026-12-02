#pragma once
#include "CoreMinimal.h"
#include "Fd2DosAssets.h"
#include "Fd2SourceAniFile.h"

class FFd2DosStory;
struct FKey;

struct FFd2TitleSound
{
    int32 Bank=0,Sub=0,Loops=1,Channel=0;
    double SourceSeconds=0.;
};

// Original1CFDC, including opening, source keyboard polls,1D6C1 and the
// selected-choice RET. Save availability is supplied at original1D563.
class FFd2DosTitle
{
public:
    bool Begin(FFd2DosStory& Story,FFd2DosAssets& Assets,const FFd2IndexedCanvas& CurrentScreen,
               double SourceSeconds,TFunction<int32()> Availability,FString& Error);
    bool Advance(double DeltaSeconds,FString& Error);
    bool HandleKey(const FKey& Key,double SourceSeconds,FString& Error);
    bool HandleSourceKey(uint8 Ascii,uint8 Scan,double SourceSeconds,FString& Error);
    bool Select(int32 Index,bool Accept,double SourceSeconds,FString& Error);
    void Render(FFd2IndexedCanvas& Out) const;
    void Reset();
    void HandoffSourceAllocation(); // retain3A45 until original DFD5/E10E
    bool Active() const { return Running && !Complete; }
    bool AwaitingKey() const { return MenuWaiting; }
    bool Finished() const { return Complete; }
    int32 Choice() const { return Selected; }
    int32 Available() const { return AvailableCount; }
    int32 ScrollRow() const { return Scroll; }
    int32 AniChunk() const { return Ani; }
    int32 AniFrame() const { return AniIndex; }
    int32 PaletteChunk() const { return BaseChunk; }
    uint32 SourcePc() const { return Pc; }
    double SourceSeconds() const { return Clock; }
    TArray<FFd2TitleSound> DrainSounds();
    FString StateJson() const;
    void SetFrameObserver(TFunction<void(const TCHAR*,double,const FFd2IndexedCanvas&)> Observer)
    { FrameObserver=MoveTemp(Observer); }
private:
    enum class EOp : uint8 { Load,Free,Clear,Image,ScrollBuild,ScrollCopy,Palette,Blend,
        WaitMs,WaitBios,Flush,Poll,StartAni,AniFrame,ReleaseAni,CloseAni,Sound,ReplaceUnits,Menu,Options,Finish };
    struct FOp { EOp Kind=EOp::Clear;int32 A=0,B=0,C=0,D=0;uint32 Pc=0; };
    struct FInput { uint8 Ascii=0,Scan=0;double Seconds=0.; };
    FFd2DosStory* Source=nullptr;
    FFd2DosAssets* Assets=nullptr;
    FFd2IndexedCanvas Frame;
    TArray<FOp> Ops;
    TArray<FInput> Keys;
    TArray<uint8> TallPixels,WholeAni;
    fd2::SourceAniFileState AniFile;
    TArray<FColor> Base;
    TMap<int32,TArray<uint8>> RawOther;
    TMap<int32,const FFd2IndexedImage*> SingleImages;
    TArray<const FFd2IndexedImage*> TitleImages;
    TArray<TArray<const FFd2IndexedImage*>> AniImages;
    uint32 Handles[6]={0,0,0,0,0,0}; // palette,77,image,7,78,unretained1CE87 image
    uint32 TitleUnits=0,ScrollBuffer=0;
    int32 Cursor=0,Selected=0,AvailableCount=1,Scroll=-1,Ani=-1,AniIndex=-1,BaseChunk=-1;
    uint32 Pc=0;
    bool Running=false,Complete=false,MenuWaiting=false,Waiting=false,BiosWaiting=false,Visible=false;
    double Clock=0.,Deadline=0.;
    TFunction<int32()> Availability;
    TFunction<void(const TCHAR*,double,const FFd2IndexedCanvas&)> FrameObserver;
    TArray<FFd2TitleSound> Sounds;
    bool Preload(FString& Error);
    void Build();
    void Add(EOp Kind,int32 A=0,int32 B=0,int32 C=0,int32 D=0,uint32 Pc=0);
    void Fade(bool In);
    void Movie(int32 Chunk,int32 Delay,bool AllowSkip);
    void EmbeddedMovie(int32 Chunk,int32 Delay,int32 Palette);
    void Still(int32 Image,int32 Palette,int32 Row);
    bool Execute(const FOp& Op,FString& Error);
    bool Pump(double End,FString& Error);
    bool Load(int32 Chunk,int32 Slot,FString& Error);
    bool Free(int32 Slot,FString& Error);
    bool Write(uint32 Address,unsigned Width,uint32 Value,FString& Error);
    bool Sound(int32 Slot,int32 Sub,int32 Channel,FString& Error);
    bool DrawOptions(int32 Highlight,FString& Error);
    bool ConsumeMenuKey(FString& Error);
    bool Observe(const TCHAR* Kind,FString& Error);
};
