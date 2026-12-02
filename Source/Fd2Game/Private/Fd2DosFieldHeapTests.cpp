#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "Misc/Paths.h"
#include "Misc/FileHelper.h"
#include "Serialization/JsonSerializer.h"
#include "Fd2DosField.h"
#include "Fd2DosDatabase.h"
#include "Fd2DosAssets.h"
#include "Fd2ScriptVm.h"
#include "Fd2SourceRuntime.h"
#include <algorithm>

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFd2OriginalFieldHeapTest,"Fd2.Dos.OriginalFieldSharedBackground",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FFd2OriginalFieldHeapTest::RunTest(const FString&)
{
    const FString Root=FPaths::ProjectDir()/TEXT("work/field-heap37");
    FFd2DosAssets Assets;FString Error,Text;TSharedPtr<FJsonObject> Fixture;
    if(!Assets.Load(FPaths::ProjectContentDir()/TEXT("Dos"),Error) ||
       !FFileHelper::LoadFileToString(Text,*(Root/TEXT("source-fixture.json"))) ||
       !FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text),Fixture) || !Fixture)
    {AddError(Error.IsEmpty()?TEXT("Missing original field heap fixture"):Error);return false;}
    fd2::Database Data;fd2::SourceRuntimeData SourceData;fd2::Game Game;fd2::SourceRuntimeContext Context;
    if(!FFd2DosDatabase::Build(Assets.Data(),Data,Error) || !FFd2DosDatabase::BuildSourceRuntimeData(Assets.Data(),Data,SourceData,Error) ||
       !Game.LoadDatabase(Data) || !Context.Configure(Game,SourceData))
    {AddError(Error.IsEmpty()?TEXT("Unable to bind source background clocks"):Error);return false;}
    auto RasterData=MakeShared<FJsonObject>();RasterData->Values=Assets.Data()->Values;TArray<TSharedPtr<FJsonValue>> Maps;
    for(const auto& Value:Assets.Data()->GetArrayField(TEXT("maps")))
    {
        auto M=MakeShared<FJsonObject>();M->Values=Value->AsObject()->Values;
        M->SetNumberField(TEXT("width"),0);M->SetNumberField(TEXT("height"),0);Maps.Add(MakeShared<FJsonValueObject>(M));
    }
    RasterData->SetArrayField(TEXT("maps"),Maps);
    FFd2DosField Field;Field.Initialize(RasterData);Field.SetSourceContext(&Context);
    const auto Load=[&](const TSharedPtr<FJsonObject>& Row,const TCHAR* Key,TArray<uint8>& Bytes)
    {
        const auto O=Row->GetObjectField(Key);
        return FFileHelper::LoadFileToArray(Bytes,*(Root/O->GetStringField(TEXT("path")))) && Bytes.Num()==O->GetIntegerField(TEXT("bytes"));
    };
    int32 Cases=0;
    for(const auto& Value:Fixture->GetArrayField(TEXT("cases")))
    {
        const auto Row=Value->AsObject();const FString Name=Row->GetStringField(TEXT("name"));
        TArray<uint8> Input,Known,Expected,ExpectedKnown,Viewport,ViewportKnown;
        if(!Load(Row,TEXT("input"),Input)||!Load(Row,TEXT("input_known"),Known)||
           !Load(Row,TEXT("output"),Expected)||!Load(Row,TEXT("output_known"),ExpectedKnown)||
           !Load(Row,TEXT("viewport"),Viewport)||!Load(Row,TEXT("viewport_known"),ViewportKnown))
        {AddError(Name+TEXT(": fixture binary is absent/truncated"));return false;}
        fd2::ScriptVm Machine;const uint32 Base=Row->GetIntegerField(TEXT("arena_base"));
        if(!Machine.LoadPrograms({{"controlled-field-heap37",1,{{1,1,"ret",""}}}},"field-heap37-fixture") ||
           !Machine.MapMemoryKnown(Base,std::vector<uint8>(Input.GetData(),Input.GetData()+Input.Num()),std::vector<uint8>(Known.GetData(),Known.GetData()+Known.Num()),true) ||
           !Machine.MapUninitialized(0xb00000,64000,true))
        {AddError(TEXT("Unable to bind controlled original arena bytes and mask"));return false;}
        for(const auto& Pair:Row->GetObjectField(TEXT("initial_globals"))->Values)
        {
            const uint32 Address=FCString::Strtoui64(*Pair.Key,nullptr,16);
            Context.BindGlobal(Address,Address==0x3a40||Address==0x3a04?1:4,static_cast<uint32>(Pair.Value->AsNumber()));
        }
        Context.BindGlobal(0x3aff,4,Row->GetIntegerField(TEXT("background_pointer")));
        Context.BindGlobal(0x3b03,4,Row->GetIntegerField(TEXT("wave_pointer")));
        Context.BindGlobal(0x1a10,1,Row->GetIntegerField(TEXT("speed")));
        //The backing store is the actual ScriptVm. Host callbacks isolate Field
        //from allocation policy. Rotation replays the original captured34E64
        //copy boundaries; allocator correctness is owned by SourceHeap tests.
        const auto Snapshot=[&](uint32 Address,int32 Length,TArray<uint8>& Bytes,TArray<uint8>& Mask,FString& Why)
        {
            for(const auto& Region:Machine.State().memory)
                if(Address>=Region.address && static_cast<uint64>(Address)+Length<=static_cast<uint64>(Region.address)+Region.bytes.size())
                {
                    const uint32 At=Address-Region.address;Bytes.Reset();Mask.Reset();
                    Bytes.Append(Region.bytes.data()+At,Length);Mask.Append(Region.initialized.data()+At,Length);return true;
                }
            Why=TEXT("Fixture span is outside its declared source arena");return false;
        };
        const auto Resolve=[&](uint32 Global,int64 Offset,uint32& Address,FString& Why)
        {
            uint32 Pointer=0;if(!Context.ReadGlobal(Global,4,Pointer).ok || !Pointer ||
               static_cast<int64>(Pointer)+Offset<0 || static_cast<uint64>(static_cast<int64>(Pointer)+Offset)>MAX_uint32)
            {Why=TEXT("Source background pointer is unbound");return false;}
            Address=static_cast<uint32>(static_cast<int64>(Pointer)+Offset);return true;
        };
        const auto Copy=[&](uint32 Destination,uint32 Source,int32 Length,FString& Why)
        {
            TArray<uint8> Bytes,Mask;if(!Snapshot(Source,Length,Bytes,Mask,Why))return false;
            const auto R=Machine.WriteMemoryKnown(Destination,std::span<const uint8>(Bytes.GetData(),Bytes.Num()),std::span<const uint8>(Mask.GetData(),Mask.Num()));
            if(!R.ok)Why=UTF8_TO_TCHAR(R.message.c_str());return R.ok;
        };
        int32 Words=0,Rotations=0;
        FFd2SourceBackgroundHost Host;
        Host.ReadMasked=[&](uint32 Global,int64 Offset,int32 Length,TArray<uint8>& Bytes,TArray<uint8>& Mask,FString& Why)
        {uint32 Address=0;return Resolve(Global,Offset,Address,Why)&&Snapshot(Address,Length,Bytes,Mask,Why);};
        Host.CopyWords=[&](uint32 From,int64 FromOffset,uint32 To,int64 ToOffset,int32 Count,FString& Why)
        {
            uint32 Source=0,Destination=0;
            if(!Resolve(From,FromOffset,Source,Why)||!Resolve(To,ToOffset,Destination,Why))return false;
            //REP MOVSD performs each forward source read after preceding writes.
            const bool Overlap=Source<static_cast<uint64>(Destination)+Count*4 && Destination<static_cast<uint64>(Source)+Count*4;
            if(!Overlap){if(!Copy(Destination,Source,Count*4,Why))return false;}
            else for(int32 I=0;I<Count;++I)if(!Copy(Destination+I*4,Source+I*4,4,Why))return false;
            Words+=Count;return true;
        };
        Host.Rotate=[&](FString& Why)
        {
            ++Rotations;
            for(const auto& CopyValue:Row->GetArrayField(TEXT("rotation_copy_trace")))
            {const auto& A=CopyValue->AsArray();if(!Copy(A[0]->AsNumber(),A[1]->AsNumber(),A[2]->AsNumber(),Why))return false;}
            return true;
        };
        Field.SetSourceBackgroundHost(MoveTemp(Host));
        //Revision deliberately remains1, including external same-tick writes.
        const int32 Resource=Row->GetIntegerField(TEXT("resource"));Field.SetBackgroundResource(Resource,1);
        Field.SetBackgroundAlgorithmMap(Row->GetIntegerField(TEXT("algorithm")));Field.SetBackgroundScrollSpeed(Row->GetIntegerField(TEXT("speed")));
        const auto& C=Row->GetArrayField(TEXT("camera"));const auto& S=Row->GetArrayField(TEXT("scroll"));
        const FIntPoint Scroll(S[0]->AsNumber(),S[1]->AsNumber());const FIntPoint Camera=FIntPoint(C[0]->AsNumber(),C[1]->AsNumber())*24+Scroll;
        const double Seconds=(Row->GetNumberField(TEXT("tick"))+.125)*(65536./1193182.);
        FFd2IndexedCanvas Canvas;Canvas.BeginSourceTracking();
        for(int32 Y=0;Y<200;++Y)for(int32 X=0;X<320;++X)Canvas.SourcePixel(X,Y,37,true);
        if(!Field.DrawBase(Resource,Camera,Seconds,Assets,Canvas,Scroll,192,&Error)){AddError(Name+TEXT(": ")+Error);return false;}
        TArray<uint8> Actual,ActualKnown;
        if(!Snapshot(Base,Input.Num(),Actual,ActualKnown,Error)){AddError(Error);return false;}
        TestTrue(Name+TEXT(" complete original arena bytes"),Actual==Expected);
        TestTrue(Name+TEXT(" complete propagated known mask"),ActualKnown==ExpectedKnown);
        TArray<uint8> Visible,VisibleKnown;
        for(int32 Y=0;Y<192;++Y){Visible.Append(Canvas.Pixels().GetData()+(Y+4)*320+4,312);VisibleKnown.Append(Canvas.SourceKnownMask().GetData()+(Y+4)*320+4,312);}
        TestTrue(Name+TEXT(" all59904 original viewport bytes"),Visible==Viewport);
        TestTrue(Name+TEXT(" viewport unknown overwrites prior known"),VisibleKnown==ViewportKnown);
        TestEqual(Name+TEXT(" exact original REP words"),Words,Row->GetIntegerField(TEXT("copy_words")));
        TestEqual(Name+TEXT(" exact original rotation calls"),Rotations,Row->GetIntegerField(TEXT("rotations")));
        for(const auto& Pair:Row->GetObjectField(TEXT("final_globals"))->Values)
        {
            const uint32 Address=FCString::Strtoui64(*Pair.Key,nullptr,16);uint32 ActualClock=0;
            if(!Context.ReadGlobal(Address,Address==0x3a40||Address==0x3a04?1:4,ActualClock).ok){AddError(TEXT("Clock read failed"));return false;}
            TestEqual(Name+TEXT(" DS")+Pair.Key,ActualClock,static_cast<uint32>(Pair.Value->AsNumber()));
        }
        //A missing physical span is never replaced by Assets.Image or zeros.
        Context.BindGlobal(0x3aff,4,0);Context.BindGlobal(0x3b03,4,0);Error.Reset();
        TestFalse(Name+TEXT(" unbound shared pointer is explicit failure"),Field.DrawBase(Resource,Camera,Seconds,Assets,Canvas,Scroll,192,&Error));
        TestFalse(Name+TEXT(" shared failure has a diagnostic"),Error.IsEmpty());++Cases;
    }
    TestEqual(TEXT("All bounded original background observations"),Cases,10);
    return true;
}
#endif
