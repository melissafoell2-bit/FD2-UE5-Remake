#if WITH_DEV_AUTOMATION_TESTS
#include "Fd2DosStory.h"
#include "Fd2DosAssets.h"
#include "Fd2DosDatabase.h"
#include "Fd2DosSourceRaster.h"
#include "Fd2DosSourceStartup.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Misc/SecureHash.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
namespace {
bool DialogueJson(const FString& P,TSharedPtr<FJsonObject>& O)
{FString S;return FFileHelper::LoadFileToString(S,*P)&&FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(S),O)&&O;}
FString DialogueSha(std::span<const uint8> B)
{FSHAHash H;FSHA1::HashBuffer(B.data(),B.size(),H.Hash);return H.ToString().ToLower();}
std::vector<uint8> DialogueVector(const TArray<uint8>& B){return {B.GetData(),B.GetData()+B.Num()};}
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFd2OriginalDialogueHeapTest,"Fd2.Dos.OriginalDialogueHeap",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FFd2OriginalDialogueHeapTest::RunTest(const FString&)
{
    const FString Root=FPaths::ProjectDir()/TEXT("Tests/Core/Fixtures/source-dialogue");
    FFd2DosAssets Assets;FString Error;TSharedPtr<FJsonObject> Fixture;
    if(!Assets.Load(FPaths::ProjectContentDir()/TEXT("Dos"),Error)||!DialogueJson(Root/TEXT("dialogue-source.json"),Fixture))
    {AddError(Error.IsEmpty()?TEXT("Original dialogue fixture absent"):Error);return false;}
    const auto Input=Fixture->GetObjectField(TEXT("actual_heap_input"));TArray<uint8> DS,Control;
    if(!FFileHelper::LoadFileToArray(DS,*(Root/TEXT("entry-object2.bin")))||
       !FFileHelper::LoadFileToArray(Control,*(Root/Input->GetStringField(TEXT("control_path")))))
    {AddError(TEXT("Actual13CF4 memory input absent"));return false;}
    const auto Word=[&](uint32 At){return uint32(DS[At])|(uint32(DS[At+1])<<8)|(uint32(DS[At+2])<<16)|(uint32(DS[At+3])<<24);};
    int32 Frames=0,Released=0;
    for(const auto& C:Fixture->GetArrayField(TEXT("cases")))
    {
        const auto Case=C->AsObject();FFd2DosStory Story;FFd2IndexedCanvas Frame;
        Story.Database=Assets.Data();Story.View.CurrentMap=32;Story.View.CursorCell={7,9};Story.View.CameraCell={4,5};
        Story.SourceExecutionSeconds=Case->GetNumberField(TEXT("start"));Story.DialogueOwnsVga=true;
        for(const uint32 Address:{0x3a81u,0x3c07u,0x3c0bu,0x3c0fu})Story.SetGlobal(Address,Word(Address));
        Story.SetGlobal(0x3c67,Case->GetBoolField(TEXT("top"))?0x728:0x9017);Story.SetGlobal(0x3ab9,3);Story.SetGlobal(0x3abd,4);
        fd2::SourceHeapInstall Install;Install.control=Input->GetIntegerField(TEXT("control_address"));
        Install.origin=TCHAR_TO_UTF8(*Assets.Data()->GetObjectField(TEXT("source_startup"))->GetStringField(TEXT("origin")));
        Install.regions.push_back({static_cast<uint32>(Input->GetIntegerField(TEXT("control_base"))),DialogueVector(Control),std::vector<uint8>(Control.Num(),1)});
        for(const auto& Row:Input->GetArrayField(TEXT("regions")))
        {
            const auto Region=Row->AsObject();TArray<uint8> Raw;
            if(!FFileHelper::LoadFileToArray(Raw,*(Root/Region->GetStringField(TEXT("path")))))return false;
            Install.regions.push_back({static_cast<uint32>(Region->GetNumberField(TEXT("address"))),DialogueVector(Raw),std::vector<uint8>(Raw.Num(),1)});
        }
        const auto Installed=fd2::SourceHeapVm::Install(Story.Vm,std::move(Install));
        if(!Installed.ok){AddError(UTF8_TO_TCHAR(Installed.message.c_str()));return false;}
        std::vector<uint8> Vga(64000);
        for(int32 Y=0;Y<200;++Y)for(int32 X=0;X<320;++X){const uint8 Value=(X*17+Y*29+(X^Y)*3)&255;Vga[Y*320+X]=Value;Frame.SourcePixel(X,Y,Value,true);}
        if(!Story.Vm.MapMemory(0xa0000,Vga,true).ok){AddError(TEXT("Declared VGA input failed"));return false;}
        Story.SetSourceFieldSurface(Assets,[&](FFd2IndexedCanvas& Out){Out=Frame;},{},[&](const FFd2IndexedCanvas& Out,int32){Frame=Out;});
        // Declared10432 leaf leaves the known multicolor VGA unchanged. Its
        // actual camera/field implementation is exercised by the startup test.
        Story.SetSourceMovementObservers([](double){},[](double){},[](double,bool,bool){});
        const auto& Expected=Case->GetArrayField(TEXT("frames"));int32 Index=0;
        const auto Check=[&]()
        {
            if(!Expected.IsValidIndex(Index)){AddError(TEXT("Extra original dialogue boundary"));return false;}
            const auto Row=Expected[Index++]->AsObject();Story.DrawSourceDialogueVga(Frame);
            TestEqual(TEXT("Original whole VGA at source wait/RET"),DialogueSha(std::span<const uint8>(Frame.Pixels().GetData(),Frame.Pixels().Num())),Row->GetStringField(TEXT("sha1")));
            TestTrue(TEXT("Original10ms boundaries"),FMath::Abs(Story.SourceExecutionSeconds-Case->GetNumberField(TEXT("start"))-Row->GetNumberField(TEXT("seconds")))<1.e-8);
            TestTrue(TEXT("No unknown VGA pixels are promoted"),std::all_of(Frame.SourceKnownMask().begin(),Frame.SourceKnownMask().end(),[](uint8 V){return V==1;}));
            ++Frames;return !HasAnyErrors();
        };
        const auto Finish=[&]()
        {
            if(!Check())return false;
            while(Story.SourceDialogueRunning())
            {Story.SourceExecutionSeconds+=.01;if(!Story.ResumeSourceDialogueProgram(Error)||!Check()){if(!Error.IsEmpty())AddError(Error);return false;}}
            return true;
        };
        if(!Story.StartSourceDialogueProgram(0x13cf4,{7,9,static_cast<uint32>(Case->GetIntegerField(TEXT("source_side")))},Error)||!Finish())
        {if(!Error.IsEmpty())AddError(Error);return false;}
        TestEqual(TEXT("Original opening boundaries"),Index,Case->GetIntegerField(TEXT("open_frame_count")));
        TArray<uint32> Buffers;
        for(int32 I=0;I<5;++I)
        {
            uint32 Pointer=0;if(!Story.ReadGlobal(0x3a18+I*4,Pointer)){AddError(TEXT("Missing actual buffer table"));return false;}
            Buffers.Add(Pointer);fd2::SourceHeapAllocation Live;fd2::SourceHeapRegion Raw;
            if(!fd2::SourceHeapVm::Allocation(Story.Vm,Pointer,Live).ok || !fd2::SourceHeapVm::Snapshot(Story.Vm,Pointer,26668,Raw).ok)return false;
            TestEqual(TEXT("Five real original malloc sizes"),Live.length,26668u);
            TestEqual(TEXT("Every actual captured payload/header"),DialogueSha(Raw.bytes),Case->GetArrayField(TEXT("buffers"))[I]->AsObject()->GetStringField(TEXT("sha1")));
        }
        if(!Story.StartSourceDialogueProgram(0x1428b,{0x3a18,static_cast<uint32>(Case->GetIntegerField(TEXT("source_side")))},Error)||!Finish())
        {if(!Error.IsEmpty())AddError(Error);return false;}
        for(const uint32 Pointer:Buffers){fd2::SourceHeapAllocation Live;
            TestFalse(TEXT("Original1428B actually frees each buffer"),fd2::SourceHeapVm::Allocation(Story.Vm,Pointer,Live).ok);
            TestTrue(TEXT("Released source payload remains physical memory"),fd2::SourceHeapVm::OwnsAddress(Story.Vm,Pointer,26668));++Released;}
        TestEqual(TEXT("Original frame count"),Index,Expected.Num());
        TestTrue(TEXT("Original close restores the complete entering VGA"),DialogueSha(std::span<const uint8>(Frame.Pixels().GetData(),Frame.Pixels().Num()))==DialogueSha(Vga));
    }
    TestEqual(TEXT("Four cases, all72 original frames"),Frames,72);TestEqual(TEXT("Four complete five-buffer frees"),Released,20);
    AddInfo(TEXT("Actual first-dialogue DOS heap input, unchanged strict OS provider; source upper/lower/focus/no-focus rasters and10ms boundaries. Full B0 integration is a separate test."));
    return !HasAnyErrors();
}
#endif
