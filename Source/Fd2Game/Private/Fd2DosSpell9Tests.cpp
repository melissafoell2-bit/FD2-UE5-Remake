#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "Misc/Paths.h"
#include "Fd2DosBattle.h"
#include "Fd2DosDatabase.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFd2OriginalSpell9CallerTest,"Fd2.Dos.OriginalSpell9Caller",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FFd2OriginalSpell9CallerTest::RunTest(const FString&)
{
    FFd2DosAssets Assets;FString Error;fd2::Database Data;fd2::SourceRuntimeData Source;
    if(!Assets.Load(FPaths::ProjectContentDir()/TEXT("Dos"),Error)||!FFd2DosDatabase::Build(Assets.Data(),Data,Error)||
       !FFd2DosDatabase::BuildSourceRuntimeData(Assets.Data(),Data,Source,Error)){AddError(Error);return false;}
    // Isolated synthetic participants and placement; original spell9, cast272,
    // effect code/images, palettes, audio and source timing remain unchanged.
    auto Friend=Data.initialParty.front();Friend.cell={4,4};Friend.hp=Friend.maxHp=100;Friend.status={};
    Data.initialParty={Friend};auto& Chapter=Data.chapters.front();Chapter.initialParty.clear();Chapter.playerStarts={{4,4}};
    Chapter.turnEvents.clear();Chapter.spawns.clear();Chapter.defeatOnDeath.clear();Chapter.victoryOnDeath.clear();
    auto Enemy=Friend;Enemy.character=fd2::CharacterId(-1);Enemy.camp=fd2::Camp::Enemy;Enemy.form=fd2::ResourceIndex(90);
    Enemy.cell={5,4};Enemy.sourceRecord=fd2::RosterRecordIndex(0);Enemy.mp=Enemy.maxMp=80;
    Enemy.spellMask=std::uint64_t{1}<<9;Chapter.spawns.push_back({Enemy,-1,1,-1,true});
    bool SawHit=false,SawMiss=false;
    // FX9 consumes no random numbers before target preparation. Source
    // rotate/add RNG gives seed0->32 (hit), seed3->56 (MISS) modulo100.
    for(const int Seed:{0,3,21,65535})
    {
        std::string Baseline;TArray<FString> BaselineAudio;
        for(const double Delta:{.002,.25})
        {
            fd2::Game Game;fd2::SourceRuntimeContext Context;
            const auto Check=[this](fd2::CommandResult R){if(!R.ok)AddError(UTF8_TO_TCHAR(R.message.c_str()));return R.ok;};
            if(!Check(Game.LoadDatabase(Data))||!Check(Game.NewGame(Seed))||!Check(Context.Configure(Game,Source))||
               !Check(Game.EndPhase())||!Check(Game.EndPhase()))return false;
            Context.BindGlobal(0x3af9,1,0);
            Context.BindGlobal(0x3ef1,1,1);Context.BindGlobal(0x1e62,1,1); // retain positive source-audio coverage
            fd2::RuntimeSlot Caster;for(const auto& U:Game.State().units)if(U.camp==fd2::Camp::Enemy)Caster=U.slot;
            if(!Check(Game.Cast(Caster,fd2::SpellId(9),{4,4})))return false;
            fd2::SourceSpellRoute Route;
            if(!Check(Context.PendingSpellRoute(Route)))return false;
            TestTrue(TEXT("AI9 with3AF9 zero selects full2D649"),Route==fd2::SourceSpellRoute::Battle);
            FFd2DosBattle Battle;Battle.Initialize(Assets.Data());Battle.SetSourceState(&Context.State());
            FFd2IndexedCanvas Canvas;Canvas.Clear(37);auto Hud=[](const fd2::Unit&,FIntPoint){};
            bool SawDeathHold=false,SawJitter=false;double FirstHold=-1,LastHold=-1,Time=0.;int32 Iterations=0;
            TArray<FString> Audio;
            for(;Iterations<24000&&(Game.HasPendingAction()||Battle.Visible());++Iterations)
            {
                Battle.Advance(Game,Assets,&Context,Delta,true);Time+=Delta;
                if(!Battle.Error().IsEmpty()){AddError(Battle.Error());return false;}
                if(Battle.Visible())Battle.Render(Game,Assets,Canvas,Hud);
                const auto State=Battle.Diagnostics()->GetObjectField(TEXT("spell_presentation"));
                if(State->GetIntegerField(TEXT("stage"))==9)
                {
                    if(FirstHold<0)FirstHold=Time;LastHold=Time;SawDeathHold=true;
                    TestFalse(TEXT("Source9 disappears during500ms wait"),State->GetBoolField(TEXT("draws_caster")));
                    TestEqual<fd2::Number>(TEXT("No target hit precedes source9 wait"),Game.FindUnit(fd2::RuntimeSlot(0))->hp,100);
                    TestEqual<fd2::Number>(TEXT("Source9 has already charged exactly30MP"),Game.FindUnit(Caster)->mp,50);
                    if(Delta<.01)
                    {
                        const auto Save=Game.Serialize();const auto Pixels=Canvas.Pixels();
                        Battle.Render(Game,Assets,Canvas,Hud);
                        TestTrue(TEXT("Repaint is pure during source9 wait"),Game.Serialize()==Save&&Canvas.Pixels()==Pixels);
                    }
                }
                if(State->GetIntegerField(TEXT("stage"))==3)
                {TestFalse(TEXT("Source9 omits caster throughout target FX"),State->GetBoolField(TEXT("draws_caster")));SawJitter|=State->GetIntegerField(TEXT("background_jitter"))!=0;}
                for(const auto& Cue:Battle.DrainSourceAudio())Audio.Add(FString::Printf(TEXT("%d:%d:%d"),Cue.Chunk,Cue.Sub,Cue.Stop));
                Battle.DrainAudio();
            }
            TestTrue(TEXT("Source9 caller terminates"),Iterations<24000);
            TestTrue(TEXT("Source9 explicit departure wait observed"),SawDeathHold);
            if(Delta<.01){TestTrue(TEXT("Original500ms hold retained"),LastHold-FirstHold>=.496);TestTrue(TEXT("Original9 target background jitter present"),SawJitter);}
            TestEqual<fd2::Number>(TEXT("Only one source9 MP debit"),Game.FindUnit(Caster)->mp,50);
            const auto State=Battle.Diagnostics()->GetObjectField(TEXT("spell_presentation"));
            TestEqual(TEXT("Original unpaced departure copy count"),State->GetIntegerField(TEXT("source_departure_copy_count")),11);
            TestEqual(TEXT("Original unpaced return copy count"),State->GetIntegerField(TEXT("source_return_copy_count")),8);
            SawHit|=State->GetIntegerField(TEXT("hit_markers"))>0;SawMiss|=State->GetIntegerField(TEXT("hit_markers"))==0;
            if(Baseline.empty()){Baseline=Game.Serialize();BaselineAudio=Audio;}
            else {TestTrue(TEXT("Fine/coarse retain source9 complete rules and RNG"),Game.Serialize()==Baseline);TestTrue(TEXT("Fine/coarse retain source9 audio order"),Audio==BaselineAudio);}
        }
    }
    TestTrue(TEXT("Original50percent spell9 has hit and MISS coverage"),SawHit&&SawMiss);
    return true;
}
#endif
