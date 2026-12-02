#if WITH_DEV_AUTOMATION_TESTS
#include "Fd2DosCommandRing.h"
#include "Fd2DosMenus.h"
#include "Fd2DosDatabase.h"
#include "Fd2DosSourceRaster.h"
#include "Misc/AutomationTest.h"
#include "Misc/Compression.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Serialization/JsonSerializer.h"
namespace {
TArray<uint8> ConfigBlob(const FString& Root,const TSharedPtr<FJsonObject>& O)
{
    TArray<uint8> Z,B;if(!FFileHelper::LoadFileToArray(Z,*(Root/O->GetStringField(TEXT("path")))))return B;
    B.SetNumUninitialized(O->GetIntegerField(TEXT("bytes")));
    if(!FCompression::UncompressMemory(NAME_Zlib,B.GetData(),B.Num(),Z.GetData(),Z.Num()))B.Reset();return B;
}
std::array<uint32,4> ConfigWords(const TSharedPtr<FJsonObject>& O,const TCHAR* Key)
{std::array<uint32,4> Out{};const auto& A=O->GetArrayField(Key);for(int32 I=0;I<4&&I<A.Num();++I)Out[I]=A[I]->AsNumber();return Out;}
FKey ConfigKey(int32 Scan)
{switch(Scan){case 1:return EKeys::Escape;case 0x53:return EKeys::Delete;case 0x48:return EKeys::Up;case 0x50:return EKeys::Down;
case 0x4b:return EKeys::Left;case 0x4d:return EKeys::Right;case 0x1c:return EKeys::Enter;case 0x52:return EKeys::Insert;default:return EKeys::SpaceBar;}}
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFd2OriginalConfigMenuTest,"Fd2.Dos.OriginalConfigMenu",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FFd2OriginalConfigMenuTest::RunTest(const FString&)
{
    const FString Root=FPaths::ProjectDir()/TEXT("Tests/Core/Fixtures/source-config45");FString Text,Error;TSharedPtr<FJsonObject> Fixture;
    if(!FFileHelper::LoadFileToString(Text,*(Root/TEXT("config-source.json")))||!FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text),Fixture))
    {AddError(TEXT("Independent original149D4 outer-caller fixture is absent"));return false;}
    FFd2DosAssets Assets;fd2::Database Database;
    if(!Assets.Load(FPaths::ProjectContentDir()/TEXT("Dos"),Error)||!FFd2DosDatabase::Build(Assets.Data(),Database,Error)){AddError(Error);return false;}
    int32 TotalFrames=0;
    for(const auto& Value:Fixture->GetArrayField(TEXT("cases")))
    {
        const auto Case=Value->AsObject(),Input=Case->GetObjectField(TEXT("input"));
        constexpr uint32 SettingAddresses[4]={0x1e61,0x1e62,0x3af9,0x1aab};
        fd2::ScriptVm Vm;FFd2DosCommandRing Ring;FFd2DosMenus Menus;fd2::Game Game;FFd2CommandRingHost Host;
        if(!Game.LoadDatabase(Database)||!Game.NewGame(0x1234,fd2::ChapterId(1)))return false;
        TMap<uint32,uint32> Globals;
        for(const auto& G:Input->GetObjectField(TEXT("globals"))->Values)Globals.Add(FCString::Strtoui64(*G.Key,nullptr,0),G.Value->AsNumber());
        const uint32 Field=Globals[0x3a49],Unit=Globals[0x3a45],Images=Globals[0x3a89];
        const auto Seed=ConfigBlob(Root,Input->GetObjectField(TEXT("field"))),Vga=ConfigBlob(Root,Input->GetObjectField(TEXT("vga"))),
            Units=ConfigBlob(Root,Input->GetObjectField(TEXT("units"))),O2=ConfigBlob(Root,Input->GetObjectField(TEXT("o2")));
        if(Seed.Num()!=153216||Vga.Num()!=64000||Units.Num()!=240||O2.IsEmpty())return false;
        const auto Vec=[](const TArray<uint8>& B){return std::vector<uint8>(B.GetData(),B.GetData()+B.Num());};
        std::vector<uint8> FieldKnown(153216,1),VgaKnown(64000,1);FieldKnown.front()=FieldKnown.back()=0;VgaKnown.front()=VgaKnown.back()=0;
        if(!Vm.MapMemoryKnown(Field,Vec(Seed),FieldKnown,true).ok||!Vm.MapMemoryKnown(0xa0000,Vec(Vga),VgaKnown,true).ok||
           !Vm.MapMemory(Unit,Vec(Units),true).ok||!Vm.MapMemory(Images,Vec(O2),false).ok||!Vm.MapUninitialized(0x8027a3,0x15,true).ok)return false;
        uint32 Next=Input->GetIntegerField(TEXT("first_allocation"));int32 EventIndex=0,FrameIndex=0;bool Matches=true;
        double Clock=Input->GetNumberField(TEXT("start"));auto CurrentIds=ConfigWords(Input,TEXT("ids")),CurrentFlags=ConfigWords(Input,TEXT("disabled"));
        const auto Event=[&](const TCHAR* Kind)->TSharedPtr<FJsonObject>{const auto& Events=Case->GetArrayField(TEXT("events"));
            if(!Events.IsValidIndex(EventIndex)){AddError(TEXT("Extra original command leaf event"));Matches=false;return {};}
            const auto E=Events[EventIndex++]->AsObject();Matches&=TestEqual(TEXT("Original ring event order"),E->GetStringField(TEXT("kind")),FString(Kind));
            Matches&=TestTrue(TEXT("Original ring leaf source time"),FMath::Abs(E->GetNumberField(TEXT("time"))-Clock)<1.e-9);return E;};
        const auto BytesEqual=[&](uint32 A,const TSharedPtr<FJsonObject>& B){fd2::VmMemoryRegion Actual;const auto Expected=ConfigBlob(Root,B);
            return !Expected.IsEmpty()&&FFd2DosSourceRaster::CaptureMemory(Vm,A,Expected.Num(),Actual,Error)&&Actual.bytes==Vec(Expected);};
        const auto ValuesEqual=[&](const TSharedPtr<FJsonObject>& E){const auto& Values=E->GetArrayField(TEXT("raw_values"));
            for(int32 I=0;I<4;++I)if(Globals[SettingAddresses[I]]!=uint32(Values[I]->AsNumber()))return false;return true;};
        Host.Read=[&](uint32 A,unsigned W,uint32& V,FString& Why){if(const auto* G=Globals.Find(A)){V=*G;return true;}
            if(Vm.ReadMemory(A,W,V))return true;Why=FString::Printf(TEXT("Command reads unbound input0x%x"),A);return false;};
        Host.Write=[&](uint32 A,unsigned,uint32 V,FString&){Globals.Add(A,V);return true;};
        Host.Allocate=[&](uint32 N,uint32& A,FString& Why){const auto E=Event(TEXT("allocate"));if(!E)return false;
            A=Next;Next+=(N+4095)&~4095u;
            Matches&=TestEqual(TEXT("Original72x72 allocation extent"),N,5184u)&&TestEqual(TEXT("Declared original malloc return"),A,static_cast<uint32>(E->GetIntegerField(TEXT("address"))));
            std::vector<uint8> B(N),K(N,0);for(uint32 I=0;I<N;++I)B[I]=(I*17+0xa3)&255;
            const auto R=Vm.MapMemoryKnown(A,std::move(B),std::move(K),true);if(!R.ok)Why=UTF8_TO_TCHAR(R.message.c_str());return Matches&&R.ok;};
        Host.Release=[&](uint32 A,FString& Why){const auto E=Event(TEXT("release"));if(!E)return false;
            Matches&=TestEqual(TEXT("Next14CF1 releases previous3A71"),A,static_cast<uint32>(E->GetIntegerField(TEXT("address"))));
            const auto R=Vm.UnmapMemory(A);if(!R.ok)Why=UTF8_TO_TCHAR(R.message.c_str());return Matches&&R.ok;};
        Host.FieldLeaf=[&](uint32 Pc,int32 Slot,double,FString& Why){const auto E=Event(TEXT("leaf"));if(!E)return false;
            Matches&=TestEqual(TEXT("Original field leaf PC"),Pc,static_cast<uint32>(E->GetIntegerField(TEXT("pc"))))&&TestEqual(TEXT("Original raw center slot"),Slot,E->GetIntegerField(TEXT("slot")));
            if(Pc==0xf636&&!Vm.WriteMemoryKnown(Field,Vec(Seed),FieldKnown).ok)return false;
            if(Pc==0x1843b&&Globals[0x1aab]&&!Vm.WriteMemoryKnown(Field+0x8088+191*456+250,std::vector<uint8>(12,231)).ok)return false;
            if(Pc==0xff28){if(!TestEqual(TEXT("10355 skips dead slot0 and retains HP0 live flag slot1"),Slot,1))return false;
                const uint32 At=Field+0x8088+Globals[0x3abd]*24*456+Globals[0x3ab9]*24+8*456+8;
                if(!Vm.WriteMemoryKnown(At,std::vector<uint8>(8,241+Slot)).ok)return false;}
            if(!Matches)Why=TEXT("Original command field leaf differs");return Matches;};
        Host.PalettePoll=[&](double,FString&){return Event(TEXT("palette")).IsValid()&&Matches;};
        Host.Sound=[&](uint32 Handle,int32 Sub,int32 Loops,double,FString&){const auto E=Event(TEXT("sound"));if(!E)return false;const auto& A=E->GetArrayField(TEXT("args"));
            Matches&=TestEqual(TEXT("Original SFX handle"),Handle,static_cast<uint32>(A[0]->AsNumber()))&&TestEqual(TEXT("Original SFX sub8"),Sub,8)&&TestEqual(TEXT("Original SFX repeat1"),Loops,1)&&
                TestEqual(TEXT("SFX setting is effective before next14B64 sound"),Globals[0x1e62],static_cast<uint32>(E->GetIntegerField(TEXT("effects_enabled"))));return Matches;};
        Host.FlushKeys=[&](){Event(TEXT("flush"));};
        Host.CopyObserver=[&](uint32 Pc,double,FString& Why){const auto& Frames=Case->GetArrayField(TEXT("frames"));
            if(!Frames.IsValidIndex(FrameIndex)){Why=TEXT("Extra original command VGA copy");return false;}const auto E=Frames[FrameIndex++]->AsObject();
            Matches&=TestEqual(TEXT("Original VGA caller PC"),Pc,static_cast<uint32>(E->GetIntegerField(TEXT("pc"))))&&
                TestEqual(TEXT("Original command phase"),Globals[0x3c13],static_cast<uint32>(E->GetIntegerField(TEXT("phase"))))&&
                TestEqual(TEXT("Original command selected slot"),Globals[0x3c57],static_cast<uint32>(E->GetIntegerField(TEXT("selected"))))&&
                TestEqual(TEXT("Original command shared tick"),Globals[0x3c17],static_cast<uint32>(E->GetIntegerField(TEXT("tick"))));
            Matches&=TestTrue(TEXT("Every copied frame uses original flags and recomputed IDs"),ValuesEqual(E)&&CurrentIds==ConfigWords(E,TEXT("ids")));
            Matches&=TestTrue(TEXT("Whole original VGA,456-stride backing and72x72 background"),BytesEqual(0xa0000,E->GetObjectField(TEXT("vga")))&&
                BytesEqual(Field,E->GetObjectField(TEXT("field")))&&BytesEqual(Globals[0x3a71],E->GetObjectField(TEXT("background"))));
            fd2::VmMemoryRegion M;if(!FFd2DosSourceRaster::CaptureMemory(Vm,0xa0000,64000,M,Why))return false;
            Matches&=TestFalse(TEXT("Original copies retain opaque VGA border"),M.initialized.front()!=0||M.initialized.back()!=0);
            const auto Copy=Event(TEXT("copy"));if(!Copy)return false;++TotalFrames;
            if(!Matches)Why=TEXT("Original command frame comparison failed");return Matches;};
        {FFd2MenuCallbacks C;
            C.DrawTokens=[](FFd2IndexedCanvas&,const TArray<int32>&,int32,int32,int32,uint8,int32,bool){};
            C.SourceSeconds=[&](){return Clock;};C.ReadSourceMenuClock=[&](uint32& P,uint32& T,FString&){P=Globals[0x3c13];T=Globals[0x3c17];return true;};
            C.WriteSourceMenuClock=[&](uint32,uint32,FString& Why){Why=TEXT("Native menu must not duplicate original ring clock");return false;};
            C.NoKeyLoop=[&](FString& Why){Why=TEXT("Native menu must not duplicate14FE0 palette polling");return false;};
            C.FieldRedraw=[](bool,FFd2IndexedCanvas&,FString& Why){Why=TEXT("Native menu must not repeat source field drawing");return false;};
            C.ReadSourceFieldPointer=[](uint32& P,FString&){P=0x40100000;return true;};
            C.BeginSourceCommandRing=[&](const auto& Ids,const auto& Flags,int32 Selected,double At,FString& Why){const auto E=Event(TEXT("begin"));if(!E)return false;
                Matches&=TestTrue(TEXT("14A0C IDs and settings committed before14A6C"),Ids==ConfigWords(E,TEXT("ids"))&&ValuesEqual(E)&&Flags==std::array<uint32,4>{0,0,0,0})&&
                    TestEqual(TEXT("149D4 retains selected after each toggle"),Selected,E->GetIntegerField(TEXT("selected")));
                CurrentIds=Ids;CurrentFlags=Flags;return Matches&&Ring.Begin(Vm,Ids,Flags,Selected,At,Host,Why);};
            C.ObserveSourceCommandRing=[&](double At,int32 Scan,int32& Selected,int32& Result,FString& Why){return Ring.Observe(At,Scan,Selected,Result,Why);};
            C.ReconfigureSourceCommandRing=[](const auto&,const auto&,FString& Why){Why=TEXT("149D4 never toggles a setting in-place through14F44");return false;};
            C.CloseSourceCommandRing=[&](double At,FString& Why){const auto E=Event(TEXT("close"));if(!E)return false;
                Matches&=TestTrue(TEXT("14A92 closes using previous settings"),ValuesEqual(E))&&
                    TestEqual(TEXT("14A92 selected direction"),Globals[0x3c57],static_cast<uint32>(E->GetIntegerField(TEXT("selected"))));
                if(!Matches||!Ring.Close(At,Why))return false;const auto Closed=Event(TEXT("closed"));if(!Closed)return false;
                Matches&=TestFalse(TEXT("14DFC releases selector ownership before setting writes"),Ring.Active())&&
                    TestEqual(TEXT("14DFC retains3A71 until next14CF1"),Globals[0x3a71],static_cast<uint32>(Closed->GetIntegerField(TEXT("pointer"))))&&
                    TestTrue(TEXT("Original final backing restore without an additional VGA copy"),BytesEqual(Field,Closed->GetObjectField(TEXT("field")))&&BytesEqual(0xa0000,Closed->GetObjectField(TEXT("vga"))));
                return Matches;};
            C.CommitSourceConfigChange=[&](int32 Index,int32 RawValue,double At,FString&){const auto E=Event(TEXT("setting"));if(!E)return false;
                Matches&=TestFalse(TEXT("Config setting committed after closing"),Ring.Active())&&TestEqual(TEXT("Original setting index"),Index,E->GetIntegerField(TEXT("index")))&&
                    TestEqual(TEXT("Original byte toggle"),RawValue,E->GetIntegerField(TEXT("value")))&&TestTrue(TEXT("Config commit shares the input clock"),At==Clock);
                Globals.Add(SettingAddresses[Index],RawValue);
                if(Index==0){const auto Music=Event(TEXT("music"));if(!Music)return false;const auto& Args=Music->GetArrayField(TEXT("args"));
                    Matches&=TestEqual(TEXT("Original3886C handle"),Globals[0x3ed0],static_cast<uint32>(Args[0]->AsNumber()))&&
                        TestEqual(TEXT("Original3886C volume"),RawValue?127:0,int32(Args[1]->AsNumber()))&&TestEqual(TEXT("Original3886C fade milliseconds"),1000,int32(Args[2]->AsNumber()));}
                return Matches;};
            C.DrawSourceCommandRing=[&](FFd2IndexedCanvas& Out,FString& Why){fd2::VmMemoryRegion M;if(!FFd2DosSourceRaster::CaptureMemory(Vm,0xa0000,64000,M,Why))return false;
                for(int32 I=0;I<64000;++I)Out.SourcePixel(I%320,I/320,M.bytes[I],M.initialized[I]!=0);return true;};
            if(!Menus.Initialize(Assets,Game,MoveTemp(C),Error)){AddError(Error);return false;}
        }
        for(const auto& A:Case->GetArrayField(TEXT("actions"))){const auto Action=A->AsObject();const FString Kind=Action->GetStringField(TEXT("kind"));
            const double PreviousClock=Clock;Clock=Action->GetNumberField(TEXT("time"));
            if(Kind==TEXT("open")){
                uint8 Raw=0;const auto& Values=Action->GetArrayField(TEXT("raw_values"));for(int32 I=0;I<4;++I)Raw|=int32(Values[I]->AsNumber())<<I;
                Menus.OpenCommand(EFd2CommandGroup::Config,{int32(4+Globals[0x3ab9]*24),int32(4+Globals[0x3abd]*24)},0,Raw);
            }else{
                const int32 Scan=Action->GetIntegerField(TEXT("scan"));
                if(Scan<0)Menus.Advance(Clock-PreviousClock);else Menus.HandleKey(ConfigKey(Scan));
                if(!TestEqual(TEXT("Original outer caller active state"),Menus.Active(),Action->GetBoolField(TEXT("active")))||
                   !TestEqual(TEXT("Original selected direction after outer continuation"),Globals[0x3c57],static_cast<uint32>(Action->GetIntegerField(TEXT("selected"))))||
                   !TestTrue(TEXT("Original setting values after outer continuation"),ValuesEqual(Action)))return false;
                FFd2MenuRequest Request;
                if(!Menus.Active()){
                    if(!TestTrue(TEXT("149D4 exits on cancel"),Menus.DrainRequest(Request))||!TestEqual(TEXT("One outer cancel request"),Request.Kind,EFd2MenuRequest::Cancel))return false;
                    if(!TestTrue(TEXT("Original outer caller final backing and VGA"),BytesEqual(Field,Action->GetObjectField(TEXT("field")))&&BytesEqual(0xa0000,Action->GetObjectField(TEXT("vga")))))return false;
                }
                if(!TestFalse(TEXT("Config commit is synchronous with no deferred setting request"),Menus.DrainRequest(Request)))return false;
            }
            if(Menus.Faulted()){AddError(Menus.Error());return false;}
            if(Menus.Active()){const int32 Events=EventIndex,Frames=FrameIndex;const double Before=Ring.SourceSeconds();FFd2IndexedCanvas Draw;
                Menus.Render(Draw);Menus.Render(Draw);
                if(!TestTrue(TEXT("Pure render does not advance the source caller"),Events==EventIndex&&Frames==FrameIndex&&Before==Ring.SourceSeconds()))return false;}
            if(!Matches)return false;
        }
        if(!TestEqual(TEXT("Every original ring leaf consumed"),EventIndex,Case->GetArrayField(TEXT("events")).Num())||
           !TestEqual(TEXT("Every original ring frame compared"),FrameIndex,Case->GetArrayField(TEXT("frames")).Num()))return false;
    }
    return TestEqual(TEXT("90 complete original149D4 VGA frames through native menu input"),TotalFrames,90);
}
#endif
