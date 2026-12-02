#include "Fd2Core.h"

#include <algorithm>

namespace fd2 {
namespace {
CommandResult Yes(){return {true,{}};}
CommandResult No(const char* message){return {false,message};}
bool Blade(int id){return id==24 || (id>=28 && id<=31);}
}

CommandResult Game::BeginSpecialCast(){
    auto& action=state_.pending;
    if(!action.Active() || action.command!=CommandKind::Cast || action.cursor!=0 || action.steps[0].kind!=StepKind::Begin ||
       action.special.active || action.field.active || action.spell.active || action.physical.active ||
       (!Blade(action.sourceId) && (action.sourceId<32 || action.sourceId>35)))
        return No("No unprepared original special-spell caller");
    auto* actor=MutableUnit(action.actor);if(!actor || !FindSpell(SpellId(action.sourceId)))return No("Special caster or spell is absent");
    SpecialCastState special;special.active=true;special.actor=action.actor;special.spell=SpellId(action.sourceId);
    special.kind=Blade(action.sourceId)?SpecialCastKind::Blade:SpecialCastKind::Summon;
    special.costMpBefore=special.costMpAfter=actor->mp;
    if(special.kind==SpecialCastKind::Blade){const int multiplier=action.sourceId==24?15:action.sourceId==28?20:action.sourceId==29?12:18;
        special.scaledAttack=SignedStatWord(*actor,actor->attack)*multiplier/10;}
    const int first=action.steps.size()>1?action.steps[1].detail:-1;
    for(std::size_t i=1;i<action.steps.size() && action.steps[i].kind==StepKind::SpellTarget && action.steps[i].detail==first;++i){
        if(action.steps[i].actor!=action.actor || !FindUnit(action.steps[i].target))return No("Special target list is unbound");
        special.targets.push_back(action.steps[i].target);
    }
    if(special.targets.empty())return No("Original special caller requires at least one target");
    CommitMove(action.actor);action.special=std::move(special);action.deferredSpellDeaths=true;++action.cursor;
    Emit({EventKind::ActionBegan,action.actor,{},actor->cell,action.sourceId});++state_.revision;return Yes();
}
CommandResult Game::CommitSpecialCastCost(){
    auto& action=state_.pending;auto& special=action.special;
    if(!special.active || special.stage!=SpecialCastStage::Casting || special.costMarkers>=255)return No("No source special prefix MP marker");
    auto* actor=MutableUnit(special.actor);const auto* spell=FindSpell(special.spell);
    if(!actor || !spell)return No("Original1A1D1 participant is absent");
    special.costMpBefore=actor->mp;actor->mp=StatWord(*actor,actor->mp-spell->mpCost);special.costMpAfter=actor->mp;
    ++special.costMarkers;++state_.revision;return Yes();
}
CommandResult Game::CompleteSpecialCastCasting(){
    auto& special=state_.pending.special;
    if(!special.active || special.stage!=SpecialCastStage::Casting)return No("No unfinished special cast prefix");
    // Source does not invent a cost when the original block contains no prefix marker.
    special.stage=special.kind==SpecialCastKind::Blade?SpecialCastStage::AwaitingBladeTarget:SpecialCastStage::AwaitingSummonTail;
    ++state_.revision;return Yes();
}
CommandResult Game::PrepareBladeTarget(){
    auto& action=state_.pending;auto& special=action.special;
    if(!action.Active() || !special.active || special.kind!=SpecialCastKind::Blade || special.stage!=SpecialCastStage::AwaitingBladeTarget ||
       special.targetIndex>=special.targets.size() || action.steps[action.cursor].kind!=StepKind::SpellTarget ||
       action.steps[action.cursor].target!=special.targets[special.targetIndex])return No("No original blade target preparation boundary");
    auto* target=MutableUnit(special.targets[special.targetIndex]);if(!target || !target->maxHp)return No("Blade target has no source HP divisor");
    BladeTargetState blade;blade.prepared=true;blade.target=target->slot;blade.initialHp=SignedStatWord(*target,target->hp);blade.divisor=action.sourceId==28?8:1;
    const Number power=special.scaledAttack-SignedStatWord(*target,target->defense);
    blade.rawDamage=SpellJitter(power,state_.rng); // original19F67 always consumes one4C32B, including zero/negative power
    const Number helperRemaining=Max(0,StatWord(*target,target->hp)-blade.rawDamage);
    if(target->form.value>=68){Number experience=target->expPerLevel*target->level;
        if(helperRemaining!=0){const auto product=static_cast<std::uint32_t>(experience)*static_cast<std::uint32_t>(blade.rawDamage);
            experience=IsEasy()?experience*blade.rawDamage/target->maxHp:(product<0x80000000u?static_cast<int>(product):-1-static_cast<int>(~product))/target->maxHp;}
        blade.experienceDelta=experience;action.experienceLedger+=experience;}
    blade.displayDamage=Min(blade.rawDamage,blade.initialHp); // source upper clamp only, after19F67 XP calculation
    // Original19FE7 temporary HP write is immediately restored at2ABF5; no observer runs between them.
    special.blade=blade;special.stage=SpecialCastStage::BladeTarget;++state_.revision;return Yes();
}
CommandResult Game::AdvanceBladeHit(){
    auto& special=state_.pending.special;auto& blade=special.blade;
    if(!special.active || special.stage!=SpecialCastStage::BladeTarget || !blade.prepared)return No("No prepared original blade hit marker");
    auto* target=MutableUnit(blade.target);if(!target)return No("Blade target is absent");
    blade.hitOrdinal=static_cast<std::uint8_t>(blade.hitOrdinal+1);
    target->hp=StatWord(*target,blade.initialHp-(blade.displayDamage*blade.hitOrdinal/blade.divisor));
    Emit({EventKind::SpellHit,special.actor,blade.target,target->cell,blade.displayDamage,special.spell.value});
    ++state_.revision;return Yes();
}
CommandResult Game::CompleteBladeTarget(){
    auto& action=state_.pending;auto& special=action.special;
    if(!special.active || special.stage!=SpecialCastStage::BladeTarget || !special.blade.prepared)return No("No played blade suffix to complete");
    // The original frame block, not the fixed HP divisor, owns the number of markers.
    ++special.targetIndex;++action.cursor;special.blade={};
    special.stage=special.targetIndex==special.targets.size()?SpecialCastStage::AwaitingReturn:SpecialCastStage::AwaitingBladeTarget;
    ++state_.revision;return Yes();
}
CommandResult Game::CompleteSpecialCast(){
    auto& action=state_.pending;auto& special=action.special;
    if(!action.Active() || !special.active || special.stage!=SpecialCastStage::AwaitingReturn ||
       action.steps[action.cursor].kind!=StepKind::SpellCleanup)return No("Special spell has not returned from its complete original presentation");
    special.stage=SpecialCastStage::Finished;
    const bool advanced=AdvanceAction();
    if(sourceOutcomeManaged_)return action.cleanup.stage==PhysicalCleanupStage::Requested?Yes():No("Source spell cleanup was not requested");
    return advanced && AdvanceAction()?Yes():No("Standalone special spell could not finish its caller");
}
CommandResult Game::CompleteSpellCleanupRules(Number experience){
    auto& action=state_.pending;auto& cleanup=action.cleanup;
    if(!action.Active() || action.command!=CommandKind::Cast || action.steps[action.cursor].kind!=StepKind::SpellCleanup ||
       cleanup.stage!=PhysicalCleanupStage::AwaitingRewards)return No("Source spell cleanup is not awaiting18165 return");
    auto* actor=MutableUnit(action.actor);if(!actor)return No("Source spell actor is absent");
    if(actor->camp==Camp::Friend){
        actor->acted=true; //16769, before the source spell-specific division and XP window
        experience/=Max(1,actor->level+(actor->job>8?30:0));experience=Min(99,experience);
        action.experienceLedger=experience;
        if(experience && !actor->dead && (actor->unrestrictedProgression || actor->level!=((actor->form.value==30 || actor->form.value==31)?99:40))){
            if(experience<0)actor->experience=static_cast<std::uint8_t>(actor->experience+experience); //1BC5B/1BC5F writes AL, no negative guard
            else AwardExperience(*actor,experience);
            action.experienceLedger=0;
        }
    } else action.experienceLedger=0; //12BB2; no AI spell XP award
    action.earnedExperience.clear();action.deferredSpellDeaths=false;cleanup.stage=PhysicalCleanupStage::Complete;
    ++action.cursor;++state_.revision;return Yes();
}
} // namespace fd2
