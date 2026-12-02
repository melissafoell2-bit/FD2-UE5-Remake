#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "Misc/Paths.h"
#include "Misc/FileHelper.h"
#include "Serialization/JsonSerializer.h"
#include "Fd2DosField.h"
#include "Fd2DosDatabase.h"
#include "Fd2DosAssets.h"
#include "Fd2SourceRuntime.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFd2OriginalFieldRenderTest,"Fd2.Dos.OriginalFieldWalkingAndForeground",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FFd2OriginalFieldRenderTest::RunTest(const FString&)
{
    const FString Root=FPaths::ProjectDir()/TEXT("work/field-render38");
    FFd2DosAssets Assets;FString Error,Text;TSharedPtr<FJsonObject> Fixture;
    if(!Assets.Load(FPaths::ProjectContentDir()/TEXT("Dos"),Error)||
       !FFileHelper::LoadFileToString(Text,*(Root/TEXT("source-fixture.json")))||
       !FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text),Fixture)||!Fixture)
    {AddError(Error.IsEmpty()?TEXT("Missing original Field38 fixture"):Error);return false;}
    fd2::Database Data;fd2::SourceRuntimeData SourceData;
    if(!FFd2DosDatabase::Build(Assets.Data(),Data,Error)||!FFd2DosDatabase::BuildSourceRuntimeData(Assets.Data(),Data,SourceData,Error))
    {AddError(Error);return false;}
    const auto Load=[&](const TSharedPtr<FJsonObject>& Row,const TCHAR* Key,TArray<uint8>& Bytes)
    {
        const auto O=Row->GetObjectField(Key);
        return FFileHelper::LoadFileToArray(Bytes,*(Root/O->GetStringField(TEXT("path"))))&&Bytes.Num()==O->GetIntegerField(TEXT("bytes"));
    };
    fd2::Game Game;fd2::SourceRuntimeContext Context;
    if(!Game.LoadDatabase(Data)||!Context.Configure(Game,SourceData)){AddError(TEXT("Field38 clock fixture initialization failed"));return false;}
    int32 Total=0,Walking=0,Foreground=0;
    for(const TCHAR* Kind:{TEXT("walking"),TEXT("foreground")})for(const auto& Value:Fixture->GetArrayField(Kind))
    {
        const bool IsWalking=FCString::Strcmp(Kind,TEXT("walking"))==0;
        const auto Row=Value->AsObject();const FString Name=Row->GetStringField(TEXT("name"));
        const int32 MapId=Row->GetIntegerField(TEXT("map"));
        const auto Resource=Fixture->GetObjectField(TEXT("resources"))->GetObjectField(FString::FromInt(MapId));
        TArray<uint8> Before,Expected,Viewport,Globals,Units,Cells,Controls,Lookup,Background;
        if(!Load(Row,TEXT("before"),Before)||!Load(Row,TEXT("after"),Expected)||!Load(Row,TEXT("viewport"),Viewport)||
           !Load(Row,TEXT("globals"),Globals)||!Load(Row,TEXT("units"),Units)||
           !Load(Row->HasField(TEXT("cells"))?Row:Resource,TEXT("cells"),Cells)||
           !Load(Resource,TEXT("controls"),Controls)||!Load(Resource,TEXT("lookup"),Lookup)||!Load(Resource,TEXT("background"),Background))
        {AddError(Name+TEXT(": fixture payload is missing/truncated"));return false;}
        const auto Raw=[&](uint32 Address,unsigned Width)
        {uint32 Out=0;for(unsigned I=0;I<Width;++I)Out|=uint32(Globals[Address+I])<<(8*I);return Out;};
        static constexpr uint32 Clocks[]={0x3c0b,0x3c07,0x3c0f,0x3a00,0x3a40,0x3a08,0x3a04,0x39f8,0x39fc,0x39f4,0x3c1f};
        for(uint32 Address:Clocks)Context.BindGlobal(Address,4,Raw(Address,4));
        TArray<FIntPoint> CellReads;
        const auto Scalar=[&](uint32 Address,unsigned Width,uint32& Out,FString& Why)
        {
            if(Width!=1&&Width!=2&&Width!=4){Why=TEXT("Invalid source scalar width");return false;}
            const TArray<uint8>* Plane=nullptr;uint32 Offset=0;
            if(uint64(Address)+Width<=uint64(Globals.Num())){Plane=&Globals;Offset=Address;}
            else
            {
                struct FSpan{uint32 Base;const TArray<uint8>* Bytes;};
                const FSpan Spans[]={{0x400000,&Background},{0x580000,&Cells},{0x590000,&Controls},{0x5a0000,&Lookup},{0x5b0000,&Units}};
                for(const auto& Span:Spans)if(Address>=Span.Base&&uint64(Address)+Width<=uint64(Span.Base)+Span.Bytes->Num())
                {Plane=Span.Bytes;Offset=Address-Span.Base;break;}
            }
            if(!Plane){Why=FString::Printf(TEXT("Fixture source read0x%x/%u is outside declared bytes"),Address,Width);return false;}
            Out=0;
            for(unsigned I=0;I<Width;++I)
            {
                uint32 Byte=(*Plane)[Offset+I];
                if(Plane==&Globals)for(uint32 Start:Clocks)if(Address+I>=Start&&Address+I<Start+4)
                {if(!Context.ReadGlobal(Address+I,1,Byte).ok){Why=TEXT("Bound source clock disappeared");return false;}break;}
                Out|=Byte<<(8*I);
            }
            if(!IsWalking&&Width==2&&Address>=0x580004&&uint64(Address)+Width<=0x580000ull+Cells.Num())
            {const int32 Index=(Address-0x580004)/4,MapWidth=Raw(0x3ac1,4);CellReads.Emplace(Index%MapWidth,Index/MapWidth);}
            return true;
        };
        FFd2DosField Field;Field.Initialize(Assets.Data());Field.SetSourceContext(&Context);Field.SetSourceMemoryReader(Scalar);
        FFd2SourceBackgroundHost Host;
        Host.ReadMasked=[&](uint32 Global,int64 Offset,int32 Count,TArray<uint8>& Bytes,TArray<uint8>& Known,FString& Why)
        {
            uint32 Pointer=0;if(!Scalar(Global,4,Pointer,Why))return false;
            Bytes.Reset();Known.Init(1,Count);
            for(int32 I=0;I<Count;++I){uint32 Byte=0;if(!Scalar(static_cast<uint32>(int64(Pointer)+Offset+I),1,Byte,Why))return false;Bytes.Add(Byte);}return true;
        };
        Host.CopyWords=[](uint32,int64,uint32,int64,int32,FString& Why){Why=TEXT("Unexpected wave call in original walking fixtures");return false;};
        Host.Rotate=[](FString& Why){Why=TEXT("Unexpected rotation call in original walking fixtures");return false;};
        Field.SetSourceBackgroundHost(MoveTemp(Host));
        FFd2IndexedCanvas Canvas;Canvas.Clear(77);const TArray<uint8> PriorDisplay=Canvas.Pixels();TArray<uint8> Known;Known.Init(1,Before.Num());
        const int32 ViewportOffset=Row->GetIntegerField(TEXT("viewport_offset"));
        if(!Canvas.BeginSourceSurface(Before,Known,456,336,int64(ViewportOffset)-4-4*456))
        {AddError(Name+TEXT(": unable to enter actual456x336 surface"));return false;}
        const auto& CameraValue=Row->GetArrayField(TEXT("view_camera"));const FIntPoint Camera(CameraValue[0]->AsNumber(),CameraValue[1]->AsNumber());
        if(IsWalking)
        {
            const auto& C=Row->GetArrayField(TEXT("source_camera"));const auto& S=Row->GetArrayField(TEXT("background_step"));const auto& Size=Row->GetArrayField(TEXT("tile_count"));
            const FFd2SourceFieldCoordinates Coordinates{FIntPoint(C[0]->AsNumber(),C[1]->AsNumber()),FIntPoint(S[0]->AsNumber(),S[1]->AsNumber()),FIntPoint(Size[0]->AsNumber(),Size[1]->AsNumber())};
            const double Seconds=(Row->GetNumberField(TEXT("tick"))+.125)*(65536./1193182.);
            if(!Field.DrawBase(MapId,Camera,Seconds,Assets,Canvas,FIntPoint::ZeroValue,192,&Error,&Coordinates)||
               !Field.DrawForeground(MapId,Camera,Seconds,Assets,Canvas,192,&Error))
            {AddError(Name+TEXT(": ")+Error);return false;}
            ++Walking;
        }
        else
        {
            if(!Field.DrawForeground(MapId,Camera,0.,Assets,Canvas,192,&Error)){AddError(Name+TEXT(": ")+Error);return false;}
            TArray<FIntPoint> ExpectedCalls;
            for(const auto& Point:Row->GetArrayField(TEXT("stamp_calls")))
            {const auto& A=Point->AsArray();ExpectedCalls.Emplace(A[0]->AsNumber(),A[1]->AsNumber());}
            TestTrue(Name+TEXT(" exact10134 cell order without whole-viewport scan"),CellReads==ExpectedCalls);++Foreground;
        }
        //Physical writes beyond the visible rectangle must survive. Black
        //display clipping is deferred until the complete source surface ends.
        Field.ClipViewport(Canvas);
        TestTrue(Name+TEXT(" all153216 original backing bytes"),Canvas.Pixels()==Expected);
        TestTrue(Name+TEXT(" complete initialized mask retained"),Canvas.SourceKnownMask()==Known);
        TArray<uint8> ActualViewport;
        for(int32 Y=0;Y<192;++Y)ActualViewport.Append(Canvas.Pixels().GetData()+ViewportOffset+Y*456,312);
        TestTrue(Name+TEXT(" all59904 original VGA copy bytes"),ActualViewport==Viewport);
        Canvas.EndSourceSurface();TestTrue(Name+TEXT(" ending source scope preserves prior display until source copy"),Canvas.Pixels()==PriorDisplay);
        ++Total;
    }
    TestEqual(TEXT("All original walking phases"),Walking,48);
    TestEqual(TEXT("All original actor foreground branches"),Foreground,10);
    TestEqual(TEXT("Bounded original raster execution cases"),Total,58);
    return true;
}
#endif
