#include "Fd2SourceTarget.h"
#include "Fd2SourceRuntime.h"
#include "Fd2GridInternal.h"

#include <algorithm>
#include <cstdlib>

namespace fd2 {
namespace {
CommandResult Yes(){return {true,{}};}
CommandResult No(const char* message){return {false,message};}
bool Dimensions(const SourceRuntimeState& source,int& width,int& height){
    if(source.cells.size()<4)return false;
    width=source.cells[0]|(int(source.cells[1])<<8);height=source.cells[2]|(int(source.cells[3])<<8);
    return width>0 && width<=255 && height>0 && height<=255 && source.cells.size()>=4+std::size_t(width)*height*4;
}
bool Contains(int width,int height,Cell cell){return cell.x>=0 && cell.y>=0 && cell.x<width && cell.y<height;}
bool CampMatches(Camp camp,int selector){
    switch(selector){case 0:return camp==Camp::Enemy;case 1:return camp!=Camp::Enemy;
    case 2:return camp==Camp::Npc;case 3:return camp==Camp::Friend;default:return false;}
}
}

CommandResult SourceRuntimeContext::ClearSourceTargetRange(){
    int width=0,height=0;if(!Dimensions(state_,width,height))return No("Original target field dimensions are unbound");
    bool changed=false;for(std::size_t i=7;i<4+std::size_t(width)*height*4;i+=4){changed|=state_.cells[i]!=255;state_.cells[i]=255;}
    if(changed)++fieldRevision_;return Yes();
}

CommandResult SourceRuntimeContext::PreparePlayerTargetSelection(const SourcePlayerTargetRequest& request,SourceTargetSelection& selection){
    if(!game_ || !state_.usesCoreUnits || state_.field!=game_->State().map || state_.active || NativeContinuationPending() || game_->HasPendingAction() ||
       game_->State().phase!=Camp::Friend || game_->State().outcome!=BattleOutcome::Ongoing)
        return No("Original player target selector has no idle field owner");
    const auto* actor=game_->FindUnit(request.actor);
    if(!actor || actor->dead || actor->camp!=Camp::Friend)return No("Original target selector actor is unavailable");
    int width=0,height=0;std::uint32_t globalWidth=0,globalHeight=0,count=0;
    if(!Dimensions(state_,width,height) || !ReadGlobal(0x3ac1,4,globalWidth).ok || !ReadGlobal(0x3ac5,4,globalHeight).ok ||
       globalWidth!=static_cast<unsigned>(width) || globalHeight!=static_cast<unsigned>(height) ||
       !ReadGlobal(0x3beb,4,count).ok || count>96 || !Contains(width,height,request.origin))
        return No("Original selector field, dimensions or runtime count is unbound");
    SourceTargetSelection prepared;prepared.request=request;
    if(request.kind==SourcePlayerTargetKind::Attack){
        const auto* weapon=game_->Weapon(*actor);if(!weapon)return No("Original attack selector has no equipped weapon");
        prepared.range=weapon->rangeMax;prepared.minimum=weapon->rangeMin;
    }else if(request.kind==SourcePlayerTargetKind::Give){
        prepared.range=1;prepared.minimum=1;prepared.campSelector=3;prepared.selectorMode=3;
    }else if(request.kind==SourcePlayerTargetKind::Spell){
        const auto* spell=game_->FindSpell(SpellId(request.sourceIndex));if(!spell)return No("Original selector spell is absent");
        prepared.range=spell->distance+(spell->line?16:0);prepared.minimum=request.sourceIndex==23?1:0;
        prepared.campSelector=static_cast<int>(spell->target);prepared.selectorMode=prepared.campSelector;prepared.cursorMode=spell->area+2;
        if(prepared.range==0){ //1AAAE captures hostile targets once, then passes ECFE a zero-length list
            prepared.fixedAffectedTargets=true;prepared.range=spell->area;prepared.minimum=0;
            prepared.campSelector=0;prepared.cursorMode=1;prepared.selectorMode=4;
        }
    }else if(request.kind==SourcePlayerTargetKind::Item){
        if(request.sourceIndex<0 || request.sourceIndex>=8 || actor->inventory[request.sourceIndex].Empty())return No("Original selector inventory slot is absent");
        const auto* item=game_->FindItem(actor->inventory[request.sourceIndex].item);
        if(!item || item->effectKind==0)return No("Original selector item has no use effect");
        prepared.range=item->useDistance+(item->useLine?16:0);prepared.minimum=item->effectKind==23?1:0;
        prepared.campSelector=static_cast<int>(item->target);prepared.selectorMode=prepared.campSelector;prepared.cursorMode=item->useArea+2;
    }else if(request.kind==SourcePlayerTargetKind::TeleportDestination){
        if(!game_->FindUnit(request.target))return No("Original destination selector target is absent");
        std::uint32_t cursorMode=0;if(!ReadGlobal(0x1a83,4,cursorMode).ok || cursorMode>257)return No("Original destination cursor mode is unbound");
        prepared.selectorMode=6;prepared.campSelector=3;prepared.cursorMode=static_cast<int>(cursorMode);
    }else return No("Unknown original player target selector");
    if(prepared.range<0 || prepared.range>255 || prepared.minimum<0 || prepared.minimum>255 ||
       prepared.campSelector<0 || prepared.campSelector>3 || prepared.cursorMode<1 || prepared.cursorMode>257)
        return No("Original target selection metadata is outside the source byte domain");
    // Caller range reset followed by11F60. Only byte3 is owned here; cell
    // identity/event and the caller's already-established high flags survive.
    std::vector<std::uint8_t> plane(std::size_t(width)*height,255);
    if(prepared.selectorMode!=6){
        if(prepared.range<16){
            std::vector<int> costs(plane.size());std::vector<unsigned> flags(plane.size());
            for(std::size_t i=0;i<plane.size();++i){const auto cell=4+4*i;
                const auto shape=unsigned(state_.cells[cell])|((unsigned(state_.cells[cell+1])&3u)<<8);
                if(4*shape+1>=state_.shapeControls.size())return No("Original target shape control is unbound");
                const auto terrain=state_.shapeControls[4*shape+1];
                if(terrain>=6)return No("Original target movement type is outside table0");
                costs[i]=game_->Data().moveCosts[0][terrain];flags[i]=state_.cells[cell+2]&0xc0u;
                if(costs[i]<0 || costs[i]>255)return No("Original target movement cost is outside byte range");
            }
            const auto flooded=internal::SourceFlood(width,height,request.origin,prepared.range,costs,flags);
            for(std::size_t i=0;i<plane.size();++i)if(flooded.remaining[i]>=0)plane[i]=static_cast<std::uint8_t>(flooded.remaining[i]);
            if(prepared.minimum)for(int y=0;y<height;++y)for(int x=0;x<width;++x)
                if(Manhattan(request.origin,{x,y})<prepared.minimum)plane[std::size_t(y)*width+x]=255;
        }else{ //1200F: cross, not rays; the minimum argument is ignored by this branch
            const int distance=prepared.range-16;
            for(int x=0;x<width;++x)if(std::abs(x-request.origin.x)<=distance)plane[std::size_t(request.origin.y)*width+x]=0;
            for(int y=0;y<height;++y)if(std::abs(y-request.origin.y)<=distance)plane[std::size_t(y)*width+request.origin.x]=0;
        }
        std::vector<RuntimeSlot> found;
        for(std::uint32_t slot=0;slot<count;++slot){const auto* unit=game_->FindUnit(RuntimeSlot(static_cast<int>(slot)));
            if(!unit)return No("Original target runtime slot is absent");
            if(unit->dead)continue; //120C9 tests flags&1; HP, retired and statuses are not selection filters
            if(!Contains(width,height,unit->cell))return No("Original live target cell is outside its field allocation");
            if(plane[std::size_t(unit->cell.y)*width+unit->cell.x]!=255 && CampMatches(unit->camp,prepared.campSelector))found.push_back(unit->slot);
        }
        if(prepared.fixedAffectedTargets){prepared.affectedTargets=std::move(found);prepared.selectorMode=prepared.affectedTargets.empty()?5:4;}
        else {prepared.cycleSlots=std::move(found);
            if(!prepared.cycleSlots.empty()){const auto* first=game_->FindUnit(prepared.cycleSlots.front());
                if(first->form.value!=121)prepared.initialFocus=first->slot; //ED5A suppresses focus, not list membership
            }
        }
    }
    bool changed=false;for(std::size_t i=0;i<plane.size();++i){changed|=state_.cells[7+i*4]!=plane[i];state_.cells[7+i*4]=plane[i];}
    if(changed)++fieldRevision_;selection=std::move(prepared);return Yes();
}

CommandResult SourceRuntimeContext::TargetSelectionAccepts(const SourceTargetSelection& selection,Cell cursor,bool& accepts) const {
    accepts=false;int width=0,height=0;std::uint32_t count=0;
    if(!game_ || !state_.usesCoreUnits || !Dimensions(state_,width,height) || !ReadGlobal(0x3beb,4,count).ok || count>96)
        return No("Original selector confirmation data is unbound");
    if(!Contains(width,height,cursor))return Yes();
    const int mode=selection.selectorMode;
    if(mode==6){
        const auto* target=game_->FindUnit(selection.request.target);if(!target)return No("Original transported unit is absent");
        for(std::uint32_t slot=0;slot<count;++slot){const auto* unit=game_->FindUnit(RuntimeSlot(static_cast<int>(slot)));
            if(!unit)return No("Original destination occupancy slot is absent");
            if(unit->slot!=target->slot && !unit->dead && unit->cell==cursor)return Yes();
        }
        int job=target->form.value==28?1:target->job;if(IsFlying(*target))job=19;
        const auto cell=4+4*(std::size_t(cursor.y)*width+cursor.x);
        const auto shape=unsigned(state_.cells[cell])|((unsigned(state_.cells[cell+1])&3u)<<8);
        if(job<0 || job>=29 || 4*shape+1>=state_.shapeControls.size())return No("Original destination movement table is unbound");
        const auto terrain=state_.shapeControls[4*shape+1];if(terrain>=6)return No("Original destination terrain is unbound");
        accepts=game_->Data().moveCosts[job][terrain]!=20;return Yes(); //EE4E compares equality, not >=20
    }
    if(mode<0 || mode>5)return No("Original selector mode is invalid");
    if(mode==5 || state_.cells[7+4*(std::size_t(cursor.y)*width+cursor.x)]==255)return Yes();
    if(mode==4){accepts=true;return Yes();}
    const int scanRange=selection.cursorMode>1?selection.cursorMode-1:selection.cursorMode;
    for(std::uint32_t slot=0;slot<count;++slot){const auto* unit=game_->FindUnit(RuntimeSlot(static_cast<int>(slot)));
        if(!unit)return No("Original area confirmation runtime slot is absent");
        if(!unit->dead && Manhattan(unit->cell,cursor)<scanRange && CampMatches(unit->camp,mode)){accepts=true;return Yes();}
    }
    return Yes();
}
} // namespace fd2
