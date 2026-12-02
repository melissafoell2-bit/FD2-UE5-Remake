#if WITH_DEV_AUTOMATION_TESTS
#include "Fd2DosPhaseRaster.h"
#include "Fd2DosSourceRaster.h"
#include "Misc/AutomationTest.h"
#include "Misc/Compression.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Serialization/JsonSerializer.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFd2OriginalPhaseRasterTest,"Fd2.Dos.OriginalPhaseRaster",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FFd2OriginalPhaseRasterTest::RunTest(const FString&)
{
    const FString Root=FPaths::ProjectDir()/TEXT("Tests/Core/Fixtures/phase-raster42");
    FString Json,Error;TSharedPtr<FJsonObject> Document;
    if(!FFileHelper::LoadFileToString(Json,*(Root/TEXT("phase-source.json"))) || !FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Json),Document))
    {AddError(TEXT("Missing independent original phase raster fixture"));return false;}
    TMap<FString,TSharedPtr<TArray<uint8>>> Cache;
    const auto Load=[&](const TSharedPtr<FJsonObject>& Descriptor)->const TArray<uint8>*
    {
        const FString Path=Descriptor->GetStringField(TEXT("path"));
        if(const auto* Found=Cache.Find(Path))return Found->Get();
        TArray<uint8> Compressed;if(!FFileHelper::LoadFileToArray(Compressed,*(Root/Path)))
        {AddError(TEXT("Missing original phase input/output blob: ")+Path);return nullptr;}
        TSharedPtr<TArray<uint8>> Bytes=MakeShared<TArray<uint8>>();Bytes->SetNumUninitialized(Descriptor->GetIntegerField(TEXT("bytes")));
        if(!FCompression::UncompressMemory(NAME_Zlib,Bytes->GetData(),Bytes->Num(),Compressed.GetData(),Compressed.Num()))
        {AddError(TEXT("Invalid compressed phase blob: ")+Path);return nullptr;}
        Cache.Add(Path,Bytes);return Bytes.Get();
    };
    const auto Vector=[](const TArray<uint8>& Bytes){return std::vector<uint8>(Bytes.GetData(),Bytes.GetData()+Bytes.Num());};
    int32 Compared=0;
    for(const auto& CaseValue:Document->GetArrayField(TEXT("cases")))
    {
        const auto Case=CaseValue->AsObject(),Input=Case->GetObjectField(TEXT("input"));
        const auto* InitialVga=Load(Input->GetObjectField(TEXT("vga")));
        const auto* InitialField=Load(Input->GetObjectField(TEXT("field")));
        const auto* InitialDac=Load(Input->GetObjectField(TEXT("dac")));
        const auto* Palette=Load(Input->GetObjectField(TEXT("palette_base")));
        const auto* Ui=Load(Input->GetObjectField(TEXT("ui5")));
        if(!InitialVga || !InitialField || !InitialDac || !Palette || !Ui)return false;
        for(const double Delta:{1./240.,.25})
        {
            fd2::ScriptVm Vm;FFd2IndexedCanvas Screen;FFd2DosPhaseRaster Phase;
            constexpr uint32 Field=FFd2DosSourceRaster::FieldBackingBase,UiBase=0x11000000,PaletteBase=0x12000000,Vga=0xa0000;
            const bool Opaque=Delta==.25; // same bytes, deliberately withheld provenance for raw transport
            std::vector<uint8> FieldKnown(InitialField->Num(),1),VgaKnown(InitialVga->Num(),1);
            constexpr uint32 OutsideCapture=0x8088+82*456-15;
            if(Opaque){FieldKnown[0]=FieldKnown[1]=FieldKnown[OutsideCapture]=FieldKnown.back()=0;VgaKnown[0]=VgaKnown[1]=0;}
            if(!Vm.MapMemoryKnown(Field,Vector(*InitialField),FieldKnown,true).ok || !Vm.MapMemoryKnown(Vga,Vector(*InitialVga),VgaKnown,true).ok ||
               !Vm.MapMemory(UiBase,Vector(*Ui),false).ok || !Vm.MapMemory(PaletteBase,Vector(*Palette),false).ok ||
               !Vm.MapUninitialized(0x8027b4,4,true).ok){AddError(TEXT("Independent phase input could not be mapped"));return false;}
            TArray<FColor> Colors;for(int32 I=0;I<256;++I)Colors.Emplace((*InitialDac)[3*I]<<2,(*InitialDac)[3*I+1]<<2,(*InitialDac)[3*I+2]<<2,255);
            Screen.SetPalette(Colors);
            // Context-owned globals are intentionally absent from VM memory.
            // The external renderer must use the explicit semantic callback.
            TMap<uint32,uint32> Globals{{0x3a49,Field},{0x3a81,UiBase},{0x3a65,PaletteBase},
                {0x3bef,static_cast<uint32>(Input->GetIntegerField(TEXT("turn")))},{0x3a2c,0},{0x1a83,1},{0x3ae9,123}};
            uint32 Probe=0;if(!TestFalse(TEXT("External phase globals are not copied into physical VM"),Vm.ReadMemory(0x3a81,4,Probe)))return false;
            bool Equal=true;int32 CaptureIndex=0,EventIndex=0,WaitIndex=0,PaletteWrites=0,Flushes=0,Resets=0;
            const auto& Expected=Case->GetArrayField(TEXT("captures"));
            const auto& Events=Case->GetArrayField(TEXT("events"));
            const auto& Waits=Case->GetArrayField(TEXT("waits"));
            const auto ReadSpan=[&](uint32 Address,uint32 Length,std::vector<uint8>& Bytes,std::vector<uint8>* Known=nullptr)
            {
                for(const auto& Region:Vm.State().memory)if(Address>=Region.address && uint64(Address)+Length<=uint64(Region.address)+Region.bytes.size())
                {
                    const uint32 Offset=Address-Region.address;Bytes.assign(Region.bytes.begin()+Offset,Region.bytes.begin()+Offset+Length);
                    if(Known)Known->assign(Region.initialized.begin()+Offset,Region.initialized.begin()+Offset+Length);return true;
                }
                AddError(TEXT("Missing actual phase physical span"));return false;
            };
            const auto Compare=[&](const TCHAR* Name,const TSharedPtr<FJsonObject>& Record,const std::vector<uint8>& Actual)
            {
                const auto* Bytes=Load(Record->GetObjectField(Name));
                return Bytes && TestTrue(FString::Printf(TEXT("Phase%s turn%d dt%.6f write%d complete%s bytes"),
                    *Input->GetStringField(TEXT("side")),Input->GetIntegerField(TEXT("turn")),Delta,CaptureIndex,Name),Actual==Vector(*Bytes));
            };
            Phase.SetFrameObserver([&](const TCHAR* Kind,uint32 Pc,double Seconds,const FFd2IndexedCanvas& Frame)
            {
                if(!Equal)return;if(!Expected.IsValidIndex(CaptureIndex)){AddError(TEXT("Unexpected extra original phase write"));Equal=false;return;}
                const auto Record=Expected[CaptureIndex]->AsObject();
                Equal&=TestEqual(TEXT("Original phase write kind"),FString(Kind),Record->GetStringField(TEXT("kind")));
                Equal&=TestEqual(TEXT("Original phase write sourcePC"),Pc,static_cast<uint32>(Record->GetNumberField(TEXT("pc"))));
                Equal&=TestTrue(TEXT("Original phase exact write time"),FMath::Abs(Seconds-Record->GetNumberField(TEXT("time")))<1.e-8);
                std::vector<uint8> Physical,VgaBytes;
                Equal&=ReadSpan(Field,153216,Physical)&&ReadSpan(Vga,64000,VgaBytes);
                if(Equal)Equal&=Compare(TEXT("field"),Record,Physical)&&Compare(TEXT("vga"),Record,VgaBytes);
                Equal&=TestTrue(TEXT("Presentation replays actual complete VGA"),VgaBytes==Vector(Frame.Pixels()));
                std::vector<uint8> Dac;for(const auto& C:Frame.PaletteColors()){Dac.push_back(C.R>>2);Dac.push_back(C.G>>2);Dac.push_back(C.B>>2);}
                if(Equal)Equal&=Compare(TEXT("dac"),Record,Dac);
                uint32 Width=0,Height=0;Equal&=Vm.ReadMemory(0x8027b4,2,Width)&&Vm.ReadMemory(0x8027b6,2,Height);
                Equal&=TestEqual(TEXT("Original capture/restore scratch width"),Width,static_cast<uint32>(Record->GetNumberField(TEXT("scratch_width"))));
                Equal&=TestEqual(TEXT("Original capture/restore scratch height"),Height,static_cast<uint32>(Record->GetNumberField(TEXT("scratch_height"))));
                Equal&=TestEqual(TEXT("Original BIOS timer shared state"),Globals[0x3a2c],static_cast<uint32>(Record->GetNumberField(TEXT("timer"))));
                Equal&=TestEqual(TEXT("Original cursor remains at the source boundary"),Globals[0x1a83],static_cast<uint32>(Record->GetNumberField(TEXT("cursor"))));
                Equal&=TestEqual(TEXT("Original allocation lifetime at every write"),Phase.LiveAllocationCount(),Record->GetIntegerField(TEXT("live_buffers")));
                ++CaptureIndex;++Compared;
            });
            Phase.SetEventObserver([&](const TCHAR* Kind,double Seconds,int32 Value)
            {
                if(!Equal)return;const bool Wait=FCString::Strcmp(Kind,TEXT("bios"))==0||FCString::Strcmp(Kind,TEXT("ms"))==0;
                const auto& List=Wait?Waits:Events;int32& Index=Wait?WaitIndex:EventIndex;
                if(!List.IsValidIndex(Index)){AddError(TEXT("Unexpected phase source event"));Equal=false;return;}
                const auto Record=List[Index++]->AsObject();
                Equal&=TestEqual(TEXT("Original phase event order"),FString(Kind),Record->GetStringField(TEXT("kind")));
                Equal&=TestTrue(TEXT("Original phase event exact clock"),FMath::Abs(Seconds-Record->GetNumberField(TEXT("time")))<1.e-8);
                if(Wait)Equal&=TestEqual(TEXT("Unmodified original wait argument"),Value,Record->GetIntegerField(TEXT("value")));
                else if(Record->HasField(TEXT("bytes")))Equal&=TestEqual(TEXT("Original temporary/capture allocation size"),Value,Record->GetIntegerField(TEXT("bytes")));
            });
            FFd2PhaseRasterHost Host;
            Host.ReadGlobal=[&](uint32 Address,unsigned Width,uint32& Value,FString& Out)
            {
                const auto* Found=Globals.Find(Address);if(Width==4&&Found){Value=*Found;return true;}
                Out=TEXT("Unexpected original phase global read");return false;
            };
            Host.WriteGlobal=[&](uint32 Address,unsigned Width,uint32 Value,FString& Out)
            {
                if(Width!=4 || (Address!=0x3a2c&&Address!=0x1a83)){Out=TEXT("Unexpected phase source global mutation");return false;}
                Globals.Add(Address,Value);return true;
            };
            Host.ClearActedFlags=[&](FString&){++Resets;return true;}; // unit mutation belongs to the separately tested Core10C7E
            Host.FlushKeys=[&](){++Flushes;};
            Host.PaletteWritten=[&](double,const TArray<FColor>&){++PaletteWrites;};
            Host.DrawField=[&](EFd2PhaseFieldPart Part,double,FFd2IndexedCanvas&,FString& Out)
            {
                if(!Equal)return false;
                if(Part!=EFd2PhaseFieldPart::Actors)
                {
                    std::vector<uint8> Row(312),Known(312,1);
                    for(int32 Y=0;Y<192;++Y)
                    {for(int32 X=0;X<312;++X)Row[X]=static_cast<uint8>(X*7+Y*23+(X/24)*9+53);
                        const auto R=Vm.WriteMemoryKnown(Field+0x8088+Y*456,Row,Known);if(!R.ok){Out=UTF8_TO_TCHAR(R.message.c_str());return false;}}
                    const std::vector<uint8> Stamp{0x91,0x27,0x45,0x63},StampKnown(4,1);
                    if(!Vm.WriteMemoryKnown(Field+71*456+71,Stamp,StampKnown).ok)return false;
                }
                if(Part!=EFd2PhaseFieldPart::Terrain)
                    for(int32 Y=51;Y<57;++Y)
                    {const std::vector<uint8> Row(9,200+Y-51),Known(9,1);if(!Vm.WriteMemoryKnown(Field+0x8088+Y*456+67,Row,Known).ok)return false;}
                return true;
            };
            const auto Side=Input->GetStringField(TEXT("side"))==TEXT("enemy")?EFd2PhaseSide::Enemy:EFd2PhaseSide::Friend;
            if(!Phase.Begin(Vm,Screen,Side,Input->GetNumberField(TEXT("start")),MoveTemp(Host),Error))
            {AddError(Error);return false;}
            for(int32 Iteration=0;Phase.Active()&&Iteration<3000&&Equal;++Iteration)
            {
                if(!Phase.Advance(Delta,Error)){AddError(Error);return false;}
                if(Phase.NeedsFriendMusic())
                {
                    const double Remaining=Phase.UnusedSeconds(),At=Phase.SourceSeconds();
                    if(!Phase.ResumeFriendMusic(Error)||!Phase.Advance(Remaining,Error)){AddError(Error);return false;}
                    Equal&=TestTrue(TEXT("Music handoff does not add the complete host delta twice"),Phase.SourceSeconds()<=At+Remaining+1.e-8);
                }
            }
            if(!Equal)return false;
            if(!TestTrue(TEXT("Exact original phase segment completes"),Phase.Finished()) ||
               !TestEqual(TEXT("All original raster writes compared"),CaptureIndex,Expected.Num()) ||
               !TestEqual(TEXT("All source lifecycle events retained"),EventIndex,Events.Num()) ||
               !TestEqual(TEXT("All original waits retained"),WaitIndex,Waits.Num()))return false;
            TestEqual(TEXT("Original phase partial palette has33 writes"),PaletteWrites,33);
            TestEqual(TEXT("Original open flush happens once"),Flushes,1);TestEqual(TEXT("Original10C7E happens once"),Resets,1);
            TestEqual(TEXT("Core-owned3AE9 is not cleared by the raster presenter"),Globals[0x3ae9],uint32(123));
            TestEqual(TEXT("Original phase exact completion PC"),Phase.SourcePc(),static_cast<uint32>(Case->GetNumberField(TEXT("source_pc"))));
            TestTrue(TEXT("Original phase exact completion clock"),FMath::Abs(Phase.SourceSeconds()-Case->GetNumberField(TEXT("final_time")))<1.e-8);
            if(Opaque)
            {
                std::vector<uint8> Bytes,Known;if(!ReadSpan(Field,153216,Bytes,&Known))return false;
                TestTrue(TEXT("Opaque VGA border/padding survive physical copies and source restores"),!Known[0]&&!Known[1]&&!Known[OutsideCapture]&&!Known.back()&&Bytes[1]==(*InitialVga)[1]&&Bytes[OutsideCapture]==(*InitialField)[OutsideCapture]);
                if(!ReadSpan(Vga,64000,Bytes,&Known))return false;
                TestTrue(TEXT("Explicit35058 plus full VGA copy initializes the source black border"),Known[0]&&Known[1]&&Bytes[0]==0&&Bytes[1]==0);
            }
            const auto Before=Vm.Serialize();FFd2IndexedCanvas A,B;Phase.Render(A);Phase.Render(B);
            TestTrue(TEXT("Rendering does not allocate, redraw, consume keys, mutate source memory or advance time"),Before==Vm.Serialize()&&A.Pixels()==B.Pixels());
        }
    }
    AddInfo(FString::Printf(TEXT("Compared%d original full field/VGA/DAC writes, both host deltas, exact allocation/wait/phase boundaries"),Compared));
    return true;
}
#endif
