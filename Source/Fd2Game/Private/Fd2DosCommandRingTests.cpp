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
TArray<uint8> CommandBlob(const FString& Root,const TSharedPtr<FJsonObject>& O)
{
    TArray<uint8> Z,B;if(!FFileHelper::LoadFileToArray(Z,*(Root/O->GetStringField(TEXT("path")))))return B;
    B.SetNumUninitialized(O->GetIntegerField(TEXT("bytes")));
    if(!FCompression::UncompressMemory(NAME_Zlib,B.GetData(),B.Num(),Z.GetData(),Z.Num()))B.Reset();return B;
}
std::array<uint32,4> CommandWords(const TSharedPtr<FJsonObject>& O,const TCHAR* Key)
{std::array<uint32,4> Out{};const auto& A=O->GetArrayField(Key);for(int32 I=0;I<4&&I<A.Num();++I)Out[I]=A[I]->AsNumber();return Out;}
FKey CommandKey(int32 Scan)
{switch(Scan){case 1:return EKeys::Escape;case 0x53:return EKeys::Delete;case 0x48:return EKeys::Up;case 0x50:return EKeys::Down;
case 0x4b:return EKeys::Left;case 0x4d:return EKeys::Right;case 0x1c:return EKeys::Enter;case 0x52:return EKeys::Insert;default:return EKeys::SpaceBar;}}
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFd2OriginalCommandRingTest,"Fd2.Dos.OriginalCommandRing",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FFd2OriginalCommandRingTest::RunTest(const FString&)
{
    const FString Root=FPaths::ProjectDir()/TEXT("Tests/Core/Fixtures/source-command44");FString Text,Error;TSharedPtr<FJsonObject> Fixture;
    if(!FFileHelper::LoadFileToString(Text,*(Root/TEXT("command-source.json")))||!FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text),Fixture))
    {AddError(TEXT("Independent original command-ring fixture is absent"));return false;}
    FFd2DosAssets Assets;fd2::Database Database;
    if(!Assets.Load(FPaths::ProjectContentDir()/TEXT("Dos"),Error)||!FFd2DosDatabase::Build(Assets.Data(),Database,Error)){AddError(Error);return false;}
    int32 TotalFrames=0;
    for(const auto& Value:Fixture->GetArrayField(TEXT("cases")))for(int32 ViaMenus=0;ViaMenus<2;++ViaMenus)
    {
        const auto Case=Value->AsObject(),Input=Case->GetObjectField(TEXT("input"));
        //The old config-repeat supplied its own caller. Full149D4 is now
        //covered by OriginalConfigMenu, including every close/update/reopen.
        if(Input->GetStringField(TEXT("group"))==TEXT("config"))continue;
        fd2::ScriptVm Vm;FFd2DosCommandRing Ring;FFd2DosMenus Menus;fd2::Game Game;FFd2CommandRingHost Host;
        if(!Game.LoadDatabase(Database)||!Game.NewGame(0x1234,fd2::ChapterId(1)))return false;
        TMap<uint32,uint32> Globals;
        for(const auto& G:Input->GetObjectField(TEXT("globals"))->Values)Globals.Add(FCString::Strtoui64(*G.Key,nullptr,0),G.Value->AsNumber());
        const uint32 Field=Globals[0x3a49],Unit=Globals[0x3a45],Images=Globals[0x3a89];
        const auto Seed=CommandBlob(Root,Input->GetObjectField(TEXT("field"))),Vga=CommandBlob(Root,Input->GetObjectField(TEXT("vga"))),
            Units=CommandBlob(Root,Input->GetObjectField(TEXT("units"))),O2=CommandBlob(Root,Input->GetObjectField(TEXT("o2")));
        if(Seed.Num()!=153216||Vga.Num()!=64000||Units.Num()!=240||O2.IsEmpty())return false;
        const auto Vec=[](const TArray<uint8>& B){return std::vector<uint8>(B.GetData(),B.GetData()+B.Num());};
        std::vector<uint8> FieldKnown(153216,1),VgaKnown(64000,1);FieldKnown.front()=FieldKnown.back()=0;VgaKnown.front()=VgaKnown.back()=0;
        if(!Vm.MapMemoryKnown(Field,Vec(Seed),FieldKnown,true).ok||!Vm.MapMemoryKnown(0xa0000,Vec(Vga),VgaKnown,true).ok||
           !Vm.MapMemory(Unit,Vec(Units),true).ok||!Vm.MapMemory(Images,Vec(O2),false).ok||!Vm.MapUninitialized(0x8027a3,0x15,true).ok)return false;
        uint32 Next=Input->GetIntegerField(TEXT("first_allocation"));int32 EventIndex=0,FrameIndex=0;bool Matches=true;
        double Clock=Input->GetNumberField(TEXT("start"));auto CurrentIds=CommandWords(Input,TEXT("ids")),CurrentFlags=CommandWords(Input,TEXT("disabled"));
        const auto Event=[&](const TCHAR* Kind)->TSharedPtr<FJsonObject>{const auto& Events=Case->GetArrayField(TEXT("events"));
            if(!Events.IsValidIndex(EventIndex)){AddError(TEXT("Extra original command leaf event"));Matches=false;return {};}
            const auto E=Events[EventIndex++]->AsObject();Matches&=TestEqual(TEXT("Original ring event order"),E->GetStringField(TEXT("kind")),FString(Kind));
            Matches&=TestTrue(TEXT("Original ring leaf source time"),FMath::Abs(E->GetNumberField(TEXT("time"))-Clock)<1.e-9);return E;};
        const auto BytesEqual=[&](uint32 A,const TSharedPtr<FJsonObject>& B){fd2::VmMemoryRegion Actual;const auto Expected=CommandBlob(Root,B);
            return !Expected.IsEmpty()&&FFd2DosSourceRaster::CaptureMemory(Vm,A,Expected.Num(),Actual,Error)&&Actual.bytes==Vec(Expected);};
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
            if(Pc==0x1843b&&!Vm.WriteMemoryKnown(Field+0x8088+191*456+250,std::vector<uint8>(12,231)).ok)return false;
            if(Pc==0xff28){if(!TestEqual(TEXT("10355 skips dead slot0 and retains HP0 live flag slot1"),Slot,1))return false;
                const uint32 At=Field+0x8088+Globals[0x3abd]*24*456+Globals[0x3ab9]*24+8*456+8;
                if(!Vm.WriteMemoryKnown(At,std::vector<uint8>(8,241+Slot)).ok)return false;}
            if(!Matches)Why=TEXT("Original command field leaf differs");return Matches;};
        Host.PalettePoll=[&](double,FString&){return Event(TEXT("palette")).IsValid()&&Matches;};
        Host.Sound=[&](uint32 Handle,int32 Sub,int32 Loops,double,FString&){const auto E=Event(TEXT("sound"));if(!E)return false;const auto& A=E->GetArrayField(TEXT("args"));
            Matches&=TestEqual(TEXT("Original SFX handle"),Handle,static_cast<uint32>(A[0]->AsNumber()))&&TestEqual(TEXT("Original SFX sub8"),Sub,8)&&TestEqual(TEXT("Original SFX repeat1"),Loops,1);return Matches;};
        Host.FlushKeys=[&](){Event(TEXT("flush"));};
        Host.CopyObserver=[&](uint32 Pc,double,FString& Why){const auto& Frames=Case->GetArrayField(TEXT("frames"));
            if(!Frames.IsValidIndex(FrameIndex)){Why=TEXT("Extra original command VGA copy");return false;}const auto E=Frames[FrameIndex++]->AsObject();
            Matches&=TestEqual(TEXT("Original VGA caller PC"),Pc,static_cast<uint32>(E->GetIntegerField(TEXT("pc"))))&&
                TestEqual(TEXT("Original command phase"),Globals[0x3c13],static_cast<uint32>(E->GetIntegerField(TEXT("phase"))))&&
                TestEqual(TEXT("Original command selected slot"),Globals[0x3c57],static_cast<uint32>(E->GetIntegerField(TEXT("selected"))))&&
                TestEqual(TEXT("Original command shared tick"),Globals[0x3c17],static_cast<uint32>(E->GetIntegerField(TEXT("tick"))));
            Matches&=TestTrue(TEXT("Whole original VGA,456-stride backing and72x72 background"),BytesEqual(0xa0000,E->GetObjectField(TEXT("vga")))&&
                BytesEqual(Field,E->GetObjectField(TEXT("field")))&&BytesEqual(Globals[0x3a71],E->GetObjectField(TEXT("background"))));
            fd2::VmMemoryRegion M;if(!FFd2DosSourceRaster::CaptureMemory(Vm,0xa0000,64000,M,Why))return false;
            Matches&=TestFalse(TEXT("Original copies retain opaque VGA border"),M.initialized.front()!=0||M.initialized.back()!=0);
            const auto Copy=Event(TEXT("copy"));if(!Copy)return false;++TotalFrames;
            if(!Matches)Why=TEXT("Original command frame comparison failed");return Matches;};
        if(ViaMenus){FFd2MenuCallbacks C;
            C.DrawTokens=[](FFd2IndexedCanvas&,const TArray<int32>&,int32,int32,int32,uint8,int32,bool){};
            C.SourceSeconds=[&](){return Clock;};C.ReadSourceMenuClock=[&](uint32& P,uint32& T,FString&){P=Globals[0x3c13];T=Globals[0x3c17];return true;};
            C.WriteSourceMenuClock=[&](uint32,uint32,FString& Why){Why=TEXT("Native menu must not duplicate original ring clock");return false;};
            C.NoKeyLoop=[&](FString& Why){Why=TEXT("Native menu must not duplicate14FE0 palette polling");return false;};
            C.FieldRedraw=[](bool,FFd2IndexedCanvas&,FString& Why){Why=TEXT("Native menu must not repeat source field drawing");return false;};
            C.ReadSourceFieldPointer=[](uint32& P,FString&){P=0x40100000;return true;};
            C.BeginSourceCommandRing=[&](const auto& Ids,const auto& Flags,int32 Selected,double At,FString& Why){CurrentIds=Ids;CurrentFlags=Flags;return Ring.Begin(Vm,Ids,Flags,Selected,At,Host,Why);};
            C.ObserveSourceCommandRing=[&](double At,int32 Scan,int32& Selected,int32& Result,FString& Why){return Ring.Observe(At,Scan,Selected,Result,Why);};
            C.ReconfigureSourceCommandRing=[&](const auto& Ids,const auto& Flags,FString& Why){CurrentIds=Ids;CurrentFlags=Flags;return Ring.Reconfigure(Ids,Flags,Why);};
            C.CloseSourceCommandRing=[&](double At,FString& Why){return Ring.Close(At,Why);};
            C.DrawSourceCommandRing=[&](FFd2IndexedCanvas& Out,FString& Why){fd2::VmMemoryRegion M;if(!FFd2DosSourceRaster::CaptureMemory(Vm,0xa0000,64000,M,Why))return false;
                for(int32 I=0;I<64000;++I)Out.SourcePixel(I%320,I/320,M.bytes[I],M.initialized[I]!=0);return true;};
            if(!Menus.Initialize(Assets,Game,MoveTemp(C),Error)){AddError(Error);return false;}
        }
        const FString GroupName=Input->GetStringField(TEXT("group"));const bool Config=GroupName==TEXT("config");
        const auto Group=Config?EFd2CommandGroup::Config:GroupName==TEXT("action")?EFd2CommandGroup::Action:EFd2CommandGroup::Field;
        for(const auto& A:Case->GetArrayField(TEXT("actions"))){const auto Action=A->AsObject();const FString Kind=Action->GetStringField(TEXT("kind"));const double PreviousClock=Clock;Clock=Action->GetNumberField(TEXT("time"));
            if(Kind==TEXT("open")){
                CurrentIds=CommandWords(Action,TEXT("ids"));CurrentFlags=CommandWords(Action,TEXT("disabled"));
                if(ViaMenus){uint8 Mask=0,Raw=0;for(int32 I=0;I<4;++I){Mask|=CurrentFlags[I]<<I;if(Config)Raw|=((I==2?(CurrentIds[I]&1):!(CurrentIds[I]&1))?1:0)<<I;}
                    Menus.OpenCommand(Group,{int32(4+Globals[0x3ab9]*24),int32(4+Globals[0x3abd]*24)},Mask,Raw);}
                else if(!Ring.Begin(Vm,CurrentIds,CurrentFlags,Action->GetIntegerField(TEXT("selected")),Clock,Host,Error)){AddError(Error);return false;}
            }else if(Kind==TEXT("observe")){
                const int32 Scan=Action->GetIntegerField(TEXT("scan")),Expected=Action->GetIntegerField(TEXT("result"));int32 Selected=0,Result=0;const auto BeforeIds=CurrentIds;
                if(ViaMenus){
                    if(Scan<0)Menus.Advance(Clock-PreviousClock);
                    else if(Group==EFd2CommandGroup::Field&&(Scan==0x50||Scan==0x52))
                        Menus.HandlePointer({int32(16+Globals[0x3ab9]*24),int32(38+Globals[0x3abd]*24)},Scan==0x52);
                    else Menus.HandleKey(CommandKey(Scan));
                    Selected=Globals[0x3c57];Result=Expected;
                    if(Expected){FFd2MenuRequest Q;if(!TestTrue(TEXT("Native input emits one source request"),Menus.DrainRequest(Q)))return false;
                        const auto K=Expected<0?EFd2MenuRequest::Cancel:Config?EFd2MenuRequest::ConfigChanged:EFd2MenuRequest::Command;
                        if(!TestEqual(TEXT("Native source request kind"),Q.Kind,K))return false;
                        if(Expected>0&&!Config&&!TestEqual(TEXT("Non-command4 callers retain their command ID"),Q.Value,int32(BeforeIds[Selected])))return false;
                        if(!TestFalse(TEXT("Original selection emits no extra request"),Menus.DrainRequest(Q)))return false;}
                }else if(!Ring.Observe(Clock,Scan,Selected,Result,Error)){AddError(Error);return false;}
                if(!TestEqual(TEXT("Original arrow/disabled/cancel/confirm return"),Result,Expected)||!TestEqual(TEXT("Original arrow selection"),Selected,Action->GetIntegerField(TEXT("selected"))))return false;
            }else if(Kind==TEXT("reconfigure")){
                const auto Ids=CommandWords(Action,TEXT("ids")),Flags=CommandWords(Action,TEXT("disabled"));
                if(ViaMenus){if(!TestTrue(TEXT("Config updates image IDs without a closing/reopening allocation"),CurrentIds==Ids&&CurrentFlags==Flags))return false;}
                else{CurrentIds=Ids;CurrentFlags=Flags;if(!Ring.Reconfigure(Ids,Flags,Error)){AddError(Error);return false;}}
            }else if(Kind==TEXT("close")){
                if(!ViaMenus&&!Ring.Close(Clock,Error)){AddError(Error);return false;}
                if(!TestFalse(TEXT("14DFC returns without retaining an active selector"),Ring.Active())||
                   !TestEqual(TEXT("14DFC retains original3A71 allocation"),Globals[0x3a71],static_cast<uint32>(Action->GetIntegerField(TEXT("pointer"))))||
                   !TestTrue(TEXT("Closing restores backing after last VGA copy without an extra screen copy"),BytesEqual(Field,Action->GetObjectField(TEXT("field")))&&BytesEqual(0xa0000,Action->GetObjectField(TEXT("vga")))))return false;
            }
            if(ViaMenus&&Menus.Faulted()){AddError(Menus.Error());return false;}
            if(ViaMenus&&Menus.Active()){const int32 Events=EventIndex,Frames=FrameIndex;const double Before=Ring.SourceSeconds();FFd2IndexedCanvas Draw;
                Menus.Render(Draw);Menus.Render(Draw);
                if(!TestTrue(TEXT("Pure render cannot poll,advance,draw the field or recapture background"),Events==EventIndex&&Frames==FrameIndex&&Before==Ring.SourceSeconds()))return false;}
            if(!Matches)return false;
        }
        if(!TestEqual(TEXT("Every original ring leaf consumed"),EventIndex,Case->GetArrayField(TEXT("events")).Num())||
           !TestEqual(TEXT("Every original ring frame compared"),FrameIndex,Case->GetArrayField(TEXT("frames")).Num()))return false;
    }
    return TestEqual(TEXT("36 original field/action frames through runner and native menu input"),TotalFrames,72);
}
#endif
