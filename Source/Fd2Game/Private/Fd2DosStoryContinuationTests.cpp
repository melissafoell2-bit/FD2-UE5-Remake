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

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFd2OriginalStoryContinuationTest,"Fd2.Dos.OriginalStoryContinuation",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FFd2OriginalStoryContinuationTest::RunTest(const FString&)
{
    // Existing assembled Town27 was the input to the actual51d failure.
    // Ordinary Town return executes real B26 from31239, including DFD5,
    //10D25, complete10DB2(76),136CC(0) and its next original text call.
    //No script PC/return/register or animation completion is injected.
    const FString Input=FPaths::ProjectDir()/TEXT("Tests/Core/Fixtures/source-continuation52b/chapter27-town-source-component51c.fd2");
    FString Text,Error;TSharedPtr<FJsonObject> Save;
    if(!FFileHelper::LoadFileToString(Text,*Input)||!FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text),Save)||!Save)
    {AddError(TEXT("Actual failing B26 component input absent"));return false;}
    FFd2DosAssets Assets;fd2::Database Data;fd2::Game Game;FFd2DosStory Story;FFd2DosField Field;FFd2IndexedCanvas Live;
    const auto Ok=[&](const fd2::CommandResult& R){if(!R.ok)AddError(UTF8_TO_TCHAR(R.message.c_str()));return R.ok;};TArray<uint8> Core;
    Story.SetSourceAudioHost(true,true);
    if(!Assets.Load(FPaths::ProjectContentDir()/TEXT("Dos"),Error)||!FFd2DosDatabase::Build(Assets.Data(),Data,Error)||
       !FBase64::Decode(Save->GetStringField(TEXT("core")),Core)||!Ok(Game.LoadDatabase(Data))||
       !Ok(Game.Deserialize(std::string(reinterpret_cast<const char*>(Core.GetData()),Core.Num())))||
       !Story.Initialize(Assets.Data(),Game,Error)||!Story.RestoreRuntimeState(Save->GetStringField(TEXT("source_context")),Save->GetStringField(TEXT("source_vm")),Error))
    {AddError(Error);return false;}
    auto& Source=Story.Context;Field.Initialize(Assets.Data());Field.SetSourceContext(&Source);Field.SetSourceState(&Source.State());
    Field.SetSourceMemoryReader([&](uint32 A,unsigned W,uint32& V,FString& Why){return Story.ReadSourceMemory(A,W,V,Why);});
    Field.SetIconResourceResolver([&](int32 S){return Story.SourceFieldIconResource(S);});
    Field.SetIconFrameResolver([&](int32 S,int32 D,int32 F){return Story.SourceFieldIconFrame(S,D,F);});
    TArray<FColor> Palette;uint32 Pointer=0;if(!Story.ReadSourcePalette(Source,Story.Vm,Palette,Pointer,Error)){AddError(Error);return false;}
    Live.SetPalette(Palette);Story.DrawSourceDialogueVga(Live);if(Story.View.Faulted){AddError(Story.View.Error);return false;}
    Story.SetExternalTextPaletteObserver([&](double At,TArray<FColor>& P){FFd2IndexedCanvas F;F.SetPalette(P);Field.ApplyPaletteCycle(At,F,true);P=F.PaletteColors();});
    const auto Actor=[&](FFd2IndexedCanvas& Out,int32 Slot,double At,FString& Why){
        const auto& V=Story.View;const auto* A=V.Actors.FindByPredicate([&](const FFd2DosStoryActor& U){return U.RuntimeSlot==Slot;});
        if(!A){Why=TEXT("Actual FF28 raw slot absent");return false;}Field.AdvanceSpriteClock(At);
        if(A->Cell.X<V.CameraCell.X-1||A->Cell.X>V.CameraCell.X+13||A->Cell.Y<V.CameraCell.Y-1||A->Cell.Y>V.CameraCell.Y+9)return true;
        uint32 Units=0,Flags=0,Status=0;if(!Story.ReadSourceMemory(0x3a45,4,Units,Why)||!Story.ReadSourceMemory(Units+Slot*80+5,1,Flags,Why)||!Story.ReadSourceMemory(Units+Slot*80+0x26,1,Status,Why))return false;
        const auto* Sprite=Assets.Image(FString::Printf(TEXT("icons/%04d"),Story.SourceFieldIconFrame(Slot,A->Facing,Status?0:A->IconFrame)));
        if(!Sprite){Why=TEXT("Actual FF28 cache frame absent");return false;}
        Out.Blit(*Sprite,4+A->Cell.X*24+FMath::RoundToInt(A->PixelOffset.X)-V.CameraCell.X*24+(Status?Field.ParalyzeOffset():0),
            4+A->Cell.Y*24+FMath::RoundToInt(A->PixelOffset.Y)-V.CameraCell.Y*24-6,(Flags&0x80)!=0);return true;};
    Story.SetSourceCommandDrawHosts({},Actor);
    Story.SetSourceFieldSurface(Assets,[&](FFd2IndexedCanvas& Out){Out=Live;},
        [&](FFd2IndexedCanvas& Out,EFd2FieldEffectDrawPart Part,double At,int32 Rows,bool Cycle,FString& Why){
            const auto& V=Story.View;const FIntPoint Camera=V.CameraCell*24;uint32 Algorithm=0;
            if(!Story.ReadSourceMemory(0x3c03,4,Algorithm,Why))return false;
            Field.SetBackgroundResource(V.BackgroundResourceMap,V.BackgroundRevision);Field.SetBackgroundAlgorithmMap(Algorithm);Field.SetHighlightCells({},false);Field.SetHighlightPhaseOverride(-1);
            if(Part==EFd2FieldEffectDrawPart::ForegroundOnly)return Field.DrawForeground(V.CurrentMap,Camera,At,Assets,Out,Rows,&Why);
            if(Part==EFd2FieldEffectDrawPart::Full&&Cycle)Field.ApplyPaletteCycle(At,Out,true);
            FFd2SourceFieldCoordinates C;C.TileCamera=V.CameraCell;C.TileCount={13,Rows==193?9:8};
            if((Part==EFd2FieldEffectDrawPart::Full||Part==EFd2FieldEffectDrawPart::TerrainOnly)&&!Field.DrawBase(V.CurrentMap,Camera,At,Assets,Out,FIntPoint::ZeroValue,Rows,&Why,&C))return false;
            if(Part==EFd2FieldEffectDrawPart::Full){uint32 Mode=0;if(!Story.ReadSourceMemory(0x1a83,4,Mode,Why)||!Field.DrawCursor(V.CameraCell,V.CursorCell,Mode,Assets,Out,Why))return false;}
            if(Part!=EFd2FieldEffectDrawPart::TerrainOnly){for(const auto& A:V.Actors)if(!A.Dead&&!Actor(Out,A.RuntimeSlot,At,Why))return false;
                if(Part!=EFd2FieldEffectDrawPart::UnitsOnly&&!Field.DrawForeground(V.CurrentMap,Camera,At,Assets,Out,Rows,&Why))return false;}
            if(Part==EFd2FieldEffectDrawPart::Full)Field.DrawHud(V.CurrentMap,Camera,V.CursorCell,Game,Assets,Out,true);return true;
        },[&](const FFd2IndexedCanvas& Out,int32){Live=Out;});
    double Time=Story.SourceClockSeconds;
    if(!Story.ContinueAfterInterchapterMenu(Error)){AddError(Error);return false;}
    bool SawDrama=false,FirstTextConfirmed=false,NextText=false;int32 FirstTextConfirmations=0;
    for(int32 I=0;I<3000&&Story.View.Active&&!NextText;++I)
    {
        // A frame containing the128ms field fade must retain its surplus.
        //This is the actual re-entry that previously resumed parent10DB2 early.
        Time+=.25;Story.Advance(.25,Time);
        if(Story.View.Faulted){AddError(Story.View.Error);return false;}
        if(Story.SourceStoryDramaActive())
        {
            SawDrama=true;
            if(!Story.Vm.State().yielded||Story.Vm.State().pendingCall.address!=0x10db2||Story.Vm.State().pendingCall.callSite!=0x31256)
            {AddError(TEXT("Active original drama76 lost its suspended B26 parent10DB2 before child RET"));return false;}
        }
        Story.DrawSourceDialogue(Assets,Live);Story.DrawSourcePalette(Assets,Live);
        if(Story.View.Faulted){AddError(Story.View.Error);return false;}
        if(Story.SourceDialogueFramePending())Story.ReleaseSourceDialogueFrame();
        if(Story.View.AwaitingConfirmation)
        {
            if(!Story.Vm.State().yielded||Story.Vm.State().pendingCall.address!=0x136cc||Story.SourceDrama.Active())
            {AddError(TEXT("Original136CC confirmation has no unique returned-drama parent continuation"));return false;}
            if(Story.Vm.State().pendingCall.callSite==0x312b3||Story.Vm.State().pendingCall.callSite==0x312da)
            {NextText=true;break;}
            if(Story.Vm.State().pendingCall.callSite!=0x3127d){AddError(TEXT("Unexpected B26 first text source caller"));return false;}
            ++FirstTextConfirmations;FirstTextConfirmed=true;if(!Story.Confirm()||Story.View.Faulted){AddError(Story.View.Error);return false;}
        }
    }
    TestTrue(TEXT("Real B26 suspends during original76"),SawDrama);
    TestTrue(TEXT("Complete first136CC confirms and returns to the next originalB26 text call"),FirstTextConfirmed&&FirstTextConfirmations>0&&NextText);
    TestFalse(TEXT("Original76 is no longer active at the next text caller"),Story.SourceDrama.Active());
    return !HasAnyErrors();
}
#endif
