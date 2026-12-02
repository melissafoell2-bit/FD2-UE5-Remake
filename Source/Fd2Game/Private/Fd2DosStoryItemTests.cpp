#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "Misc/Paths.h"
#include "Fd2DosAssets.h"
#include "Fd2DosDatabase.h"
#include "Fd2DosStory.h"
#include "InputCoreTypes.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFd2OriginalStoryItemCleanupTest,"Fd2.Dos.OriginalStoryItemCleanup",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FFd2OriginalStoryItemCleanupTest::RunTest(const FString&)
{
    FFd2DosAssets Assets;FString Error;fd2::Database Data;fd2::Game Game;FFd2DosStory Story;
    if(!Assets.Load(FPaths::ProjectContentDir()/TEXT("Dos"),Error) || !FFd2DosDatabase::Build(Assets.Data(),Data,Error) ||
       !Game.LoadDatabase(Data) || !Game.NewGame(0x1234,fd2::ChapterId(1)) ||
       !Story.Initialize(Assets.Data(),Game,Error) || !Story.BeginIntro(1,Error))
    {AddError(Error.IsEmpty()?TEXT("Cannot prepare the original B0 item-cleanup fixture"):Error);return false;}
    double Time=0.;
    for(int32 Step=0;Step<30000 && Story.Presentation().Active;++Step)
    {
        Time+=.0625;Story.Advance(.0625,Time);
        if(Story.Presentation().AwaitingConfirmation)Story.Confirm();
        if(Story.Presentation().Faulted){AddError(Story.Presentation().Error);return false;}
    }
    if(!TestTrue(TEXT("Original B0 reaches its actual field-control boundary"),Story.Presentation().Completed && !Story.Presentation().Active))return false;
    FString ContextSave,MachineSave;
    if(!Story.SaveRuntimeState(ContextSave,MachineSave,Error)){AddError(Error);return false;}
    const auto CoreSave=Game.Serialize();const double BaseTime=Time;
    constexpr int32 Item=56,Reward=192;
    for(int32 Scenario=0;Scenario<3;++Scenario)
    {
        if(!Game.Deserialize(CoreSave) || !Story.RestoreRuntimeState(ContextSave,MachineSave,Error))
        {AddError(Error.IsEmpty()?TEXT("Cannot restore original B0 checkpoint"):Error);return false;}
        Time=BaseTime;auto* Source=Story.SourceRuntime();
        if(!Source){AddError(TEXT("Original source context is absent"));return false;}
        const fd2::RuntimeSlot Player(0);
        auto Write=[&](int32 Slot,uint32 Offset,uint32 Width,uint32 Value)
        {
            const bool Written=Source->WriteMemory(fd2::SourceRuntimeContext::UnitBuffer+Slot*80+Offset,Width,Value)==fd2::VmMemoryResult::Handled;
            if(!Written)AddError(FString::Printf(TEXT("Fixture unit%d byte0x%x width%u is unbound"),Slot,Offset,Width));
            return Written;
        };
        // These are deliberately explicit caller inputs, not a claimed natural
        // playthrough: one-HP target, item56, controlled reward and inventory.
        // The actual item definitions, damage/RNG,1B2AD,18165 and D55 CFG run.
        const auto Enemy=std::find_if(Game.State().units.begin(),Game.State().units.end(),[](const fd2::Unit& Unit){return Unit.Alive() && Unit.camp==fd2::Camp::Enemy;});
        if(Enemy==Game.State().units.end()){AddError(TEXT("Original B0 enemy is absent"));return false;}
        const fd2::RuntimeSlot Target=Enemy->slot;
        if(!Write(0,0,2,10|(10<<8)) || !Write(Target.value,0,2,11|(10<<8)) ||
           !Write(Target.value,5,1,0) || !Write(Target.value,0x40,2,1) || !Write(Target.value,0x42,2,1) ||
           !Write(Target.value,0x31,1,Scenario==2?2:0) || !Write(Target.value,0x32,2,Scenario==2?55:Reward) ||
           !Write(0,10,2,0x40) || !Write(0,12,2,Item<<8))return false;
        for(int32 Index=2;Index<8;++Index)
            if(!Write(0,10+Index*2,2,Scenario==1?static_cast<uint32>(Index-1)<<8:0x80))return false;
        if(Scenario==2)
        {
            // D55 names runtime17, independently of map identity. Authoritative
            // map0 group4/5 supply that slot; their activation timing and D55
            // occurrence are fixture inputs, not source campaign assertions.
            const int32 OldCount=Game.State().units.size();
            if(!Game.ActivateSourceGroup(4) || !Game.ActivateSourceGroup(5))
            {AddError(TEXT("Cannot construct original roster units for the nested D55 caller"));return false;}
            uint32 CacheCount=0;
            if(!Source->ReadGlobal(0x3bdf,4,CacheCount).ok || CacheCount!=5)
            {AddError(TEXT("B0 fixture no longer has its four party icons and enemy96"));return false;}
            Source->BindGlobal(0x3b17+5*4,4,97);Source->BindGlobal(0x3bdf,4,6);
            for(int32 Index=OldCount;Index<static_cast<int32>(Game.State().units.size());++Index)
            {
                const auto* Unit=Game.FindUnit(fd2::RuntimeSlot(Index));
                if(!Unit || (Unit->form.value!=96 && Unit->form.value!=97) ||
                   !Source->BindFieldIconCacheSlot(Unit->slot,Unit->form.value==97?5:4).ok)
                {AddError(TEXT("Nested fixture has an unexpected original icon producer"));return false;}
            }
            Source->BindGlobal(0x3beb,4,Game.State().units.size());
            if(Source->WriteMemory(fd2::SourceRuntimeContext::FlagBuffer,1,0)!=fd2::VmMemoryResult::Handled ||
               !Write(17,0,2,15|(10<<8)) || !Write(17,5,1,0) || !Write(17,0x40,2,1000) || !Write(17,0x42,2,1000) ||
               !Write(17,0x48,2,1) || !Write(0,0x40,2,1000) || !Write(0,0x42,2,1000) || !Write(0,0x4a,2,1000))return false;
        }
        Story.SyncFieldPresentation({5,5},{10,10});
        // Position the existing shared RNG at a deterministic successful item
        // hit using the real primitive; no table change or seed replacement.
        fd2::ScriptVm FixtureMachine;bool HitReady=false;
        for(int32 Draw=0;Draw<256;++Draw)
        {
            auto Probe=Game.State().rng;
            if(fd2::RandomModulo(Probe,100)<90){HitReady=true;break;}
            if(Source->Call(FixtureMachine,{0x4c32b,0,0}).disposition!=fd2::VmCallDisposition::Completed)
            {AddError(TEXT("Shared source RNG fixture call failed"));return false;}
        }
        if(!HitReady){AddError(TEXT("Cannot select a successful original item hit in the bounded fixture"));return false;}
        const auto BeforeInventory=Game.FindUnit(Player)->inventory;
        const int32 BeforeExperience=Game.FindUnit(Player)->experience,BeforeMp=Game.FindUnit(Player)->mp;
        Game.DrainEvents();
        for(const auto Result:{Game.UseItem(Player,1,{11,10}),Source->BeginFieldEffect(fd2::FieldEffectCaller::Item),
            Game.CommitFieldEffectTarget(),Game.CompleteFieldEffectTarget()})
            if(!Result.ok){AddError(UTF8_TO_TCHAR(Result.message.c_str()));return false;}
        if(!TestTrue(TEXT("Actual item helper reaches HP0 before source death and acted"),Game.FindUnit(Target)->hp==0 && !Game.FindUnit(Target)->dead && !Game.FindUnit(Player)->acted))return false;
        TestEqual<fd2::Number>(TEXT("This actual reusable attack item has no MP cost"),Game.FindUnit(Player)->mp,BeforeMp);
        const auto FieldReturned=Source->CompleteFieldEffect();
        if(!FieldReturned.ok){AddError(UTF8_TO_TCHAR(FieldReturned.message.c_str()));return false;}
        bool Requested=false,FinishedEarly=false;
        for(const auto& Event:Game.DrainEvents())
        {Requested|=Event.kind==fd2::EventKind::ItemCleanupRequested;FinishedEarly|=Event.kind==fd2::EventKind::ActionComplete;}
        TestTrue(TEXT("Field helper requests its own item cleanup without finishing action"),Requested && !FinishedEarly);
        if(!Story.BeginItemCleanup(Error)){AddError(Error);return false;}
        TestTrue(TEXT("Item caller remains distinct from physical and spell callers"),Story.StateJson()->GetBoolField(TEXT("item_cleanup_active")) &&
            !Story.StateJson()->GetBoolField(TEXT("physical_cleanup_active")) && !Story.StateJson()->GetBoolField(TEXT("spell_cleanup_active")));
        TestTrue(TEXT("Visible original death sweep precedes reward execution"),Game.State().pending.cleanup.stage==fd2::PhysicalCleanupStage::AwaitingDeathSweep && !Game.FindUnit(Target)->dead);
        FString RejectedContext,RejectedMachine,RejectedError;
        TestFalse(TEXT("Host checkpoint cannot skip a live item/death continuation"),Story.SaveRuntimeState(RejectedContext,RejectedMachine,RejectedError));
        FFd2IndexedCanvas Canvas;Canvas.Clear(37);bool SawConfirm=false,SawInventory=false;int32 NestedBattles=0;
        // The completed B0 VM is deliberately restarted at18165 only after
        // the death sweep. Its instruction counter starts a new invocation.
        // Once rewards start, nested D55 must keep that same continuation.
        double PreviousInstructions=0;bool SawRewardVm=false;
        for(int32 Step=0;Step<16000 && Story.Presentation().Active;++Step)
        {
            Story.DrawSourceDialogue(Assets,Canvas);Story.DrawSourcePalette(Assets,Canvas);
            Time+=.0625;Story.Advance(.0625,Time);
            if(Story.Presentation().Faulted){AddError(Story.Presentation().Error);return false;}
            if(Story.StateJson()->GetBoolField(TEXT("physical_reward_vm_running")) ||
               Game.State().pending.cleanup.stage==fd2::PhysicalCleanupStage::Complete || SawRewardVm)
            {
                const double Instructions=Story.StateJson()->GetNumberField(TEXT("executed_instructions"));
                if(SawRewardVm && !TestTrue(TEXT("Reward and nested D execute in one monotonically advancing VM"),Instructions>=PreviousInstructions))return false;
                PreviousInstructions=Instructions;SawRewardVm=true;
            }
            if(Story.Presentation().AwaitingSourceBattle)
            {
                ++NestedBattles;
                if(!TestTrue(TEXT("D55 preserves outer Item AwaitingRewards"),Scenario==2 && Source->State().sourceBattle &&
                    Source->State().sourceBattle->suspendedAction.command==fd2::CommandKind::Item &&
                    Source->State().sourceBattle->suspendedAction.cleanup.stage==fd2::PhysicalCleanupStage::AwaitingRewards &&
                    Game.State().pending.command==fd2::CommandKind::SourceAttack))return false;
                // The visual physical presenter has its own accepted fixtures.
                // Here production Core resolves that action, then the same
                // Story VM resumes precisely after D55's original2B9F8 call.
                Game.ResolvePending();
                if(!Story.ResumeSourceBattle(Error)){AddError(Error);return false;}
            }
            else if(Story.Presentation().AwaitingSourceChoice)
            {
                const int32 Kind=Story.StateJson()->GetIntegerField(TEXT("source_choice_kind"));
                if(Kind==1){SawConfirm=true;Story.HandleKey(EKeys::Enter);}
                else if(Kind==2 && Story.StateJson()->GetBoolField(TEXT("source_choice_layout_ready")))
                {
                    SawInventory=true;Story.HandleKey(EKeys::Down);Story.HandleKey(EKeys::Down);Story.HandleKey(EKeys::Down);Story.HandleKey(EKeys::Enter);
                }
            }
            else if(Story.Presentation().AwaitingConfirmation)Story.Confirm();
        }
        if(Story.Presentation().Faulted){AddError(Story.Presentation().Error);return false;}
        if(!TestTrue(TEXT("Original18165 executes after the death sweep"),SawRewardVm && PreviousInstructions>0))return false;
        if(!TestTrue(TEXT("Original18165 returns to the exact item Finish boundary"),!Story.Presentation().Active &&
            Game.HasPendingAction() && Game.State().pending.command==fd2::CommandKind::Item &&
            Game.State().pending.cleanup.stage==fd2::PhysicalCleanupStage::Complete))return false;
        TestEqual(TEXT("Full inventory alone uses the original confirmation and exchange selectors"),SawConfirm && SawInventory,Scenario==1);
        TestEqual(TEXT("Only explicit reward D55 produces one suspended source battle"),NestedBattles,Scenario==2?1:0);
        TestTrue(TEXT("Source1B2AD, then the item-specific player acted tail completed"),Game.FindUnit(Target)->dead && Game.FindUnit(Player)->acted);
        TestEqual<fd2::Number>(TEXT("Items discard helper and nested battle XP"),Game.FindUnit(Player)->experience,BeforeExperience);
        uint32 Ledger=1;TestTrue(TEXT("Source item outer return clears3EC8"),Source->ReadGlobal(0x3ec8,4,Ledger).ok && !Ledger);
        const auto& Inventory=Game.FindUnit(Player)->inventory;
        if(Scenario==0)TestEqual(TEXT("Original18165 appends reward to first free inventory slot"),Inventory[2].item.value,Reward);
        else if(Scenario==1)
            for(int32 Index=0;Index<8;++Index)
            {
                const auto Expected=Index<3?BeforeInventory[Index].item:Index<7?BeforeInventory[Index+1].item:fd2::ItemId(Reward);
                TestEqual(TEXT("Original selection removes index3, packs and appends reward"),Inventory[Index].item.value,Expected.value);
            }
        else
        {
            TestEqual<fd2::Number>(TEXT("Surviving runtime17 returns from the actual D55 branch"),Game.FindUnit(fd2::RuntimeSlot(17))->hp,1000);
            for(int32 Index=0;Index<8;++Index)
                TestTrue(TEXT("D55 survivor branch does not add or remove an item"),Inventory[Index].item==BeforeInventory[Index].item && Inventory[Index].flags==BeforeInventory[Index].flags);
        }
        TestEqual(TEXT("Reusable original item survives its use"),Inventory[1].item.value,Item);
        bool PrematureActionComplete=false;
        for(const auto& Event:Game.DrainEvents())PrematureActionComplete|=Event.kind==fd2::EventKind::ActionComplete;
        TestFalse(TEXT("Original reward RET does not bypass the outer action boundary"),PrematureActionComplete);
        if(!Game.AdvanceAction() || Game.HasPendingAction()){AddError(TEXT("Item Finish failed after the original reward return"));return false;}
        int32 ActionCompletions=0;
        for(const auto& Event:Game.DrainEvents())if(Event.kind==fd2::EventKind::ActionComplete)++ActionCompletions;
        TestEqual(TEXT("Exactly one final ordinary item action completion"),ActionCompletions,1);
    }
    return true;
}
#endif
