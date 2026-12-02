#if WITH_DEV_AUTOMATION_TESTS
#include "Fd2DosRestRaster.h"
#include "Fd2DosStory.h"
#include "Fd2DosDatabase.h"
#include "Fd2DosFieldEffects.h"
#include "Fd2DosSourceRaster.h"
#include "Fd2SourceHeapVm.h"
#include "Misc/AutomationTest.h"
#include "Misc/Compression.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Serialization/JsonSerializer.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFd2OriginalRestRasterTest,"Fd2.Dos.OriginalRestRaster",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FFd2OriginalRestRasterTest::RunTest(const FString&)
{
    const FString Root=FPaths::ProjectDir()/TEXT("Tests/Core/Fixtures/source-rest43");
    FString Text,Error;TSharedPtr<FJsonObject> Document;
    if(!FFileHelper::LoadFileToString(Text,*(Root/TEXT("rest-source.json")))||!FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text),Document))
    {AddError(TEXT("Missing independent original17A53 rest fixture"));return false;}
    TMap<FString,TSharedPtr<TArray<uint8>>> Cache;
    const auto Load=[&](const TSharedPtr<FJsonObject>& D)->const TArray<uint8>*
    {
        const FString Path=D->GetStringField(TEXT("path"));if(const auto* F=Cache.Find(Path))return F->Get();
        TArray<uint8> Compressed;if(!FFileHelper::LoadFileToArray(Compressed,*(Root/Path))){AddError(Path);return nullptr;}
        TSharedPtr<TArray<uint8>> Bytes=MakeShared<TArray<uint8>>();Bytes->SetNumUninitialized(D->GetIntegerField(TEXT("bytes")));
        if(!FCompression::UncompressMemory(NAME_Zlib,Bytes->GetData(),Bytes->Num(),Compressed.GetData(),Compressed.Num())){AddError(Path);return nullptr;}
        Cache.Add(Path,Bytes);return Bytes.Get();
    };
    const auto Vec=[](const TArray<uint8>& B){return std::vector<uint8>(B.GetData(),B.GetData()+B.Num());};
    int32 Compared=0;
    for(const auto& Value:Document->GetArrayField(TEXT("cases")))for(const double Delta:{1./240.,.25})
    {
        const auto Case=Value->AsObject(),Input=Case->GetObjectField(TEXT("input"));
        const auto* Field=Load(Input->GetObjectField(TEXT("field"))),*Vga=Load(Input->GetObjectField(TEXT("vga"))),*Dac=Load(Input->GetObjectField(TEXT("dac"))),
            *Units=Load(Input->GetObjectField(TEXT("units"))),*Icons=Load(Input->GetObjectField(TEXT("cache"))),*Full=Load(Input->GetObjectField(TEXT("full_field")));
        if(!Field||!Vga||!Dac||!Units||!Icons||!Full)return false;
        TMap<uint32,uint32> Globals;for(const auto& Pair:Input->GetObjectField(TEXT("globals"))->Values)
            Globals.Add(FCString::Strtoui64(*Pair.Key,nullptr,16),static_cast<uint32>(Pair.Value->AsNumber()));
        const uint32 F=Globals[0x3a49],U=Globals[0x3a45],I=Globals[0x3a61];
        fd2::ScriptVm Vm;FFd2IndexedCanvas Screen;FFd2DosRestRaster Rest;
        std::vector<uint8> FieldKnown(Field->Num(),1),VgaKnown(Vga->Num(),1);
        // Deliberately opaque nonzero bytes lie outside all source sprite and
        // viewport writes. They must travel/persist without becoming known.
        if(Delta==.25){FieldKnown.front()=FieldKnown.back()=0;VgaKnown.front()=VgaKnown.back()=0;}
        if(!Vm.MapMemoryKnown(F,Vec(*Field),FieldKnown,true).ok||!Vm.MapMemoryKnown(0xa0000,Vec(*Vga),VgaKnown,true).ok||
           !Vm.MapMemory(U,Vec(*Units),true).ok||!Vm.MapMemory(I,Vec(*Icons),false).ok)return false;
        Screen.BeginSourceTracking();for(int32 Y=0;Y<200;++Y)for(int32 X=0;X<320;++X)Screen.SourcePixel(X,Y,(*Vga)[Y*320+X],VgaKnown[Y*320+X]!=0);
        TArray<FColor> Colors;for(int32 N=0;N<256;++N)Colors.Emplace((*Dac)[N*3]<<2,(*Dac)[N*3+1]<<2,(*Dac)[N*3+2]<<2,255);Screen.SetPalette(Colors);
        const auto& Captures=Case->GetArrayField(TEXT("captures"));const auto& Calls=Case->GetArrayField(TEXT("calls"));
        const auto& Writes=Case->GetArrayField(TEXT("writes"));const auto& Waits=Case->GetArrayField(TEXT("waits"));
        int32 CaptureIndex=0,CallIndex=0,WriteIndex=0,WaitIndex=0;bool Equal=true;
        const auto Compare=[&](const TSharedPtr<FJsonObject>& Record,const TCHAR* Key,uint32 Address,uint32 Length)
        {
            const auto* Expected=Load(Record->GetObjectField(Key));fd2::VmMemoryRegion Actual;
            return Expected&&FFd2DosSourceRaster::CaptureMemory(Vm,Address,Length,Actual,Error)&&
                TestTrue(FString::Printf(TEXT("Rest%s dt%.6f sample%d complete%s"),*Input->GetStringField(TEXT("name")),Delta,CaptureIndex,Key),Actual.bytes==Vec(*Expected));
        };
        Rest.SetFrameObserver([&](const TCHAR* Kind,uint32 Pc,double Seconds,const FFd2IndexedCanvas& Out)
        {
            if(!Equal)return;if(!Captures.IsValidIndex(CaptureIndex)){AddError(TEXT("Extra rest display write"));Equal=false;return;}
            const auto E=Captures[CaptureIndex]->AsObject();
            Equal&=TestEqual(TEXT("Original rest observation kind"),FString(Kind),E->GetStringField(TEXT("kind")));
            Equal&=TestEqual(TEXT("Original rest observation PC"),Pc,static_cast<uint32>(E->GetNumberField(TEXT("pc"))));
            Equal&=TestTrue(TEXT("Original rest precise source time"),FMath::Abs(Seconds-E->GetNumberField(TEXT("time")))<1.e-8);
            Equal&=Compare(E,TEXT("field"),F,153216)&&Compare(E,TEXT("vga"),0xa0000,64000)&&Compare(E,TEXT("units"),U,Units->Num());
            const auto* ExpectedVga=Load(E->GetObjectField(TEXT("vga")));Equal&=ExpectedVga&&TestTrue(TEXT("Rest draws actual VM VGA"),Out.Pixels()==*ExpectedVga);
            TArray<uint8> ActualDac;for(const auto& C:Out.PaletteColors()){ActualDac.Add(C.R>>2);ActualDac.Add(C.G>>2);ActualDac.Add(C.B>>2);}
            Equal&=TestTrue(TEXT("Rest leaves original DAC intact before explicit full-field callback"),ActualDac==*Dac);
            Equal&=TestEqual(TEXT("Rest shared151F1 timer"),Globals[0x3a2c],static_cast<uint32>(E->GetNumberField(TEXT("timer"))));
            if(Delta==.25){fd2::VmMemoryRegion A;if(!FFd2DosSourceRaster::CaptureMemory(Vm,F,153216,A,Error)){AddError(Error);Equal=false;return;}
                Equal&=TestFalse(TEXT("Unknown field padding stays unknown"),A.initialized.front()!=0||A.initialized.back()!=0);
                Equal&=TestFalse(TEXT("Unknown VGA border stays unknown"),Out.SourceKnownMask()[0]!=0||Out.SourceKnownMask().Last()!=0);}
            ++CaptureIndex;++Compared;
        });
        Rest.SetEventObserver([&](const TCHAR* Kind,uint32 Pc,double Seconds,int32 Amount)
        {
            if(!Equal)return;if(FCString::Strcmp(Kind,TEXT("hp"))==0)return;
            const bool Wait=FCString::Strcmp(Kind,TEXT("bios"))==0;const auto& List=Wait?Waits:Calls;int32& Index=Wait?WaitIndex:CallIndex;
            if(!List.IsValidIndex(Index)){AddError(TEXT("Extra rest source call"));Equal=false;return;}
            const auto E=List[Index++]->AsObject();Equal&=TestEqual(TEXT("Rest source call order"),FString(Kind),E->GetStringField(TEXT("kind")));
            Equal&=TestEqual(TEXT("Rest source call PC"),Pc,static_cast<uint32>(E->GetNumberField(TEXT("pc"))));
            Equal&=TestTrue(TEXT("Rest call source time"),FMath::Abs(Seconds-E->GetNumberField(TEXT("time")))<1.e-8);
            if(Wait)Equal&=TestEqual(TEXT("Original rest BIOS argument including zero"),Amount,E->GetIntegerField(TEXT("value")));
        });
        FFd2RestRasterHost Host;
        Host.ReadSource=[&](uint32 A,unsigned Width,uint32& V,FString& Why){
            if(const auto* G=Globals.Find(A)){if(Width==4){V=*G;return true;}}
            if(Vm.ReadMemory(A,Width,V))return true;Why=TEXT("Rest reads unknown test input");return false;};
        Host.WriteSource=[&](uint32 A,unsigned Width,uint32 V,FString& Why){
            if(A==0x3a2c&&Width==4){Globals[A]=V;return true;}
            if(A<U||uint64(A)+Width>uint64(U)+Units->Num()){Why=TEXT("Unexpected source rest write");return false;}
            if(!Writes.IsValidIndex(WriteIndex)){Why=TEXT("Extra rest unit write");return false;}
            const auto E=Writes[WriteIndex++]->AsObject();
            Equal&=TestEqual(TEXT("Rest exact unit write offset"),A-U,static_cast<uint32>(E->GetNumberField(TEXT("offset"))));
            Equal&=TestEqual(TEXT("Rest exact unit write width"),Width,static_cast<unsigned>(E->GetNumberField(TEXT("width"))));
            Equal&=TestEqual(TEXT("Rest exact unit write value"),V,static_cast<uint32>(E->GetNumberField(TEXT("value"))));
            Equal&=TestTrue(TEXT("Rest HP/acted write time"),FMath::Abs(Rest.SourceSeconds()-E->GetNumberField(TEXT("time")))<1.e-8);
            return Vm.WriteMemory(A,Width,V);};
        Host.ReadIconByte=[&](uint32 FrameIndex,uint32 Offset,uint8& V,FString& Why){uint32 Rel=0,B=0;
            if(Vm.ReadMemory(I+FrameIndex*4,4,Rel)&&Vm.ReadMemory(I+Rel+Offset,1,B)){V=B;return true;}Why=TEXT("Rest icon stream is unknown");return false;};
        Host.Sound=[&](uint32 Handle,int32 Sub,int32 Loops,double Seconds,FString&){
            const auto E=Calls[CallIndex-1]->AsObject();const auto& Args=E->GetArrayField(TEXT("args"));
            Equal&=TestEqual(TEXT("Rest original bank handle"),Handle,static_cast<uint32>(Args[0]->AsNumber()));
            Equal&=TestEqual(TEXT("Rest original sub4"),Sub,static_cast<int32>(Args[1]->AsNumber()));
            Equal&=TestEqual(TEXT("Rest original repeat1"),Loops,static_cast<int32>(Args[2]->AsNumber()));
            Equal&=TestTrue(TEXT("Rest audio order/source clock"),FMath::Abs(Seconds-E->GetNumberField(TEXT("time")))<1.e-8);return true;};
        Host.DrawFull=[&](double,FFd2IndexedCanvas&,FString&){for(int32 Y=0;Y<192;++Y){std::vector<uint8> Row(Full->GetData()+Y*312,Full->GetData()+(Y+1)*312),Known(312,1);
            if(!Vm.WriteMemoryKnown(F+0x8088+Y*456,Row,Known).ok)return false;}return true;};
        const double Start=Input->GetNumberField(TEXT("start"));
        if(!Rest.Begin(Vm,Screen,Start,MoveTemp(Host),Error)){AddError(Error);return false;}
        // Pure render during the only real wait cannot move clocks or buffers.
        FFd2IndexedCanvas Replay;Rest.Render(Replay);if(!TestTrue(TEXT("Rest waits on the incoming original display"),Replay.Pixels()==*Vga))return false;
        for(int32 N=0;N<1000&&Rest.Active()&&Equal;++N)if(!Rest.Advance(Delta,Error)){AddError(Error);return false;}
        if(!Equal||!TestTrue(TEXT("Original rest reaches17C0D"),Rest.Finished())||
           !TestEqual(TEXT("All rest source observations consumed"),CaptureIndex,Captures.Num())||
           !TestEqual(TEXT("All rest source calls consumed"),CallIndex,Calls.Num())||
           !TestEqual(TEXT("All rest source writes consumed"),WriteIndex,Writes.Num())||
           !TestEqual(TEXT("All rest source waits consumed"),WaitIndex,Waits.Num()))return false;
    }
    // One constructed caller case verifies the real Context write owner and
    // entry/RET guards. It does not replace the independent raster comparisons.
    FFd2DosAssets Assets;fd2::Database Data;fd2::Game Game;FFd2DosStory Story;
    if(!Assets.Load(FPaths::ProjectContentDir()/TEXT("Dos"),Error)||!FFd2DosDatabase::Build(Assets.Data(),Data,Error))
    {AddError(Error);return false;}
    auto LeafData=MakeShared<FJsonObject>(*Assets.Data());LeafData->Values.Remove(TEXT("source_startup"));
    if(!Game.LoadDatabase(Data)||!Game.NewGame(0x1234,fd2::ChapterId(1))||!Story.Initialize(LeafData,Game,Error)||!Story.BeginIntro(1,Error))
    {AddError(Error);return false;}
    double Clock=0.;for(int32 N=0;N<30000&&Story.Presentation().Active;++N){Clock+=.0625;Story.Advance(.0625,Clock);
        if(Story.Presentation().AwaitingConfirmation)Story.Confirm();if(Story.Presentation().Faulted){AddError(Story.Presentation().Error);return false;}}
    if(!TestTrue(TEXT("rest fixture actual B0 returned"),!Story.Presentation().Active&&Story.Presentation().Completed))return false;
    auto& Context=Story.Context;const uint32 UnitsBase=fd2::SourceRuntimeContext::UnitBuffer;
    const auto UnitWrite=[&](uint32 A,unsigned Width,uint32 V){return Context.WriteMemory(A,Width,V)==fd2::VmMemoryResult::Handled;};
    for(const auto& Actor:Game.State().units)if(!UnitWrite(UnitsBase+Actor.slot.value*80+5,1,Actor.dead?0x81:0x80))return false;
    const auto* Player=Game.FindUnit(fd2::RuntimeSlot(0));if(!Player||Player->maxHp<5)return false;const uint32 Maximum=Player->maxHp;
    if(!UnitWrite(UnitsBase+5,1,0)||!UnitWrite(UnitsBase+4,1,0)||!UnitWrite(UnitsBase+0x25,1,0)||!UnitWrite(UnitsBase+0x26,1,0)||
       !UnitWrite(UnitsBase+0x40,2,Maximum-1))return false;
    for(uint32 N=3;N<0x33;++N)if(!UnitWrite(fd2::SourceRuntimeContext::ControlBuffer+N,1,255))return false;
    // Actual D85 is an immediate RET after the rest prefix, so its dispatch
    // must invalidate the completed rest receipt even without a new wait.
    const uint8 Row[3]={1,85,1};for(uint32 N=0;N<3;++N)if(!UnitWrite(fd2::SourceRuntimeContext::ControlBuffer+3+N,1,Row[N]))return false;
    if(!Context.BindGlobal(0x3ef1,4,1).ok||!Context.BindGlobal(0x1e62,1,1).ok||!Context.BindGlobal(0x4133,1,0).ok)return false;
    FFd2IndexedCanvas Live;TArray<FColor> Palette;if(!Story.SourceBasePalette(Palette,Error)){AddError(Error);return false;}Live.SetPalette(Palette);
    for(int32 N=0;N<64000;++N)Live.SourcePixel(N%320,N/320,static_cast<uint8>((N*17+31)&255),N!=0);
    uint32 BackingAddress=0;if(!FFd2DosSourceRaster::FieldBackingAddress(Story.Vm,BackingAddress,Error)){AddError(Error);return false;}
    std::vector<uint8> Backing(153216),Known(153216,1);for(size_t N=0;N<Backing.size();++N)Backing[N]=(N*13+29)&255;Known.back()=0;
    if(!Story.Vm.WriteMemoryKnown(BackingAddress,Backing,Known).ok)return false;
    int32 FullCalls=0;double FullAt=0.;
    Story.SetSourceFieldSurface(Assets,[&](FFd2IndexedCanvas& Out){Out=Live;},
        [&](FFd2IndexedCanvas& Out,EFd2FieldEffectDrawPart Part,double At,int32 Rows,bool Cycle,FString& Why){
            if(!Out.SourceSurfaceActive()||Part!=EFd2FieldEffectDrawPart::Full||Rows!=192||!Cycle){Why=TEXT("Unexpected rest full-field call");return false;}
            ++FullCalls;FullAt=At;for(int32 Y=4;Y<196;++Y)for(int32 X=4;X<316;++X)Out.SourcePixel(X,Y,static_cast<uint8>((X*7+Y*23)&255),true);return true;
        },[&](const FFd2IndexedCanvas& Out,int32){Live=Out;});
    const uint64 BeforeInstructions=Story.Vm.State().executed;const auto BeforeRng=Game.State().rng;const uint64 BeforeSound=Story.Presentation().SoundRevision;
    constexpr double Start=100.013;Story.Advance(0.,Start);
    if(!Story.BeginSourceRest(Error,Start)){AddError(Error);return false;}
    const auto BeforeDenied=Game.Serialize();FString A,B;
    if(!TestFalse(TEXT("rest rejects duplicate EndPhase entry"),Story.BeginSourceRest(Error,Start))||
       !TestFalse(TEXT("rest rejects partial field saving"),Story.SaveRuntimeState(A,B,Error))||
       !TestTrue(TEXT("rejected rest/save leave rules unchanged"),Game.Serialize()==BeforeDenied))return false;
    Error.Reset();Story.Advance(.25,Start+.25);
    if(Story.Presentation().Faulted){AddError(Story.Presentation().Error);return false;}
    uint32 Hp=0,Flags=0;if(Context.ReadMemory(UnitsBase+0x40,2,Hp)!=fd2::VmMemoryResult::Handled)return false;
    if(Context.ReadMemory(UnitsBase+5,1,Flags)!=fd2::VmMemoryResult::Handled)return false;
    if(!TestEqual(TEXT("rest heals once through source owner"),Hp,Maximum)||!TestTrue(TEXT("rest sets original acted bit"),(Flags&128)!=0)||
       !TestTrue(TEXT("NPC starts only after full rest prefix"),Game.State().phase==fd2::Camp::Npc&&Game.State().sourcePhaseStage==fd2::SourcePhaseStage::TurnEvents)||
       !TestEqual(TEXT("rest has exactly one actual F3F4"),FullCalls,1)||!TestEqual(TEXT("rest adds no random draw"),Game.State().rng,BeforeRng)||
       !TestTrue(TEXT("rest uses the existing VM without starting a synthetic program"),Story.Vm.State().executed==BeforeInstructions)||
       !TestEqual(TEXT("rest emits original one source sample"),Story.Presentation().SoundRevision,BeforeSound+1)||
       !TestTrue(TEXT("rest completed frame is retained"),Story.SourceRestFramePending()))return false;
    double Returned=0.,Unused=0.;if(!Story.TakeSourcePhaseContinuation(Returned,Unused)||!TestTrue(TEXT("rest exact RET and remaining frame time"),
        FMath::Abs(Returned-FullAt)<1.e-8&&FMath::Abs(Returned+Unused-(Start+.25))<1.e-8))return false;
    if(!Story.BeginPhaseEvents(fd2::Camp::Npc,1,Error)){AddError(Error);return false;}
    if(!TestFalse(TEXT("actual NPC D dispatch invalidates old rest frame"),Story.SourceRestFramePending()))return false;
    AddInfo(FString::Printf(TEXT("Original player rest prefix: %d complete backing/VGA/state observations"),Compared));return true;
}
#endif
