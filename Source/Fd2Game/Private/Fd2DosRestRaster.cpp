#include "Fd2DosRestRaster.h"
#include "Fd2DosSourceRaster.h"

namespace {
constexpr uint32 RestVga=0xa0000,RestFieldOffset=0x8088;
constexpr double RestBios=65536./1193182.;
int64 RestTick(double Seconds){return FMath::FloorToInt64(Seconds/RestBios+1.e-9);}
}
bool FFd2DosRestRaster::Read(uint32 Address,unsigned Width,uint32& Value,FString& Error) const
{return Host.ReadSource(Address,Width,Value,Error);}
bool FFd2DosRestRaster::Write(uint32 Address,unsigned Width,uint32 Value,FString& Error)
{return Host.WriteSource(Address,Width,Value,Error);}
bool FFd2DosRestRaster::Snapshot(uint32 Address,uint32 Length,std::vector<uint8>& Bytes,std::vector<uint8>& Known,FString& Error) const
{
    fd2::VmMemoryRegion Region;if(!FFd2DosSourceRaster::CaptureMemory(*Vm,Address,Length,Region,Error))return false;
    Bytes=MoveTemp(Region.bytes);Known=MoveTemp(Region.initialized);return true;
}
bool FFd2DosRestRaster::Timer(FString& Error)
{
    const uint32 Tick=static_cast<uint32>(static_cast<int32>(static_cast<int16>(RestTick(Clock)&65535)));
    return Write(0x3a2c,4,Tick,Error);
}
bool FFd2DosRestRaster::Observe(const TCHAR* Kind,uint32 SourcePc,FString& Error)
{
    std::vector<uint8> Pixels,Known;if(!Snapshot(RestVga,64000,Pixels,Known,Error))return false;
    Frame.BeginSourceTracking();for(int32 Y=0;Y<200;++Y)for(int32 X=0;X<320;++X)
        Frame.SourcePixel(X,Y,Pixels[Y*320+X],Known[Y*320+X]!=0);
    Pc=SourcePc;if(FrameObserver)FrameObserver(Kind,Pc,Clock,Frame);return true;
}
bool FFd2DosRestRaster::CopyViewport(FString& Error)
{
    for(uint32 Y=0;Y<192;++Y){std::vector<uint8> Pixels,Known;
        if(!Snapshot(Field+RestFieldOffset+Y*456,312,Pixels,Known,Error))return false;
        const auto R=Vm->WriteMemoryKnown(RestVga+0x504+Y*320,Pixels,Known);
        if(!R.ok){Error=UTF8_TO_TCHAR(R.message.c_str());return false;}
    }
    return true;
}
bool FFd2DosRestRaster::Eligible(uint32 Slot,uint32& Address,uint32& Hp,uint32& MaxHp,bool& Result,FString& Error) const
{
    uint32 Base=0,Value=0;Result=false;
    if(!Read(0x3a45,4,Base,Error) || uint64(Base)+Slot*80ull+80>uint64(MAX_uint32)+1)
    {if(Error.IsEmpty())Error=TEXT("Original rest actor leaves its32-bit span");return false;}
    Address=Base+Slot*80;
    // Original order reads HP/max even for an actor later excluded by camp.
    if(!Read(Address+0x40,2,Hp,Error)||!Read(Address+0x42,2,MaxHp,Error)||!Read(Address+6,1,Value,Error))return false;
    if(Value!=2)return true;
    if(!Read(Address+5,1,Value,Error))return false;if(Value&0x81)return true;
    if(!Read(Address+0x25,1,Value,Error))return false;if(Value)return true;
    if(!Read(Address+0x26,1,Value,Error))return false;if(Value)return true;
    Result=Hp!=MaxHp;return true;
}
bool FFd2DosRestRaster::DrawIcon(uint32 ActorAddress,bool Tint,FString& Error)
{
    uint32 X=0,Y=0,Cache=0,Facing=0,Step=0,Cx=0,Cy=0,Cols=0,Rows=0;
    if(!Read(ActorAddress,1,X,Error)||!Read(ActorAddress+1,1,Y,Error)||!Read(ActorAddress+2,1,Cache,Error)||
       !Read(ActorAddress+3,1,Facing,Error)||!Read(ActorAddress+4,1,Step,Error)||!Read(0x3aa9,4,Cx,Error))return false;
    if(int64(X)<int64(static_cast<int32>(Cx))-1)return true;
    if(!Read(0x1a87,4,Cols,Error))return false;if(int64(X)>int64(static_cast<int32>(Cx))+static_cast<int32>(Cols))return true;
    if(!Read(0x3aad,4,Cy,Error))return false;if(int64(Y)<int64(static_cast<int32>(Cy))-1)return true;
    if(!Read(0x1a8b,4,Rows,Error))return false;if(int64(Y)>int64(static_cast<int32>(Cy))+static_cast<int32>(Rows)+1)return true;
    uint32 Phase=0;if(!Read(Step?0x3c07:0x3c0b,4,Phase,Error))return false;if(Phase==3)Phase=1;
    const uint64 FrameIndex=Cache*12ull+Facing*3ull+Phase;
    if(FrameIndex>MAX_uint32){Error=TEXT("Original rest icon index overflow");return false;}
    const int64 Movement=Facing==0?456*4:Facing==1?-4:Facing==2?-456*4:4;
    const int64 Destination=int64(Field)+RestFieldOffset-456*6+
        (int64(Y)-static_cast<int32>(Cy))*456*24+(int64(X)-static_cast<int32>(Cx))*24+Step*Movement;
    uint32 Offset=0;
    const auto Next=[&](uint8& Value){return Host.ReadIconByte(static_cast<uint32>(FrameIndex),Offset++,Value,Error);};
    for(int32 Row=0;Row<24;++Row){int32 Column=0;
        while(Column<24){uint8 Op=0,Value=0;if(!Next(Op))return false;
            const int32 Mode=Op&192,Run=(Op&63)+1,Consumed=Mode==64?Run*2:Run;
            if(Consumed>24-Column){Error=TEXT("Original rest24x24 icon has a row-crossing packet");return false;}
            if((Mode==0||Mode==64)&&!Next(Value))return false;
            for(int32 I=0;I<Run;++I){
                if(Mode==64)++Column;if(Mode==128&&!Next(Value))return false;
                if(Mode!=192){const int64 Address=Destination+Row*456+Column;
                    if(Address<0 || Address>MAX_uint32 || !Vm->WriteMemory(static_cast<uint32>(Address),1,Tint?200:Value))
                    {Error=TEXT("Original rest icon write leaves known mapped field storage");return false;}
                }
                ++Column;
            }
        }
    }
    return true;
}
bool FFd2DosRestRaster::Begin(fd2::ScriptVm& Machine,const FFd2IndexedCanvas& Screen,double Seconds,FFd2RestRasterHost Callbacks,FString& Error)
{
    if(Running || Screen.SourceSurfaceActive() || Screen.Pixels().Num()!=64000 || Screen.PaletteColors().Num()!=256 ||
       !FMath::IsFinite(Seconds) || !Callbacks.ReadSource || !Callbacks.WriteSource || !Callbacks.ReadIconByte || !Callbacks.Sound || !Callbacks.DrawFull)
    {Error=TEXT("Original rest prefix requires idle current VGA and complete source callbacks");return false;}
    Vm=&Machine;Host=MoveTemp(Callbacks);Frame=Screen;Clock=Seconds;Unused=0.;Complete=false;
    if(!Read(0x3a49,4,Field,Error))return false;
    std::vector<uint8> Bytes,Known;
    if(!Snapshot(Field,153216,Bytes,Known,Error)||!Snapshot(RestVga,64000,Bytes,Known,Error))return false;
    Event(TEXT("bios"),0x151f1,1);if(!Timer(Error))return false;
    Deadline=(RestTick(Clock)+1)*RestBios;Running=true;return true;
}
bool FFd2DosRestRaster::FinishPrefix(FString& Error)
{
    bool Any=false;
    for(uint32 Slot=0;;++Slot){uint32 Count=0,Actor=0,Hp=0,MaxHp=0;bool Match=false;
        if(!Read(0x3beb,4,Count,Error))return false;
        if(Count>96){Error=TEXT("Original rest actor count exceeds the admitted active buffer");return false;}if(Slot>=Count)break;
        if(!Eligible(Slot,Actor,Hp,MaxHp,Match,Error))return false;
        if(!Match)continue;
        Event(TEXT("icon"),0x1b15e,static_cast<int32>(Slot));
        if(!DrawIcon(Actor,true,Error)||!Observe(TEXT("tint"),0x1b15e,Error))return false;Any=true;
    }
    Event(TEXT("copy"),0xf5f8);if(!CopyViewport(Error)||!Observe(TEXT("copy"),0xf5f8,Error))return false;
    if(Any){uint32 Handle=0;if(!Read(0x3eec,4,Handle,Error))return false;
        Event(TEXT("sound"),0x231de,4);if(!Host.Sound(Handle,4,1,Clock,Error))return false;}
    Event(TEXT("bios"),0x151f1,0);if(!Timer(Error)||!Timer(Error))return false;
    for(uint32 Slot=0;;++Slot){uint32 Count=0,Actor=0,Hp=0,MaxHp=0;bool Match=false;
        if(!Read(0x3beb,4,Count,Error))return false;if(Slot>=Count)break;
        if(!Eligible(Slot,Actor,Hp,MaxHp,Match,Error))return false;if(!Match)continue;
        Event(TEXT("hp"),0x17b9d,static_cast<int32>(Slot));
        if(!Write(Actor+0x40,2,FMath::Min(MaxHp,Hp+MaxHp/5),Error))return false;
        Event(TEXT("icon"),0x1b15e,static_cast<int32>(Slot));
        if(!DrawIcon(Actor,false,Error)||!Observe(TEXT("normal"),0x1b15e,Error))return false;
        Event(TEXT("acted"),0x10c5a,static_cast<int32>(Slot));uint32 Flags=0;
        if(!Read(Actor+5,1,Flags,Error)||!Write(Actor+5,1,Flags|0x80,Error))return false;
    }
    Event(TEXT("copy"),0xf5f8);if(!CopyViewport(Error)||!Observe(TEXT("copy"),0xf5f8,Error))return false;
    Event(TEXT("bios"),0x151f1,0);if(!Timer(Error)||!Timer(Error))return false;
    Event(TEXT("full"),0xf3f4);if(!Host.DrawFull(Clock,Frame,Error)||!CopyViewport(Error)||!Observe(TEXT("full"),0xf3f4,Error))return false;
    Running=false;Complete=true;return Observe(TEXT("boundary"),0x17c0d,Error);
}
bool FFd2DosRestRaster::Advance(double Delta,FString& Error)
{
    if(!Running || !FMath::IsFinite(Delta) || Delta<0.){Error=TEXT("Original rest advance has no active finite source interval");return false;}
    const double End=Clock+Delta;
    if(End+1.e-10<Deadline){Clock=End;Unused=0.;return true;}
    Clock=Deadline;Unused=FMath::Max(0.,End-Clock);
    return Timer(Error)&&FinishPrefix(Error);
}
