#if WITH_DEV_AUTOMATION_TESTS
#include "Fd2DosStory.h"
#include "Fd2DosDatabase.h"
#include "Fd2DosFieldEffects.h"
#include "Fd2DosSourceRaster.h"
#include "Misc/AutomationTest.h"
#include "Misc/Crc.h"
#include "Misc/Paths.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFd2OriginalStoryPhaseTest,"Fd2.Dos.OriginalStoryPhase",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FFd2OriginalStoryPhaseTest::RunTest(const FString&)
{
    FFd2DosAssets Assets;fd2::Database Data;FString Error;fd2::Game Game;FFd2DosStory Story;
    if(!Assets.Load(FPaths::ProjectContentDir()/TEXT("Dos"),Error) || !FFd2DosDatabase::Build(Assets.Data(),Data,Error))
    {AddError(Error);return false;}
    // Declared component input: execute actual B0 in the legacy VM resource
    // domain, not a partial Title/shared-heap prefix. Full StartupFlow is separate.
    auto LeafData=MakeShared<FJsonObject>(*Assets.Data());LeafData->Values.Remove(TEXT("source_startup"));
    if(!Game.LoadDatabase(Data) || !Game.NewGame(0x1234,fd2::ChapterId(1)) ||
       !Story.Initialize(LeafData,Game,Error) || !Story.BeginIntro(1,Error))
    {AddError(Error.IsEmpty()?TEXT("Cannot create original B0 phase component input"):Error);return false;}
    TestFalse(TEXT("phase component does not claim shared startup"),Story.HasSourceHeap());
    double Clock=0.;
    for(int32 Step=0;Step<30000 && Story.Presentation().Active;++Step){
        Clock+=.0625;Story.Advance(.0625,Clock);
        if(Story.Presentation().AwaitingConfirmation)Story.Confirm();
        if(Story.Presentation().Faulted){AddError(Story.Presentation().Error);return false;}
    }
    if(!TestTrue(TEXT("actual B0 returns before constructed phase inputs"),Story.Presentation().Completed && !Story.Presentation().Active))return false;
    FString SourceSave,VmSave;if(!Story.SaveRuntimeState(SourceSave,VmSave,Error)){AddError(Error);return false;}
    const auto CoreSave=Game.Serialize();
    const auto Ok=[&](const fd2::CommandResult& Result){if(!Result.ok){AddError(UTF8_TO_TCHAR(Result.message.c_str()));return false;}return true;};
    int32 Runs=0;
    for(const fd2::Camp Side:{fd2::Camp::Enemy,fd2::Camp::Friend})for(int32 Kind=0;Kind<4;++Kind)
    {
        TArray<uint32> ReferenceFrames;TArray<double> ReferenceFullTimes;
        std::string ReferenceGame;double ReferenceReturn=0.,ReferenceCardReturn=0.,ReferenceMusic=0.;
        for(int32 Rate=0;Rate<(Kind==3?1:2);++Rate)
        {
            if(!Ok(Game.Deserialize(CoreSave)) || !Story.RestoreRuntimeState(SourceSave,VmSave,Error))
            {AddError(Error);return false;}
            auto& Source=Story.Context;
            // Only event-row inputs are constructed. D85 is the original
            // zero-wait RET; D27 executes its actual100ms/E296/100ms caller.
            for(uint32 I=3;I<0x33;++I)if(Source.WriteMemory(fd2::SourceRuntimeContext::ControlBuffer+I,1,255)!=fd2::VmMemoryResult::Handled)
            {AddError(TEXT("Cannot bind declared turn-slot input"));return false;}
            FFd2IndexedCanvas Canvas;TArray<FColor> Palette;
            if(!Story.SourceBasePalette(Palette,Error)){AddError(Error);return false;}
            Canvas.SetPalette(Palette);
            for(int32 I=0;I<64000;++I)Canvas.SourcePixel(I%320,I/320,static_cast<uint8>((I*7+19)&255),I!=0 && I!=1);
            std::vector<uint8> Backing(456*336),Known(Backing.size(),1);
            for(size_t I=0;I<Backing.size();++I)Backing[I]=static_cast<uint8>((I*11+23)&255);
            Known[0]=Known.back()=0;
            uint32 Field=0;if(!FFd2DosSourceRaster::FieldBackingAddress(Story.Vm,Field,Error) ||
               !Ok(Story.Vm.WriteMemoryKnown(Field,Backing,Known))){AddError(Error);return false;}
            int32 TerrainCalls=0,ActorCalls=0,FullCalls=0;TArray<uint32> Frames;TArray<double> FullTimes;
            Story.SetSourceFieldSurface(Assets,[&](FFd2IndexedCanvas& Out){Out=Canvas;},
                [&](FFd2IndexedCanvas& Out,EFd2FieldEffectDrawPart Part,double Seconds,int32 Rows,bool Cycle,FString& Why)
                {
                    if(!Out.SourceSurfaceActive() || Rows!=192){Why=TEXT("Phase field callback lost the physical456-stride surface");return false;}
                    if(Part==EFd2FieldEffectDrawPart::Full){++FullCalls;FullTimes.Add(Seconds);}
                    else if(Part==EFd2FieldEffectDrawPart::TerrainOnly)++TerrainCalls;
                    else if(Part==EFd2FieldEffectDrawPart::UnitsAndForeground)++ActorCalls;
                    else {Why=TEXT("Unexpected phase field leaf");return false;}
                    if(Cycle!=(Part==EFd2FieldEffectDrawPart::Full)){Why=TEXT("Partial phase redraw requested an extra palette cycle");return false;}
                    // Independent declared field leaf. Raster pixels/known mask
                    // are checked separately against the original ISA fixture.
                    for(int32 Y=0;Y<192;++Y)for(int32 X=0;X<320;++X)
                        if(Part!=EFd2FieldEffectDrawPart::UnitsAndForeground || ((X+Y)&15)==0)
                            Out.SourcePixel(X,Y,static_cast<uint8>((X*3+Y*5+static_cast<int32>(Part)*17)&255),true);
                    return true;
                },[&](const FFd2IndexedCanvas& In,int32){Canvas=In;Frames.Add(FCrc::MemCrc32(In.Pixels().GetData(),In.Pixels().Num()));});
            if(Side==fd2::Camp::Enemy && Kind==0 && Rate==0){
                const FFd2IndexedCanvas Tracked=Canvas;
                Canvas=FFd2IndexedCanvas();Canvas.Clear(29);Canvas.SetPalette(Palette);
                FFd2IndexedCanvas Handoff;
                if(!Story.BindPhaseRasterMemory(Handoff,Error)){AddError(Error);return false;}
                bool Checked=false;
                for(const auto& Region:Story.Vm.State().memory)if(Region.address==0xa0000u){
                    Checked=true;TestTrue(TEXT("absent Canvas provenance remains unknown in the VM"),
                        std::all_of(Region.initialized.begin(),Region.initialized.end(),[](uint8 V){return V==0;}));
                    TestTrue(TEXT("unknown nonzero VGA payload is preserved"),std::all_of(Region.bytes.begin(),Region.bytes.end(),[](uint8 V){return V==29;}));
                }
                if(!TestTrue(TEXT("VGA handoff has a physical span"),Checked))return false;
                Canvas=Tracked;
            }
            const auto FinishBoundary=[&]()
            {
                double Returned=0.,Unused=0.;if(Story.SourcePhaseContinuationReady())Story.TakeSourcePhaseContinuation(Returned,Unused);
                if(!Ok(Game.ApplySourcePhasePoison()) || !Story.BeginGate(0,Error,true) || Story.Presentation().Active ||
                   !Ok(Game.CompleteSourcePhaseStatus()) || !Story.FinishPhaseCaller(Error))
                {if(!Error.IsEmpty())AddError(Error);return false;}return true;
            };
            // Move through real no-event NPC caller to the desired actual camp.
            if(!Ok(Game.EndPhase()) || !Story.BeginPhaseEvents(fd2::Camp::Npc,1,Error) || !FinishBoundary())
            {AddError(Error);return false;}
            if(!Ok(Game.EndPhase()))return false;
            if(Side==fd2::Camp::Friend){
                if(!Story.BeginPhaseEvents(fd2::Camp::Enemy,1,Error)){AddError(Error);return false;}
                for(int32 I=0;I<2000 && Story.Presentation().Active;++I)Story.Advance(.025);
                if(Story.Presentation().Faulted || !FinishBoundary() || !Ok(Game.EndPhase())){AddError(Story.Presentation().Error+Error);return false;}
            }
            TerrainCalls=ActorCalls=FullCalls=0;Frames.Reset();FullTimes.Reset();
            if(Kind){
                const uint8 Row[3]={static_cast<uint8>(Game.State().turn),static_cast<uint8>(Kind==1?85:Kind==2?27:75),static_cast<uint8>(Side==fd2::Camp::Enemy?0:2)};
                for(uint32 I=0;I<3;++I)if(Source.WriteMemory(fd2::SourceRuntimeContext::ControlBuffer+3+I,1,Row[I])!=fd2::VmMemoryResult::Handled)
                {AddError(TEXT("Cannot bind declared original D row"));return false;}
            }
            Clock=100.141;Story.Advance(0.,Clock);const auto Instructions=Story.Vm.State().executed;
            if(!Story.BeginPhaseEvents(Side,Game.State().turn,Error)){AddError(Error);return false;}
            if(!TestTrue(TEXT("card suspends D before any VM execution"),Story.SourcePhasePresentationActive() &&
                Story.Vm.State().executed==Instructions && Source.State().phasePrelude.has_value()))return false;
            FString A,B;TestFalse(TEXT("partial raster cannot be saved as an idle field"),Story.SaveRuntimeState(A,B,Error));Error.Reset();
            const double Delta=Rate?.25:1./240.;bool SawDWait=false,ConfirmedDirectReturn=false;
            for(int32 Step=0;Step<10000 && Story.Presentation().Active;++Step){
                Clock+=Delta;Story.Advance(Delta,Clock);
                if(!Story.SourcePhasePresentationActive() && Story.Presentation().Active){
                    SawDWait=true;TestFalse(TEXT("D wait does not expose the earlier card return"),Story.SourcePhaseContinuationReady());
                }
                if(Story.Presentation().Faulted){AddError(Story.Presentation().Error);return false;}
                if(Kind==3 && Story.Presentation().AwaitingConfirmation){
                    if(!Story.Confirm()){AddError(TEXT("Actual D75 confirmation was rejected"));return false;}
                    if(!Story.Presentation().Active)ConfirmedDirectReturn=Story.SourcePhaseContinuationReady();
                }
            }
            if(Kind==3){
                TestTrue(TEXT("actual D75 final1439F Confirm records RET without a following Advance"),ConfirmedDirectReturn);
                TestFalse(TEXT("D75 replaces the old completed phase frame"),Story.SourcePhaseFramePending());
            }
            if(!TestTrue(TEXT("phase and original D return to the outer caller"),!Story.Presentation().Active && Story.SourcePhaseContinuationReady()))return false;
            const double CardReturn=Story.PhaseRaster.SourceSeconds();double Returned=0.,Unused=0.;
            if(!TestTrue(TEXT("outer caller takes exactly one return receipt"),Story.TakeSourcePhaseContinuation(Returned,Unused) &&
                !Story.TakeSourcePhaseContinuation(Returned,Unused)))return false;
            if(Kind<3)TestTrue(TEXT("return includes original D waits exactly once"),FMath::Abs(Returned-CardReturn-(Kind==2?.2:0.))<1.e-8);
            TestTrue(TEXT("unused delta belongs to the final source RET"),FMath::Abs(Returned+Unused-Clock)<1.e-8 && Unused>=0. && Unused<=Delta+1.e-8);
            TestEqual(TEXT("taking receipt synchronizes only the original caller clock"),Story.SourceClockSeconds,Returned);
            if(Kind==2 && !Rate)TestTrue(TEXT("fine delta observes original D wait continuation"),SawDWait);
            if(Kind<3){TestEqual(TEXT("one close terrain draw"),TerrainCalls,1);TestEqual(TEXT("one close actors draw"),ActorCalls,1);}
            if(Kind<3)TestEqual(TEXT("only source full redraws"),FullCalls,Side==fd2::Camp::Enemy?1:2);
            TestTrue(TEXT("same VM never mounts ending programs for phase cards"),!Story.EndingDomainMounted && Story.PhaseRaster.LiveAllocationCount()==0);
            uint32 Probe=0;TestFalse(TEXT("semantic globals are not copied into scalar VM memory"),Story.Vm.ReadMemory(0x3a81,4,Probe));
            const auto FinalGame=Game.Serialize();const double MusicSeconds=Story.Presentation().MusicSourceSeconds;
            if(Rate==0){ReferenceFrames=Frames;ReferenceFullTimes=FullTimes;ReferenceGame=FinalGame;ReferenceReturn=Returned;ReferenceCardReturn=CardReturn;ReferenceMusic=MusicSeconds;}
            else {
                TestTrue(TEXT("phase output frames independent of host delta"),Frames==ReferenceFrames);
                TestTrue(TEXT("exact source full-draw times independent of host delta"),FullTimes==ReferenceFullTimes);
                TestTrue(TEXT("actual D world and RNG identical across host deltas"),FinalGame==ReferenceGame);
                TestTrue(TEXT("actual phase/D return times independent of delta"),FMath::Abs(Returned-ReferenceReturn)<1.e-8 && FMath::Abs(CardReturn-ReferenceCardReturn)<1.e-8);
                TestTrue(TEXT("friend music is at exact17D60 not next host frame"),FMath::Abs(MusicSeconds-ReferenceMusic)<1.e-8);
            }
            if(!FinishBoundary())return false;
            TestFalse(TEXT("phase outer caller consumes continuation tracking"),Story.PhaseContinuationTracking);
            Story.ReleaseSourcePhaseFrame();Story.SetSourceFieldSurface(Assets,{}, {}, {});++Runs;
        }
    }
    AddInfo(FString::Printf(TEXT("Original phase bridge: %d camp/D/delta cases; actualB0,D85,D27,D75 andC; declared field leaves and legacy resource domain, no UE natural-campaign claim."),Runs));
    return !HasAnyErrors();
}
#endif
