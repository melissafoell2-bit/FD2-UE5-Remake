#include "Fd2Core.h"

#include <algorithm>

namespace fd2 {
namespace {
CommandResult Yes() { return {true,{}}; }
CommandResult No(const char* message) { return {false,message}; }
Number Word(Number value) { return static_cast<std::uint16_t>(value); }
Number EffectiveLevel(const Unit& unit) { return unit.level+(unit.job>8 && unit.job<25?30:0); }
bool PermanentItem(int kind) { return (kind>=8 && kind<=10) || (kind>=17 && kind<=19); }
bool ConsumedItem(int kind) { return (kind>=5 && kind<=11) || (kind>=17 && kind<=19) || kind==EasyExperiencePillEffect || kind==EasyRunningPillEffect; }
int ItemSpell(int kind,Number amount) {
    switch(kind) {
    case 5: case 11: case 13: case EasyExperiencePillEffect: case EasyRunningPillEffect: return 13;
    case 6: return 20; case 7: return 21; case 12: return 19;
    case 14: return 27; case 15: return 18; case 16: return 17;
    case 20: case 21: case 24: return amount;
    case 22: return 22; case 23: return 23;
    default: return -1;
    }
}
}

SourceSpellRoute ResolveSourceSpellRoute(FieldEffectCaller caller,SpellId spell,bool simplifiedBattleEffects) {
    if(spell.value<0 || spell.value>35)return SourceSpellRoute::Invalid;
    if(caller==FieldEffectCaller::PlayerSpell)
        return spell.value<9 || spell.value==24 || spell.value>27?SourceSpellRoute::Battle:SourceSpellRoute::Field;
    if(caller==FieldEffectCaller::AiSpell) {
        if(spell.value<10 && !simplifiedBattleEffects)return SourceSpellRoute::Battle;
        return spell.value<28?SourceSpellRoute::Field:SourceSpellRoute::Invalid; // DS1D01 has exactly28 entries
    }
    if(caller==FieldEffectCaller::SummonTail && spell.value>=32)return SourceSpellRoute::Field;
    return SourceSpellRoute::Invalid;
}

CommandResult Game::ConfigureFieldEffectGroup() {
    auto& action=state_.pending;auto& field=action.field;
    if(!action.Active())return No("No source field effect target group");
    const auto& first=action.steps[action.cursor];
    if(first.kind!=StepKind::SpellTarget && first.kind!=StepKind::ItemTarget)return No("Source field group does not begin with a target");
    field.groupBegin=action.cursor;field.groupEnd=action.cursor;
    field.targets.clear();field.receipts.clear();field.savedMoveExperience=-1;
    while(field.groupEnd<action.steps.size()) {
        const auto& step=action.steps[field.groupEnd];
        if(step.kind!=first.kind || step.detail!=first.detail)break;
        if(step.actor!=action.actor || !FindUnit(step.target))return No("Source field target list has an absent participant");
        field.targets.push_back(step.target);++field.groupEnd;
    }
    field.itemEffectKind=-1;field.effectSpell=first.detail;
    if(first.kind==StepKind::ItemTarget) {
        const auto* item=FindItem(ItemId(first.detail));
        if(!item || item->effectKind<5 || item->effectKind>EasyRunningPillEffect)return No("Unsupported original item effect kind");
        field.itemEffectKind=item->effectKind;field.effectSpell=ItemSpell(item->effectKind,item->effectAmount);
        field.sourceStyle=field.effectSpell;
        if(PermanentItem(item->effectKind))
            field.sourceStyle=item->effectKind==8?17:item->effectKind==9?18:item->effectKind==10 || item->effectKind==19?19:13;
    } else {
        // Only the28-entry field table has this alias; offensive global spell24 stays unchanged.
        if(field.caller!=FieldEffectCaller::SummonTail && first.detail==24)field.effectSpell=16;
        field.sourceStyle=field.effectSpell==33?13:field.effectSpell;
    }
    if(!PermanentItem(field.itemEffectKind) && !FindSpell(SpellId(field.effectSpell)))return No("Source field helper references an absent spell definition");
    field.singleTarget=PermanentItem(field.itemEffectKind) || field.effectSpell==23 ||
        (field.itemEffectKind<0 && field.effectSpell==9);
    if(field.itemEffectKind==19)field.savedMoveExperience=FindUnit(field.targets.front())->experience;
    field.stage=field.costCommitted?FieldEffectStage::AwaitingTarget:FieldEffectStage::AwaitingCost;
    return Yes();
}

CommandResult Game::BeginFieldEffect(FieldEffectCaller caller,bool simplifiedBattleEffects) {
    auto& action=state_.pending;
    if(!action.Active() || action.field.active || action.physical.active || action.spell.active)
        return No("Source field effect requires an unprepared pending action");
    if(caller>FieldEffectCaller::SummonTail)return No("Unknown source field caller");
    const bool tail=caller==FieldEffectCaller::SummonTail;
    const bool item=caller==FieldEffectCaller::Item;
    if((item && action.command!=CommandKind::Item) || (!item && action.command!=CommandKind::Cast))
        return No("Source field caller does not match the pending command");
    if(!item && ResolveSourceSpellRoute(caller,SpellId(action.sourceId),simplifiedBattleEffects)!=SourceSpellRoute::Field)
        return No("This source caller does not dispatch the spell through the field consumer");
    if((tail && (action.cursor!=1 || action.steps[action.cursor].kind!=StepKind::SpellTarget)) ||
        (!tail && (action.cursor!=0 || action.steps[action.cursor].kind!=StepKind::Begin)))
        return No("Source field Begin is not at its original caller boundary");
    if(tail && action.special.active && (action.special.kind!=SpecialCastKind::Summon || action.special.stage!=SpecialCastStage::AwaitingSummonTail))
        return No("Summon field tail precedes its complete outer presentation");
    auto* actor=MutableUnit(action.actor);if(!actor)return No("Source field actor is absent");
    if((caller==FieldEffectCaller::PlayerSpell && actor->camp!=Camp::Friend) || (caller==FieldEffectCaller::AiSpell && actor->camp==Camp::Friend))
        return No("Source field caller disagrees with the actor camp");
    FieldEffectState field;field.active=true;field.caller=caller;
    field.literalCostSpell=item?-1:action.sourceId;
    if(tail)field.literalCostSpell=-1;
    else if(item) {
        const auto* source=FindItem(ItemId(action.sourceId));
        if(!source)return No("Source field item definition is absent");
        if(source->effectKind==23)field.literalCostSpell=23; // direct1F8D2 has its own cost even for an item
    } else if(action.sourceId==17)field.literalCostSpell=18; // literal1FE46 operand
    else if(action.sourceId==24)field.literalCostSpell=16; // DS1D01[24] is wrapper1F89B
    if(field.literalCostSpell>=0 && !FindSpell(SpellId(field.literalCostSpell)))return No("Literal source MP cost spell is absent");
    field.costCommitted=field.literalCostSpell<0;
    field.costBoundary=field.costCommitted?FieldCostBoundary::None:
        (field.literalCostSpell<10 || (field.literalCostSpell>=13 && field.literalCostSpell<=16)?FieldCostBoundary::AfterVisual:FieldCostBoundary::BeforeVisual);
    // Validate the entire pending group before exposing any committed move or event.
    const auto oldCursor=action.cursor;if(!tail)++action.cursor;
    action.field=std::move(field);
    if(const auto result=ConfigureFieldEffectGroup();!result.ok){action.field={};action.cursor=oldCursor;return result;}
    action.deferredSpellDeaths=true;
    if(tail && action.special.active)action.special.stage=SpecialCastStage::SummonTail;
    if(!tail) {
        CommitMove(action.actor);
        Emit({EventKind::ActionBegan,action.actor,{},actor->cell,action.sourceId});
    } else if(action.sourceId==33) {
        // 2B538..566 clears all three adverse bytes before1E8EC starts any target visuals.
        for(const auto slot:action.field.targets)if(auto* target=MutableUnit(slot))for(int index=3;index<6;++index) {
            if(target->status[index])Emit({EventKind::StatusExpired,action.actor,slot,target->cell,0,index});
            target->status[index]=0;
        }
    }
    ++state_.revision;return Yes();
}

CommandResult Game::CommitFieldEffectCost() {
    auto& field=state_.pending.field;
    if(!field.active || field.stage!=FieldEffectStage::AwaitingCost || field.costCommitted || field.literalCostSpell<0)
        return No("No unconsumed source1A1D1 field cost boundary");
    auto* actor=MutableUnit(state_.pending.actor);const auto* spell=FindSpell(SpellId(field.literalCostSpell));
    if(!actor || !spell)return No("Source field MP participant or literal spell is absent");
    field.costMpBefore=actor->mp;actor->mp=StatWord(*actor,actor->mp-spell->mpCost);field.costMpAfter=actor->mp;
    field.costCommitted=true;field.stage=FieldEffectStage::AwaitingTarget;++state_.revision;return Yes();
}

CommandResult Game::CommitFieldEffectTarget() {
    auto& action=state_.pending;auto& field=action.field;
    if(!field.active || field.stage!=FieldEffectStage::AwaitingTarget || !field.costCommitted ||
        action.cursor<field.groupBegin || action.cursor>=field.groupEnd || action.cursor-field.groupBegin!=field.receipts.size())
        return No("No uncommitted source field target boundary");
    const auto& step=action.steps[action.cursor];auto* actor=MutableUnit(step.actor);auto* target=MutableUnit(step.target);
    if(!actor || !target)return No("Source field participant is absent");
    const auto* item=field.itemEffectKind>=0?FindItem(ItemId(action.sourceId)):nullptr;
    const auto* spell=FindSpell(SpellId(field.effectSpell));
    if((field.itemEffectKind>=0 && !item) || (!PermanentItem(field.itemEffectKind) && !spell))return No("Source field effect definition is absent");
    if(target->maxHp<1)return No("Source target has zero HP divisor");
    const bool rawDamage=(field.itemEffectKind==20 || field.itemEffectKind==21 || field.itemEffectKind==24) ||
        (field.itemEffectKind<0 && (field.effectSpell<=12 || field.effectSpell==32));
    if(rawDamage && (target->job<1 || target->job>28))return No("Source19EA6 resistance index has no mapped job row");
    FieldEffectReceipt receipt;receipt.target=target->slot;receipt.hpBefore=target->hp;receipt.mpBefore=target->mp;
    receipt.origin=receipt.destination=target->cell;
    const Number ledgerBefore=action.experienceLedger;const int id=field.effectSpell,kind=field.itemEffectKind;
    const auto number=[&](Number amount,int glyph=105){receipt.numberKind=FieldNumberKind::Number;receipt.amount=amount;receipt.glyphBase=glyph;};
    const auto miss=[&](){receipt.numberKind=FieldNumberKind::Miss;receipt.amount=0;Emit({EventKind::Miss,actor->slot,target->slot,target->cell,0,id});};
    const auto heal=[&](Number amount,bool mana=false) {
        const Number rolled=SpellJitter(amount,state_.rng);Number& current=mana?target->mp:target->hp;
        const Number maximum=mana?target->maxMp:target->maxHp;const Number original=current;
        const Number result=Min(current+rolled,maximum);current=StatWord(*target,result);
        const Number actual=result-original;
        if(target->form.value<75)action.experienceLedger+=40*(mana?target->level:EffectiveLevel(*target))*actual/maximum;
        number(rolled);Emit({mana?EventKind::ManaRestored:EventKind::Healed,actor->slot,target->slot,target->cell,actual,id});
    };
    const auto statusBefore=[&](int index){receipt.statusIndex=index;receipt.statusBefore=target->status[index];};
    if(rawDamage) {
        // Literal19EA6 always uses its signed table power and resistance; it
        // does not dispatch healing/status/blade semantics for the supplied ID.
        if((id>=10 && id<=12 && IsFlying(*target)) || RandomModulo(state_.rng,100)>=spell->hitRate)miss();
        else {
            const Number power=static_cast<int>(static_cast<std::int64_t>(spell->damage)*database_.magicResistance[target->job-1]/10);
            const Number damage=SpellJitter(power,state_.rng);target->hp=StatWord(*target,Max(0,target->hp-damage));
            if(target->form.value>=68) {
                Number experience=target->expPerLevel*target->level;
                if(target->hp>0)experience=experience*damage/target->maxHp;
                action.experienceLedger+=experience;
            }
            if(damage)number(damage,94);else receipt.numberKind=FieldNumberKind::Miss;
            Emit({damage?EventKind::SpellHit:EventKind::Miss,actor->slot,target->slot,target->cell,damage,id});
        }
    } else if(kind==EasyRunningPillEffect) {
        // Independent Easy-only permanent movement owner: no adjacent XP byte,
        // no temporary speed status, no15x reward or gameplay RNG consumption.
        target->move+=item->effectAmount;number(item->effectAmount);
        Emit({EventKind::Healed,actor->slot,target->slot,target->cell,item->effectAmount,item->id.value});
    } else if(kind==EasyExperiencePillEffect) {
        // Fixed item XP uses the same growth/learning/RNG owner as combat, once.
        AwardExperience(*target,item->effectAmount,false);number(item->effectAmount);
    } else if(PermanentItem(kind)) {
        // 1E7CA writes only targets[0], and postpones18E98(actor) until after the numbers.
        Number* value=kind==8?&target->baseAttack:kind==9?&target->baseDefense:kind==10?&target->baseDexterity:
            kind==17?&target->maxHp:kind==18?&target->maxMp:nullptr;
        if(value)*value=StatWord(*target,*value+item->effectAmount);
        else if(target->unrestrictedProgression)target->move=static_cast<int>(Min<Number,Number>(INT32_MAX,Number(target->move)+item->effectAmount));
        else {const int word=Word(target->move+256*target->experience+item->effectAmount);target->move=word&255;target->experience=word>>8;}
        number(item->effectAmount,94);
    } else if(kind==11) {
        if(!target->maxMp)miss();else heal(item->effectAmount,true); // 1E57B excludes maxMP0 without a random draw
    } else if(kind==5 || kind==13 || (id>=13 && id<=16) || id==33) {
        heal(kind==5 || kind==13?item->effectAmount:id==33?800:spell->damage);
    } else if(id>=17 && id<=19) {
        const int index=id-17;statusBefore(index);
        if(target->status[index])miss();
        else {
            target->status[index]=static_cast<std::uint8_t>(RandomModulo(state_.rng,4)+2);
            Number gain=15;
            if(index==0){gain=static_cast<Number>(static_cast<double>(target->attack)*0.15+1.0);target->attack=StatWord(*target,target->attack+gain);}
            else if(index==1){gain=static_cast<Number>(static_cast<double>(target->defense)*0.15+1.0);target->defense=StatWord(*target,target->defense+gain);}
            else {target->hit=StatWord(*target,target->hit+15);target->evade=StatWord(*target,target->evade+15);}
            number(gain);action.experienceLedger+=2*EffectiveLevel(*target);
            Emit({EventKind::StatusApplied,actor->slot,target->slot,target->cell,target->status[index],index});
        }
    } else if(id==20 || id==21) {
        const int index=id==20?3:4;statusBefore(index);
        if(!target->status[index])miss();
        else {heal(10);target->status[index]=0;action.experienceLedger+=4*EffectiveLevel(*target);
            Emit({EventKind::StatusExpired,actor->slot,target->slot,target->cell,0,index});}
    } else if(id==22 || id==26 || id==27) {
        const int index=id==22?5:id==26?3:4;statusBefore(index);
        if(target->status[index] || target->job==25 || target->job==26)miss();
        else if(RandomModulo(state_.rng,100)>=50)miss();
        else {
            const Number damage=SpellJitter(10,state_.rng);target->hp=StatWord(*target,Max(0,target->hp-damage));number(damage,94);
            if(target->form.value>=68) {
                Number experience=target->expPerLevel*target->level;
                if(target->hp>0)experience=experience*damage/target->maxHp;
                action.experienceLedger+=experience;
            }
            Emit({EventKind::SpellHit,actor->slot,target->slot,target->cell,damage,id});
            target->status[index]=static_cast<std::uint8_t>(RandomModulo(state_.rng,4)+2); // even a lethal target receives this byte
            action.experienceLedger+=8*target->level;
            Emit({EventKind::StatusApplied,actor->slot,target->slot,target->cell,target->status[index],index});
        }
    } else if(id==25) {
        if(!target->acted)miss();else {target->acted=false;action.experienceLedger+=8*EffectiveLevel(*target);} // success has no number entry
    } else if(id==23) {
        action.experienceLedger+=10*EffectiveLevel(*target);receipt.destination=action.destination;
    } else return No("No source field mutator is bound for this effect");
    receipt.hpAfter=target->hp;receipt.mpAfter=target->mp;receipt.experienceDelta=action.experienceLedger-ledgerBefore;
    if(receipt.statusIndex>=0)receipt.statusAfter=target->status[receipt.statusIndex];
    field.receipts.push_back(receipt);field.stage=id==23?FieldEffectStage::TeleportReady:FieldEffectStage::TargetCommitted;
    ++state_.revision;return Yes();
}

CommandResult Game::CommitFieldTeleportDeparture() {
    auto& field=state_.pending.field;
    if(!field.active || field.effectSpell!=23 || field.stage!=FieldEffectStage::TeleportReady || field.receipts.size()!=1)
        return No("No source teleport departure boundary");
    auto* target=MutableUnit(field.receipts.back().target);if(!target)return No("Source teleport target is absent");
    target->cell={255,255};field.stage=FieldEffectStage::TeleportDeparted;++state_.revision;return Yes();
}
CommandResult Game::CommitFieldTeleportArrival() {
    auto& field=state_.pending.field;
    if(!field.active || field.effectSpell!=23 || field.stage!=FieldEffectStage::TeleportDeparted || field.receipts.size()!=1)
        return No("No source teleport arrival boundary");
    auto* target=MutableUnit(field.receipts.back().target);if(!target)return No("Source teleport target is absent");
    target->cell=field.receipts.back().destination;field.stage=FieldEffectStage::TargetCommitted;
    Emit({EventKind::Teleported,state_.pending.actor,target->slot,target->cell});++state_.revision;return Yes();
}
CommandResult Game::CompleteFieldEffectTarget() {
    auto& action=state_.pending;auto& field=action.field;
    if(!field.active || field.stage!=FieldEffectStage::TargetCommitted || field.receipts.empty())return No("No committed source field target to advance");
    action.cursor=field.singleTarget?field.groupEnd:action.cursor+1;
    field.stage=action.cursor==field.groupEnd?FieldEffectStage::AwaitingPresentationEnd:FieldEffectStage::AwaitingTarget;
    ++state_.revision;return Yes();
}
CommandResult Game::CompleteFieldEffect() {
    auto& action=state_.pending;auto& field=action.field;
    if(!field.active || field.stage!=FieldEffectStage::AwaitingPresentationEnd || action.cursor!=field.groupEnd || !action.Active())
        return No("Source field group has unfinished target or presentation work");
    if(action.steps[action.cursor].kind==StepKind::SpellTarget) {
        if(field.caller!=FieldEffectCaller::SummonTail || (action.sourceId!=34 && action.sourceId!=35))return No("Unexpected next source field target group");
        const auto configured=ConfigureFieldEffectGroup();if(configured.ok)++state_.revision;return configured;
    }
    if(action.steps[action.cursor].kind!=StepKind::Finish && action.steps[action.cursor].kind!=StepKind::SpellCleanup &&
       action.steps[action.cursor].kind!=StepKind::ItemCleanup)return No("Source field caller has no final cleanup boundary");
    auto* actor=MutableUnit(action.actor);if(!actor)return No("Source field caller actor is absent");
    if(action.command==CommandKind::Item) {
        const int kind=field.itemEffectKind;
        if(ConsumedItem(kind) && (action.inventoryIndex<0 || action.inventoryIndex>=8 || actor->inventory[action.inventoryIndex].Empty() ||
            actor->inventory[action.inventoryIndex].item!=ItemId(action.sourceId)))return No("Source field inventory changed before its consume boundary");
        if(PermanentItem(kind))Recalculate(*actor); // original1E848 receives actor, not targets[0]
        if(ConsumedItem(kind)) {RemoveItem(*actor,action.inventoryIndex);Emit({EventKind::ItemConsumed,actor->slot,{},actor->cell,1,action.sourceId});}
        if(kind==19)if(auto* target=MutableUnit(field.targets.front()))target->experience=field.savedMoveExperience; //1E69F restores saved adjacent XP byte
        action.experienceLedger=0; //1E78E, before death sweep/rewards; shared helper XP never reaches the player award path
    }
    field.stage=FieldEffectStage::Finished;
    if(action.special.active){action.special.stage=SpecialCastStage::AwaitingReturn;++state_.revision;return Yes();}
    const bool sourceCleanup=action.steps[action.cursor].kind==StepKind::SpellCleanup || action.steps[action.cursor].kind==StepKind::ItemCleanup;
    const bool advanced=AdvanceAction();
    if(sourceCleanup && sourceOutcomeManaged_)return action.cleanup.stage==PhysicalCleanupStage::Requested?Yes():No("Source field cleanup was not requested");
    if(sourceCleanup && advanced)return AdvanceAction()?Yes():No("Standalone source field Finish could not complete");
    return advanced?Yes():No("Source field Finish could not complete");
}

} // namespace fd2
