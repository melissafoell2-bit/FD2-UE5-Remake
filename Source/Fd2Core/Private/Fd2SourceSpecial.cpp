#include "Fd2SourceRuntime.h"

#include <limits>

namespace fd2 {
namespace {
CommandResult Yes(){return {true,{}};}
CommandResult No(const char* message){return {false,message};}
}
CommandResult SourceRuntimeContext::BeginSpecialCast(){
    if(!game_ || !state_.usesCoreUnits || state_.field!=game_->State().map || state_.sourceBattle || state_.cinematicBattle)
        return No("Special spell requires the current tactical source owner");
    SourceSpellRoute route;const auto routed=PendingSpellRoute(route);if(!routed.ok)return routed;
    if(route!=SourceSpellRoute::Battle)return No("Source caller does not enter a special battle presentation");
    const auto result=game_->BeginSpecialCast();if(result.ok){BindGlobal(0x1a83,4,0);BindGlobal(0x3ec8,4,static_cast<std::uint32_t>(game_->State().pending.experienceLedger));}return result;
}
CommandResult SourceRuntimeContext::CompleteSpecialCast(){return game_?game_->CompleteSpecialCast():No("Source game is absent");}
CommandResult SourceRuntimeContext::BeginSpellCleanup(){
    if(!game_ || !state_.usesCoreUnits || state_.field!=game_->State().map || state_.active || state_.sourceBattle || state_.cinematicBattle ||
       !game_->HasPendingAction() || game_->State().pending.command!=CommandKind::Cast)return No("No original source spell cleanup caller");
    auto& pending=game_->state_.pending;
    if(pending.steps[pending.cursor].kind!=StepKind::SpellCleanup || pending.physical.active || pending.spell.active ||
       (pending.field.active && pending.field.stage!=FieldEffectStage::Finished) ||
       (pending.special.active && pending.special.stage!=SpecialCastStage::Finished))return No("Spell targets or presentation have not completed");
    if(pending.cleanup.stage==PhysicalCleanupStage::AwaitingDeathSweep)return Yes();
    if(pending.cleanup.stage!=PhysicalCleanupStage::None && pending.cleanup.stage!=PhysicalCleanupStage::Requested)return No("Spell cleanup already passed collection");
    const auto* actor=game_->FindUnit(pending.actor);if(!actor)return No("Spell cleanup actor is absent");
    const bool player=actor->camp==Camp::Friend;PhysicalCleanupState collected;collected.stage=PhysicalCleanupStage::AwaitingDeathSweep;
    collected.recipient=pending.actor;
    if(!player){std::uint32_t recipient=0;if(!ReadGlobal(0x3c4b,4,recipient).ok || recipient>static_cast<std::uint32_t>(std::numeric_limits<int>::max()))
        return No("AI spell reward recipient3C4B is unbound");
        collected.recipient=RuntimeSlot(static_cast<int>(recipient));}
    // AI18D9B collects only type3 text records. Original18165 returns before
    // using the recipient for an empty list; its type3 branch also never
    // dereferences it. Retain3C4B even if it names a previous field's slot.
    // The player recipient was already validated as the current actor above.
    for(const auto& unit:game_->State().units)if(!unit.dead && unit.hp==0){
        collected.deaths.push_back(unit.slot);std::uint8_t type=255;
        if(!ReadUnitByte(false,static_cast<std::uint32_t>(unit.slot.value),0x31,type))return No("Source spell reward type is unbound");
        if((player && type!=255) || (!player && type==3)){std::uint8_t low=0,high=0;
            if(!ReadUnitByte(false,static_cast<std::uint32_t>(unit.slot.value),0x32,low) || !ReadUnitByte(false,static_cast<std::uint32_t>(unit.slot.value),0x33,high))
                return No("Source spell reward payload is unbound");
            collected.rewardBytes.insert(collected.rewardBytes.end(),{type,low,high});}
    }
    BindGlobal(0x3ec8,4,static_cast<std::uint32_t>(pending.experienceLedger));pending.cleanup=std::move(collected);++game_->state_.revision;return Yes();
}
CommandResult SourceRuntimeContext::CompleteSpellDeathSweep(){
    if(!game_ || !game_->HasPendingAction() || game_->State().pending.command!=CommandKind::Cast ||
       game_->State().pending.cleanup.stage!=PhysicalCleanupStage::AwaitingDeathSweep)return No("No source spell death sweep is pending");
    for(const auto slot:game_->State().pending.cleanup.deaths){const auto* unit=game_->FindUnit(slot);if(!unit || !unit->dead)return No("Source1B2AD has not marked every collected death");}
    game_->state_.pending.cleanup.stage=PhysicalCleanupStage::AwaitingRewards;++game_->state_.revision;return Yes();
}
CommandResult SourceRuntimeContext::CompleteSpellCleanup(){
    if(!game_)return No("Source game is absent");std::uint32_t raw=0;if(!ReadGlobal(0x3ec8,4,raw).ok)return No("Source spell XP ledger is unbound");
    const Number experience=game_->IsEasy()?game_->State().pending.experienceLedger:raw<=static_cast<std::uint32_t>(std::numeric_limits<int>::max())?static_cast<int>(raw):-1-static_cast<int>(~raw);
    const auto* actor=game_->FindUnit(game_->State().pending.actor);if(!actor)return No("Source spell actor is absent");
    const bool player=actor->camp==Camp::Friend;const auto result=game_->CompleteSpellCleanupRules(experience);
    if(result.ok){BindGlobal(0x1a83,4,player?1:0);BindGlobal(0x3ec8,4,static_cast<std::uint32_t>(game_->State().pending.experienceLedger));}return result;
}
} // namespace fd2
