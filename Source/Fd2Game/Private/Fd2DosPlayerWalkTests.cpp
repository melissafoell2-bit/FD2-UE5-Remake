#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "Misc/Paths.h"
#include "Misc/Crc.h"
#include "Fd2DosAssets.h"
#include "Fd2DosDatabase.h"
#include "Fd2DosField.h"
#include "Fd2DosStory.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFd2OriginalPlayerSourceWalkingTest,"Fd2.Dos.OriginalPlayerSourceWalking",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FFd2OriginalPlayerSourceWalkingTest::RunTest(const FString&)
{
    FFd2DosAssets Assets;FString Error;fd2::Database Data;fd2::Game Game;FFd2DosStory Story;
    if(!Assets.Load(FPaths::ProjectContentDir()/TEXT("Dos"),Error) || !FFd2DosDatabase::Build(Assets.Data(),Data,Error) ||
       !Game.LoadDatabase(Data) || !Game.NewGame(0x1234,fd2::ChapterId(1)) ||
       !Story.Initialize(Assets.Data(),Game,Error) || !Story.BeginIntro(1,Error))
    {AddError(Error.IsEmpty()?TEXT("Cannot prepare actual B0 player movement fixture"):Error);return false;}
    double Time=0.;
    for(int32 Step=0;Step<30000 && Story.Presentation().Active;++Step)
    {
        Time+=.0625;Story.Advance(.0625,Time);
        if(Story.Presentation().AwaitingConfirmation)Story.Confirm();
        if(Story.Presentation().Faulted){AddError(Story.Presentation().Error);return false;}
    }
    if(!Story.Presentation().Completed){AddError(TEXT("Original B0 did not return to field control"));return false;}
    FString SourceSave,VmSave;
    if(!Story.SaveRuntimeState(SourceSave,VmSave,Error)){AddError(Error);return false;}
    const auto CoreSave=Game.Serialize();
    const auto* First=Game.FindUnit(fd2::RuntimeSlot(0));
    if(!First){AddError(TEXT("Original party runtime0 is absent"));return false;}
    const fd2::Cell Origin=First->cell;
    fd2::Cell Destination=Origin;std::size_t Longest=0;
    for(const auto& Cell:Game.Movement(First->slot))
        if(Cell.canStop && Cell.path.size()>Longest){Destination=Cell.cell;Longest=Cell.path.size();}
    if(!TestTrue(TEXT("The original movement owner supplies a multistep route"),Longest>=3))return false;
    // These are declared native player-caller fixtures after actual B0:
    // a legal source route and a zero-step choice, each stopping before the
    // player's ordinary action menu. This is not natural full-campaign proof.
    const double Deltas[]={1./240.,.25,1.};
    for(int32 RouteCase=0;RouteCase<2;++RouteCase)
    {
        std::string ReferenceGame,ReferenceContext;
        TArray<double> ReferencePalette,ReferenceSprite;
        TArray<uint32> ReferenceFrames;
        double ReferenceCompletion=0.;
        for(int32 Rate=0;Rate<3;++Rate)
        {
            if(!Game.Deserialize(CoreSave) || !Story.RestoreRuntimeState(SourceSave,VmSave,Error))
            {AddError(Error.IsEmpty()?TEXT("Cannot restore the complete B0 fixture"):Error);return false;}
            auto* Source=Story.SourceRuntime();
            if(!Source){AddError(TEXT("Source movement context is absent"));return false;}
            FFd2DosField Field;Field.Initialize(Assets.Data());Field.SetSourceContext(Source);Field.SetSourceState(&Source->State());
            Field.SetIconResourceResolver([&Story](int32 Slot){return Story.SourceFieldIconResource(Slot);});
            FFd2IndexedCanvas Canvas;if(const auto* Palette=Assets.Palette(TEXT("master")))Canvas.SetPalette(*Palette);
            TArray<double> PaletteCalls,SpriteCalls;
            TArray<uint32> FrameHashes;TArray<int32> FocusModes,WalkingModes;
            Story.SetSourceMovementObservers(
                [&](double Seconds){SpriteCalls.Add(Seconds);Field.AdvanceSpriteClock(Seconds);},
                [&](double Seconds){PaletteCalls.Add(Seconds);Field.ApplyPaletteCycle(Seconds,Canvas,true);},
                [&](double Seconds,bool TerrainOnly,bool FullRedraw)
                {
                    const auto& View=Story.Presentation();
                    const FIntPoint Offset(FMath::RoundToInt(View.CameraPixelOffset.X),FMath::RoundToInt(View.CameraPixelOffset.Y));
                    const FIntPoint Camera=View.CameraCell*24+Offset;
                    if(TerrainOnly)
                    {
                        Field.DrawBase(View.CurrentMap,Camera,Seconds,Assets,Canvas,Offset);
                        uint32 Mode=0;Source->ReadGlobal(0x1a83,4,Mode);
                        (FullRedraw?FocusModes:WalkingModes).Add(static_cast<int32>(Mode));
                        if(FullRedraw && (Mode==1 || Mode==2))
                            if(const auto* Image=Assets.Image(FString::Printf(TEXT("ui/001/%03d"),Mode-1)))
                                Canvas.Blit(*Image,4+View.CursorCell.X*24-Camera.X,4+View.CursorCell.Y*24-Camera.Y);
                        return;
                    }
                    for(const auto& ActorView:View.Actors)
                    {
                        if(ActorView.Dead)continue;
                        uint32 Paralyzed=0;Source->ReadMemory(fd2::SourceRuntimeContext::UnitBuffer+ActorView.RuntimeSlot*80+0x26,1,Paralyzed);
                        const int32 ImageIndex=ActorView.IconResource*12+ActorView.Facing*3+(Paralyzed?0:ActorView.IconFrame);
                        if(const auto* Image=Assets.Image(FString::Printf(TEXT("icons/%04d"),ImageIndex)))
                            Canvas.Blit(*Image,4+ActorView.Cell.X*24+FMath::RoundToInt(ActorView.PixelOffset.X)-Camera.X+(Paralyzed?Field.ParalyzeOffset():0),
                                4+ActorView.Cell.Y*24+FMath::RoundToInt(ActorView.PixelOffset.Y)-Camera.Y-6,(ActorView.RawFlags&0x80)!=0);
                    }
                    Field.DrawForeground(View.CurrentMap,Camera,Seconds,Assets,Canvas);
                    if(FullRedraw)Field.DrawHud(View.CurrentMap,Camera,View.CursorCell,Game,Assets,Canvas,true);
                    FFd2DosField::ClipViewport(Canvas);
                    FrameHashes.Add(FCrc::MemCrc32(Canvas.Pixels().GetData(),Canvas.Pixels().Num()));
                });
            Time=1000.;Story.Advance(0.,Time);
            auto Result=Source->BeginPlayerSelection(fd2::RuntimeSlot(0));
            if(Result.ok)Result=Source->BeginPlayerMove(fd2::RuntimeSlot(0),RouteCase?Origin:Destination);
            if(!Result.ok){AddError(UTF8_TO_TCHAR(Result.message.c_str()));return false;}
            if(!TestTrue(TEXT("Route selection leaves coordinates and action uncommitted"),
                Source->State().pendingSourceMove.has_value() && !Game.HasPendingAction() && Game.FindUnit(fd2::RuntimeSlot(0))->cell==Origin))return false;
            const auto Route=Source->State().pendingSourceMove->path;
            const auto Actor=Source->State().pendingSourceMove->actor;
            TestEqual(TEXT("Original player caller focuses its origin once"),Source->State().pendingSourceMove->actorFocusCount,1u);
            TestTrue(TEXT("Retained route owns its original start and chosen end"),Route.front()==Origin && Route.back()==(RouteCase?Origin:Destination));
            const auto VmBefore=Story.StateJson();
            const double BeforePc=VmBefore->GetNumberField(TEXT("source_pc"));
            const double BeforeInstructions=VmBefore->GetNumberField(TEXT("executed_instructions"));
            if(!Story.BeginSourceMovement(Error)){AddError(Error);return false;}
            std::size_t Previous=1;
            for(int32 Step=0;Step<10000 && Story.SourceMovementActive();++Step)
            {
                Time+=Deltas[Rate];Story.Advance(Deltas[Rate],Time);
                if(Story.Presentation().Faulted){AddError(Story.Presentation().Error);return false;}
                if(Source->State().pendingSourceMove)
                {
                    const auto& Pending=*Source->State().pendingSourceMove;
                    if(!TestTrue(TEXT("Each visible cell comes from the committed original route prefix"),Pending.nextCell>=Previous &&
                        Pending.nextCell<=Route.size() && Game.FindUnit(Actor)->cell==Route[Pending.nextCell-1] && !Game.HasPendingAction()))return false;
                    Previous=Pending.nextCell;
                }
            }
            if(!TestTrue(TEXT("Only the completed player caller opens its movement preview"),
                !Story.SourceMovementActive() && !Source->State().pendingSourceMove && !Game.HasPendingAction() &&
                Game.State().movePreview.active && Game.State().movePreview.actor==Actor &&
                Game.State().movePreview.origin==Origin && Game.State().movePreview.destination==Route.back() &&
                Game.FindUnit(Actor)->cell==Route.back()))return false;
            TestTrue(TEXT("Original player origin focus uses cursor mode0"),!FocusModes.IsEmpty() && !FocusModes.ContainsByPredicate([](int32 V){return V!=0;}));
            TestTrue(TEXT("Original16176 enables cursor before every walking frame"),!WalkingModes.ContainsByPredicate([](int32 V){return V!=1;}));
            const double Ready=Story.StateJson()->GetNumberField(TEXT("source_move_menu_ready_seconds"));
            if(RouteCase)TestEqual(TEXT("Zero-step selection skips10C2C and20ms"),Ready,0.);
            else
            {
                TestEqual(TEXT("Player movement finishes at the original20ms return boundary"),Story.SourceMovementContinuationSeconds(),Ready);
                constexpr double BiosTick=65536./1193182.;
                const double SourceReturn=(FMath::FloorToInt64(SpriteCalls.Last()/BiosTick+1.e-9)+1)*BiosTick+.02;
                TestTrue(TEXT("Last phase6 copy waits its original next BIOS tick, then precisely20ms before the menu"),
                    FMath::Abs(Story.SourceMovementContinuationSeconds()-SourceReturn)<1.e-8);
                for(const auto& U:Game.State().units)TestEqual(TEXT("Original10C2C resets all active unit facing bytes"),U.facing,0);
            }
            const auto VmAfter=Story.StateJson();
            TestEqual(TEXT("Native movement does not start or resume the Story VM"),VmAfter->GetNumberField(TEXT("source_pc")),BeforePc);
            TestEqual(TEXT("Native movement preserves the source VM instruction count"),VmAfter->GetNumberField(TEXT("executed_instructions")),BeforeInstructions);
            TestEqual(TEXT("Every original copy has one palette and sprite observation"),PaletteCalls.Num(),SpriteCalls.Num());
            TestEqual(TEXT("Every original copy produces one complete frame"),PaletteCalls.Num(),FrameHashes.Num());
            TestTrue(TEXT("Original actor focus remains observable for a zero-step call"),PaletteCalls.Num()>=1);
            TestTrue(TEXT("All six original phases are observed for each walked cell"),PaletteCalls.Num()>=static_cast<int32>(6*(Route.size()-1)+1));
            uint32 Phase=255;Source->ReadMemory(fd2::SourceRuntimeContext::UnitBuffer+Actor.value*80+4,1,Phase);
            if(!RouteCase)TestEqual(TEXT("Source movement resets its phase at the exact cell tail"),Phase,0u);
            if(Rate==0)
            {
                ReferenceGame=Game.Serialize();ReferenceContext=Source->Serialize();ReferencePalette=PaletteCalls;ReferenceSprite=SpriteCalls;
                ReferenceFrames=FrameHashes;
                ReferenceCompletion=Story.SourceMovementContinuationSeconds();
            }
            else
            {
                TestTrue(TEXT("240Hz/250ms/1s preserve the complete game continuation"),ReferenceGame==Game.Serialize());
                TestTrue(TEXT("240Hz/250ms/1s preserve the complete source context"),ReferenceContext==Source->Serialize());
                TestTrue(TEXT("Host frame rate does not change original redraw clocks"),ReferencePalette==PaletteCalls && ReferenceSprite==SpriteCalls);
                TestTrue(TEXT("Host frame rate does not skip or duplicate cached source frames"),ReferenceFrames==FrameHashes);
                TestEqual(TEXT("Original caller resumes at the same source time"),Story.SourceMovementContinuationSeconds(),ReferenceCompletion);
            }
            fd2::SourcePlayerMoveCancel Cancelled;
            const auto Cancel=Source->CancelPlayerMove(Cancelled);
            if(!TestTrue(TEXT("Ordinary player cancel restores origin immediately without a reverse walk or action"),
                Cancel.ok && !Cancelled.actionCommitted && Cancelled.focusRequired==!RouteCase &&
                !Game.State().movePreview.active && !Game.HasPendingAction() && Game.FindUnit(Actor)->cell==Origin))return false;
            if(Cancelled.focusRequired)
            {
                const auto CancelledGame=Game.Serialize();
                const int32 BeforeFocusFrames=FrameHashes.Num(),BeforeFocusModes=FocusModes.Num(),BeforeWalkingModes=WalkingModes.Num();
                if(!Story.BeginSourceFocus(Actor.value,Error)){AddError(Error);return false;}
                TestFalse(TEXT("Cancel focus does not create a walking presentation"),Story.SourceMovementActive());
                for(int32 Step=0;Step<10000 && Story.SourceFocusActive();++Step)
                {
                    Time+=Deltas[Rate];Story.Advance(Deltas[Rate],Time);
                    if(Story.Presentation().Faulted){AddError(Story.Presentation().Error);return false;}
                }
                TestFalse(TEXT("Independent original cancel focus returns to selection"),Story.SourceFocusActive());
                TestTrue(TEXT("Independent focus preserves the complete cancelled game"),CancelledGame==Game.Serialize());
                TestFalse(TEXT("Independent focus does not retain or create a source move"),Source->State().pendingSourceMove.has_value());
                TestTrue(TEXT("Independent focus includes its original entry and full redraw copies"),
                    FrameHashes.Num()>BeforeFocusFrames && FocusModes.Num()>BeforeFocusModes &&
                    FrameHashes.Num()-BeforeFocusFrames==FocusModes.Num()-BeforeFocusModes);
                TestEqual(TEXT("Independent focus adds no terrain-only walking copies"),WalkingModes.Num(),BeforeWalkingModes);
                TestEqual(TEXT("Cancel focus preserves the idle VM PC"),Story.StateJson()->GetNumberField(TEXT("source_pc")),BeforePc);
                TestEqual(TEXT("Cancel focus does not execute the Story VM"),Story.StateJson()->GetNumberField(TEXT("executed_instructions")),BeforeInstructions);
                TestEqual(TEXT("Independent focus retains one palette sample per source copy"),PaletteCalls.Num(),FrameHashes.Num());
                TestEqual(TEXT("Independent focus retains one sprite sample per source copy"),SpriteCalls.Num(),FrameHashes.Num());
            }
            Story.SetSourceMovementObservers({},{},{});
        }
    }
    return true;
}
#endif
