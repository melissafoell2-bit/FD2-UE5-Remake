#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "Misc/Paths.h"
#include "Fd2DosAssets.h"
#include "Fd2DosDatabase.h"
#include "Fd2DosStory.h"
#include "InputCoreTypes.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFd2OriginalIconCacheTest,"Fd2.Dos.OriginalStoryIconCache",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FFd2OriginalIconCacheTest::RunTest(const FString&)
{
    FFd2DosAssets Assets;FString Error;fd2::Database Data;fd2::Game Game;FFd2DosStory Story;
    if(!Assets.Load(FPaths::ProjectContentDir()/TEXT("Dos"),Error) || !FFd2DosDatabase::Build(Assets.Data(),Data,Error) ||
       !Game.LoadDatabase(Data) || !Game.NewGame(0x1234,fd2::ChapterId(1)) ||
       !Story.Initialize(Assets.Data(),Game,Error) || !Story.BeginIntro(1,Error))
    {AddError(Error.IsEmpty()?TEXT("Cannot prepare original B0 icon-cache fixture"):Error);return false;}
    TSet<int32> Maps;bool SawThroneCache=false;
    for(int32 Step=0;Step<30000 && Story.Presentation().Active;++Step)
    {
        const auto& View=Story.Presentation();Maps.Add(View.CurrentMap);
        if(View.CurrentMap==32 && !View.Actors.IsEmpty())
        {
            // Original group0 starts with form48, allocated at cache slot0.
            TestEqual(TEXT("Throne-room icon resolves through its separate cache identity"),Story.SourceFieldIconResource(0),48);
            SawThroneCache=true;
        }
        Story.Advance(.0625,(Step+1)*.0625);
        if(Story.Presentation().AwaitingConfirmation)Story.Confirm();
        if(Story.Presentation().Faulted){AddError(Story.Presentation().Error);return false;}
    }
    if(!TestTrue(TEXT("Original B0 reaches field control"),Story.Presentation().Completed && !Story.Presentation().Active))return false;
    TestTrue(TEXT("Actual source maps32,31,0 executed"),SawThroneCache && Maps.Contains(31) && Maps.Contains(0));
    auto* Context=Story.SourceRuntime();if(!Context){AddError(TEXT("Source context absent"));return false;}
    const int32 PartyForms[]={0,9,4,30};
    for(int32 Slot=0;Slot<4;++Slot)
    {
        uint32 Cache=255;TestTrue(TEXT("Party cache byte is bound"),Context->ReadMemory(fd2::SourceRuntimeContext::UnitBuffer+Slot*80+2,1,Cache)==fd2::VmMemoryResult::Handled);
        TestEqual(TEXT("Actual party constructor cache order"),Cache,static_cast<uint32>(Slot));
        TestEqual(TEXT("Party original icon resource"),Story.SourceFieldIconResource(Slot),PartyForms[Slot]);
    }
    const auto Unit=std::find_if(Game.State().units.begin(),Game.State().units.end(),[](const fd2::Unit& U){return U.sourceRecord.value==0;});
    if(Unit==Game.State().units.end()){AddError(TEXT("Original initial enemy record0 absent"));return false;}
    const int32 Slot=Unit->slot.value;uint32 Cache=0;
    Context->ReadMemory(fd2::SourceRuntimeContext::UnitBuffer+Slot*80+2,1,Cache);
    TestEqual(TEXT("Enemy source form96 uses cache4 after four party resources"),Cache,4u);
    TestEqual(TEXT("Enemy cache resolves original96"),Story.SourceFieldIconResource(Slot),96);
    const int32 OriginalForm=Unit->form.value;
    Context->WriteMemory(fd2::SourceRuntimeContext::UnitBuffer+Slot*80+7,1,0);
    TestEqual(TEXT("A changed combat form does not mutate its already allocated field icon"),Story.SourceFieldIconResource(Slot),96);
    Context->WriteMemory(fd2::SourceRuntimeContext::UnitBuffer+Slot*80+7,1,OriginalForm);
    TestTrue(TEXT("Raw+2 script writes select an existing cache slot"),Context->BindFieldIconCacheSlot(fd2::RuntimeSlot(Slot),0).ok);
    TestEqual(TEXT("Map resource follows cache selection, not current combat form"),Story.SourceFieldIconResource(Slot),0);
    Context->BindFieldIconCacheSlot(fd2::RuntimeSlot(Slot),static_cast<uint8>(Cache));
    FString Source,Machine;
    if(!Story.SaveRuntimeState(Source,Machine,Error)){AddError(Error);return false;}
    const auto Before=Game.Serialize();
    TestTrue(TEXT("Saved cache validates at real idle source boundary"),Story.ValidateRuntimeState(Game,Source,Machine,Error));
    TestTrue(TEXT("Candidate cache validation leaves live game unchanged"),Before==Game.Serialize());
    if(!Story.RestoreRuntimeState(Source,Machine,Error)){AddError(Error);return false;}
    TestEqual(TEXT("Restored cache retains enemy original96"),Story.SourceFieldIconResource(Slot),96);
    TestFalse(TEXT("Current cache snapshot needs no legacy hydration"),Story.StateJson()->GetBoolField(TEXT("icon_cache_hydrated_on_restore")));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFd2OriginalRewardChoiceTest,"Fd2.Dos.OriginalStoryRewardChoices",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FFd2OriginalRewardChoiceTest::RunTest(const FString&)
{
    FFd2DosAssets Assets;FString Error;fd2::Database Data;fd2::Game Game;FFd2DosStory Story;
    if(!Assets.Load(FPaths::ProjectContentDir()/TEXT("Dos"),Error) || !FFd2DosDatabase::Build(Assets.Data(),Data,Error) ||
       !Game.LoadDatabase(Data) || !Game.NewGame(0x1234,fd2::ChapterId(1)) ||
       !Story.Initialize(Assets.Data(),Game,Error) || !Story.BeginIntro(1,Error))
    {AddError(Error.IsEmpty()?TEXT("Cannot prepare source reward fixture"):Error);return false;}
    double Time=0.;
    for(int32 Step=0;Step<30000 && Story.Presentation().Active;++Step)
    {
        Time+=.0625;Story.Advance(.0625,Time);
        if(Story.Presentation().AwaitingConfirmation)Story.Confirm();
        if(Story.Presentation().Faulted){AddError(Story.Presentation().Error);return false;}
    }
    if(!Story.Presentation().Completed){AddError(TEXT("OriginalB0 did not complete"));return false;}
    FString ContextSave,MachineSave;
    if(!Story.SaveRuntimeState(ContextSave,MachineSave,Error)){AddError(Error);return false;}
    const auto CoreSave=Game.Serialize();
    const int32 Reward=Data.items.back().id.value;
    for(int32 Scenario=0;Scenario<4;++Scenario)
    {
        if(!Game.Deserialize(CoreSave) || !Story.RestoreRuntimeState(ContextSave,MachineSave,Error))
        {AddError(Error.IsEmpty()?TEXT("Cannot restore B0 fixture"):Error);return false;}
        auto* Source=Story.SourceRuntime();const fd2::RuntimeSlot Player(0);
        const auto Enemy=std::find_if(Game.State().units.begin(),Game.State().units.end(),[](const fd2::Unit& U){return U.Alive() && U.camp==fd2::Camp::Enemy;});
        if(!Source || Enemy==Game.State().units.end()){AddError(TEXT("Source initial enemy absent"));return false;}
        const int32 EnemySlot=Enemy->slot.value;
        auto Write=[&](int32 Slot,uint32 Offset,uint32 Width,uint32 Value)
        {return Source->WriteMemory(fd2::SourceRuntimeContext::UnitBuffer+Slot*80+Offset,Width,Value)==fd2::VmMemoryResult::Handled;};
        // Explicit test facts: adjacent actors and a packed full inventory. The
        // original18165 receives a source reward record; this is not a natural
        // campaign or damage-output acceptance scenario.
        if(!Write(0,0,2,10|(10<<8)) || !Write(EnemySlot,0,2,11|(10<<8)))return false;
        for(int32 Slot=1;Slot<8;++Slot)
            if(!Write(0,10+Slot*2,2,static_cast<uint32>(Data.items[Slot-1].id.value)<<8))return false;
        const auto Before=Game.FindUnit(Player)->inventory;
        const auto Attack=Game.Attack(Player,fd2::RuntimeSlot(EnemySlot));
        if(!Attack.ok){AddError(UTF8_TO_TCHAR(Attack.message.c_str()));return false;}
        if(Scenario==0)
        {
            Source->BindGlobal(0x1a83,4,1);const auto PendingBefore=Game.Serialize();
            const auto VmPc=Story.StateJson()->GetNumberField(TEXT("source_pc"));
            const auto VmInstructions=Story.StateJson()->GetNumberField(TEXT("executed_instructions"));
            if(!Story.BeginSourceFocus(EnemySlot,Error)){AddError(Error);return false;}
            for(int32 Step=0;Step<3000 && Story.SourceFocusActive();++Step)
            {Time+=.25;Story.Advance(.25,Time);}
            TestFalse(TEXT("Pending actor focus completes independently of VM"),Story.SourceFocusActive());
            TestTrue(TEXT("Focus leaves the complete pending game action unchanged"),PendingBefore==Game.Serialize());
            TestEqual(TEXT("Focus does not execute original VM instructions"),Story.StateJson()->GetNumberField(TEXT("executed_instructions")),VmInstructions);
            TestEqual(TEXT("Focus preserves original VM caller PC"),Story.StateJson()->GetNumberField(TEXT("source_pc")),VmPc);
        }
        Game.ResolvePending();
        if(Game.State().pending.cleanup.stage!=fd2::PhysicalCleanupStage::Requested)
        {AddError(TEXT("Physical fixture did not pause at original cleanup boundary"));return false;}
        // Inject the source18DFF post-battle input explicitly. This isolates the
        // real death/reward/choice call chain from hit and crit probabilities.
        if(!Write(EnemySlot,5,1,0) || !Write(EnemySlot,0x40,2,0) || !Write(EnemySlot,0x31,1,0) || !Write(EnemySlot,0x32,2,Reward))return false;
        if(!Story.BeginPhysicalCleanup(Error)){AddError(Error);return false;}
        FFd2IndexedCanvas Canvas;Canvas.Clear(37);bool SawConfirm=false,SawInventory=false;
        for(int32 Step=0;Step<12000 && Story.Presentation().Active;++Step)
        {
            Story.DrawSourceDialogue(Assets,Canvas);Story.DrawSourcePalette(Assets,Canvas);
            Time+=.0625;Story.Advance(.0625,Time);
            if(Story.Presentation().Faulted){AddError(Story.Presentation().Error);return false;}
            if(Story.Presentation().AwaitingSourceChoice)
            {
                const int32 Kind=Story.StateJson()->GetIntegerField(TEXT("source_choice_kind"));
                if(Kind==1)
                {
                    SawConfirm=true;
                    if(Scenario==1)Story.HandleKey(EKeys::Right);
                    Story.HandleKey(Scenario==2?EKeys::Escape:EKeys::Enter);
                }
                else if(Kind==2 && Story.StateJson()->GetBoolField(TEXT("source_choice_layout_ready")))
                {
                    SawInventory=true;
                    if(Scenario==0)
                    {
                        Story.HandleKey(EKeys::Insert);Story.HandleKey(EKeys::Delete);
                        TestTrue(TEXT("Original19126 ignores Insert/Delete aliases"),Story.Presentation().AwaitingSourceChoice && Story.StateJson()->GetIntegerField(TEXT("source_choice_kind"))==2);
                        TestEqual(TEXT("Ignored inventory keys retain selection"),Story.StateJson()->GetIntegerField(TEXT("source_choice_selected")),0);
                        Story.HandleKey(EKeys::Down);Story.HandleKey(EKeys::Down);Story.HandleKey(EKeys::Down);Story.HandleKey(EKeys::Enter);
                    }
                    else Story.HandleKey(EKeys::Escape);
                }
            }
            else if(Story.Presentation().AwaitingConfirmation)Story.Confirm();
        }
        if(Story.Presentation().Faulted){AddError(Story.Presentation().Error);return false;}
        TestTrue(TEXT("Full inventory executes original1709B"),SawConfirm);
        TestEqual(TEXT("Only accepted confirmation opens original1907A"),SawInventory,Scenario==0 || Scenario==3);
        TestTrue(TEXT("Original18165 returns to pending ordinary action"),!Story.Presentation().Active && Game.State().pending.cleanup.stage==fd2::PhysicalCleanupStage::Complete);
        const auto* Unit=Game.FindUnit(Player);
        TestFalse(TEXT("Reward VM does not finish acted before its caller"),Unit->acted);
        for(int32 Slot=0;Slot<8;++Slot)
        {
            const auto Expected=Scenario!=0?Before[Slot].item:Slot<3?Before[Slot].item:Slot<7?Before[Slot+1].item:fd2::ItemId(Reward);
            TestEqual(TEXT("Source selection alone determines retained inventory identity"),Unit->inventory[Slot].item.value,Expected.value);
        }
    }
    return true;
}
#endif
