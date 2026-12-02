#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "Misc/Paths.h"
#include "Fd2DosBattle.h"
#include "Fd2DosDatabase.h"
#include "../../../Tests/Core/cinematic_source_cases.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFd2OriginalCinematicTest,"Fd2.Dos.OriginalEndingBattle",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FFd2OriginalCinematicTest::RunTest(const FString&)
{
    FFd2DosAssets Assets;FString Error;fd2::Database Data;fd2::SourceRuntimeData SourceData;
    if(!Assets.Load(FPaths::ProjectContentDir()/TEXT("Dos"),Error) ||
       !FFd2DosDatabase::Build(Assets.Data(),Data,Error) || !FFd2DosDatabase::BuildSourceRuntimeData(Assets.Data(),Data,SourceData,Error))
    {AddError(Error);return false;}
    for(const auto& Case:SourceCinematicCases)for(const double Delta:{1./240.,.25})
    {
        // Explicit source ending fixture, not a claimed campaign playthrough.
        // Expected pairs, modes, marker counts and RNG are original i386 traces.
        fd2::Game Game;fd2::SourceRuntimeContext Context;fd2::SourceDispatch Dispatch;
        if(!Game.LoadDatabase(Data) || !Game.NewGame(Case.seed,fd2::ChapterId(30)) || !Context.Configure(Game,SourceData) ||
           !Context.ReloadField(fd2::MapId(29),true))
        {AddError(TEXT("Cannot prepare the original ending source fixture"));return false;}
        Game.SetSourceOutcomeManaged(true);Game.SetSourcePhaseManaged(true);
        Context.BindGlobal(0x3ef1,1,1);Context.BindGlobal(0x1e62,1,1); //4133 must be the tested reason for silence
        if(!Game.ResolveStoryOutcome(fd2::BattleOutcome::Victory) || !Context.BeginDispatch({fd2::SourceDispatchKind::Outro,fd2::ChapterId(30)},Dispatch) ||
           !Context.BindGlobal(0x3c03,4,30) || !Context.LoadEndingField())
        {AddError(TEXT("Cannot enter the explicit source A29/field30 fixture"));return false;}
        auto Write=[&](unsigned Slot,unsigned Offset,unsigned Width,uint32 Value)
        {return Context.WriteMemory(fd2::SourceRuntimeContext::UnitBuffer+Slot*80+Offset,Width,Value)==fd2::VmMemoryResult::Handled;};
        if(!Write(0,7,1,Case.actorForm)||!Write(1,7,1,Case.targetForm)||
           !Write(0,6,1,Case.actorForm<76?2:0)||!Write(1,6,1,Case.targetForm<76?2:0)||!Context.BindGlobal(0x4133,4,Case.mode)||
           !Context.BeginCinematicBattle(fd2::RuntimeSlot(0),fd2::RuntimeSlot(1),Case.mode))
        {AddError(TEXT("Cannot bind original ending pair bytes"));return false;}
        Game.DrainEvents();
        auto PartyBytes=[&]()
        {
            std::string Bytes;
            for(unsigned I=0;I<Game.State().party.size()*80;++I)
            {uint32 V=0;Context.ReadMemory(fd2::SourceRuntimeContext::PartyBuffer+I,1,V);Bytes.push_back(static_cast<char>(V));}
            return Bytes;
        };
        const auto PartyBefore=PartyBytes();
        FFd2DosBattle Battle;Battle.Initialize(Assets.Data());Battle.SetSourceState(&Context.State());
        FFd2IndexedCanvas Canvas;Canvas.Clear(37);int32 HudCalls=0;
        auto Hud=[&](const fd2::Unit&,FIntPoint){++HudCalls;};
        Battle.Advance(Game,Assets,&Context,0.,false);Battle.Render(Game,Assets,Canvas,Hud);
        TestEqual(TEXT("Ending entry starts before first shared RNG draw"),Game.State().rng,static_cast<uint16>(Case.seed));
        Battle.Advance(Game,Assets,&Context,.128,false);Battle.Render(Game,Assets,Canvas,Hud);
        int32 Iterations=0;bool SawFinalMarker=false;
        for(;Iterations<10000 && !Battle.CinematicFinished();++Iterations)
        {
            const auto& C=*Context.State().cinematicBattle;
            if(C.side && C.hitsApplied==C.hitCount && C.hitCount && C.stage==fd2::SourceCinematicStage::PlayingStrike)SawFinalMarker=true;
            Battle.Advance(Game,Assets,&Context,Delta,false);
            if(!Battle.Error().IsEmpty()){AddError(Battle.Error());return false;}
        }
        if(!TestTrue(TEXT("Ending presentation completes at final marker latency"),Battle.CinematicFinished()))return false;
        Battle.Render(Game,Assets,Canvas,Hud);
        TestTrue(TEXT("Ending last frame survives until caller adopts it"),Battle.Visible());
        TestEqual(TEXT("Ending suppresses ordinary HUD"),HudCalls,0);
        TestEqual(TEXT("Ending uses one entry only"),Battle.Diagnostics()->GetIntegerField(TEXT("entry_viewport_copies")),9);
        TestEqual(TEXT("Original cinematic RNG sequence"),Game.State().rng,static_cast<uint16>(Case.secondRandom));
        TestEqual(TEXT("Original source nonzero marker count"),Battle.Diagnostics()->GetIntegerField(TEXT("hit_commits")),
                  static_cast<int32>(Case.firstStrikes*Case.attackerMarkers+Case.defenderMarkers));
        TestEqual<fd2::Number>(TEXT("Source transient actor HP write"),Game.FindUnit(fd2::RuntimeSlot(0))->hp,0xf8c0);
        TestEqual<fd2::Number>(TEXT("Source transient target HP write"),Game.FindUnit(fd2::RuntimeSlot(1))->hp,0xf8c0);
        TestTrue(TEXT("Ending leaves persistent party unchanged"),PartyBytes()==PartyBefore);
        TestTrue(TEXT("Ending emits no tactical action or reward event"),Game.DrainEvents().empty() && !Game.HasPendingAction());
        TestTrue(TEXT("Nonzero4133 suppresses both SFX channels"),Battle.DrainAudio().IsEmpty() && Battle.DrainSourceAudio().IsEmpty());
        if(Delta<.01)TestTrue(TEXT("Last marker waits for all BIOS latency ticks"),SawFinalMarker);
        TestTrue(TEXT("Original ending caller can return"),Context.CompleteCinematicBattle().ok);
        Battle.Reset();TestFalse(TEXT("Host releases adopted final frame"),Battle.Visible());
    }
    return true;
}
#endif
