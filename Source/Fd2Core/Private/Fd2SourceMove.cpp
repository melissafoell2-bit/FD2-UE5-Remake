#include "Fd2SourceRuntime.h"

#include <cstdlib>

namespace fd2 {
namespace {
CommandResult Yes(){return {true,{}};}
CommandResult No(const char* message){return {false,message};}
}
CommandResult SourceRuntimeContext::QueueSourceMove(SourceMoveCaller caller,RuntimeSlot actor,std::vector<Cell> path,
    RuntimeSlot target,std::optional<SourceAiArrival> arrival,unsigned focusCount,int cursorAfter){
    if(!game_ || NativeContinuationPending() || !state_.usesCoreUnits || state_.field!=game_->State().map || state_.active ||
        state_.pendingGateCaller || state_.pendingTreasure || state_.pendingDispatch || game_->HasPendingAction() || game_->State().movePreview.active ||
        !game_->CanAct(actor) || caller>SourceMoveCaller::PlayerPreview || cursorAfter<-1 || cursorAfter>1 || focusCount>3)
        return No("Source movement requires its idle original caller");
    const auto* unit=game_->FindUnit(actor);const auto* map=game_->CurrentMap();if(!unit || !map)return No("Source move actor/field is absent");
    if(path.empty())path.push_back(unit->cell);
    if(path.front()!=unit->cell || path.size()>static_cast<std::size_t>(map->width*map->height))return No("Original source path has an invalid origin/length");
    for(std::size_t i=0;i<path.size();++i)if(!map->Contains(path[i]) || (i && std::abs(path[i].x-path[i-1].x)+std::abs(path[i].y-path[i-1].y)!=1))
        return No("Original source path is not a contiguous cardinal route");
    if(caller==SourceMoveCaller::AiPhysical && !game_->FindUnit(target))return No("Source physical continuation lacks its target");
    SourceMoveState move;move.caller=caller;move.actor=actor;move.target=target;move.path=std::move(path);move.arrival=arrival;
    move.actorFocusCount=focusCount;move.cursorAfterMove=cursorAfter;
    // A completed mode11 spell receipt belongs to the preceding native call.
    // Its only remaining continuation now lives in this exact source route.
    game_->state_.pending={};state_.pendingSourceMove=std::move(move);++game_->state_.revision;return Yes();
}
CommandResult SourceRuntimeContext::CommitSourceMoveCell(Cell expected){
    if(!game_ || !state_.pendingSourceMove || state_.active || game_->HasPendingAction())return No("No original per-cell movement commit is pending");
    auto& move=*state_.pendingSourceMove;const auto* unit=game_->FindUnit(move.actor);
    if(!unit || move.nextCell>=move.path.size() || expected!=move.path[move.nextCell] || unit->cell!=move.path[move.nextCell-1])
        return No("Source walking commit does not match its retained next cell");
    if(!WriteUnitBytes(false,static_cast<std::uint32_t>(move.actor.value),0,2,static_cast<std::uint32_t>(expected.x)|(static_cast<std::uint32_t>(expected.y)<<8)))
        return No("Original source walking cell bytes are unavailable");
    std::optional<SourceDispatchRequest> pending;const auto event=CellEvent(expected,0,move.actor,pending);if(!event.ok)return event;
    ++move.nextCell;++game_->state_.revision;return Yes();
}
CommandResult SourceRuntimeContext::CompleteSourceMove(){
    if(!game_ || !state_.pendingSourceMove || state_.active || game_->HasPendingAction())return No("No completed source walking caller");
    const auto move=*state_.pendingSourceMove;const auto* unit=game_->FindUnit(move.actor);
    if(!unit || move.nextCell!=move.path.size() || unit->cell!=move.path.back())return No("Source walking still has uncommitted cells");
    if(move.caller==SourceMoveCaller::PlayerPreview && move.path.size()>1 && !move.playerFacingsReset)
        return No("Original player walking has not reached its post-walk facing reset");
    state_.pendingSourceMove.reset();
    const auto priorPreview=game_->state_.movePreview;
    if(move.path.front()!=move.path.back())game_->state_.movePreview={true,move.actor,move.path.front(),move.path.back()};
    CommandResult submitted;
    if(move.caller==SourceMoveCaller::AiPhysical)submitted=game_->Attack(move.actor,move.target);
    else if(move.caller==SourceMoveCaller::AiWait)submitted=game_->Wait(move.actor);
    else if(move.caller==SourceMoveCaller::PlayerPreview){
        game_->state_.movePreview={true,move.actor,move.path.front(),move.path.back()};
        game_->Emit({EventKind::MovePreview,move.actor,{},move.path.back()});submitted=Yes();
    }
    else {
        PendingAction action;action.command=CommandKind::March;action.actor=move.actor;action.center=move.path.front();action.destination=move.path.back();
        action.steps={{StepKind::Begin,move.actor,{}},{StepKind::Finish,move.actor,{}}};game_->state_.pending=std::move(action);submitted=Yes();
    }
    if(!submitted.ok){game_->state_.movePreview=priorPreview;state_.pendingSourceMove=move;return submitted;}
    if(move.cursorAfterMove>=0)BindGlobal(0x1a83,4,static_cast<std::uint32_t>(move.cursorAfterMove));
    if(move.arrival)state_.aiArrival=move.arrival;
    ++game_->state_.revision;return Yes();
}
} // namespace fd2
