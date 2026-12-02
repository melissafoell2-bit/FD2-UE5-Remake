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

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFd2OriginalChapter9PanTest,"Fd2.Dos.OriginalChapter9Pan",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FFd2OriginalChapter9PanTest::RunTest(const FString&)
{
    // This component retains actualT10 party records and explicitly dispatches
    // B8/map8, then original D31. It is not natural chapter9 campaign progress.
    // Camera/clock expectations come from complete unchanged original D31 ISA;
    // its vacant-party input is independent, so no whole-frame equality is claimed.
    const FString Root=FPaths::ProjectDir()/TEXT("Tests/Core/Fixtures/source-chapter5-exit45");
    const FString ExpectedPath=FPaths::ProjectDir()/TEXT("Tests/Core/Fixtures/source-chapters6-10-47/source-d31.json");
    FString Text,Error;TSharedPtr<FJsonObject> Save,Original;
    const auto Json=[&](const TCHAR* Name,TSharedPtr<FJsonObject>& Out){return FFileHelper::LoadFileToString(Text,*(Root/Name))&&FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text),Out);};
    if(!Json(TEXT("natural-T10.fd2"),Save)||!(FFileHelper::LoadFileToString(Text,*ExpectedPath)&&FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text),Original))){AddError(TEXT("Missing original map8 D31 component input"));return false;}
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
    const auto& Frames=Original->GetArrayField(TEXT("frames"));
    TArray<TSharedPtr<FJsonValue>> ObservedFrames;
    Story.SetSourceFieldSurface(Assets,[&](FFd2IndexedCanvas& Out){Out=Live;},
        [&](FFd2IndexedCanvas& Out,EFd2FieldEffectDrawPart Part,double At,int32 Rows,bool Cycle,FString& Why){
            const auto& V=Story.Presentation();const FIntPoint Camera=V.CameraCell*24;
            uint32 Algorithm=0,Mode=0,Cols=0,VisibleRows=0;
            if(!Story.ReadSourceMemory(0x3c03,4,Algorithm,Why)||!Story.ReadSourceMemory(0x1a83,4,Mode,Why)||
               !Story.ReadSourceMemory(0x1a87,4,Cols,Why)||!Story.ReadSourceMemory(0x1a8b,4,VisibleRows,Why))return false;
            if(Capturing)
            {
                if(Algorithm!=8||Mode!=0||Rows!=192||!Cycle||Part!=EFd2FieldEffectDrawPart::Full||V.Primitive!=0x10d25||Draws>=Frames.Num())
                {Why=TEXT("D31 camera cell must complete its original F3F4(0) surface");return false;}
                const auto Expected=Frames[Draws]->AsObject()->GetObjectField(TEXT("after"));
                const auto& Cam=Expected->GetArrayField(TEXT("camera"));const auto& Cursor=Expected->GetArrayField(TEXT("cursor"));
                uint32 Fast=0,Slow=0,Last=0,RelativeX=0,RelativeY=0;
                if(!Source->ReadGlobal(0x3ab9,4,RelativeX).ok||!Source->ReadGlobal(0x3abd,4,RelativeY).ok||!Source->ReadGlobal(0x3c07,4,Fast).ok||!Source->ReadGlobal(0x3c0b,4,Slow).ok||!Source->ReadGlobal(0x3c0f,4,Last).ok)return false;
                if(RelativeX!=2||RelativeY!=3||V.CameraCell!=FIntPoint(Cam[0]->AsNumber(),Cam[1]->AsNumber())||V.CursorCell!=FIntPoint(Cursor[0]->AsNumber(),Cursor[1]->AsNumber())||
                   Fast!=uint32(Expected->GetIntegerField(TEXT("fast")))||Slow!=uint32(Expected->GetIntegerField(TEXT("slow")))||Last!=uint32(Expected->GetIntegerField(TEXT("last_tick")))||
                   !FMath::IsNearlyEqual(At,Expected->GetNumberField(TEXT("seconds")),1.e-6)||(Story.EndingKeyPending!=(Draws==0)||Story.TextSkipKeyPending!=(Draws==0)))
                {Why=FString::Printf(TEXT("Original10D25 cell%d: actual cam%d,%d cursor%d,%d rel%u,%u fast%u slow%u last%u seconds%.9f keys%d,%d; expected cam%.0f,%.0f cursor%.0f,%.0f rel2,3 fast%d slow%d last%d seconds%.9f keys%d,%d"),
                    Draws,V.CameraCell.X,V.CameraCell.Y,V.CursorCell.X,V.CursorCell.Y,RelativeX,RelativeY,Fast,Slow,Last,At,Story.EndingKeyPending,Story.TextSkipKeyPending,
                    Cam[0]->AsNumber(),Cam[1]->AsNumber(),Cursor[0]->AsNumber(),Cursor[1]->AsNumber(),Expected->GetIntegerField(TEXT("fast")),Expected->GetIntegerField(TEXT("slow")),
                    Expected->GetIntegerField(TEXT("last_tick")),Expected->GetNumberField(TEXT("seconds")),Draws==0,Draws==0);return false;}
                auto Row=MakeShared<FJsonObject>();Row->SetNumberField(TEXT("x"),V.CameraCell.X);Row->SetNumberField(TEXT("y"),V.CameraCell.Y);Row->SetNumberField(TEXT("seconds"),At);ObservedFrames.Add(MakeShared<FJsonValueObject>(Row));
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
        },[&](const FFd2IndexedCanvas& Out,int32){Live=Out;if(Capturing)++Copies;});
    Story.SetExternalTextPaletteObserver([&](double At,TArray<FColor>& Palette){FFd2IndexedCanvas Frame;Frame.SetPalette(Palette);Field.ApplyPaletteCycle(At,Frame,true);Palette=Frame.PaletteColors();});
    Story.SyncFieldPresentation({Save->GetIntegerField(TEXT("camera_x"))/24,Save->GetIntegerField(TEXT("camera_y"))/24},
        {Save->GetIntegerField(TEXT("cursor_x")),Save->GetIntegerField(TEXT("cursor_y"))});
    Story.Advance(0.,Seconds);
    TArray<TSharedPtr<FJsonValue>> Stages;
    const auto Drain=[&](const TCHAR* Label,int32 ExpectedWaits=-1){
        int32 Waits=0;TSet<int32> Sites;
        for(int32 I=0;I<200000&&Story.Presentation().Active&&!Story.Presentation().Faulted;++I)
        {
            Sites.Add(Story.Presentation().SourcePc);
            Story.DrawSourceDialogue(Assets,Live);Story.DrawSourcePalette(Assets,Live);
            if(Story.Presentation().AwaitingConfirmation){++Waits;if(!Story.Confirm())break;}
            Seconds+=1./120.;Story.Advance(1./120.,Seconds);
        }
        if(Story.Presentation().Faulted){AddError(FString(Label)+TEXT(": ")+Story.Presentation().Error);return false;}
        if(!TestFalse(FString(Label)+TEXT(" original caller returned within bound"),Story.Presentation().Active))return false;
        if(ExpectedWaits>=0&&!TestEqual(FString(Label)+TEXT(" first-poll original confirmation count"),Waits,ExpectedWaits))return false;
        auto Row=MakeShared<FJsonObject>();Row->SetStringField(TEXT("stage"),Label);Row->SetNumberField(TEXT("waits"),Waits);
        Row->SetNumberField(TEXT("rng"),Game.State().rng);Row->SetNumberField(TEXT("field"),Source->State().field.value);
        Row->SetNumberField(TEXT("draws"),Draws);Row->SetNumberField(TEXT("copies"),Copies);
        TArray<TSharedPtr<FJsonValue>> SourceSites;for(int32 P:Sites)SourceSites.Add(MakeShared<FJsonValueNumber>(P));Row->SetArrayField(TEXT("observed_host_callsites"),SourceSites);Stages.Add(MakeShared<FJsonValueObject>(Row));return true;
    };
    // Use public original B8 to load actual map/roster/icon/text resources.
    // The retained seven named party members provide its source identities0/8;
    // the addressed runtime11 is the original map8 boss record.
    if(!Story.BeginIntro(9,Error)||!Drain(TEXT("B8_setup"))){AddError(Error);return false;}
    if(!TestEqual(TEXT("B8 source map8 setup"),Game.State().map.value,8)||
       !TestEqual(TEXT("original 11 reserved +23 group0 slots"),int32(Game.State().units.size()),34))return false;
    if(Source->WriteMemory(fd2::SourceRuntimeContext::FlagBuffer+16,1,2)!=fd2::VmMemoryResult::Handled)
    {AddError(TEXT("D30-declared flag16 input has no source owner"));return false;}
    // Isolate the original four-corner pan from this fixture's setup camera.
    // There is no change to the natural save, unit HP/AI or random state.
    Story.SyncFieldPresentation({6,4},{12,10});Seconds=Original->GetObjectField(TEXT("before"))->GetNumberField(TEXT("seconds"));
    Story.Advance(0.,Seconds);Source->BindGlobal(0x3c07,4,0);Source->BindGlobal(0x3c0b,4,0);
    Source->BindGlobal(0x3c0f,4,Original->GetObjectField(TEXT("before"))->GetIntegerField(TEXT("last_tick")));
    Source->BindGlobal(0x3ab9,4,2);Source->BindGlobal(0x3abd,4,3);
    Story.TextSkipKeyPending=Story.EndingKeyPending=true;Capturing=true;const auto Rng=Game.State().rng;
    if(!Story.BeginEvent(31,0,Error)||!Drain(TEXT("D31"),0)){AddError(Error);return false;}
    uint32 Flag=0;if(Source->ReadMemory(fd2::SourceRuntimeContext::FlagBuffer+16,1,Flag)!=fd2::VmMemoryResult::Handled)return false;
    if(!TestEqual(TEXT("all original45 per-cell field calls"),Draws,Frames.Num())||
       !TestEqual(TEXT("each pan field call has a real surface copy"),Copies,45)||
       !TestEqual(TEXT("D31 activates original six group2 records"),int32(Game.State().units.size()),40)||
       !TestEqual(TEXT("D31 increments flag16 after E296"),Flag,3u)||
       !TestEqual(TEXT("camera raster and E296 do not consume RNG"),Game.State().rng,Rng)||
       !TestEqual(TEXT("original final camera"),Story.Presentation().CameraCell,FIntPoint(0,11))||
       !TestEqual(TEXT("original cursor displacement"),Story.Presentation().CursorCell,FIntPoint(6,17))||
       !TestFalse(TEXT("4BAC9 follows last completed source copy"),(Story.EndingKeyPending||Story.TextSkipKeyPending)))return false;
    // Original no-op10D25 changes mode only. In particular no skipped-step
    // keyboard clear or icon-clock increment may be hidden at function entry.
    Story.TextSkipKeyPending=Story.EndingKeyPending=true;Source->BindGlobal(0x1a83,4,1);const int32 BeforeCopies=Copies;
    fd2::ScriptVm Arguments;std::vector<uint8> Args(12,0);Args[8]=11;
    if(!Arguments.MapMemory(0x60000000,std::move(Args)).ok)return false;
    Arguments.SetRegister(fd2::VmRegister::Esp,0x60000000);
    const auto Noop=Story.Call(Arguments,{0x10d25,0x32623,0});
    uint32 Mode=1;Source->ReadGlobal(0x1a83,4,Mode);
    if(!TestTrue(TEXT("original no-op returns without render/key clear"),Noop.disposition==fd2::VmCallDisposition::Completed&&Copies==BeforeCopies&&Story.EndingKeyPending&&Story.TextSkipKeyPending&&Mode==0))return false;
    Story.TextSkipKeyPending=Story.EndingKeyPending=false;FString ContextSave,VmSave;
    if(!Story.SaveRuntimeState(ContextSave,VmSave,Error)){AddError(Error);return false;}
    auto Report=MakeShared<FJsonObject>();Report->SetBoolField(TEXT("ok"),true);Report->SetArrayField(TEXT("stages"),Stages);Report->SetArrayField(TEXT("pan_frames"),ObservedFrames);
    Report->SetNumberField(TEXT("draws"),Draws);Report->SetNumberField(TEXT("copies"),Copies);
    Report->SetStringField(TEXT("scope"),TEXT("Explicit map8 component from actualT10 party; complete productionB8 thenD31; every original10D25 camera/cursor/100C5/time/copy/key order. Original ISA uses declared vacant party; no VGA pixel identity, natural chapter9 progress or shared-heap-layout claim."));
    FJsonSerializer::Serialize(Report,TJsonWriterFactory<>::Create(&Text));const FString Output=FPaths::ProjectSavedDir()/TEXT("Checks");IFileManager::Get().MakeDirectory(*Output,true);
    return FFileHelper::SaveStringToFile(Text,*(Output/TEXT("chapter9-pan47-native.json")),FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
}
#endif
