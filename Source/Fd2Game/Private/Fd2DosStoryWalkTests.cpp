#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "Misc/Paths.h"
#include "Misc/FileHelper.h"
#include "Misc/Base64.h"
#include "Serialization/JsonSerializer.h"
#include "Fd2DosAssets.h"
#include "Fd2DosDatabase.h"
#include "Fd2DosStory.h"
#include "Fd2DosField.h"
#include "Fd2DosFieldEffects.h"
#include "Fd2DosSourceRaster.h"
namespace {
bool WalkJson(const FString& Path,TSharedPtr<FJsonObject>& Out)
{FString Text;return FFileHelper::LoadFileToString(Text,*Path)&&FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text),Out)&&Out;}
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFd2OriginalStoryWalkTest,"Fd2.Dos.OriginalStoryWalk",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FFd2OriginalStoryWalkTest::RunTest(const FString&)
{
    // SOURCE COMPONENT REVIEW. A real T10 legacy resource host supplies the
    // normal ReloadField32/E398 constructors. The entire observed DOS13ADC
    // actor/backing/VGA input replaces its mutable scene bytes before108CD.
    // This is not a natural136CC return or a captured108CD entry.
    const FString Root=FPaths::ProjectDir()/TEXT("Tests/Core/Fixtures/source-storywalk52");
    TSharedPtr<FJsonObject> Save,Original;FString Error;
    if(!WalkJson(FPaths::ProjectDir()/TEXT("Tests/Core/Fixtures/source-chapter5-exit45/natural-T10.fd2"),Save)||
       !WalkJson(Root/TEXT("source-storywalk.json"),Original))
    {AddError(TEXT("Original108CD component inputs absent"));return false;}
    FFd2DosAssets Assets;fd2::Database Data;fd2::Game Game;FFd2DosStory Story;FFd2DosField Field;FFd2IndexedCanvas Live;
    const auto Ok=[&](const fd2::CommandResult& R){if(!R.ok)AddError(UTF8_TO_TCHAR(R.message.c_str()));return R.ok;};
    TArray<uint8> CoreBytes;
    Story.SetSourceAudioHost(true,true);
    if(!Assets.Load(FPaths::ProjectContentDir()/TEXT("Dos"),Error)||!FFd2DosDatabase::Build(Assets.Data(),Data,Error)||
       !FBase64::Decode(Save->GetStringField(TEXT("core")),CoreBytes)||!Ok(Game.LoadDatabase(Data))||
       !Ok(Game.Deserialize(std::string(reinterpret_cast<const char*>(CoreBytes.GetData()),CoreBytes.Num())))||
       !Story.Initialize(Assets.Data(),Game,Error)||!Story.RestoreRuntimeState(Save->GetStringField(TEXT("source_context")),Save->GetStringField(TEXT("source_vm")),Error))
    {AddError(Error);return false;}
    if(!TestFalse(TEXT("Declared component starts from retained legacy allocation host"),Story.HasSourceHeap()))return false;
    Story.SetSourceAudioHost(true,true);Story.SetGlobal(0x3c03,32);
    if(!Story.ReloadField(Error)){AddError(Error);return false;}
    if(!TestEqual(TEXT("Actual map32 E398 group0 builds21 slots"),Story.View.Actors.Num(),21))return false;
    const auto Entry=Original->GetObjectField(TEXT("entry"));
    uint32 Units=0,Backing=0;
    if(!Story.ReadSourceMemory(0x3a45,4,Units,Error)||!Story.ReadSourceMemory(0x3a49,4,Backing,Error)){AddError(Error);return false;}
    TArray<uint8> Raw,Known;
    if(!FFileHelper::LoadFileToArray(Raw,*(Root/TEXT("entry-units.bin")))||!FFileHelper::LoadFileToArray(Known,*(Root/TEXT("entry-units.known")))||Raw.Num()!=1680||Known.Num()!=1680)
    {AddError(TEXT("Actual21-slot source input is incomplete"));return false;}
    // The original cache indices must already match their normal constructors.
    // The input binding is not permitted to invent a cache mapping.
    for(int32 I=0;I<21;++I){uint32 Cache=0;
        if(!Story.ReadSourceMemory(Units+I*80+2,1,Cache,Error)||Cache!=Raw[I*80+2])
        {AddError(FString::Printf(TEXT("Map32 native cache%d differs from observed raw slot%d cache%d"),Cache,I,Raw[I*80+2]));return false;}}
    Story.SceneBytes.Reset();
    for(int32 I=0;I<Raw.Num();++I)if(Known[I]&&Story.WriteMemory(Units+I,1,Raw[I])!=fd2::VmMemoryResult::Handled)
    {AddError(FString::Printf(TEXT("Observed source actor byte%d has no owner"),I));return false;}
    for(const auto& V:Entry->GetArrayField(TEXT("scalars")))
    {const auto S=V->AsObject();const auto Bound=Story.Context.BindGlobal(static_cast<uint32>(S->GetNumberField(TEXT("address"))),S->GetIntegerField(TEXT("width")),static_cast<uint32>(S->GetNumberField(TEXT("value"))));
        if(!Bound.ok){AddError(UTF8_TO_TCHAR(Bound.message.c_str()));return false;}}
    const auto BindBytes=[&](uint32 Address,const TCHAR* Name,const TCHAR* Mask,int32 Length){
        TArray<uint8> B,K;if(!FFileHelper::LoadFileToArray(B,*(Root/Name))||!FFileHelper::LoadFileToArray(K,*(Root/Mask))||B.Num()!=Length||K.Num()!=Length)return false;
        return Ok(Story.Vm.WriteMemoryKnown(Address,std::span<const uint8>(B.GetData(),B.Num()),std::span<const uint8>(K.GetData(),K.Num())));};
    if(!BindBytes(Backing,TEXT("entry-backing.bin"),TEXT("entry-backing.known"),153216)||
       !BindBytes(0xa0000,TEXT("entry-vga.bin"),TEXT("entry-vga.known"),64000))return false;
    Story.Actions.Reset();Story.ActionCursor=0;Story.ActionStarted=false;Story.ActionElapsed=0.;
    Story.SourceClockSeconds=Story.SourceExecutionSeconds=Entry->GetNumberField(TEXT("seconds"));
    Story.View.Active=true;Story.View.Completed=false;Story.View.Primitive=0x108cd;Story.PullSourcePresentation();
    TArray<FColor> Colors;uint32 Palette=0;
    if(!Story.ReadSourcePalette(Story.Context,Story.Vm,Colors,Palette,Error)){AddError(Error);return false;}
    Live.SetPalette(Colors);Story.DrawSourceDialogueVga(Live);
    Field.Initialize(Assets.Data());Field.SetSourceState(&Story.Context.State());Field.SetSourceContext(&Story.Context);
    Field.SetSourceMemoryReader([&](uint32 A,unsigned W,uint32& V,FString& Why){return Story.ReadSourceMemory(A,W,V,Why);});
    Field.SetIconResourceResolver([&](int32 S){return Story.SourceFieldIconResource(S);});
    Field.SetIconFrameResolver([&](int32 S,int32 D,int32 F){return Story.SourceFieldIconFrame(S,D,F);});
    Field.SetBackgroundResource(32,Story.View.BackgroundRevision);Field.SetBackgroundAlgorithmMap(32);
    Field.SetHighlightCells({},false);Field.SetHighlightPhaseOverride(-1);
    Story.SetExternalTextPaletteObserver([&](double At,TArray<FColor>& P){FFd2IndexedCanvas Frame;Frame.SetPalette(P);Field.ApplyPaletteCycle(At,Frame,true);P=Frame.PaletteColors();});
    const auto Frames=Original->GetArrayField(TEXT("frames"));int32 Copies=0,Sounds=0;bool Compared=true;uint64 SoundRevision=Story.View.SoundRevision;
    const auto CompareState=[&](const TSharedPtr<FJsonObject>& State,FString& Why){
        for(const auto& V:Entry->GetArrayField(TEXT("scalars"))){const auto S=V->AsObject();const uint32 A=static_cast<uint32>(S->GetNumberField(TEXT("address")));uint32 Actual=0;
            const double Expected=State->GetNumberField(FString::Printf(TEXT("0x%x"),A));
            if(!Story.ReadSourceMemory(A,S->GetIntegerField(TEXT("width")),Actual,Why))return false;
            if(Actual!=static_cast<uint32>(Expected)){Why=FString::Printf(TEXT("108CD copy%d global0x%x actual%u expected%.0f at%.12f"),Copies,A,Actual,Expected,Story.SourceExecutionSeconds);return false;}}
        if(!FMath::IsNearlyEqual(Story.SourceExecutionSeconds,State->GetNumberField(TEXT("seconds")),1.e-7))
        {Why=FString::Printf(TEXT("108CD copy%d seconds actual%.12f expected%.12f"),Copies,Story.SourceExecutionSeconds,State->GetNumberField(TEXT("seconds")));return false;}return true;};
    const auto CompareUnits=[&](const FString& Name,const FString& Mask,FString& Why){
        TArray<uint8> B,K;if(!FFileHelper::LoadFileToArray(B,*(Root/Name))||!FFileHelper::LoadFileToArray(K,*(Root/Mask))||B.Num()!=1680||K.Num()!=1680){Why=TEXT("Original raw frame absent");return false;}
        for(int32 I=0;I<B.Num();++I){uint32 A=0;FString Local;const bool Present=Story.ReadSourceMemory(Units+I,1,A,Local);
            if(Present!=(K[I]!=0)||(Present&&A!=B[I])){Why=FString::Printf(TEXT("108CD copy%d raw%d+0x%x actual%u known%d expected%u known%d"),Copies,I/80,I%80,A,Present,B[I],K[I]);return false;}}return true;};
    Story.SetSourceFieldSurface(Assets,[&](FFd2IndexedCanvas& Out){Out=Live;},
        [&](FFd2IndexedCanvas& Out,EFd2FieldEffectDrawPart Part,double At,int32 Rows,bool Cycle,FString& Why){
            const auto& V=Story.View;const FIntPoint Camera=V.CameraCell*24;
            if(Cycle){Why=TEXT("108CD has no additionalF3F4 DAC cycle");return false;}
            if(Part==EFd2FieldEffectDrawPart::TerrainOnly){
                FFd2SourceFieldCoordinates C;C.TileCamera=Story.SourceStoryWalkTerrainCamera();C.TileCount={13,9};
                return Field.DrawBase(32,Camera,At,Assets,Out,FIntPoint::ZeroValue,Rows,&Why,&C);}
            if(Part!=EFd2FieldEffectDrawPart::UnitsAndForeground){Why=TEXT("108CD emitted an unobserved raster part");return false;}
            for(const auto& A:V.Actors)if(!A.Dead){
                Field.AdvanceSpriteClock(At);
                if(A.Cell.X<V.CameraCell.X-1||A.Cell.X>V.CameraCell.X+13||A.Cell.Y<V.CameraCell.Y-1||A.Cell.Y>V.CameraCell.Y+9)continue;
                uint32 Flags=0,Status=0;if(!Story.ReadSourceMemory(Units+A.RuntimeSlot*80+5,1,Flags,Why)||!Story.ReadSourceMemory(Units+A.RuntimeSlot*80+0x26,1,Status,Why))return false;
                const auto* Sprite=Assets.Image(FString::Printf(TEXT("icons/%04d"),Story.SourceFieldIconFrame(A.RuntimeSlot,A.Facing,Status?0:A.IconFrame)));
                if(!Sprite){Why=TEXT("108CD FF28 exact cache frame absent");return false;}
                Out.Blit(*Sprite,4+A.Cell.X*24+FMath::RoundToInt(A.PixelOffset.X)-Camera.X+(Status?Field.ParalyzeOffset():0),
                    4+A.Cell.Y*24+FMath::RoundToInt(A.PixelOffset.Y)-Camera.Y-6,(Flags&0x80)!=0);
            }
            return Field.DrawForeground(32,Camera,At,Assets,Out,Rows,&Why);
        },[&](const FFd2IndexedCanvas& Out,int32){
            Live=Out;if(!Compared)return;if(Copies>=Frames.Num()){Compared=false;Error=TEXT("Extra108CD field copy");return;}
            const auto Expected=Frames[Copies]->AsObject();
            Compared=CompareState(Expected->GetObjectField(TEXT("state")),Error)&&CompareUnits(Expected->GetStringField(TEXT("unit_file")),Expected->GetStringField(TEXT("known_file")),Error);
            TArray<uint8> B,K;
            if(Compared)Compared=FFileHelper::LoadFileToArray(B,*(Root/Expected->GetStringField(TEXT("vga_file"))))&&FFileHelper::LoadFileToArray(K,*(Root/Expected->GetStringField(TEXT("vga_known_file"))));
            if(Compared){if(B.Num()!=64000||K.Num()!=64000){Compared=false;Error=TEXT("108CD completeVGA fixture absent");}
                else for(int32 I=0;I<64000;++I)if(Live.SourceKnownMask()[I]!=(K[I]!=0)||(K[I]&&Live.Pixels()[I]!=B[I]))
                {Compared=false;Error=FString::Printf(TEXT("108CD copy%d VGA(%d,%d) actual%u known%d expected%u known%d"),Copies,I%320,I/320,Live.Pixels()[I],Live.SourceKnownMask()[I],B[I],K[I]);break;}}
            if(Compared){TArray<uint8> Actual,ActualKnown;fd2::VmMemoryRegion Snapshot;
                // This declared legacy host retains the mapped3A49 field owner.
                // Capture its complete bytes/mask without requiring a physical-heap registry.
                Compared=FFd2DosSourceRaster::CaptureFieldBacking(Story.Vm,Snapshot,Error);
                if(Compared&&Snapshot.address!=Backing)
                {Compared=false;Error=TEXT("108CD changed the fixture's actual field backing owner");}
                if(Compared){Actual.Append(Snapshot.bytes.data(),Snapshot.bytes.size());ActualKnown.Append(Snapshot.initialized.data(),Snapshot.initialized.size());
                    Compared=FFileHelper::LoadFileToArray(B,*(Root/Expected->GetStringField(TEXT("backing_file"))))&&
                        FFileHelper::LoadFileToArray(K,*(Root/Expected->GetStringField(TEXT("backing_known_file"))));}
                if(Compared){if(B.Num()!=153216||K.Num()!=153216||Actual.Num()!=153216||ActualKnown.Num()!=153216){Compared=false;Error=TEXT("108CD complete backing fixture absent");}
                    else for(int32 I=0;I<153216;++I)if(ActualKnown[I]!=(K[I]!=0)||(K[I]&&Actual[I]!=B[I]))
                    {Compared=false;Error=FString::Printf(TEXT("108CD copy%d backing+0x%x actual%u known%d expected%u known%d"),Copies,I,Actual[I],ActualKnown[I],B[I],K[I]);break;}}}
            if(Story.View.SoundRevision!=SoundRevision){SoundRevision=Story.View.SoundRevision;++Sounds;
                if(Story.View.SoundSub!=9||Story.View.SoundLoopCount!=1||Story.View.SoundChannel!=0||Story.View.SoundRawPcm.IsEmpty())
                {Compared=false;Error=TEXT("108CD original231DE sample9 did not reach its actual PCM consumer");}}
            ++Copies;
        });
    if(!CompareState(Original->GetObjectField(TEXT("before")),Error)||!Story.BeginSourceStoryWalk(2,Error)||!Compared){AddError(Error);return false;}
    if(!TestEqual(TEXT("First10BA8 returns immediately, so two copies precede first yield"),Copies,2))return false;
    FString C,V,SaveError;if(Story.SaveRuntimeState(C,V,SaveError)){AddError(TEXT("Active108CD allowed field save"));return false;}
    for(int32 N=0;Story.SourceStoryWalker.Active()&&N<6;++N)
        if(!Story.SourceStoryWalker.Advance(Story.SourceStoryWalker.WaitUntil(),Error)||!Compared){AddError(Error);return false;}
    Story.SourceExecutionSeconds=Story.SourceStoryWalker.SourceSeconds();
    if(Story.SourceStoryWalker.Active()||Copies!=6||!CompareState(Original->GetObjectField(TEXT("after")),Error)||
       !CompareUnits(Original->GetStringField(TEXT("final_unit_file")),Original->GetStringField(TEXT("final_known_file")),Error))
    {AddError(Error.IsEmpty()?TEXT("Original108CD failed its complete six copies and1118C/10580 RET"):Error);return false;}
    TestEqual(TEXT("Original six2F978 calls emit sample9 once"),Sounds,1);
    TestEqual(TEXT("Original walk preserves gameplay RNG"),Game.State().rng,uint16(53427));
    return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFd2OriginalStoryBiosWaitTest,"Fd2.Dos.OriginalStoryBiosWait",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FFd2OriginalStoryBiosWaitTest::RunTest(const FString&)
{
    // Reuse the exact accepted151F1 entry/RET observations. This exercises the
    // ordinary Story consumer directly; it does not claim an outer D47 run.
    TSharedPtr<FJsonObject> Save,Original;FString Error;
    if(!WalkJson(FPaths::ProjectDir()/TEXT("Tests/Core/Fixtures/source-chapter5-exit45/natural-T10.fd2"),Save)||
       !WalkJson(FPaths::ProjectDir()/TEXT("Tests/Core/Fixtures/source-storywalk52/ordinary151F1.json"),Original))
    {AddError(TEXT("Original151F1 input absent"));return false;}
    FFd2DosAssets Assets;fd2::Database Data;
    if(!Assets.Load(FPaths::ProjectContentDir()/TEXT("Dos"),Error)||!FFd2DosDatabase::Build(Assets.Data(),Data,Error)){AddError(Error);return false;}
    for(const auto& V:Original->GetArrayField(TEXT("waits")))
    {
        const auto Event=V->AsObject(),Before=Event->GetObjectField(TEXT("before")),After=Event->GetObjectField(TEXT("after"));
        fd2::Game Game;FFd2DosStory Story;TArray<uint8> CoreBytes;
        const auto Ok=[&](const fd2::CommandResult& R){if(!R.ok)AddError(UTF8_TO_TCHAR(R.message.c_str()));return R.ok;};
        if(!FBase64::Decode(Save->GetStringField(TEXT("core")),CoreBytes)||!Ok(Game.LoadDatabase(Data))||
           !Ok(Game.Deserialize(std::string(reinterpret_cast<const char*>(CoreBytes.GetData()),CoreBytes.Num())))||
           !Story.Initialize(Assets.Data(),Game,Error)||!Story.RestoreRuntimeState(Save->GetStringField(TEXT("source_context")),Save->GetStringField(TEXT("source_vm")),Error))
        {AddError(Error);return false;}
        const uint32 Globals[]={0x4132,0x3afb,0x3aa9,0x3aad,0x3ab1,0x3ab5,0x3ab9,0x3abd,0x3c07,0x3c0b,0x3c0f,0x3a2c,0x1a83};
        for(const uint32 A:Globals)Story.Context.BindGlobal(A,A==0x4132?1:4,static_cast<uint32>(Before->GetNumberField(FString::Printf(TEXT("0x%x"),A))));
        Story.TextSkipKeyPending=Story.EndingKeyPending=Before->GetIntegerField(TEXT("0x41c"))!=Before->GetIntegerField(TEXT("0x41a"));
        Story.SourceClockSeconds=Story.SourceExecutionSeconds=Before->GetNumberField(TEXT("seconds"));
        Story.View.Active=true;Story.View.Completed=false;Story.PullSourcePresentation();
        const auto GameBefore=Game.Serialize();const auto ActorsBefore=Story.View.Actors;
        fd2::ScriptVm Args;Args.MapMemory(0x60000000,{0,0,0,0,1,0,0,0});Args.SetRegister(fd2::VmRegister::Esp,0x60000000);
        const auto Call=Story.Call(Args,{0x151f1,0,0});uint32 Tick=0;
        if(!TestTrue(TEXT("Ordinary151F1 yields its real BIOS action"),Call.disposition==fd2::VmCallDisposition::Yielded&&Story.Actions.Num()==1&&Story.SourceStoryWaitActive())||
           !Story.ReadGlobal(0x3a2c,Tick)||!TestEqual(TEXT("151F1 entry writes signed currentBIOS"),Tick,static_cast<uint32>(Before->GetIntegerField(TEXT("bios")))))return false;
        const auto Action=Story.Actions[0];
        const double End=After->GetNumberField(TEXT("seconds")),Duration=End-Story.SourceExecutionSeconds;
        if(!TestTrue(TEXT("151F1 ends at the source absoluteBIOS boundary"),FMath::IsNearlyEqual(Action.Duration,Duration,1.e-9)))return false;
        Story.BeginAction(Action);Story.ActionElapsed=Duration*.5;Story.SourceExecutionSeconds+=Duration*.5;Story.UpdateAction(Action,.5);
        if(!TestTrue(TEXT("Ordinary source waiting retains presentation ownership during its interior"),Story.SourceStoryWaitActive()))return false;
        Story.SourceClockSeconds=Story.SourceExecutionSeconds=End;Story.ActionElapsed=Duration;Story.UpdateAction(Action,1.);Story.EndAction(Action);++Story.ActionCursor;
        if(!TestFalse(TEXT("151F1 owner ends on the actual return boundary"),Story.SourceStoryWaitActive()))return false;
        for(const uint32 A:Globals){uint32 Actual=0;if(!Story.ReadSourceMemory(A,A==0x4132?1:4,Actual,Error))return false;
            if(!TestEqual(FString::Printf(TEXT("151F1 exact after global0x%x"),A),Actual,static_cast<uint32>(After->GetNumberField(FString::Printf(TEXT("0x%x"),A)))))return false;}
        if(!TestTrue(TEXT("151F1 has no source actor or gameplay write"),Game.Serialize()==GameBefore))return false;
        if(!TestEqual(TEXT("151F1 retains all presentation actors"),Story.View.Actors.Num(),ActorsBefore.Num()))return false;
        for(int32 I=0;I<ActorsBefore.Num();++I){const auto& A=ActorsBefore[I];const auto& B=Story.View.Actors[I];
            if(A.Cell!=B.Cell||A.Facing!=B.Facing||A.WalkPhase!=B.WalkPhase||A.PixelOffset!=B.PixelOffset||A.IconFrame!=B.IconFrame||A.RawFlags!=B.RawFlags)
            {AddError(TEXT("Ordinary151F1 unexpectedly updated a field actor"));return false;}}
        const bool Keys=After->GetIntegerField(TEXT("0x41c"))!=After->GetIntegerField(TEXT("0x41a"));
        if(!TestTrue(TEXT("151F1 does not consume source keys"),Story.TextSkipKeyPending==Keys&&Story.EndingKeyPending==Keys))return false;
        // Zero-tick is the same verified original conditional loop and must
        // still perform the entry/return3A2C store without enqueuing a frame.
        // MapMemory is read-only by default. Supply a separately bound zero
        //argument; mutating the earlier immutable1 was rejected by the VM.
        fd2::ScriptVm ZeroArgs;
        if(!Ok(ZeroArgs.MapMemory(0x60000000,{0,0,0,0,0,0,0,0})))return false;
        ZeroArgs.SetRegister(fd2::VmRegister::Esp,0x60000000);uint32 ZeroInput=1;
        if(!TestTrue(TEXT("Zero wait receives its real immutable0 argument"),ZeroArgs.ReadArgument(0,ZeroInput)&&ZeroInput==0))return false;
        const auto Zero=Story.Call(ZeroArgs,{0x151f1,0,0});
        if(!TestTrue(TEXT("151F1(0) returns currentEAX immediately"),Zero.disposition==fd2::VmCallDisposition::Completed&&Zero.writesEax&&Zero.eax==static_cast<uint32>(After->GetIntegerField(TEXT("bios")))&&Story.Actions.IsEmpty()))return false;
    }
    return !HasAnyErrors();
}
#endif
