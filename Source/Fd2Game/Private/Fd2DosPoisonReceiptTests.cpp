#if WITH_DEV_AUTOMATION_TESTS
#include "Fd2DosPoisonReceipt.h"
#include "Misc/AutomationTest.h"
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFd2PoisonReceiptTest,"Fd2.Dos.PoisonPresentationReceipt",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FFd2PoisonReceiptTest::RunTest(const FString&)
{
    // Deliberately small declared roster; commits execute the real Core phase
    // functions. No presentation formula predicts or applies their damage.
    fd2::Database DB;DB.sourceVariant="poison-presentation:isolated-original-phase-consumer";
    fd2::Map Map;Map.id=fd2::MapId(1);Map.width=10;Map.height=10;Map.terrain.resize(100,0);DB.maps.push_back(Map);
    fd2::Unit Hero;Hero.character=fd2::CharacterId(0);Hero.form=fd2::ResourceIndex(0);Hero.hp=Hero.maxHp=40;Hero.cell={1,1};DB.initialParty.push_back(Hero);
    fd2::Chapter Chapter;Chapter.id=fd2::ChapterId(1);Chapter.map=fd2::MapId(1);Chapter.playerStarts.push_back({1,1});
    for(int32 I=0;I<4;++I)
    {
        fd2::Spawn Spawn;Spawn.entryTurn=1;Spawn.unit.sourceRecord=fd2::RosterRecordIndex(10+I);Spawn.unit.camp=fd2::Camp::Npc;
        Spawn.unit.form=fd2::ResourceIndex(96);Spawn.unit.cell={3+I,3};Spawn.unit.maxHp=I==2?7:28;Spawn.unit.hp=I==1?1:Spawn.unit.maxHp;
        Spawn.unit.status[3]=I==3?0:I==2?1:2;Chapter.spawns.push_back(Spawn);
    }
    DB.chapters.push_back(Chapter);fd2::Game Game;
    if(!Game.LoadDatabase(DB)){AddError(TEXT("Cannot load declared poison roster"));return false;}
    Game.SetSourcePhaseManaged(true);Game.SetSourceOutcomeManaged(true);
    if(!Game.NewGame(31)||!Game.EndPhase()){AddError(TEXT("Cannot enter actual NPC turn boundary"));return false;}
    const auto Before=Game.State();
    TestTrue(TEXT("Source D precedes poison"),Before.sourcePhaseStage==fd2::SourcePhaseStage::TurnEvents);
    if(!Game.ApplySourcePhasePoison()){AddError(TEXT("Actual source poison pass failed"));return false;}
    const auto Committed=Game.Serialize();const auto After=Game.State();
    FFd2DosPoisonReceipt Receipt;FString Error;
    if(!TestTrue(TEXT("Capture actual appended events"),Receipt.Capture(Before,After,Error))){AddError(Error);return false;}
    TestEqual(TEXT("Only afflicted camp members, including zero damage and lethal"),Receipt.Results().Num(),3);
    TestTrue(TEXT("Read-only capture leaves entire core unchanged"),Committed==Game.Serialize());
    TestEqual(TEXT("Original phase consumes no RNG"),Before.rng,After.rng);
    bool SawLethal=false,SawZero=false;
    for(const auto& R:Receipt.Results())
    {
        if(R.Before.hp==1){SawLethal=true;TestEqual(TEXT("Lethal displayed damage is event value, not clamped HP delta"),R.DisplayAmount,fd2::Number(2));TestEqual(TEXT("Original death HP"),R.HpAfter,fd2::Number(0));TestFalse(TEXT("Original death state"),R.AliveAfter);}
        if(R.Before.maxHp==7){SawZero=true;TestEqual(TEXT("No fabricated minimum-one damage"),R.DisplayAmount,fd2::Number(0));TestEqual(TEXT("Zero tick retains HP"),R.HpAfter,fd2::Number(7));}
    }
    TestTrue(TEXT("Both edge receipts present"),SawLethal&&SawZero);
    TestFalse(TEXT("Cannot overwrite unfinished presentation"),Receipt.Capture(Before,After,Error));Error.Empty();
    TestFalse(TEXT("Reject foreign acknowledgement"),Receipt.Acknowledge(Receipt.Id()+1,Error));Error.Empty();
    TestTrue(TEXT("Acknowledge completed presentation"),Receipt.Acknowledge(Receipt.Id(),Error));
    TestTrue(TEXT("Repeated acknowledgement is harmless"),Receipt.Acknowledge(Receipt.Id(),Error));
    TestFalse(TEXT("No active presentation after acknowledgement"),Receipt.Active());
    TestTrue(TEXT("Presentation acknowledgement does not mutate core"),Committed==Game.Serialize());
    TestFalse(TEXT("Original poison commit cannot replay before C"),Game.ApplySourcePhasePoison().ok);
    TestTrue(TEXT("Original countdown only follows acknowledged C handoff"),Game.CompleteSourcePhaseStatus().ok);
    for(const auto& R:Receipt.Results())if(R.Before.maxHp==7)
    {const auto* U=Game.FindUnit(R.Before.slot);TestNotNull(TEXT("Zero tick unit retained"),U);if(U)TestEqual(TEXT("Original expiry after zero damage"),int32(U->status[3]),0);}
    // An earlier poison event in the same undrained queue must not be replayed.
    auto OlderBefore=Before,OlderAfter=After;const fd2::Event Old{fd2::EventKind::PoisonTick,fd2::RuntimeSlot(0),fd2::RuntimeSlot(0),{1,1},99,3};
    OlderBefore.events.insert(OlderBefore.events.begin(),Old);OlderAfter.events.insert(OlderAfter.events.begin(),Old);
    FFd2DosPoisonReceipt Fresh;TestTrue(TEXT("Capture bounded appended event slice"),Fresh.Capture(OlderBefore,OlderAfter,Error));
    TestEqual(TEXT("Old poison event excluded"),Fresh.Results().Num(),3);
    return true;
}
#endif
