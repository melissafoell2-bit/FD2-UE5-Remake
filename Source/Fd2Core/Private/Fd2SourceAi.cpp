#include "Fd2SourceRuntime.h"
#include "Fd2GridInternal.h"

#include <algorithm>
#include <cstdlib>
#include <limits>
#include <tuple>

namespace fd2 {
namespace {
CommandResult AiOk(){return {true,{}};}
CommandResult AiError(std::string message){return {false,std::move(message)};}
int AiDistance(Cell a,Cell b){return std::abs(a.x-b.x)+std::abs(a.y-b.y);}
bool AiOpposite(Camp a,Camp b){return (a==Camp::Enemy)!=(b==Camp::Enemy);}
bool AiGrid(const Game& game,const Unit& actor,int job,std::vector<int>& costs,std::vector<unsigned>& flags){
    const auto* map=game.CurrentMap();if(!map || job<0 || job>=29)return false;
    costs.assign(static_cast<std::size_t>(map->width*map->height),255);flags.assign(costs.size(),0);
    for(int y=0;y<map->height;++y)for(int x=0;x<map->width;++x){const Cell cell{x,y};const int n=y*map->width+x;int terrain=-1;
        if(!game.TerrainAt(cell,terrain))return false;costs[n]=game.Data().moveCosts[job][terrain];
        for(const auto& target:game.State().units)if(!target.dead && AiOpposite(actor.camp,target.camp)){
            if(target.cell==cell)flags[n]|=0x40;else if(AiDistance(target.cell,cell)==1)flags[n]|=0x80;}
    }
    return true;
}
// Original122C0 projects a long route onto the current movement region and
// then minimizes Manhattan distance, breaking ties by abs(abs(dx)-abs(dy)).
bool AiDestination(const Game& game,const Unit& actor,Cell goal,bool approach,Cell& destination,std::vector<Cell>* path=nullptr,Cell* originalGoal=nullptr){
    const auto* map=game.CurrentMap();if(!map)return false;
    if(originalGoal)*originalGoal=actor.cell;
    int job=IsFlying(actor)?19:actor.job;if(actor.sourceIdentityByte8==28)job=1; //118B4/12314, distinct from player16041
    std::vector<int> costs;std::vector<unsigned> flags;if(!AiGrid(game,actor,job,costs,flags))return false;
    if(approach){const auto found=internal::SourcePath(map->width,map->height,actor.cell,{0,0},28,2,costs,flags);if(!found.found){destination=actor.cell;return true;}goal=found.target;}
    if(originalGoal)*originalGoal=goal;
    const auto direct=internal::SourcePath(map->width,map->height,actor.cell,goal,actor.move,0,costs,flags);
    if(!direct.found){
        std::vector<unsigned> clear(flags.size(),0);const auto route=internal::SourcePath(map->width,map->height,actor.cell,goal,28,1,costs,clear);
        if(route.found){const auto range=internal::SourceFlood(map->width,map->height,actor.cell,actor.move,costs,flags);
            for(auto cell:route.path)if(range.remaining[cell.y*map->width+cell.x]>=0)goal=cell;}
    }
    const auto range=internal::SourceFlood(map->width,map->height,actor.cell,actor.move,costs,flags);
    int distance=255,balance=255;destination=goal;
    for(int y=0;y<map->height;++y)for(int x=0;x<map->width;++x){const Cell cell{x,y};if(range.remaining[y*map->width+x]<0)continue;
        const auto* occupied=game.UnitAt(cell);if(occupied && occupied->slot!=actor.slot)continue;
        const int dx=std::abs(x-goal.x),dy=std::abs(y-goal.y),d=dx+dy,b=std::abs(dx-dy);
        if(d<distance || (d==distance && b<balance)){distance=d;balance=b;destination=cell;}
    }
    if(distance==255)return false;
    if(path){const auto route=internal::SourcePath(map->width,map->height,actor.cell,destination,actor.move,0,costs,flags);
        if(!route.found)return false;*path=route.path;}
    return true;
}
}

CommandResult SourceRuntimeContext::EvaluateAi(RuntimeSlot slot,SourceAiEvaluation& result){return EvaluateAiParts(slot,result,7);}
CommandResult SourceRuntimeContext::EvaluateAiParts(RuntimeSlot slot,SourceAiEvaluation& result,unsigned parts){
    result={};if(!game_ || !state_.usesCoreUnits || state_.field!=game_->State().map)return AiError("Source AI requires its live gameplay field");
    const auto* actor=game_->FindUnit(slot);if(!actor || !actor->Alive())return AiError("Source AI actor is unavailable");
    auto rawAi=[&](RuntimeSlot target,std::uint32_t& raw){return ReadMemory(UnitBuffer+target.value*80+0x34,1,raw)==VmMemoryResult::Handled;};
    auto targets=[&](Cell center,int area,TargetKind kind){return game_->Targets(slot,center,area,kind);};
    int previousSpellPower=0;
    if(parts&1u)for(int id=0;id<40;++id){const auto* spell=game_->FindSpell(SpellId(id));if(!spell || !game_->CanCast(slot,spell->id))continue;
        for(auto center:game_->TargetCenters(slot,spell->distance,spell->line)){
            int score=0;for(auto targetSlot:targets(center,spell->area,spell->target)){const auto& target=*game_->FindUnit(targetSlot);std::uint32_t raw=0;
                if(id<13){if(id>=10 && IsFlying(target))continue;int weight=target.hp<spell->damage?24:8;
                    if(target.sourceIdentityByte8==0)weight=weight*3/2;score+=weight; // qword source144=1.5
                }else if(id<17){if(!rawAi(targetSlot,raw))return AiError("Source spell-heal score needs target AI byte34");
                    int weight=target.hp<target.maxHp/3?8:target.hp<target.maxHp/2?3:0;if(raw&1u)weight*=2;score+=weight;
                }else if(id<20)score+=target.status[id-17]?0:3;
                else if(id==20)score+=target.status[3]?6:0;
                else if(id==21)score+=target.status[4]?6:0;
                else if(id==22)score+=!target.status[5] && (target.spellMask&0xffffffffffull)?6:0;
                else if(id==26)score+=target.status[3]?0:4;
                else if(id==27)score+=target.status[4]?0:4;
            }
            if(score>result.spell.score || (score==result.spell.score && score>0 && spell->damage>previousSpellPower)){
                result.spell={CommandKind::Cast,actor->cell,center,{},id,score};previousSpellPower=spell->damage;}
        }
    }
    if(parts&2u)for(int index=0;index<8;++index){if(actor->inventory[index].Empty())continue;const auto* item=game_->FindItem(actor->inventory[index].item);if(!item || !item->effectKind)continue;
        const auto centers=game_->TargetCenters(slot,item->useLine?1:item->useDistance,item->useLine);
        for(auto center:centers){int score=0;const auto affected=item->useLine?game_->RayTargets(slot,center,item->useDistance):targets(center,item->useArea,item->target);
            for(auto targetSlot:affected){const auto& target=*game_->FindUnit(targetSlot);std::uint32_t raw=0;
                if(item->effectKind==5 || item->effectKind==13){
                    int weight=target.hp<=target.maxHp/3?8:target.hp<=target.maxHp/2?3:0;
                    //12FC8:13017 sets zero before13019 tests the heap byte.
                    //Both bit7 branches keep zero; retain unknown raw memory
                    //without requiring its value when it cannot affect score.
                    if(weight){if(!rawAi(targetSlot,raw))return AiError("Source item-heal score needs target AI byte34");if(raw&0x80u)weight*=3;}
                    score+=weight;
                }else if(item->effectKind==20 || item->effectKind==21 || item->effectKind==24){
                    const auto* spell=game_->FindSpell(SpellId(item->effectAmount));if(!spell)return AiError("Source AI item references an unbound spell");
                    const int power=item->effectKind==24?item->effectAmount:spell->damage;score+=power>=target.hp?18:8;
                }
            }
            if(score>result.item.score)result.item={CommandKind::Item,actor->cell,center,{},index,score};
        }
    }
    if(parts&4u)if(const auto* weapon=game_->Weapon(*actor))for(const auto& reachable:game_->Movement(slot)){if(!reachable.canStop)continue;
        Number attack=actor->attack,defense=actor->defense;
        if(IsFlying(*actor)){int terrain=-1;if(!game_->TerrainAt(reachable.cell,terrain))return AiError("Source AI attack terrain is unbound");attack=TerrainAttack(attack,terrain);defense=TerrainDefense(defense,terrain);}
        for(const auto& target:game_->State().units){const int distance=AiDistance(reachable.cell,target.cell);
            if(!target.Alive() || !AiOpposite(actor->camp,target.camp) || distance<weapon->rangeMin || distance>weapon->rangeMax)continue;
            Number targetAttack=target.attack,targetDefense=target.defense;
            if(IsFlying(target)){int terrain=-1;if(!game_->TerrainAt(target.cell,terrain))return AiError("Source AI defense terrain is unbound");targetAttack=TerrainAttack(targetAttack,terrain);targetDefense=TerrainDefense(targetDefense,terrain);}
            Number value=attack-targetDefense;int score=value>2?8:7;
            if(value>target.hp){value*=2;score=18;}
            const auto* counter=game_->Weapon(target);
            if(distance==1 && !target.status[4] && counter && counter->rangeMin<=1)value+=defense-targetAttack; //1B606
            if(target.sourceIdentityByte8==0)value=value>0?value*3/2:value*2/3;
            if(score>result.physical.score || (score==result.physical.score && value>result.physicalValue)){
                result.physical={CommandKind::Attack,reachable.cell,target.cell,target.slot,weapon->id.value,score};result.physicalValue=value;result.physicalPath=reachable.path;}
        }
    }
    if(parts&1u)BindGlobal(0x3c23,4,result.spell.score);if(parts&2u)BindGlobal(0x3c33,4,result.item.score);if(parts&4u)BindGlobal(0x3c4f,4,result.physical.score);
    for(auto [choice,x,y,id]:{std::tuple{&result.spell,0x3c27u,0x3c2bu,0x3c2fu},std::tuple{&result.item,0x3c37u,0x3c3bu,0x3c3fu}})
        if(choice->command!=CommandKind::None){BindGlobal(x,4,choice->center.x);BindGlobal(y,4,choice->center.y);BindGlobal(id,4,choice->sourceId);}
    if(result.physical.command!=CommandKind::None){BindGlobal(0x3c43,4,result.physical.destination.x);BindGlobal(0x3c47,4,result.physical.destination.y);BindGlobal(0x3c4b,4,result.physical.target.value);}
    return AiOk();
}

CommandResult SourceRuntimeContext::StepAi(){
    if(!game_ || !state_.usesCoreUnits || state_.field!=game_->State().map || state_.active || state_.pendingGateCaller || state_.pendingTreasure || state_.aiArrival || state_.aiContinuation || NativeContinuationPending() || game_->HasPendingAction() ||
        game_->State().phase==Camp::Friend || game_->State().sourcePhaseStage!=SourcePhaseStage::None || game_->State().outcome!=BattleOutcome::Ongoing)
        return AiError("Source AI caller has unfinished action, event, phase or outcome work");
    auto& cursor=game_->state_.sourceAiSlotCursor;
    if(cursor>=game_->State().units.size()){
        if(game_->State().phase==Camp::Enemy && state_.aiPass==0){state_.aiPass=1;cursor=0;}
        else return game_->EndPhase();
    }
    const auto slot=game_->State().units[cursor].slot;const auto* actor=game_->FindUnit(slot);
    BindGlobal(0x1a8f,4,255);BindGlobal(0x1a83,4,0);
    auto skip=[&](){++cursor;game_->Emit({EventKind::AiBoundary,slot,{},{},0,static_cast<int>(state_.aiPass)});return AiOk();};
    if(!game_->CanAct(slot))return skip();
    std::uint32_t raw=0,flags=0;
    if(ReadMemory(UnitBuffer+slot.value*80+0x34,1,raw)!=VmMemoryResult::Handled || ReadMemory(UnitBuffer+slot.value*80+5,1,flags)!=VmMemoryResult::Handled)
        return AiError("Source AI actor control bytes are unbound");
    int mode=static_cast<int>(raw&15u);SourceAiEvaluation evaluation;
    const unsigned parts=mode==11?(game_->State().phase==Camp::Enemy && state_.aiPass==0?3u:1u):7u;
    if(auto evaluated=EvaluateAiParts(slot,evaluation,parts);!evaluated.ok)return evaluated;
    if(game_->State().phase==Camp::Enemy && state_.aiPass==0 && evaluation.spell.score<6 && evaluation.item.score<6)return skip();
    if((flags&5u) || mode==8)return skip();
    const Unit* follow=nullptr;
    auto findFollow=[&](std::uint32_t identity){BindGlobal(0x3c1b,4,0);bool matched=false;
        for(const auto& candidate:game_->State().units)if(candidate.sourceIdentityByte8==static_cast<int>(identity)){
            std::uint32_t pointer=UnitBuffer;ReadGlobal(0x3a45,4,pointer);
            matched=true;BindGlobal(0x3c1b,4,pointer+candidate.slot.value*80);if(!candidate.dead)return &candidate;}
        if(!matched)for(std::size_t index=0;index<game_->State().party.size();++index)if(game_->State().party[index].sourceIdentityByte8==static_cast<int>(identity)){
            std::uint32_t pointer=PartyBuffer;ReadGlobal(0x3bf7,4,pointer);BindGlobal(0x3c1b,4,pointer+static_cast<std::uint32_t>(index)*80);}
        return static_cast<const Unit*>(nullptr);};
    if(mode==9){std::uint32_t identity=0;if(ReadMemory(UnitBuffer+slot.value*80+0x35,1,identity)!=VmMemoryResult::Handled)return AiError("Source follow identity is unbound");
        follow=findFollow(identity);if(!follow)mode=0; //11500 jumps to mode0's priority selector when identity is absent/dead
    }
    if(mode==6 || mode>=12){auto* mutableActor=game_->MutableUnit(slot);mutableActor->acted=true;++cursor;
        game_->Emit({EventKind::ActionComplete,slot,{},actor->cell});return AiOk();} //111E7 falls directly through115A2
    const auto* selected=static_cast<const SourceAiChoice*>(nullptr);
    const int p=evaluation.physical.score,s=evaluation.spell.score,i=evaluation.item.score;
    bool handled=false;
    if(mode==0 || mode==1 || mode==2 || mode==3 || mode==5 || mode==10){
        if(p>=6 || s>=6 || i>=6){handled=true;
            if(p>s && p>i)selected=&evaluation.physical;
            else if(p==s && p>i){const auto* spell=game_->FindSpell(SpellId(evaluation.spell.sourceId));const auto* target=game_->FindUnit(evaluation.physical.target);
                if(!spell || !target)return AiError("Source AI equal-score comparison has no selected attack/spell");
                selected=spell->id.value<11?(spell->damage<actor->attack-target->defense?&evaluation.physical:&evaluation.spell):
                    (raw&0x40u?&evaluation.physical:&evaluation.spell);
            }else if(p==i && p>s)selected=raw&0x40u?&evaluation.physical:&evaluation.item;
            else if(s>p && s>=i)selected=&evaluation.spell;
            else if(i>p && i>s)selected=&evaluation.item;
        }
    }
    if(selected){CommandResult command;
        if(selected->command==CommandKind::Cast)command=game_->Cast(slot,SpellId(selected->sourceId),selected->center);
        else if(selected->command==CommandKind::Item)command=game_->UseItem(slot,selected->sourceId,selected->center);
        else command=QueueSourceMove(SourceMoveCaller::AiPhysical,slot,evaluation.physicalPath,selected->target,{},1,1);
        if(command.ok)++cursor;return command;
    }
    if(handled){auto* mutableActor=game_->MutableUnit(slot);mutableActor->acted=true;++cursor;game_->Emit({EventKind::ActionComplete,slot,{},actor->cell});return AiOk();}
    if(mode==11){
        CommandResult command;
        if(evaluation.spell.score>=6){command=game_->Cast(slot,SpellId(evaluation.spell.sourceId),evaluation.spell.center);
            if(command.ok){game_->state_.pending.deferAiCompletion=true;state_.aiContinuation=slot;}}
        else command=SubmitAiAfterSpell(slot);
        if(command.ok)++cursor;return command;
    }
    if(mode==2){const auto command=game_->Wait(slot);if(command.ok)++cursor;return command;}
    std::uint32_t x=0,y=0,objective=0;
    if((mode>=3 && mode<=10) && (ReadMemory(UnitBuffer+slot.value*80+0x35,1,x)!=VmMemoryResult::Handled || ReadMemory(UnitBuffer+slot.value*80+0x36,1,y)!=VmMemoryResult::Handled))
        return AiError("Source AI destination bytes are unbound");
    Cell goal{static_cast<int>(x),static_cast<int>(y)},destination=actor->cell;bool approach=mode==0 || mode==1;
    if(mode==3 || mode==9){if(mode==3)follow=findFollow(x);
        if(follow)goal=follow->cell;else approach=true;
    }
    if(mode==5){
        if(ReadMemory(UnitBuffer+slot.value*80+0x3d,1,objective)!=VmMemoryResult::Handled || objective>=32)return AiError("Source thief objective is unbound");
        bool found=false;const auto* map=game_->CurrentMap();
        if(!state_.flags[objective])for(int cy=0;cy<map->height && !found;++cy)for(int cx=0;cx<map->width;++cx){const auto at=4+4*(cy*map->width+cx);
            if((state_.cells[at+2]&31u)!=objective)continue;const unsigned shape=state_.cells[at]|((state_.cells[at+1]&3u)<<8);
            if(shape*4+4>state_.shapeControls.size())return AiError("Source thief treasure shape is unbound");
            if(state_.shapeControls[shape*4]&0x60){goal={cx,cy};found=true;break;}}
        approach=!found;
    }
    std::vector<Cell> path;Cell originalGoal;unsigned focusCount=mode==5?1u:0u;int cursorAfter=0;
    if(!AiDestination(*game_,*actor,goal,approach,destination,&path,&originalGoal))return AiError("Source AI movement region is unbound");
    if(approach){if(originalGoal!=actor->cell){++focusCount;cursorAfter=1;}}else if(mode!=5)++focusCount;
    if(approach && mode!=1 && destination==actor->cell){
        // Mode0, missing follower3/9 and missing/opened treasure5 fall back115E4.
        // That source helper deliberately includes dead opposite-camp records in its nearest-cell scan.
        const Unit* nearest=nullptr;int distance=65535;
        for(const auto& candidate:game_->State().units)if(AiOpposite(actor->camp,candidate.camp)){
            const int current=AiDistance(actor->cell,candidate.cell);if(current<distance){nearest=&candidate;distance=current;}}
        if(nearest){if(nearest->cell!=actor->cell){++focusCount;cursorAfter=1;}
            if(!AiDestination(*game_,*actor,nearest->cell,false,destination,&path))return AiError("Source AI fallback movement region is unbound");}
    }
    std::optional<SourceAiArrival> arrival;
    if((mode==5 && !approach) || mode==7)arrival=SourceAiArrival{slot,goal,mode,static_cast<int>(objective)};
    const auto command=QueueSourceMove(SourceMoveCaller::AiWait,slot,std::move(path),{},arrival,focusCount,cursorAfter);if(!command.ok)return command;
    ++cursor;return AiOk();
}


CommandResult SourceRuntimeContext::SubmitAiAfterSpell(RuntimeSlot slot){
    const auto* actor=game_->FindUnit(slot);if(!actor || !game_->CanAct(slot))return AiError("Source mode11 actor cannot continue");
    SourceAiEvaluation evaluation;if(auto evaluated=EvaluateAiParts(slot,evaluation,4);!evaluated.ok)return evaluated;
    if(evaluation.physical.score>=6){const auto& selected=evaluation.physical;
        return QueueSourceMove(SourceMoveCaller::AiPhysical,slot,std::move(evaluation.physicalPath),selected.target,{},1,1);
    }
    Cell destination,originalGoal;std::vector<Cell> path;
    if(!AiDestination(*game_,*actor,{0,0},true,destination,&path,&originalGoal))return AiError("Source mode11 approach region is unbound");
    // Source11869 has no115E4 fallback; an origin-only route returns to1171C rest.
    return QueueSourceMove(SourceMoveCaller::AiWait,slot,std::move(path),{},{},originalGoal!=actor->cell?1u:0u,originalGoal!=actor->cell?1:-1);
}
CommandResult SourceRuntimeContext::ContinueAiActor(RuntimeSlot actor){
    if(!game_ || !state_.aiContinuation || *state_.aiContinuation!=actor || game_->HasPendingAction() ||
        state_.active || state_.pendingGateCaller || state_.pendingTreasure || NativeContinuationPending() || game_->State().pending.command!=CommandKind::Cast ||
        game_->State().pending.actor!=actor || !game_->State().pending.deferAiCompletion)
        return AiError("Source mode11 spell has not returned to its actor caller");
    BindGlobal(0x3ec8,4,0);BindGlobal(0x1a83,4,0); // original12BB2/12BBC before return to1156C
    const auto result=SubmitAiAfterSpell(actor);if(result.ok)state_.aiContinuation.reset();return result;
}

CommandResult SourceRuntimeContext::BeginMarch(Cell destination){
    if(!game_ || !state_.usesCoreUnits || state_.field!=game_->State().map || !game_->CurrentMap() || !game_->CurrentMap()->Contains(destination) ||
        state_.active || state_.pendingDispatch || state_.pendingGateCaller || state_.pendingTreasure || state_.aiArrival || state_.aiContinuation || state_.march || NativeContinuationPending() ||
        game_->HasPendingAction() || game_->State().movePreview.active || game_->State().phase!=Camp::Friend ||
        game_->State().sourcePhaseStage!=SourcePhaseStage::None || game_->State().outcome!=BattleOutcome::Ongoing)
        return AiError("March requires idle player input on its live source field");
    state_.march=SourceMarchState{destination};BindGlobal(0x3ab1,4,destination.x);BindGlobal(0x3ab5,4,destination.y);
    BindGlobal(0x1a83,4,0);BindGlobal(0x1aac,1,0);return AiOk();
}
CommandResult SourceRuntimeContext::StepMarch(){
    if(!game_ || !state_.march || state_.active || state_.pendingGateCaller || state_.pendingTreasure || NativeContinuationPending() || game_->HasPendingAction())
        return AiError("March has unfinished source caller work");
    auto& march=*state_.march;
    if(march.awaitingPhase){
        if(game_->State().phase!=Camp::Friend || game_->State().sourcePhaseStage!=SourcePhaseStage::None)return AiError("March is awaiting the automatic phase caller");
        BindGlobal(0x1a83,4,1);BindGlobal(0x1aac,1,1);state_.march.reset();return AiOk();
    }
    if(march.actor.Valid() || game_->State().phase!=Camp::Friend || game_->State().sourcePhaseStage!=SourcePhaseStage::None)
        return AiError("Complete the previous March actor before advancing");
    while(march.nextSlot<game_->State().units.size()){
        const auto& actor=game_->State().units[march.nextSlot];std::uint32_t flags=0;
        if(ReadMemory(UnitBuffer+actor.slot.value*80+5,1,flags)!=VmMemoryResult::Handled)return AiError("March source actor flags are unbound");
        if((flags&0x85u) || actor.camp!=Camp::Friend){++march.nextSlot;continue;}
        Cell destination;std::vector<Cell> path;
        if(!AiDestination(*game_,actor,march.destination,false,destination,&path))return AiError("March source movement region is unbound");
        BindGlobal(0x1a8f,4,255);
        const auto slot=actor.slot;
        const auto queued=QueueSourceMove(SourceMoveCaller::March,slot,std::move(path),{},{},1,-1);if(!queued.ok)return queued;
        march.actor=slot;++march.nextSlot;return AiOk();
    }
    const auto result=game_->EndPhase();if(result.ok)march.awaitingPhase=true;return result;
}
CommandResult SourceRuntimeContext::CompleteMarchActor(RuntimeSlot actor){
    if(!game_ || !state_.march || state_.march->actor!=actor || state_.march->awaitingPhase || state_.active || NativeContinuationPending() || game_->HasPendingAction())
        return AiError("March actor's movement and pending D must finish first");
    auto* unit=game_->MutableUnit(actor);if(!unit)return AiError("March actor disappeared during its source event");
    for(auto& candidate:game_->state_.units)candidate.facing=0; //10C2C resets every active record, including dead slots
    unit->acted=true;state_.march->actor={};++game_->state_.revision;return AiOk();
}

CommandResult SourceRuntimeContext::CompleteAiAction(RuntimeSlot actor){
    if(!game_ || game_->HasPendingAction() || state_.aiContinuation || NativeContinuationPending())return AiError("Source AI action/continuation has not finished");
    if(!state_.aiArrival)return AiOk();const auto arrival=*state_.aiArrival;
    if(arrival.actor!=actor)return AiError("Source AI arrival belongs to another actor");
    auto* unit=game_->MutableUnit(actor);if(!unit)return AiError("Source AI arrival actor is absent");
    if(unit->cell==arrival.destination && !unit->dead){
        if(arrival.mode==7 && !WriteUnitBytes(false,static_cast<std::uint32_t>(actor.value),5,1,1))return AiError("Source escape actor flags are unbound");
        else if(arrival.mode==5){const auto at=0x53+3*arrival.objective;
            if(arrival.objective<0 || arrival.objective>=16 || std::size_t(at+3)>state_.control.size())return AiError("Source thief treasure record is unbound");
            const unsigned kind=state_.control[at],content=state_.control[at+1]|(state_.control[at+2]<<8);
            if(kind<2){if(kind==0 && !game_->FindItem(ItemId(static_cast<int>(content))))return AiError("Source thief item is unbound");
                WriteUnitBytes(false,actor.value,0x31,1,kind);WriteUnitBytes(false,actor.value,0x32,2,content);
                unit->dropItem=kind==0?ItemId(static_cast<int>(content)):ItemId{};unit->dropGold=kind==1?static_cast<int>(content):0;
                if(kind==0)game_->AddItem(*unit,ItemId(static_cast<int>(content)));
            }
            state_.flags[arrival.objective]=1;++fieldRevision_;WriteUnitBytes(false,actor.value,0x34,1,7);
            if(auto updated=RefreshOpenedTreasureCells();!updated.ok)return updated;
        }
    }
    state_.aiArrival.reset();return AiOk();
}
} // namespace fd2
