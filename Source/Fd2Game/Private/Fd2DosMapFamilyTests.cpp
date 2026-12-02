#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "Misc/Paths.h"
#include "Misc/FileHelper.h"
#include "Serialization/JsonSerializer.h"
#include "Fd2DosField.h"
#include "Fd2DosDatabase.h"
#include "Fd2DosAssets.h"
#include "Fd2SourceHeapVm.h"
#include "Fd2SourceRuntime.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFd2OriginalMapFamilyTest,"Fd2.Dos.OriginalMapFamilyComposition",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FFd2OriginalMapFamilyTest::RunTest(const FString&)
{
    const FString Root=FPaths::ProjectDir()/TEXT("work/map-native39");
    FFd2DosAssets Assets;FString Error,Text;TSharedPtr<FJsonObject> Fixture;
    if(!Assets.Load(FPaths::ProjectContentDir()/TEXT("Dos"),Error) ||
       !FFileHelper::LoadFileToString(Text,*(Root/TEXT("fixture.json"))) ||
       !FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text),Fixture) || !Fixture)
    {AddError(Error.IsEmpty()?TEXT("Original map-family fixture is absent"):Error);return false;}
    fd2::Database Data;fd2::SourceRuntimeData SourceData;
    if(!FFd2DosDatabase::Build(Assets.Data(),Data,Error) ||
       !FFd2DosDatabase::BuildSourceRuntimeData(Assets.Data(),Data,SourceData,Error))
    {AddError(Error);return false;}
    const auto Load=[&](const TSharedPtr<FJsonObject>& Row,const TCHAR* Key,TArray<uint8>& Bytes)
    {
        const auto Entry=Row->GetObjectField(Key);
        return FFileHelper::LoadFileToArray(Bytes,*(Root/Entry->GetStringField(TEXT("path")))) &&
            Bytes.Num()==Entry->GetIntegerField(TEXT("bytes"));
    };
    const auto Equal=[&](const FString& Label,const TArray<uint8>& Actual,const TArray<uint8>& Expected)
    {
        if(TestTrue(Label,Actual==Expected))return true;
        int32 First=0;while(First<FMath::Min(Actual.Num(),Expected.Num())&&Actual[First]==Expected[First])++First;
        AddInfo(FString::Printf(TEXT("%s: first byte%d, sizes%d/%d, actual%d expected%d"),*Label,First,
            Actual.Num(),Expected.Num(),Actual.IsValidIndex(First)?Actual[First]:-1,Expected.IsValidIndex(First)?Expected[First]:-1));
        return false;
    };
    const auto HeapOk=[&](const fd2::SourceHeapResult& Result)
    {if(!Result.ok)Error=UTF8_TO_TCHAR(Result.message.c_str());return Result.ok;};
    TArray<uint8> AllocatorArena,AllocatorControl,Lookup;
    const auto Allocator=Fixture->GetObjectField(TEXT("allocator"));
    if(!Load(Allocator,TEXT("arena"),AllocatorArena)||!Load(Allocator,TEXT("control"),AllocatorControl)||
       !Load(Fixture,TEXT("lookup"),Lookup))
    {AddError(TEXT("Independent allocator/LUT inputs are absent or truncated"));return false;}

    // These six retained clocks were compared to original instructions in the
    // frozen run. Each frame0 final is also in frame1's captured DS input.
    static constexpr uint32 Clocks[]={0x3a00,0x3a40,0x39f4,0x3c1f,0x39f8,0x39fc};
    int32 Total=0;
    for(const int32 MapId:{9,19,23,27,29})
    {
        fd2::Game Game;fd2::SourceRuntimeContext Context;fd2::ScriptVm Machine;
        if(!Game.LoadDatabase(Data)||!Context.Configure(Game,SourceData)||
           !Machine.LoadPrograms({{"map-family39-controlled-input",1,{{1,1,"ret",""}}}},"map-family39"))
        {AddError(TEXT("Map-family component setup failed"));return false;}
        FFd2DosField Field;Field.Initialize(Assets.Data());Field.SetSourceContext(&Context);
        Field.SetBackgroundResource(MapId,1);Field.SetBackgroundAlgorithmMap(MapId);
        TArray<uint8> Globals,Cells,Controls,Unit,CurrentBacking,CurrentKnown;
        TArray<FIntPoint> ForegroundReads;bool ObservingForeground=false;
        const auto Raw=[&](uint32 Address,unsigned Width)
        {uint32 Value=0;for(unsigned I=0;I<Width;++I)Value|=uint32(Globals[Address+I])<<(I*8);return Value;};
        const auto Scalar=[&](uint32 Address,unsigned Width,uint32& Out,FString& Why)
        {
            if(Width!=1&&Width!=2&&Width!=4){Why=TEXT("Invalid source scalar width");return false;}
            const TArray<uint8>* Plane=nullptr;uint32 Offset=0;
            if(uint64(Address)+Width<=uint64(Globals.Num())){Plane=&Globals;Offset=Address;}
            else
            {
                struct FSpan{uint32 Base;const TArray<uint8>* Bytes;};
                const FSpan Spans[]={{0x580000,&Cells},{0x590000,&Controls},{0x5a0000,&Lookup},{0x5b0000,&Unit}};
                for(const auto& Span:Spans)if(Address>=Span.Base&&uint64(Address)+Width<=uint64(Span.Base)+Span.Bytes->Num())
                {Plane=Span.Bytes;Offset=Address-Span.Base;break;}
            }
            if(!Plane){Why=FString::Printf(TEXT("Source read0x%x/%u leaves the declared inputs"),Address,Width);return false;}
            Out=0;
            for(unsigned I=0;I<Width;++I)
            {
                uint32 Byte=(*Plane)[Offset+I];
                if(Plane==&Globals)
                {
                    bool ClockByte=(Address+I>=0x3c0b&&Address+I<0x3c0f);
                    for(uint32 Clock:Clocks)ClockByte|=Address+I>=Clock&&Address+I<Clock+4;
                    if(ClockByte&&!Context.ReadGlobal(Address+I,1,Byte).ok)
                    {Why=TEXT("Retained source clock is unbound");return false;}
                }
                Out|=Byte<<(8*I);
            }
            if(ObservingForeground&&Width==2&&Address>=0x580004&&uint64(Address)+Width<=0x580000ull+Cells.Num())
            {const int32 Index=(Address-0x580004)/4,MapWidth=Raw(0x3ac1,4);ForegroundReads.Emplace(Index%MapWidth,Index/MapWidth);}
            return true;
        };
        Field.SetSourceMemoryReader(Scalar);
        const auto Snapshot=[&](uint32 Pointer,int32 Count,TArray<uint8>& Bytes,TArray<uint8>& Known,FString& Why)
        {
            Bytes.Reset();Known.Reset();if(!Count)return true;
            fd2::SourceHeapRegion Span;const auto Result=fd2::SourceHeapVm::Snapshot(Machine,Pointer,Count,Span);
            if(!Result.ok){Why=UTF8_TO_TCHAR(Result.message.c_str());return false;}
            Bytes.Append(Span.bytes.data(),Span.bytes.size());Known.Append(Span.known.data(),Span.known.size());return true;
        };
        const auto Address=[&](uint32 Global,int64 Offset,uint32& Out,FString& Why)
        {
            uint32 Pointer=0;if(!Scalar(Global,4,Pointer,Why))return false;
            const int64 At=int64(Pointer)+Offset;
            if(!Pointer||At<0||At>MAX_uint32){Why=TEXT("Background pointer leaves the declared32-bit span");return false;}
            Out=static_cast<uint32>(At);return true;
        };
        int32 Rotations=0,CopyWords=0;
        FFd2SourceBackgroundHost Host;
        Host.ReadMasked=[&](uint32 Global,int64 Offset,int32 Count,TArray<uint8>& Bytes,TArray<uint8>& Known,FString& Why)
        {uint32 At=0;return Address(Global,Offset,At,Why)&&Snapshot(At,Count,Bytes,Known,Why);};
        Host.CopyWords=[&](uint32 From,int64 FromOffset,uint32 To,int64 ToOffset,int32 Count,FString& Why)
        {
            uint32 Source=0,Destination=0;
            if(!Address(From,FromOffset,Source,Why)||!Address(To,ToOffset,Destination,Why))return false;
            const auto Result=fd2::SourceHeapVm::CopyWordsForward(Machine,Source,Destination,Count);
            if(!Result.ok){Why=UTF8_TO_TCHAR(Result.message.c_str());return false;}CopyWords+=Count;return true;
        };
        Host.Rotate=[&](FString& Why)
        {
            uint32 Pointer=0;if(!Address(0x3aff,0,Pointer,Why))return false;
            const auto Result=fd2::SourceHeapVm::RotateFieldBackground(Machine,Pointer,Raw(0x1a10,1));
            if(!Result.ok){Why=UTF8_TO_TCHAR(Result.message.c_str());return false;}++Rotations;return true;
        };
        Field.SetSourceBackgroundHost(MoveTemp(Host));

        int32 FrameIndex=0;
        for(const auto& Value:Fixture->GetArrayField(TEXT("frames")))
        {
            const auto Row=Value->AsObject();if(Row->GetIntegerField(TEXT("map"))!=MapId)continue;
            const FString Name=Row->GetStringField(TEXT("name"));
            if(!TestEqual(Name+TEXT(" original frame order"),Row->GetIntegerField(TEXT("frame")),FrameIndex))return false;
            TArray<uint8> Before,Expected,Viewport,BackgroundBefore,BackgroundAfter,WaveBefore,WaveAfter;
            if(!Load(Row,TEXT("before"),Before)||!Load(Row,TEXT("after"),Expected)||!Load(Row,TEXT("vga"),Viewport)||
               !Load(Row,TEXT("globals_before"),Globals)||!Load(Row,TEXT("cells"),Cells)||
               !Load(Row,TEXT("controls"),Controls)||!Load(Row,TEXT("unit"),Unit)||
               !Load(Row,TEXT("background_before"),BackgroundBefore)||!Load(Row,TEXT("background_after"),BackgroundAfter)||
               !Load(Row,TEXT("wave_before"),WaveBefore)||!Load(Row,TEXT("wave_after"),WaveAfter))
            {AddError(Name+TEXT(": original frame inputs are missing/truncated"));return false;}
            if(FrameIndex==0)
            {
                CurrentBacking=Before;
                //The original harness explicitly initialized every physical
                //input byte with a declared pattern. This mask describes those
                //captured component inputs, not a guessed gameplay clear.
                CurrentKnown.Init(1,Before.Num());
                fd2::SourceHeapInstall Install;Install.control=Allocator->GetIntegerField(TEXT("control_address"));
                Install.origin="map-family39: independent captured temporary allocator plus explicit original raster inputs; not startup";
                const auto Region=[](uint32 Base,const TArray<uint8>& Bytes)
                {return fd2::SourceHeapRegion{Base,std::vector<uint8>(Bytes.GetData(),Bytes.GetData()+Bytes.Num()),std::vector<uint8>(Bytes.Num(),1)};};
                Install.regions.push_back(Region(Install.control-8,AllocatorControl));
                Install.regions.push_back(Region(Allocator->GetIntegerField(TEXT("arena_address")),AllocatorArena));
                if(BackgroundBefore.Num())Install.regions.push_back(Region(Raw(0x3aff,4),BackgroundBefore));
                if(WaveBefore.Num())Install.regions.push_back(Region(Raw(0x3b03,4),WaveBefore));
                if(!HeapOk(fd2::SourceHeapVm::Install(Machine,MoveTemp(Install)))){AddError(Name+TEXT(": ")+Error);return false;}
                for(uint32 Clock:Clocks)if(!Context.BindGlobal(Clock,4,Raw(Clock,4)).ok)
                {AddError(TEXT("Cannot bind original initial clock"));return false;}
            }
            else
            {
                //Retain the previous C++ result. Captured frame1 input is an
                //independent assertion here, never the next backing seed.
                if(!Equal(Name+TEXT(" retained backing equals next original input"),CurrentBacking,Before))return false;
                for(uint32 Clock:Clocks)
                {
                    uint32 Actual=0;if(!Context.ReadGlobal(Clock,4,Actual).ok){AddError(TEXT("Missing retained clock"));return false;}
                    if(!TestEqual(Name+FString::Printf(TEXT(" retained DS%x equals next original input"),Clock),Actual,Raw(Clock,4)))return false;
                }
                TArray<uint8> Actual,Known;
                if(!Snapshot(Raw(0x3aff,4),BackgroundBefore.Num(),Actual,Known,Error)||
                   !Equal(Name+TEXT(" retained3AFF equals next original input"),Actual,BackgroundBefore)||
                   !Snapshot(Raw(0x3b03,4),WaveBefore.Num(),Actual,Known,Error)||
                   !Equal(Name+TEXT(" retained3B03 equals next original input"),Actual,WaveBefore))
                {if(!Error.IsEmpty())AddError(Name+TEXT(": ")+Error);return false;}
            }
            //The only external changes between these source frames were the
            //BIOS tick, explicit slow phase, and map23's2246A(6) speed setter.
            if(!Context.BindGlobal(0x3c0b,4,Raw(0x3c0b,4)).ok){AddError(TEXT("Cannot bind declared slow phase"));return false;}
            Field.SetBackgroundScrollSpeed(Raw(0x1a10,1));
            const auto& P=Row->GetArrayField(TEXT("camera"));const FIntPoint Camera(P[0]->AsNumber(),P[1]->AsNumber());
            const FFd2SourceFieldCoordinates Coordinates{Camera,FIntPoint::ZeroValue,FIntPoint(13,8)};
            const double Seconds=(Row->GetNumberField(TEXT("tick"))+.125)*(65536./1193182.);
            FFd2IndexedCanvas Canvas;
            if(!Canvas.BeginSourceSurface(CurrentBacking,CurrentKnown,456,336,0x8088-4-4*456))
            {AddError(Name+TEXT(": full physical surface could not begin"));return false;}
            Rotations=CopyWords=0;ForegroundReads.Reset();
            if(!Field.DrawBase(MapId,Camera*24,Seconds,Assets,Canvas,FIntPoint::ZeroValue,192,&Error,&Coordinates))
            {AddError(Name+TEXT(": ")+Error);return false;}
            ObservingForeground=true;
            if(!Field.DrawForeground(MapId,Camera*24,Seconds,Assets,Canvas,192,&Error))
            {AddError(Name+TEXT(": ")+Error);return false;}
            ObservingForeground=false;
            if(!Equal(Name+TEXT(" all153216 original backing bytes"),Canvas.Pixels(),Expected)||
               !Equal(Name+TEXT(" declared input known mask is retained"),Canvas.SourceKnownMask(),CurrentKnown))return false;
            TArray<uint8> ActualViewport;
            for(int32 Y=0;Y<192;++Y)ActualViewport.Append(Canvas.Pixels().GetData()+0x8088+Y*456,312);
            if(!Equal(Name+TEXT(" all59904 original F5F8 viewport bytes"),ActualViewport,Viewport))return false;
            TArray<FIntPoint> ExpectedForeground;
            for(const auto& Point:Row->GetArrayField(TEXT("expected_foreground_cells")))
            {const auto& XY=Point->AsArray();ExpectedForeground.Emplace(XY[0]->AsNumber(),XY[1]->AsNumber());}
            if(!TestTrue(Name+TEXT(" original ordered10134/1020E cells"),ForegroundReads==ExpectedForeground)||
               !TestEqual(Name+TEXT(" original2246A calls in this F636"),Rotations,Row->GetIntegerField(TEXT("expected_rotation_calls")))||
               !TestEqual(Name+TEXT(" original4C628 forward DWORD count"),CopyWords,Row->GetIntegerField(TEXT("expected_copy_words"))))return false;
            TArray<uint8> ActualBackground,Known;
            if(!Snapshot(Raw(0x3aff,4),BackgroundAfter.Num(),ActualBackground,Known,Error)||
               !Equal(Name+TEXT(" all mutable3AFF bytes"),ActualBackground,BackgroundAfter)||
               !Snapshot(Raw(0x3b03,4),WaveAfter.Num(),ActualBackground,Known,Error)||
               !Equal(Name+TEXT(" all mutable3B03 bytes including untouched padding"),ActualBackground,WaveAfter))
            {if(!Error.IsEmpty())AddError(Name+TEXT(": ")+Error);return false;}
            for(const auto& Pair:Row->GetObjectField(TEXT("expected_clocks"))->Values)
            {
                const uint32 Clock=FCString::Strtoui64(*Pair.Key,nullptr,16);uint32 Actual=0;
                if(!Context.ReadGlobal(Clock,4,Actual).ok){AddError(TEXT("Missing final source clock"));return false;}
                if(!TestEqual(Name+TEXT(" original final DS")+Pair.Key,Actual,static_cast<uint32>(Pair.Value->AsNumber())))return false;
            }
            CurrentBacking=Canvas.Pixels();CurrentKnown=Canvas.SourceKnownMask();Canvas.EndSourceSurface();
            ++FrameIndex;++Total;
        }
        if(!TestEqual(FString::Printf(TEXT("Map%d complete two-frame source sequence"),MapId),FrameIndex,2))return false;
    }
    TestEqual(TEXT("Five additional source map families, two consecutive frames each"),Total,10);
    AddInfo(TEXT("Bounded original ISA versus actual C++ Field/Canvas composition; no FF28 sprite/HUD/cursor, full campaign, startup-heap history or RHI claim. Final clocks use the source-derived table verified in the frozen ISA run."));
    return !HasAnyErrors();
}
#endif
