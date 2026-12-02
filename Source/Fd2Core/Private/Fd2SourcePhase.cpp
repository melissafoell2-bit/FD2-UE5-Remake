#include "Fd2SourceRuntime.h"

namespace fd2 {
namespace {
CommandResult PhaseError(std::string text){return {false,std::move(text)};}
CommandResult PhaseTrack(const SourceRuntimeContext& context,SourcePhaseMusicTables tables,
                         bool enemy,int& track){
    const auto values=enemy?tables.enemy:tables.player;
    std::uint32_t index=0;
    if(values.size()!=30 || !context.ReadGlobal(0x3c03,4,index).ok || index>=values.size())
        return PhaseError("Original phase music needs its30-byte table and live source3C03 index");
    track=values[index];return {true,{}};
}
CommandResult PhaseMusic(const SourcePhaseMusicConsumer& consume,std::uint32_t pc,int track){
    if(!consume)return PhaseError("Original phase230BF request has no synchronous music owner");
    return consume({pc,track,0});
}
}

CommandResult SourceRuntimeContext::BeginPhaseCaller(Camp camp,int turn,SourcePhaseMusicTables tables,
                                                     const SourcePhaseMusicConsumer& consume){
    if(!game_ || game_->State().phase!=camp || game_->State().turn!=turn ||
       game_->State().sourcePhaseStage!=SourcePhaseStage::TurnEvents || state_.phaseEventCursor!=16)
        return PhaseError("Original phase prelude is not at its next camp boundary");
    std::uint32_t outcome=0;
    if(!ReadGlobal(0x3ecc,4,outcome).ok || outcome)
        return PhaseError("Original phase prelude cannot follow an unresolved source outcome");
    int player=0,enemy=0;
    if(camp!=Camp::Npc){
        auto read=PhaseTrack(*this,tables,false,player);if(!read.ok)return read;
        read=PhaseTrack(*this,tables,true,enemy);if(!read.ok)return read;
        if(!consume)return PhaseError("Original phase230BF request has no synchronous music owner");
    }
    // The actual turn increment belongs to17D01 and already occurred in
    // Game.EndPhase. Bind that value before its conditional17D0F request.
    auto result=BeginPhaseEvents(camp,turn);if(!result.ok)return result;
    if(camp==Camp::Npc)return result; // no music call before or during NPC actions
    state_.phasePrelude=SourcePhasePrelude{camp,turn};
    if(player!=enemy){
        result=PhaseMusic(consume,camp==Camp::Enemy?0x17c65u:0x17d0fu,-1);
        if(!result.ok){state_.phasePrelude->stage=SourcePhasePreludeStage::Faulted;return result;}
    }
    // The actual1C914/hold/1CA52/10C7E/F3F4 consumer must return before
    // enemy D or friend17D60. The source caller remains suspended meanwhile.
    // Enemy17CCA is deliberately absent: D/poison/C/countdown must return first.
    return {true,{}};
}

CommandResult SourceRuntimeContext::ClearPhaseActedFlags(){
    if(!game_ || !state_.phasePrelude || state_.phasePrelude->stage!=SourcePhasePreludeStage::Banner ||
       state_.phasePrelude->actedCleared)
        return PhaseError("Original10C7E is not at its phase-banner return boundary");
    std::uint32_t count=0;
    if(!ReadGlobal(0x3beb,4,count).ok || count>96)
        return PhaseError("Original10C7E runtime count is unbound");
    std::vector<std::uint32_t> flags(count);
    for(std::uint32_t i=0;i<count;++i)
        if(ReadMemory(UnitBuffer+i*80+5,1,flags[i])!=VmMemoryResult::Handled)
            return PhaseError("Original10C7E reads an unbound runtime flag byte");
    for(std::uint32_t i=0;i<count;++i)
        if(WriteMemory(UnitBuffer+i*80+5,1,flags[i]&0x7fu)!=VmMemoryResult::Handled)
            return PhaseError("Original10C7E could not commit its runtime flag byte");
    state_.phasePrelude->actedCleared=true;return {true,{}};
}

CommandResult SourceRuntimeContext::CompletePhasePrelude(SourcePhaseMusicTables tables,
                                                         const SourcePhaseMusicConsumer& consume){
    if(!game_ || !state_.phasePrelude || state_.phasePrelude->camp!=game_->State().phase ||
       state_.phasePrelude->turn!=game_->State().turn || state_.active ||
       game_->State().sourcePhaseStage!=SourcePhaseStage::TurnEvents || !state_.phasePrelude->actedCleared)
        return PhaseError("Original phase prelude has no completed banner boundary");
    auto& prelude=*state_.phasePrelude;
    if(prelude.stage==SourcePhasePreludeStage::Faulted)
        return PhaseError("Original phase prelude failed before its continuation");
    if(prelude.stage==SourcePhasePreludeStage::Banner && prelude.camp==Camp::Friend){
        int player=0;auto result=PhaseTrack(*this,tables,false,player);if(!result.ok)return result;
        if(!consume)return PhaseError("Original17D60 has no synchronous source music owner");
        // At17D51 the previous card has returned. A real230BF failure is not
        // retryable: it may already own resource/driver side effects.
        prelude.stage=SourcePhasePreludeStage::Faulted;
        result=PhaseMusic(consume,0x17d60u,player);if(!result.ok)return result;
        prelude.stage=SourcePhasePreludeStage::Turn;return {true,{}};
    }
    if(prelude.stage==SourcePhasePreludeStage::Turn){
        if(prelude.camp!=Camp::Friend)return PhaseError("Only the friend caller has an original TURN tail");
        //17EC9 is a10-byte instruction with a4-byte destination operand.
        // Its adjacent globals must survive until their own original writes.
        const auto result=BindGlobal(0x3ae9,4,0);if(!result.ok)return result;
    }
    state_.phasePrelude.reset();return {true,{}};
}

CommandResult SourceRuntimeContext::CompletePhaseCaller(SourcePhaseMusicTables tables,
        const SourcePhaseMusicConsumer& consume,SourceDispatchCompletion& completion){
    if(!game_ || state_.phaseEventCursor!=16 || state_.phaseEventCamp!=game_->State().phase ||
       state_.phaseEventTurn!=game_->State().turn || !state_.pendingGateCaller ||
       state_.pendingGateCaller->actor!=RuntimeSlot(0))
        return PhaseError("Original phase completion requires its own exhausted D scan and C caller");
    std::uint32_t outcome=0;
    if(!ReadGlobal(0x3ecc,4,outcome).ok || outcome>2)
        return PhaseError("Original phase completion has no valid source outcome");
    int enemy=0;
    const bool requestEnemy=!outcome && game_->State().phase==Camp::Enemy;
    if(requestEnemy){
        const auto read=PhaseTrack(*this,tables,true,enemy);if(!read.ok)return read;
        if(!consume)return PhaseError("Original17CCA request has no synchronous music owner");
    }
    auto result=CompleteCallerBoundary(completion);if(!result.ok)return result;
    //17CBD reads the current chapter after D. C/outcome exits never play the
    //next camp's song. The request completes before the host can step enemy AI.
    if(requestEnemy)return PhaseMusic(consume,0x17ccau,enemy);
    return result;
}
} // namespace fd2
