#include "Fd2Core.h"
#include "Fd2PhysicalInternal.h"
#include <algorithm>
#include <limits>

namespace fd2 {
namespace {
CommandResult Ok(){return {true,{}};}
CommandResult No(const char* message){return {false,message};}
}
void Game::RecordPhysicalExperience(RuntimeSlot actorSlot,RuntimeSlot targetSlot,const StrikeResult& result) {
    const auto* actor=FindUnit(actorSlot);const auto* target=FindUnit(targetSlot);
    if(!actor || !target || actor->camp!=Camp::Friend || target->form.value<68)return;
    state_.pending.experienceLedger=result.experience;
    auto& receipts=state_.pending.earnedExperience;
    const auto old=std::find_if(receipts.begin(),receipts.end(),[&](const auto& r){return r.first==actorSlot;});
    if(old==receipts.end())receipts.emplace_back(actorSlot,result.experience);else old->second=result.experience;
}
CommandResult Game::BeginFieldPhysical() {
    if(!state_.pending.Active() || state_.pending.command!=CommandKind::Attack || state_.pending.fieldPhysical.active ||
       state_.pending.physical.active || state_.pending.physicalSeries.active || state_.pending.field.active)
        return No("No unstarted ordinary AI physical action");
    const auto* actor=FindUnit(state_.pending.actor);
    if(!actor || actor->camp==Camp::Friend || state_.phase==Camp::Friend || actor->camp!=state_.phase)
        return No("Source simplified physical belongs to the AI caller");
    if(state_.pending.steps[state_.pending.cursor].kind==StepKind::Begin && !AdvanceAction())return No("Cannot commit the source AI movement");
    if(!state_.pending.Active() || state_.pending.steps[state_.pending.cursor].kind!=StepKind::Physical)
        return No("Source simplified physical needs its first attacking step");
    state_.pending.fieldPhysical={};state_.pending.fieldPhysical.active=true;
    ++state_.revision;return Ok();
}
CommandResult Game::AdvanceFieldPhysicalRule() {
    auto& field=state_.pending.fieldPhysical;
    if(!state_.pending.Active() || !field.active || field.stage==FieldPhysicalStage::Impact || field.stage==FieldPhysicalStage::Complete)
        return No("No field physical rule boundary is ready");
    const auto& step=state_.pending.steps[state_.pending.cursor];
    if(step.kind!=StepKind::Physical && step.kind!=StepKind::Counter)return No("Field physical step is not a strike");
    auto* actor=MutableUnit(step.actor);auto* target=MutableUnit(step.target);const auto* weapon=actor?Weapon(*actor):nullptr;
    if(!actor || !target || !actor->Alive() || !target->Alive() || !weapon)return No("Field physical participants or weapon are unavailable");
    if(field.stage==FieldPhysicalStage::AwaitingStrike) {
        int attackTerrain=-1,defenseTerrain=-1;
        if(!TerrainAt(actor->cell,attackTerrain) || !TerrainAt(target->cell,defenseTerrain))return No("Field physical terrain is unbound");
        if(!field.seriesActive) {
            //1BFF9..1C024: special3 and3% set the same repeatCount=2, never add.
            field.extraStrikes=weapon->special==3?1:0;
            if(RandomModulo(state_.rng,100)<3)field.extraStrikes=1;
            field.seriesActive=true;field.strikeIndex=0;
        } else if(field.actor!=step.actor || field.target!=step.target)return No("Field series changed participants");
        field.actor=step.actor;field.target=step.target;field.stepCursor=state_.pending.cursor;
        field.weapon=weapon->id;field.weaponStyle=weapon->type;++field.strikeIndex;
        field.initialHp=field.finalHp=target->hp;field.maxHp=target->maxHp;field.result={};
        const int critical=actor->job>=1 && actor->job<=24?database_.criticalPercent[actor->job-1]:0;
        const auto in=physical_detail::Read(*actor,*target,weapon,attackTerrain,defenseTerrain,critical);
        field.attack=in.attack;field.defense=in.defense;field.accuracy=in.accuracy;field.criticalChance=in.critical;
        physical_detail::Poison(*target,weapon,state_.rng,field.result);
        if(field.result.poisonRounds) {
            Emit({EventKind::StatusApplied,actor->slot,target->slot,target->cell,field.result.poisonRounds,3});
            field.stage=FieldPhysicalStage::PoisonFlash;++state_.revision;return Ok();
        }
    }
    const physical_detail::Inputs in{field.attack,field.defense,field.accuracy,field.criticalChance};
    if(field.stage!=FieldPhysicalStage::CriticalFlash) {
        //1C604 follows both poison palette flashes.1C62C follows accuracy.
        physical_detail::Accuracy(in,state_.rng,field.result);
        physical_detail::Critical(in,state_.rng,field.result);
        if(field.result.critical) {field.stage=FieldPhysicalStage::CriticalFlash;++state_.revision;return Ok();}
    }
    physical_detail::Damage(*actor,*target,in,state_.rng,field.result); //1C716: one HP store before impact/bar animation
    field.finalHp=target->hp;RecordPhysicalExperience(actor->slot,target->slot,field.result);
    field.stage=FieldPhysicalStage::Impact;
    Emit({field.result.hit?EventKind::PhysicalHit:EventKind::Miss,actor->slot,target->slot,target->cell,
        field.initialHp-field.finalHp,step.kind==StepKind::Counter?1:0,field.result.critical});
    return Ok();
}
CommandResult Game::CompleteFieldPhysicalStrike() {
    auto& field=state_.pending.fieldPhysical;
    if(!state_.pending.Active() || !field.active || field.stage!=FieldPhysicalStage::Impact || field.stepCursor!=state_.pending.cursor)
        return No("Field impact/bar presentation has no committed strike");
    const auto* target=FindUnit(field.target);
    if(!target || target->hp!=field.finalHp)return No("Field strike HP changed during presentation");
    if(target->hp>0 && field.extraStrikes>0) {
        const auto repeated=state_.pending.steps[state_.pending.cursor];--field.extraStrikes;
        state_.pending.steps.insert(state_.pending.steps.begin()+static_cast<std::ptrdiff_t>(state_.pending.cursor+1),repeated);
    } else {field.seriesActive=false;field.extraStrikes=0;}
    ++state_.pending.cursor;
    while(state_.pending.Active()) {
        const auto& next=state_.pending.steps[state_.pending.cursor];
        if(next.kind!=StepKind::Counter && next.kind!=StepKind::Physical)break;
        const auto* a=FindUnit(next.actor);const auto* d=FindUnit(next.target);
        if(a && d && a->Alive() && d->Alive())break;
        field.seriesActive=false;field.extraStrikes=0;++state_.pending.cursor;
    }
    field.stage=state_.pending.Active() && state_.pending.steps[state_.pending.cursor].kind==StepKind::PhysicalCleanup?
        FieldPhysicalStage::Complete:FieldPhysicalStage::AwaitingStrike;
    ++state_.revision;return Ok();
}
CommandResult Game::CompletePhysicalCleanupRules(Number experience) {
    auto& cleanup=state_.pending.cleanup;
    if(!state_.pending.Active() || state_.pending.command!=CommandKind::Attack ||
       state_.pending.steps[state_.pending.cursor].kind!=StepKind::PhysicalCleanup || cleanup.stage!=PhysicalCleanupStage::AwaitingRewards)
        return No("Source physical cleanup is not awaiting its reward return");
    auto* recipient=MutableUnit(cleanup.recipient);const auto* actor=FindUnit(state_.pending.actor);
    if(!recipient || !actor)return No("Physical cleanup recipient is absent");
    if(actor->camp==Camp::Friend)experience=Min(99,experience); //original playerF0A1 only
    state_.pending.experienceLedger=experience;
    if(experience>0 && !recipient->dead && (recipient->unrestrictedProgression || recipient->level!=((recipient->form.value==30 || recipient->form.value==31)?99:40))) {
        AwardExperience(*recipient,experience);state_.pending.experienceLedger=0; //1BC62 after actual XP consumption
    }
    state_.pending.earnedExperience.clear();cleanup.stage=PhysicalCleanupStage::Complete;
    ++state_.pending.cursor;++state_.revision;return Ok();
}
} // namespace fd2
