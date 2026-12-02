#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "Misc/Paths.h"
#include "Misc/Crc.h"
#include "Fd2DosAssets.h"
#include "Fd2DosDatabase.h"
#include "Fd2DosField.h"
#include "Fd2DosStory.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFd2OriginalSourceWalkingTest,"Fd2.Dos.OriginalSourceWalking",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FFd2OriginalSourceWalkingTest::RunTest(const FString&)
{
    FFd2DosAssets Assets;FString Error;fd2::Database Data;fd2::Game Game;FFd2DosStory Story;
    if(!Assets.Load(FPaths::ProjectContentDir()/TEXT("Dos"),Error) || !FFd2DosDatabase::Build(Assets.Data(),Data,Error) ||
       !Game.LoadDatabase(Data) || !Game.NewGame(0x1234,fd2::ChapterId(1)) ||
       !Story.Initialize(Assets.Data(),Game,Error) || !Story.BeginIntro(1,Error))
    {AddError(Error.IsEmpty()?TEXT("Cannot prepare actual B0 source movement fixture"):Error);return false;}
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
    // These are declared native caller fixtures, not a natural complete march:
    // one real route and one zero-step call, each stopping at the first actor's
    // March continuation before the outer D / next party member.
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
            TArray<uint32> FrameHashes;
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
            auto Result=Source->BeginMarch(RouteCase?Origin:Destination);
            if(Result.ok)Result=Source->StepMarch();
            if(!Result.ok){AddError(UTF8_TO_TCHAR(Result.message.c_str()));return false;}
            if(!TestTrue(TEXT("Route selection leaves coordinates and action uncommitted"),
                Source->State().pendingSourceMove.has_value() && !Game.HasPendingAction() && Game.FindUnit(fd2::RuntimeSlot(0))->cell==Origin))return false;
            const auto Route=Source->State().pendingSourceMove->path;
            const auto Actor=Source->State().pendingSourceMove->actor;
            TestEqual(TEXT("Original march focuses the source actor once"),Source->State().pendingSourceMove->actorFocusCount,1u);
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
            if(!TestTrue(TEXT("Only the completed route creates its original march continuation"),
                !Story.SourceMovementActive() && !Source->State().pendingSourceMove && Game.HasPendingAction() &&
                Game.State().pending.command==fd2::CommandKind::March && Game.FindUnit(Actor)->cell==Route.back()))return false;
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
            Story.SetSourceMovementObservers({},{},{});
        }
    }
    return true;
}
#endif
