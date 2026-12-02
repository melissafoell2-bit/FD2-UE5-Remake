#include "Fd2SourceRuntime.h"

#include <algorithm>

namespace fd2 {
namespace {
CommandResult Yes(){return {true,{}};}
CommandResult No(const char* message){return {false,message};}
}
CommandResult SourceRuntimeContext::BeginPlayerSelection(RuntimeSlot actor){
    if(!game_ || !state_.usesCoreUnits || state_.field!=game_->State().map || state_.active || state_.pendingDispatch ||
        state_.pendingGateCaller || state_.pendingTreasure || state_.aiArrival || state_.aiContinuation || state_.march ||
        NativeContinuationPending() || game_->State().phase!=Camp::Friend || game_->State().movePreview.active ||
        game_->State().sourcePhaseStage!=SourcePhaseStage::None || game_->State().outcome!=BattleOutcome::Ongoing)
        return No("Original player selection requires an idle player caller");
    if(const auto check=game_->CheckActor(actor);!check.ok)return check;
    BindGlobal(0x3ec8,4,0); //F036 begins the player's ordinary command caller
    BindGlobal(0x3c53,4,0);BindGlobal(0x1a8f,4,255); //15FFB/16005 before selecting movement
    return Yes();
}
CommandResult SourceRuntimeContext::BeginPlayerMove(RuntimeSlot actor,Cell destination){
    if(!game_ || game_->State().phase!=Camp::Friend || state_.active || state_.march || state_.aiArrival || state_.aiContinuation ||
        game_->State().sourcePhaseStage!=SourcePhaseStage::None || game_->State().outcome!=BattleOutcome::Ongoing)
        return No("Original player movement has no active player selection");
    std::uint32_t lock=0,event=0;
    if(!ReadGlobal(0x3c53,4,lock).ok || !ReadGlobal(0x1a8f,4,event).ok || lock || event!=255)
        return No("Begin the original player selection before retaining its route");
    if(const auto check=game_->CheckActor(actor);!check.ok)return check;
    const auto reachable=game_->Movement(actor);
    const auto choice=std::find_if(reachable.begin(),reachable.end(),[&](const ReachableCell& cell){return cell.cell==destination && cell.canStop;});
    if(choice==reachable.end() || choice->path.empty() || choice->path.back()!=destination)
        return No("Player destination has no original legal stopping path");
    const auto queued=QueueSourceMove(SourceMoveCaller::PlayerPreview,actor,choice->path,{},{},1,1);
    if(queued.ok)BindGlobal(0x1a83,4,0); //1615C: origin10432 runs before16176 enables the walking cursor
    return queued;
}
CommandResult SourceRuntimeContext::PreparePlayerMoveMenu(){
    if(!game_ || !state_.pendingSourceMove || state_.pendingSourceMove->caller!=SourceMoveCaller::PlayerPreview ||
        state_.active || game_->HasPendingAction())return No("No original player walk is awaiting its facing reset");
    auto& move=*state_.pendingSourceMove;
    if(move.path.size()<2 || move.nextCell!=move.path.size() || move.playerFacingsReset)
        return No("Original player facing reset is unavailable or already complete");
    const auto reset=ResetPhysicalFacings();if(!reset.ok)return reset;
    move.playerFacingsReset=true;++game_->state_.revision;return Yes(); //161A2; host waits20ms before CompleteSourceMove
}
CommandResult SourceRuntimeContext::GivePlayerItem(RuntimeSlot actor,int inventorySlot,RuntimeSlot recipient,int exchangeSlot){
    if(!game_ || state_.active || NativeContinuationPending() || game_->HasPendingAction() || game_->State().phase!=Camp::Friend ||
        !game_->State().movePreview.active || game_->State().movePreview.actor!=actor)
        return No("Original field Give requires its player movement/menu caller");
    std::uint32_t lock=0;if(!ReadGlobal(0x3c53,4,lock).ok)return No("Original player cancellation lock is unbound");
    const auto* target=game_->FindUnit(recipient);if(!target || target->camp!=Camp::Friend)
        return No("Original field Give selects player-camp recipients"); //19604 selector3
    const auto given=game_->GiveItem(actor,inventorySlot,recipient,exchangeSlot);
    if(given.ok)BindGlobal(0x3c53,4,1); //196EF only follows successful giving or full-inventory exchange
    return given;
}
CommandResult SourceRuntimeContext::CancelPlayerMove(SourcePlayerMoveCancel& result){
    result={};
    if(!game_ || state_.active || NativeContinuationPending() || game_->HasPendingAction() || game_->State().phase!=Camp::Friend ||
        !game_->State().movePreview.active)return No("No original player movement menu is available to cancel");
    const auto preview=game_->State().movePreview;const auto* unit=game_->FindUnit(preview.actor);
    std::uint32_t lock=0,flags=0;
    if(!unit || !unit->Alive() || unit->acted || !ReadGlobal(0x3c53,4,lock).ok ||
        ReadMemory(UnitBuffer+static_cast<std::uint32_t>(preview.actor.value)*80+5,1,flags)!=VmMemoryResult::Handled)
        return No("Original player cancel actor/lock is unavailable");
    result.actor=preview.actor;result.focus=preview.origin;
    if(!lock){
        const auto cancelled=game_->CancelMove();if(!cancelled.ok)return cancelled;
        result.focusRequired=preview.origin!=preview.destination;
        return Yes(); //16204/0E restore immediately; moved branch16219 focuses origin, never reverse walking
    }
    game_->CommitMove(preview.actor);
    if(!WriteUnitBytes(false,static_cast<std::uint32_t>(preview.actor.value),5,1,flags|0x80u))
        return No("Original committed Give cancellation cannot write acted flags");
    std::optional<SourceDispatchRequest> pending;
    const auto registered=CellEvent(preview.destination,1,preview.actor,pending);if(!registered.ok)return registered;
    result.actionCommitted=true;result.focus=preview.destination;
    game_->Emit({EventKind::ActionComplete,preview.actor,{},preview.destination});
    return Yes(); //16223/16237 thenF0C3 gate; no Wait rest or treasure primitive
}
} // namespace fd2
