#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "Misc/Paths.h"
#include "Misc/FileHelper.h"
#include "Misc/Base64.h"
#include "HAL/FileManager.h"
#include "Serialization/JsonSerializer.h"
#include "Fd2DosAssets.h"
#include "Fd2DosDatabase.h"
#include "Fd2DosStory.h"
#include "Fd2DosField.h"
#include "Fd2DosFieldEffects.h"
#include "Fd2DosTown.h"
#include "InputCoreTypes.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFd2OriginalChapter13FocusTest,"Fd2.Dos.OriginalChapter13Focus",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FFd2OriginalChapter13FocusTest::RunTest(const FString&)
{
    // Explicit component: retained actualT10 party plus sourceE9ED identities
    //13/14/17 required by B12 text. Public BeginIntro(13) executes whole B12.
    //Only its final104C3 input clock/camera is declared below; no natural
    //chapter13 progress or whole-VGA pixel identity is claimed.
    const FString Root=FPaths::ProjectDir()/TEXT("Tests/Core/Fixtures/source-chapter5-exit45");
    const FString ExpectedPath=FPaths::ProjectDir()/TEXT("Tests/Core/Fixtures/source-chapters11-20-48/source-focus.json");
    FString Text,Error;TSharedPtr<FJsonObject> Save,Original;
    const auto Json=[&](const TCHAR* Name,TSharedPtr<FJsonObject>& Out){return FFileHelper::LoadFileToString(Text,*(Root/Name))&&FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text),Out);};
    if(!Json(TEXT("natural-T10.fd2"),Save)||!(FFileHelper::LoadFileToString(Text,*ExpectedPath)&&FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text),Original))){AddError(TEXT("Missing original map12 focus component input"));return false;}
    FFd2DosAssets Assets;fd2::Database Data;fd2::Game Game;FFd2DosStory Story;FFd2DosField Field;FFd2IndexedCanvas Live;
    const auto Ok=[&](const fd2::CommandResult& R){if(!R.ok)AddError(UTF8_TO_TCHAR(R.message.c_str()));return R.ok;};
    TArray<uint8> CoreBytes;
    if(!Assets.Load(FPaths::ProjectContentDir()/TEXT("Dos"),Error)||!FFd2DosDatabase::Build(Assets.Data(),Data,Error)||
       !FBase64::Decode(Save->GetStringField(TEXT("core")),CoreBytes)||!Ok(Game.LoadDatabase(Data))||
       !Ok(Game.Deserialize(std::string(reinterpret_cast<const char*>(CoreBytes.GetData()),CoreBytes.Num())))||
       !Story.Initialize(Assets.Data(),Game,Error)||!Story.RestoreRuntimeState(Save->GetStringField(TEXT("source_context")),Save->GetStringField(TEXT("source_vm")),Error))
    {AddError(Error);return false;}
    if(!TestEqual(TEXT("actual natural starting chapter"),Game.State().chapter.value,5)||
       !TestEqual(TEXT("actual natural starting turn"),Game.State().turn,10)||
       !TestEqual(TEXT("actual natural starting RNG"),int32(Game.State().rng),53427)||
       !TestEqual(TEXT("actual persistent party has not yet recruited Marie"),int32(Game.State().party.size()),7))return false;
    auto* Source=Story.SourceRuntime();if(!Source){AddError(TEXT("Natural source owner absent"));return false;}
    for(const uint8 Identity:{13,14,17})
    {
        fd2::ScriptVm Args;
        if(!Ok(Args.MapMemory(0x60000000,{0,0,0,0,Identity,0,0,0})))return false;
        Args.SetRegister(fd2::VmRegister::Esp,0x60000000);
        const auto Result=Source->Call(Args,{0xe9ed,0,0});
        if(Result.disposition!=fd2::VmCallDisposition::Completed)
        {AddError(UTF8_TO_TCHAR(Result.message.c_str()));return false;}
    }
    Field.Initialize(Assets.Data());Field.SetSourceState(&Source->State());Field.SetSourceContext(Source);
    Field.SetSourceMemoryReader([&](uint32 A,unsigned W,uint32& V,FString& Why){return Story.ReadSourceMemory(A,W,V,Why);});
    Field.SetIconResourceResolver([&](int32 S){return Story.SourceFieldIconResource(S);});
    Field.SetIconFrameResolver([&](int32 S,int32 D,int32 F){return Story.SourceFieldIconFrame(S,D,F);});
    if(Story.HasSourceHeap())
    {
        FFd2SourceBackgroundHost B;
        B.ReadMasked=[&](uint32 G,int64 O,int32 N,TArray<uint8>& V,TArray<uint8>& K,FString& Why){return Story.ReadSourceBackground(G,O,N,V,K,Why);};
        B.CopyWords=[&](uint32 S,int64 SO,uint32 D,int64 DO,int32 N,FString& Why){return Story.CopySourceBackgroundWords(S,SO,D,DO,N,Why);};
        B.Rotate=[&](FString& Why){return Story.RotateSourceBackground(Why);};Field.SetSourceBackgroundHost(MoveTemp(B));
    }
    if(const auto* P=Assets.Palette(TEXT("master")))Live.SetPalette(*P);
    if(!Story.ReadSourceFieldViewport(Live,0,192,Error,true)){AddError(Error);return false;}
    double Seconds=2000.013;int32 Draws=0,Copies=0;bool Capturing=false;
    const auto& Cases=Original->GetArrayField(TEXT("cases"));
    TSharedPtr<FJsonObject> CurrentCase=Cases[0]->AsObject();
    TArray<TSharedPtr<FJsonValue>> Frames=CurrentCase->GetArrayField(TEXT("frames"));
    TArray<TSharedPtr<FJsonValue>> ObservedFrames;
    Story.SetSourceFieldSurface(Assets,[&](FFd2IndexedCanvas& Out){Out=Live;},
        [&](FFd2IndexedCanvas& Out,EFd2FieldEffectDrawPart Part,double At,int32 Rows,bool Cycle,FString& Why){
            const auto& V=Story.Presentation();const FIntPoint Camera=V.CameraCell*24;
            uint32 Algorithm=0,Mode=0,Cols=0,VisibleRows=0;
            if(!Story.ReadSourceMemory(0x3c03,4,Algorithm,Why)||!Story.ReadSourceMemory(0x1a83,4,Mode,Why)||
               !Story.ReadSourceMemory(0x1a87,4,Cols,Why)||!Story.ReadSourceMemory(0x1a8b,4,VisibleRows,Why))return false;
            if(Capturing)
            {
                if(Algorithm!=12||Rows!=192||!Cycle||Part!=EFd2FieldEffectDrawPart::Full||
                   (V.Primitive!=0x104c3&&V.Primitive!=0x10432)||Draws>=Frames.Num())
                {Why=TEXT("Ordinary focus must complete its original F3F4(0) surface");return false;}
                const auto Expected=Frames[Draws]->AsObject()->GetObjectField(TEXT("after"));
                const auto Before=Frames[Draws]->AsObject()->GetObjectField(TEXT("before"));
                const auto& Cam=Expected->GetArrayField(TEXT("camera"));const auto& Cursor=Expected->GetArrayField(TEXT("cursor"));
                const auto& Rel=Expected->GetArrayField(TEXT("relative_cursor"));
                uint32 Fast=0,Slow=0,Last=0,RelativeX=0,RelativeY=0;
                if(!Source->ReadGlobal(0x3ab9,4,RelativeX).ok||!Source->ReadGlobal(0x3abd,4,RelativeY).ok||
                   !Source->ReadGlobal(0x3c07,4,Fast).ok||!Source->ReadGlobal(0x3c0b,4,Slow).ok||!Source->ReadGlobal(0x3c0f,4,Last).ok)return false;
                const bool Keys=Before->GetBoolField(TEXT("key_pending"));
                if(RelativeX!=uint32(Rel[0]->AsNumber())||RelativeY!=uint32(Rel[1]->AsNumber())||
                   Mode!=uint32(Expected->GetIntegerField(TEXT("mode")))||
                   V.CameraCell!=FIntPoint(Cam[0]->AsNumber(),Cam[1]->AsNumber())||V.CursorCell!=FIntPoint(Cursor[0]->AsNumber(),Cursor[1]->AsNumber())||
                   Fast!=uint32(Expected->GetIntegerField(TEXT("fast")))||Slow!=uint32(Expected->GetIntegerField(TEXT("slow")))||Last!=uint32(Expected->GetIntegerField(TEXT("last_tick")))||
                   !FMath::IsNearlyEqual(At,Expected->GetNumberField(TEXT("seconds")),1.e-6)||Story.EndingKeyPending!=Keys||Story.TextSkipKeyPending!=Keys)
                {Why=FString::Printf(TEXT("Original10432 %s copy%d: actual cam%d,%d cursor%d,%d rel%u,%u mode%u fast%u slow%u last%u seconds%.12f keys%d,%d; expected cam%.0f,%.0f cursor%.0f,%.0f rel%.0f,%.0f mode%d fast%d slow%d last%d seconds%.12f keys%d,%d"),
                    *CurrentCase->GetStringField(TEXT("name")),Draws,V.CameraCell.X,V.CameraCell.Y,V.CursorCell.X,V.CursorCell.Y,RelativeX,RelativeY,Mode,Fast,Slow,Last,At,Story.EndingKeyPending,Story.TextSkipKeyPending,
                    Cam[0]->AsNumber(),Cam[1]->AsNumber(),Cursor[0]->AsNumber(),Cursor[1]->AsNumber(),Rel[0]->AsNumber(),Rel[1]->AsNumber(),Expected->GetIntegerField(TEXT("mode")),
                    Expected->GetIntegerField(TEXT("fast")),Expected->GetIntegerField(TEXT("slow")),Expected->GetIntegerField(TEXT("last_tick")),Expected->GetNumberField(TEXT("seconds")),Keys,Keys);return false;}
                auto Row=MakeShared<FJsonObject>();Row->SetStringField(TEXT("case"),CurrentCase->GetStringField(TEXT("name")));
                Row->SetNumberField(TEXT("x"),V.CameraCell.X);Row->SetNumberField(TEXT("y"),V.CameraCell.Y);Row->SetNumberField(TEXT("seconds"),At);ObservedFrames.Add(MakeShared<FJsonValueObject>(Row));
            }
            Field.SetBackgroundResource(V.BackgroundResourceMap,V.BackgroundRevision);Field.SetBackgroundAlgorithmMap(Algorithm);
            Field.SetHighlightCells({},false);Field.SetHighlightPhaseOverride(-1);
            FFd2SourceFieldCoordinates Coordinates;Coordinates.TileCamera=V.CameraCell;Coordinates.TileCount={13,Rows==193?9:8};
            if(Part==EFd2FieldEffectDrawPart::Full&&Cycle)Field.ApplyPaletteCycle(At,Out,true);
            if((Part==EFd2FieldEffectDrawPart::Full||Part==EFd2FieldEffectDrawPart::TerrainOnly)&&
               !Field.DrawBase(V.CurrentMap,Camera,At,Assets,Out,FIntPoint::ZeroValue,Rows,&Why,&Coordinates))return false;
            if(Part==EFd2FieldEffectDrawPart::Full&&!Field.DrawCursor(V.CameraCell,V.CursorCell,Mode,Assets,Out,Why))return false;
            if(Part!=EFd2FieldEffectDrawPart::TerrainOnly)
            {
                TArray<const FFd2DosStoryActor*> Actors;for(const auto& A:V.Actors)if(!A.Dead)Actors.Add(&A);
                Actors.Sort([](const FFd2DosStoryActor& A,const FFd2DosStoryActor& B){return A.RuntimeSlot<B.RuntimeSlot;});
                if(!Actors.IsEmpty())Field.AdvanceSpriteClock(At);
                for(const auto* A:Actors)
                {
                    if(A->Cell.X<V.CameraCell.X-1||A->Cell.X>V.CameraCell.X+int32(Cols)||A->Cell.Y<V.CameraCell.Y-1||A->Cell.Y>V.CameraCell.Y+int32(VisibleRows)+1)continue;
                    uint32 Flags=0,Paralyzed=0;const uint32 Base=fd2::SourceRuntimeContext::UnitBuffer+A->RuntimeSlot*80;
                    if(Source->ReadMemory(Base+5,1,Flags)!=fd2::VmMemoryResult::Handled||Source->ReadMemory(Base+0x26,1,Paralyzed)!=fd2::VmMemoryResult::Handled)
                    {Why=TEXT("Declared exit actor has an unbound actual flag/pose consumer");return false;}
                    const auto* Im=Assets.Image(FString::Printf(TEXT("icons/%04d"),Story.SourceFieldIconFrame(A->RuntimeSlot,A->Facing,Paralyzed?0:A->IconFrame)));
                    if(!Im){Why=TEXT("Declared exit actor lacks its actual source icon");return false;}
                    Out.Blit(*Im,4+A->Cell.X*24-Camera.X+(Paralyzed?Field.ParalyzeOffset():0),4+A->Cell.Y*24-Camera.Y-6,(Flags&0x80)!=0);
                }
                if(Part!=EFd2FieldEffectDrawPart::UnitsOnly&&!Field.DrawForeground(V.CurrentMap,Camera,At,Assets,Out,Rows,&Why))return false;
            }
            if(Part==EFd2FieldEffectDrawPart::Full)Field.DrawHud(V.CurrentMap,Camera,V.CursorCell,Game,Assets,Out,true);
            if(Capturing)++Draws;return true;
        },[&](const FFd2IndexedCanvas& Out,int32){Live=Out;if(Capturing){++Copies;Story.TextSkipKeyPending=Story.EndingKeyPending=true;}});
    Story.SetExternalTextPaletteObserver([&](double At,TArray<FColor>& Palette){FFd2IndexedCanvas Frame;Frame.SetPalette(Palette);Field.ApplyPaletteCycle(At,Frame,true);Palette=Frame.PaletteColors();});
    Story.SyncFieldPresentation({Save->GetIntegerField(TEXT("camera_x"))/24,Save->GetIntegerField(TEXT("camera_y"))/24},
        {Save->GetIntegerField(TEXT("cursor_x")),Save->GetIntegerField(TEXT("cursor_y"))});
    Story.Advance(0.,Seconds);
    const auto SeedCase=[&](int32 Index)
    {
        CurrentCase=Cases[Index]->AsObject();Frames=CurrentCase->GetArrayField(TEXT("frames"));Draws=Copies=0;
        const auto Before=CurrentCase->GetObjectField(TEXT("before"));
        const auto& Cam=Before->GetArrayField(TEXT("camera"));const auto& Cursor=Before->GetArrayField(TEXT("cursor"));
        const auto& Relative=Before->GetArrayField(TEXT("relative_cursor"));
        const uint32 Addresses[]={0x3aa9,0x3aad,0x3ab1,0x3ab5,0x3ab9,0x3abd,0x1a83,0x3c07,0x3c0b,0x3c0f};
        const uint32 Values[]={uint32(Cam[0]->AsNumber()),uint32(Cam[1]->AsNumber()),uint32(Cursor[0]->AsNumber()),uint32(Cursor[1]->AsNumber()),
            uint32(Relative[0]->AsNumber()),uint32(Relative[1]->AsNumber()),uint32(Before->GetIntegerField(TEXT("mode"))),0,0,uint32(Before->GetIntegerField(TEXT("last_tick")))};
        for(int32 I=0;I<UE_ARRAY_COUNT(Addresses);++I)if(!Ok(Source->BindGlobal(Addresses[I],4,Values[I])))return false;
        Seconds=Before->GetNumberField(TEXT("seconds"));Story.SourceClockSeconds=Story.SourceExecutionSeconds=Seconds;
        Story.PullSourcePresentation();Story.TextSkipKeyPending=Story.EndingKeyPending=true;Capturing=true;return true;
    };
    TArray<TSharedPtr<FJsonValue>> Stages;
    const auto CheckCase=[&](uint16 Rng)
    {
        if(Story.Presentation().Faulted){AddError(Story.Presentation().Error);return false;}
        const auto Expected=CurrentCase->GetObjectField(TEXT("after"));
        const bool Keys=Expected->GetBoolField(TEXT("key_pending"));
        if(!TestEqual(TEXT("every original F3F4 has actual draw"),Draws,Frames.Num())||
           !TestEqual(TEXT("every actual draw has a completed field copy"),Copies,Frames.Num())||
           !TestEqual(TEXT("focus does not consume RNG"),Game.State().rng,Rng)||
           !TestEqual(TEXT("original final text key state"),Story.TextSkipKeyPending,Keys)||
           !TestEqual(TEXT("original final ending key state"),Story.EndingKeyPending,Keys)||
           !TestTrue(TEXT("source final BIOS return seconds"),FMath::IsNearlyEqual(Story.SourceExecutionSeconds,Expected->GetNumberField(TEXT("seconds")),1.e-6)))return false;
        auto Row=MakeShared<FJsonObject>();Row->SetStringField(TEXT("case"),CurrentCase->GetStringField(TEXT("name")));
        Row->SetNumberField(TEXT("draws"),Draws);Row->SetNumberField(TEXT("copies"),Copies);Row->SetNumberField(TEXT("return_seconds"),Story.SourceExecutionSeconds);
        Stages.Add(MakeShared<FJsonValueObject>(Row));Capturing=false;return true;
    };
    //Run all B12 setup/text consumers, stopping at its last real text wait.
    //No focus call or script PC is injected into the VM.
    if(!Story.BeginIntro(13,Error)){AddError(Error);return false;}
    bool FoundFinalWait=false;int32 TextConfirms=0;
    for(int32 I=0;I<200000&&Story.Presentation().Active&&!Story.Presentation().Faulted;++I)
    {
        Story.DrawSourceDialogue(Assets,Live);Story.DrawSourcePalette(Assets,Live);
        if(Story.Presentation().AwaitingConfirmation)
        {
            if(Story.TextEnded){FoundFinalWait=true;break;}
            ++TextConfirms;if(!Story.Confirm())break;
        }
        Seconds+=1./120.;Story.Advance(1./120.,Seconds);
    }
    if(!FoundFinalWait||Story.Presentation().Faulted){AddError(TEXT("B12 did not reach its source final text wait: ")+Story.Presentation().Error);return false;}
    if(!TestEqual(TEXT("actual B12 source text callsite"),Story.Presentation().SourcePc,0x30954)||
       !TestEqual(TEXT("original map12 loaded"),Game.State().map.value,12)||
       !TestEqual(TEXT("original map12 first player placement"),Game.State().units[0].cell,fd2::Cell{3,15}))return false;
    if(!SeedCase(0))return false;const uint16 Rng=Game.State().rng;++TextConfirms;
    if(!Story.Confirm()){AddError(Story.Presentation().Error);return false;}
    if(!TestEqual(TEXT("initial copy and first direction copy occur before first BIOS yield"),Copies,2)||
       !TestTrue(TEXT("ordinary focus owns copied frame during wait"),Story.SourceStoryFocusActive())||
       !TestFalse(TEXT("ordinary field owner cannot redraw during focus"),Story.SourceFieldBackingActive()))return false;
    //Deliberately finish the first BIOS wait exactly. The next source step
    //must draw now, even though no host time remains for its following wait.
    constexpr double Tick=65536./1193182.;
    const double FirstEnd=(FMath::FloorToDouble(Seconds/Tick+1.e-9)+1)*Tick;
    Story.Advance(FirstEnd-Seconds,FirstEnd);Seconds=FirstEnd;
    if(!TestEqual(TEXT("BIOS boundary enters next F2xx before yielding"),Copies,3))return false;
    for(int32 I=0;I<1000&&Story.Presentation().Active&&!Story.Presentation().Faulted;++I)
    {Seconds+=1./120.;Story.Advance(1./120.,Seconds);}
    //Report the actual first drawing/clock fault before the enclosing idle
    //assertion; a fault intentionally retains Active and otherwise hides why.
    if(!CheckCase(Rng)||!TestFalse(TEXT("complete B12 returns idle"),Story.Presentation().Active))return false;
    if(!TestFalse(TEXT("returned focus releases copied-frame owner"),Story.SourceStoryFocusActive()))return false;
    //Three narrow original10432 counterexamples cover its no-wait branches
    //and same-target semantics using the same real field resources.
    for(int32 Index=1;Index<Cases.Num();++Index)
    {
        if(!SeedCase(Index))return false;const auto& Args=CurrentCase->GetArrayField(TEXT("args"));
        fd2::ScriptVm Abi;std::vector<uint8> Bytes(12,0);Bytes[4]=uint8(Args[0]->AsNumber());Bytes[8]=uint8(Args[1]->AsNumber());
        if(!Ok(Abi.MapMemory(0x60000000,std::move(Bytes))))return false;Abi.SetRegister(fd2::VmRegister::Esp,0x60000000);
        const auto Result=Story.Call(Abi,{0x10432,0,0});
        if(Result.disposition!=fd2::VmCallDisposition::Completed){AddError(UTF8_TO_TCHAR(Result.message.c_str()));return false;}
        if(!CheckCase(Rng))return false;
    }
    Story.TextSkipKeyPending=Story.EndingKeyPending=false;FString ContextSave,VmSave;
    if(!Story.SaveRuntimeState(ContextSave,VmSave,Error)){AddError(Error);return false;}
    auto Report=MakeShared<FJsonObject>();Report->SetBoolField(TEXT("ok"),true);Report->SetArrayField(TEXT("cases"),Stages);Report->SetArrayField(TEXT("focus_frames"),ObservedFrames);
    Report->SetNumberField(TEXT("B12_text_confirmations"),TextConfirms);
    Report->SetStringField(TEXT("scope"),TEXT("Explicit actualT10 party plus originalE9ED13/14/17; complete productionB12 and original104C3 tail; every10432 camera/cursor/100C5/BIOS/copy/key order and three direct source-call branches. OriginalISA binds Sol plus14 dead vacant records; no whole-VGA identity, natural chapter13 progress or shared-heap history claim."));
    FJsonSerializer::Serialize(Report,TJsonWriterFactory<>::Create(&Text));const FString Output=FPaths::ProjectSavedDir()/TEXT("Checks");IFileManager::Get().MakeDirectory(*Output,true);
    return FFileHelper::SaveStringToFile(Text,*(Output/TEXT("chapter13-focus48-native.json")),FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
}
#endif
