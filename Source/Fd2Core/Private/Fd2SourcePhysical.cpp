#include "Fd2SourceRuntime.h"
#include <algorithm>
#include <cstdlib>
#include <limits>
namespace fd2 {
namespace {CommandResult Ok(){return {true,{}};} CommandResult No(const char* m){return {false,m};}}
CommandResult SourceRuntimeContext::FacePhysicalUnit(RuntimeSlot actor,RuntimeSlot target) {
    if(!game_ || !state_.usesCoreUnits)return No("No source runtime actors");
    const auto* a=game_->FindUnit(actor);const auto* d=game_->FindUnit(target);
    if(!a || !d)return No("Source facing participant is absent");
    const int dx=a->cell.x-d->cell.x,dy=a->cell.y-d->cell.y;
    const int facing=std::abs(dx)>std::abs(dy)?(dx>0?1:3):(dy>0?2:0);
    return game_->SetFacing(actor,facing);
}
CommandResult SourceRuntimeContext::ResetPhysicalFacings() {
    if(!game_ || !state_.usesCoreUnits)return No("No source runtime actors");
    std::uint32_t count=0;if(!ReadGlobal(0x3beb,4,count).ok || count>96)return No("Source facing reset count is unbound");
    for(std::uint32_t slot=0;slot<count;++slot)if(!game_->FindUnit(RuntimeSlot(static_cast<int>(slot))))return No("Source facing reset slot is absent");
    for(std::uint32_t slot=0;slot<count;++slot)game_->MutableUnit(RuntimeSlot(static_cast<int>(slot)))->facing=0;
    ++game_->state_.revision;return Ok();
}
CommandResult SourceRuntimeContext::PendingPhysicalRoute(SourcePhysicalRoute& route) const {
    route=SourcePhysicalRoute::Invalid;
    if(!game_ || !state_.usesCoreUnits || !game_->HasPendingAction())return No("No source physical caller");
    const auto& pending=game_->State().pending;
    if(pending.command==CommandKind::SourceAttack){route=SourcePhysicalRoute::Battle;return Ok();}
    if(pending.command!=CommandKind::Attack)return No("Pending source command is not ordinary physical");
    const auto* actor=game_->FindUnit(pending.actor);if(!actor)return No("Source physical actor is absent");
    if(actor->camp==Camp::Friend && game_->State().phase==Camp::Friend){route=SourcePhysicalRoute::Battle;return Ok();}
    std::uint32_t simplified=0;
    if(actor->camp!=game_->State().phase || game_->State().phase==Camp::Friend || !ReadGlobal(0x3af9,1,simplified).ok)
        return No("Source AI physical caller/configuration is unbound");
    route=simplified?SourcePhysicalRoute::Field:SourcePhysicalRoute::Battle;return Ok();
}
CommandResult SourceRuntimeContext::BeginFieldPhysical() {
    SourcePhysicalRoute route;const auto routed=PendingPhysicalRoute(route);
    if(!routed.ok)return routed;if(route!=SourcePhysicalRoute::Field)return No("Source caller requires the full physical consumer");
    return game_->BeginFieldPhysical();
}
CommandResult SourceRuntimeContext::AdvanceFieldPhysicalRule() {
    if(!game_)return No("Source game is absent");
    if(game_->State().pending.fieldPhysical.stage==FieldPhysicalStage::AwaitingStrike)BindGlobal(0x3c6b,1,1);
    const auto advanced=game_->AdvanceFieldPhysicalRule();if(!advanced.ok)return advanced;
    const auto& field=game_->State().pending.fieldPhysical;BindGlobal(0x3c6b,1,field.result.hit?0:1);
    if(field.stage==FieldPhysicalStage::Impact){const auto* actor=game_->FindUnit(field.actor);const auto* target=game_->FindUnit(field.target);
        if(actor && target && actor->camp==Camp::Friend && target->form.value>=68)BindGlobal(0x3ec8,4,field.result.experience);}
    return Ok();
}
CommandResult SourceRuntimeContext::CompleteFieldPhysicalStrike() {
    return game_?game_->CompleteFieldPhysicalStrike():No("Source game is absent");
}
CommandResult SourceRuntimeContext::BeginPhysicalCleanup() {
    if(!game_ || !state_.usesCoreUnits || state_.field!=game_->State().map || state_.active || state_.sourceBattle || state_.cinematicBattle ||
       !game_->HasPendingAction() || game_->State().pending.command!=CommandKind::Attack)
        return No("No ordinary source physical cleanup caller");
    auto& pending=game_->state_.pending;
    if(pending.steps[pending.cursor].kind!=StepKind::PhysicalCleanup || pending.physical.active || pending.physicalSeries.active ||
       (pending.fieldPhysical.active && pending.fieldPhysical.stage!=FieldPhysicalStage::Complete))return No("Physical attack/counter has not completed");
    if(pending.cleanup.stage==PhysicalCleanupStage::AwaitingDeathSweep)return Ok();
    if(pending.cleanup.stage!=PhysicalCleanupStage::None && pending.cleanup.stage!=PhysicalCleanupStage::Requested)
        return No("Physical cleanup has already advanced past collection");
    const auto* actor=game_->FindUnit(pending.actor);if(!actor)return No("Physical caller actor is absent");
    PhysicalCleanupState collected;collected.stage=PhysicalCleanupStage::AwaitingDeathSweep;
    collected.recipient=actor->camp==Camp::Friend?pending.actor:pending.steps[pending.cursor].target;
    if(!game_->FindUnit(collected.recipient))return No("Source physical reward recipient is absent");
    for(const auto& unit:game_->State().units)if(!unit.dead && unit.hp==0) {
        collected.deaths.push_back(unit.slot);
        std::uint8_t kind=255;if(!ReadUnitByte(false,static_cast<std::uint32_t>(unit.slot.value),0x31,kind))
            return No("Source death reward type byte is unbound");
        if(kind!=255){std::uint8_t low=0,high=0;
            if(!ReadUnitByte(false,static_cast<std::uint32_t>(unit.slot.value),0x32,low) || !ReadUnitByte(false,static_cast<std::uint32_t>(unit.slot.value),0x33,high))
                return No("Source death reward payload is unbound");
            collected.rewardBytes.insert(collected.rewardBytes.end(),{kind,low,high});}
    }
    // The typed receipt mirrors the source overwrite on the last qualifying strike.
    // If no such strike occurred, preserve an already-bound source caller ledger.
    if(pending.earnedExperience.empty()){std::uint32_t old=0;if(ReadGlobal(0x3ec8,4,old).ok)pending.experienceLedger=static_cast<int>(old);}
    BindGlobal(0x3ec8,4,static_cast<std::uint32_t>(pending.experienceLedger));
    pending.cleanup=std::move(collected);++game_->state_.revision;return Ok();
}
CommandResult SourceRuntimeContext::CompletePhysicalDeathSweep() {
    if(!game_ || !game_->HasPendingAction() || game_->State().pending.command!=CommandKind::Attack ||
       game_->State().pending.cleanup.stage!=PhysicalCleanupStage::AwaitingDeathSweep)return No("No source death sweep is pending");
    for(const auto slot:game_->State().pending.cleanup.deaths){const auto* unit=game_->FindUnit(slot);
        if(!unit || !unit->dead)return No("Original death sweep has not marked every collected HP0 unit");}
    game_->state_.pending.cleanup.stage=PhysicalCleanupStage::AwaitingRewards;++game_->state_.revision;return Ok();
}
CommandResult SourceRuntimeContext::CompletePhysicalCleanup() {
    if(!game_)return No("Source game is absent");std::uint32_t rawExperience=0;
    if(!ReadGlobal(0x3ec8,4,rawExperience).ok)return No("Source physical XP ledger is unbound");
    const Number experience=game_->IsEasy()?game_->State().pending.experienceLedger:rawExperience<=static_cast<std::uint32_t>(std::numeric_limits<int>::max())?static_cast<int>(rawExperience):
        -1-static_cast<int>(~rawExperience);
    const auto done=game_->CompletePhysicalCleanupRules(experience);if(done.ok)BindGlobal(0x3ec8,4,static_cast<std::uint32_t>(game_->State().pending.experienceLedger));
    return done;
}
} // namespace fd2
