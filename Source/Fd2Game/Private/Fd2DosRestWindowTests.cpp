#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Misc/Compression.h"
#include "Misc/Crc.h"
#include "Serialization/JsonSerializer.h"
#include "Fd2DosRestWindow.h"
#include "Fd2SourceHeapVm.h"
#include "Fd2DosSourceRaster.h"
namespace {
TArray<uint8> WindowBlob(const FString& Root,const TSharedPtr<FJsonObject>& O)
{
    TArray<uint8> Z,B;if(!FFileHelper::LoadFileToArray(Z,*(Root/O->GetStringField(TEXT("path")))))return B;
    B.SetNumUninitialized(O->GetIntegerField(TEXT("bytes")));
    if(!FCompression::UncompressMemory(NAME_Zlib,B.GetData(),B.Num(),Z.GetData(),Z.Num()))B.Empty();return B;
}
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFd2OriginalRestWindowTest,"Fd2.Dos.OriginalRestWindow",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FFd2OriginalRestWindowTest::RunTest(const FString&)
{
    const FString Root=FPaths::ProjectDir()/TEXT("Tests/Core/Fixtures/source-menu43");FString Text,Error;TSharedPtr<FJsonObject> Fixture;
    if(!FFileHelper::LoadFileToString(Text,*(Root/TEXT("window-source.json")))||!FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text),Fixture))
    {AddError(TEXT("Original window proof is absent"));return false;}
    TArray<uint8> Object2;if(!FFileHelper::LoadFileToArray(Object2,*(FPaths::ProjectContentDir()/TEXT("Dos/source_chunks/exe_object2.bin")))||Object2.Num()!=0x4000)return false;
    for(const auto& CaseValue:Fixture->GetArrayField(TEXT("cases")))
    {
        const auto Case=CaseValue->AsObject(),Input=Case->GetObjectField(TEXT("input"));fd2::ScriptVm Vm;FFd2DosRestWindow Window;FFd2RestWindowHost Host;TMap<uint32,uint32> Globals;
        for(const auto& Pair:Input->GetObjectField(TEXT("globals"))->Values)Globals.Add(FCString::Strtoui64(*Pair.Key,nullptr,0),Pair.Value->AsNumber());
        const auto Bytes=WindowBlob(Root,Input->GetObjectField(TEXT("vga"))),O5=WindowBlob(Root,Input->GetObjectField(TEXT("o5"))),Dato=WindowBlob(Root,Input->GetObjectField(TEXT("dato"))),Full=WindowBlob(Root,Input->GetObjectField(TEXT("full_field")));
        if(Bytes.Num()!=64000||Full.Num()!=59904||O5.IsEmpty()||Dato.IsEmpty())return false;
        if(!Vm.MapMemory(0xa0000,std::vector<uint8>(Bytes.GetData(),Bytes.GetData()+Bytes.Num()),true).ok||
           !Vm.MapMemory(Globals[0x3a81],std::vector<uint8>(O5.GetData(),O5.GetData()+O5.Num()),false).ok)return false;
        uint32 Next=Input->GetIntegerField(TEXT("first_allocation"));int32 AllocationIndex=0,FrameIndex=0,FreeIndex=0,FullCount=0;
        bool Matches=true;
        Host.ReadSource=[&](uint32 A,unsigned Width,uint32& V,FString& Why){
            if(const uint32* Found=Globals.Find(A)){V=*Found;return true;}
            if(uint64(A)+Width<=uint64(Object2.Num())){V=0;for(unsigned I=0;I<Width;++I)V|=uint32(Object2[A+I])<<(I*8);return true;}
            Why=TEXT("Window original source input was not declared");return false;};
        Host.WriteSource=[&](uint32 A,unsigned W,uint32 V,FString& Why){if(W!=4){Why=TEXT("Unexpected system-window source write width");return false;}Globals.Add(A,V);return true;};
        Host.Allocate=[&](uint32 N,uint32& A,FString& Why){
            const auto& Alloc=Case->GetArrayField(TEXT("allocations"));if(!Alloc.IsValidIndex(AllocationIndex)){Why=TEXT("Unexpected original allocation");return false;}
            const auto Expected=Alloc[AllocationIndex++]->AsObject();A=Next;Next+=(N+4095)&~4095u;
            if(A!=static_cast<uint32>(Expected->GetIntegerField(TEXT("address")))||N!=static_cast<uint32>(Expected->GetIntegerField(TEXT("length")))){Why=TEXT("Original allocation order mismatch");return false;}
            std::vector<uint8> Payload(N),Known(N,0);for(uint32 I=0;I<N;++I)Payload[I]=(I*17+0xa3)&255;
            const auto M=Vm.MapMemoryKnown(A,std::move(Payload),std::move(Known),true);if(!M.ok)Why=UTF8_TO_TCHAR(M.message.c_str());return M.ok;};
        Host.LoadPortrait=[&](uint32 Previous,int32 Portrait,uint32& A,FString& Why){
            if(Previous||Portrait!=Input->GetIntegerField(TEXT("portrait"))||!Host.Allocate(Dato.Num(),A,Why))return false;
            return Vm.WriteMemoryKnown(A,std::span<const uint8>(Dato.GetData(),Dato.Num())).ok;};
        Host.Release=[&](uint32 A,FString& Why){
            const auto& Events=Case->GetArrayField(TEXT("events"));if(!Events.IsValidIndex(FreeIndex)||Events[FreeIndex++]->AsObject()->GetIntegerField(TEXT("address"))!=A){Why=TEXT("Original three-buffer free order mismatch");return false;}
            // Readback keeps released bytes for source comparison; the actual
            // production host alone calls SourceHeapVm::Release.
            return true;};
        auto Compare=[&](uint32 Pc,double At,FString& Why){
            const auto& Frames=Case->GetArrayField(TEXT("frames"));if(!Frames.IsValidIndex(FrameIndex)){Why=TEXT("Unexpected source VGA copy");return false;}
            const auto Expected=Frames[FrameIndex++]->AsObject();
            if(Pc!=static_cast<uint32>(Expected->GetIntegerField(TEXT("pc")))||FMath::Abs(At-Expected->GetNumberField(TEXT("time")))>1.e-9){Why=TEXT("Original window copy PC/time mismatch");return false;}
            const auto CompareBytes=[&](uint32 A,const TSharedPtr<FJsonObject>& Blob){
                const auto ExpectedBytes=WindowBlob(Root,Blob);fd2::VmMemoryRegion Actual;
                return FFd2DosSourceRaster::CaptureMemory(Vm,A,ExpectedBytes.Num(),Actual,Why)&&std::equal(Actual.bytes.begin(),Actual.bytes.end(),ExpectedBytes.GetData());};
            Matches&=CompareBytes(0xa0000,Expected->GetObjectField(TEXT("vga")));
            for(const auto& Pair:Expected->GetObjectField(TEXT("buffers"))->Values){const uint32 G=FCString::Strtoui64(*Pair.Key,nullptr,0);Matches&=CompareBytes(Globals[G],Pair.Value->AsObject());}
            if(!Matches){Why=TEXT("Original complete VGA/window buffer differs");return false;}return true;};
        Host.CopyObserver=Compare;
        Host.DrawFull=[&](double At,FString& Why){++FullCount;for(int32 Y=0;Y<192;++Y)if(!Vm.WriteMemoryKnown(0xa0504+Y*320,std::span<const uint8>(Full.GetData()+Y*312,312)).ok)return false;return Compare(0xf3f4,At,Why);};
        const double Start=Input->GetNumberField(TEXT("seconds"));if(!Window.Begin(Vm,Input->GetIntegerField(TEXT("portrait")),Start,Host,Error)||!Window.Close(Start,Error)){AddError(Error);return false;}
        if(!TestEqual(TEXT("source6 opening/5 closing/restore/full copies"),FrameIndex,13)||!TestEqual(TEXT("three original releases"),FreeIndex,3)||
           !TestEqual(TEXT("one original closingF3F4"),FullCount,1)||!TestEqual(TEXT("three buffers and DATO allocation"),AllocationIndex,4)||
           !TestFalse(TEXT("original window closes"),Window.Active()))return false;
    }
    return true;
}
#endif
