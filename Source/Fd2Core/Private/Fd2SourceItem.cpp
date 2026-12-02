#include "Fd2SourceRuntime.h"

namespace fd2 {
namespace {CommandResult Yes(){return {true,{}};}CommandResult No(const char* text){return {false,text};}}

CommandResult SourceRuntimeContext::CancelPlayerInventory(RuntimeSlot actor,SourcePlayerInventoryCommand command){
    if(!game_ || command>SourcePlayerInventoryCommand::Discard || !state_.usesCoreUnits || state_.field!=game_->State().map ||
       state_.active || NativeContinuationPending() || game_->HasPendingAction() || game_->State().phase!=Camp::Friend ||
       !game_->State().movePreview.active || game_->State().movePreview.actor!=actor)
        return No("Original inventory return requires its live player movement menu");
    const auto check=game_->CheckActor(actor);if(!check.ok)return check;
    if(command==SourcePlayerInventoryCommand::Give || command==SourcePlayerInventoryCommand::Discard){
        game_->Recalculate(*game_->MutableUnit(actor));game_->SyncParty();++game_->state_.revision; //196FA /19734, even cancellation
    }
    return Yes();
}

CommandResult SourceRuntimeContext::BeginItemCleanup(){
    if(!game_ || !state_.usesCoreUnits || state_.field!=game_->State().map || state_.active || state_.sourceBattle || state_.cinematicBattle ||
       !game_->HasPendingAction() || game_->State().pending.command!=CommandKind::Item)return No("No original source item cleanup caller");
    auto& pending=game_->state_.pending;
    if(pending.steps[pending.cursor].kind!=StepKind::ItemCleanup || !pending.field.active || pending.field.stage!=FieldEffectStage::Finished)
        return No("Source item effects, consumption or presentation have not completed");
    if(pending.cleanup.stage==PhysicalCleanupStage::AwaitingDeathSweep)return Yes();
    if(pending.cleanup.stage!=PhysicalCleanupStage::None && pending.cleanup.stage!=PhysicalCleanupStage::Requested)return No("Item cleanup already passed collection");
    if(!game_->FindUnit(pending.actor))return No("Item reward recipient is absent");
    PhysicalCleanupState collected;collected.stage=PhysicalCleanupStage::AwaitingDeathSweep;collected.recipient=pending.actor;
    // The item helper always calls18DFF, including AI use; there is no18D9B type3-only branch.
    for(const auto& unit:game_->State().units)if(!unit.dead && unit.hp==0){
        collected.deaths.push_back(unit.slot);std::uint8_t kind=255;
        if(!ReadUnitByte(false,static_cast<std::uint32_t>(unit.slot.value),0x31,kind))return No("Source item reward type is unbound");
        if(kind!=255){std::uint8_t low=0,high=0;
            if(!ReadUnitByte(false,static_cast<std::uint32_t>(unit.slot.value),0x32,low) || !ReadUnitByte(false,static_cast<std::uint32_t>(unit.slot.value),0x33,high))
                return No("Source item reward payload is unbound");
            collected.rewardBytes.insert(collected.rewardBytes.end(),{kind,low,high});}
    }
    BindGlobal(0x3ec8,4,0);pending.cleanup=std::move(collected);++game_->state_.revision;return Yes(); //1E78E before18DFF
}
CommandResult SourceRuntimeContext::CompleteItemDeathSweep(){
    if(!game_ || !game_->HasPendingAction() || game_->State().pending.command!=CommandKind::Item ||
       game_->State().pending.cleanup.stage!=PhysicalCleanupStage::AwaitingDeathSweep)return No("No source item death sweep is pending");
    for(const auto slot:game_->State().pending.cleanup.deaths){const auto* unit=game_->FindUnit(slot);
        if(!unit || !unit->dead)return No("Source1B2AD has not marked every collected item death");}
    game_->state_.pending.cleanup.stage=PhysicalCleanupStage::AwaitingRewards;++game_->state_.revision;return Yes();
}
CommandResult Game::CompleteItemCleanupRules(){
    auto& action=state_.pending;
    if(!action.Active() || action.command!=CommandKind::Item || action.steps[action.cursor].kind!=StepKind::ItemCleanup ||
       action.cleanup.stage!=PhysicalCleanupStage::AwaitingRewards)return No("Source item cleanup is not awaiting18165 return");
    auto* actor=MutableUnit(action.actor);if(!actor)return No("Source item actor is absent");
    if(actor->camp==Camp::Friend)actor->acted=true; //19324:19596 precedes outer167B3, even if reward D changed the world
    action.experienceLedger=0;action.earnedExperience.clear();action.deferredSpellDeaths=false;
    action.cleanup.stage=PhysicalCleanupStage::Complete;++action.cursor;++state_.revision;return Yes();
}
CommandResult SourceRuntimeContext::CompleteItemCleanup(){
    if(!game_ || game_->State().pending.command!=CommandKind::Item || game_->State().pending.cleanup.stage!=PhysicalCleanupStage::AwaitingRewards)
        return No("No original item reward caller has returned");
    const auto* actor=game_->FindUnit(game_->State().pending.actor);if(!actor)return No("Source item actor is absent");
    if(actor->camp!=Camp::Friend){const auto reset=ResetPhysicalFacings();if(!reset.ok)return reset;} //12A40 before12A45 clears XP
    const auto result=game_->CompleteItemCleanupRules();if(result.ok)BindGlobal(0x3ec8,4,0);return result;
}
} // namespace fd2
