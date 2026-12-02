#include "Fd2SourceRuntime.h"

#include <algorithm>
#include <array>

namespace fd2 {
namespace {
CommandResult Yes(){return {true,{}};}
CommandResult No(const char* message){return {false,message};}
constexpr std::array<unsigned,5> GrowthOffsets{0x37,0x39,0x3e,0x42,0x46};
std::array<GrowthRange,5> Ranges(const SourcePromotionForm& form){return {form.growth.attack,form.growth.defense,form.growth.dexterity,form.growth.hp,form.growth.mp};}
}
CommandResult SourceRuntimeContext::PendingPromotionUnit(Unit*& unit,const SourcePromotionForm*& form){
    unit=nullptr;form=nullptr;
    if(!game_ || !state_.pendingPartyPromotion || state_.active || !state_.awaitingInterchapterMenu ||
        state_.pendingPartyRevival || state_.pendingSourceMove || game_->HasPendingAction())
        return No("No original church promotion continuation");
    const auto& pending=*state_.pendingPartyPromotion;
    if(pending.member.value<0 || static_cast<std::size_t>(pending.member.value)>=game_->state_.party.size())
        return No("Pending promotion party member is absent");
    unit=&game_->state_.party[pending.member.value];
    const auto found=std::find_if(data_.promotionForms.begin(),data_.promotionForms.end(),[&](const SourcePromotionForm& entry){return entry.form==pending.targetForm;});
    if(found==data_.promotionForms.end() || found->job!=pending.targetJob)return No("Pending promotion source form changed");
    form=&*found;
    const bool old=pending.stage==SourcePromotionStage::AwaitingForm;
    if(unit->form!=(old?pending.originalForm:pending.targetForm) || unit->job!=(old?pending.originalJob:pending.targetJob))
        return No("Pending promotion no longer has its original form boundary");
    return Yes();
}
CommandResult SourceRuntimeContext::ValidatePromotionState(const SourceRuntimeState& source)const{
    if(!source.pendingPartyPromotion)return Yes();
    const auto& pending=*source.pendingPartyPromotion;
    if(!game_ || !source.awaitingInterchapterMenu || source.active || source.pendingPartyRevival || source.pendingSourceMove ||
        source.sourceBattle || source.cinematicBattle || source.aiArrival || source.aiContinuation || source.march || source.pendingTreasure || source.pendingGateCaller ||
        game_->HasPendingAction() || game_->State().movePreview.active || pending.member.value<0 ||
        static_cast<std::size_t>(pending.member.value)>=game_->State().party.size() || pending.originalForm.value<0 || pending.originalForm.value>=18 ||
        pending.originalForm.value==7 || pending.originalJob<0 || pending.originalJob>255 || pending.stage>SourcePromotionStage::AwaitingRestore ||
        pending.growthIndex>5 || pending.row<1 || pending.row>3)
        return No("Invalid original church promotion continuation");
    const auto& unit=game_->State().party[pending.member.value];
    const bool old=pending.stage==SourcePromotionStage::AwaitingForm;
    if(unit.form!=(old?pending.originalForm:pending.targetForm) || unit.job!=(old?pending.originalJob:pending.targetJob) || unit.level<20)
        return No("Saved promotion unit does not match its form/level boundary");
    const auto found=std::find_if(data_.promotionForms.begin(),data_.promotionForms.end(),[&](const SourcePromotionForm& entry){return entry.form==pending.targetForm;});
    if(found==data_.promotionForms.end() || found->job!=pending.targetJob || found->job<0 || found->job>=29 || found->moveBonus<0 || found->moveBonus>255 ||
        static_cast<std::size_t>(pending.originalForm.value)>=data_.specialPromotionItems.size())return No("Saved promotion source tables are unavailable");
    for(const auto range:Ranges(*found))if(range.minimum<0 || range.maximumExclusive<range.minimum || range.maximumExclusive>255)
        return No("Saved promotion source growth range is invalid");
    const int original=pending.originalForm.value,target=pending.targetForm.value;
    if(target!=original+32 && target!=original+50 && !(original==9 && target==52))return No("Saved promotion target has no source branch");
    if(target>=50){const auto item=target==52?ItemId(90):data_.specialPromotionItems[original];
        if(pending.consumedInventory<0 || pending.consumedInventory>=8 || !item.Valid() || item.value==255 || pending.consumedItem!=item)
            return No("Saved special promotion lacks its actual consumed-item record");
    }else if(pending.consumedItem.Valid() || pending.consumedInventory!=-1)return No("Ordinary promotion invents a consumed special item");
    if(old && (pending.growthIndex || pending.row!=1 || pending.receipt))return No("Uncommitted form has later promotion results");
    const bool growth=pending.stage==SourcePromotionStage::GrowthReady || pending.stage==SourcePromotionStage::GrowthPrepared;
    if((growth && pending.growthIndex>=5) || (!old && !growth && pending.growthIndex!=5))return No("Promotion growth cursor does not match its source stage");
    const bool prepared=pending.stage==SourcePromotionStage::GrowthPrepared || pending.stage==SourcePromotionStage::MovePrepared;
    if(prepared!=pending.receipt.has_value())return No("Promotion receipt is absent or belongs to another source stage");
    if(pending.receipt){const auto& receipt=*pending.receipt;const bool move=pending.stage==SourcePromotionStage::MovePrepared;
        if(receipt.index!=(move?5:pending.growthIndex) || receipt.sid!=(move?596:490+static_cast<int>(receipt.index)) || receipt.row!=pending.row ||
            receipt.width!=(move?1u:2u) || receipt.wordOffset!=(move?0x3bu:GrowthOffsets[receipt.index]) || receipt.before<0 || receipt.before>(move?255:65535) ||
            (receipt.scroll && (move || !receipt.gain || receipt.row!=2)))return No("Malformed original promotion text receipt");
        if(move){if(receipt.gain!=found->moveBonus)return No("Movement receipt differs from the original promotion table");}
        else {const auto range=Ranges(*found)[receipt.index];
            if(receipt.gain<range.minimum || (range.maximumExclusive==range.minimum?receipt.gain!=range.minimum:receipt.gain>=range.maximumExclusive))
                return No("Growth receipt is outside the original half-open range");}
        if(!move || receipt.gain)for(unsigned byte=0;byte<4;++byte)if(!source.globals.contains(0x3ae1+byte))return No("Prepared promotion text has no shared source amount");
    }
    return Yes();
}
CommandResult SourceRuntimeContext::BeginPartyPromotion(PartyIndex member){
    Unit* unit=nullptr;if(auto result=PartyCommandUnit(member,unit);!result.ok)return result;
    ResourceIndex target;if(auto result=PartyPromotionTarget(member,target);!result.ok)return result;
    const auto found=std::find_if(data_.promotionForms.begin(),data_.promotionForms.end(),[&](const SourcePromotionForm& entry){return entry.form==target;});
    if(found==data_.promotionForms.end() || found->job<0 || found->job>=29 || found->moveBonus<0 || found->moveBonus>255)
        return No("Invalid source promotion form binding");
    for(const auto range:Ranges(*found))if(range.minimum<0 || range.maximumExclusive<range.minimum || range.maximumExclusive>255)
        return No("Invalid source promotion growth bounds");
    SourcePartyPromotionState pending;pending.member=member;pending.originalForm=unit->form;pending.originalJob=unit->job;
    pending.targetForm=target;pending.targetJob=found->job;
    if(target.value>=50){
        const auto item=target.value==52?ItemId(90):data_.specialPromotionItems[unit->form.value];
        const auto slot=std::find_if(unit->inventory.begin(),unit->inventory.end(),[&](const InventorySlot& entry){return !entry.Empty() && entry.item==item;});
        if(slot==unit->inventory.end())return No("Source special-promotion item is absent");
        pending.consumedItem=item;pending.consumedInventory=static_cast<int>(slot-unit->inventory.begin());
        game_->RemoveItem(*unit,pending.consumedInventory); //282FB, before music16 and2D274
    }
    state_.pendingPartyPromotion=pending;++game_->state_.revision;return Yes();
}
CommandResult SourceRuntimeContext::CommitPartyPromotionForm(){
    Unit* unit=nullptr;const SourcePromotionForm* form=nullptr;if(auto result=PendingPromotionUnit(unit,form);!result.ok)return result;
    auto& pending=*state_.pendingPartyPromotion;
    if(pending.stage!=SourcePromotionStage::AwaitingForm)return No("Promotion form was already committed");
    if(!WriteUnitBytes(true,static_cast<std::uint32_t>(pending.member.value),0x20,1,static_cast<std::uint32_t>(form->job)) ||
        !WriteUnitBytes(true,static_cast<std::uint32_t>(pending.member.value),7,1,static_cast<std::uint32_t>(form->form.value)))
        return No("Original promotion form writes are unavailable");
    unit->growth=form->growth;pending.stage=SourcePromotionStage::GrowthReady;return Yes();
}
CommandResult SourceRuntimeContext::PreparePartyPromotionGrowth(){
    Unit* unit=nullptr;const SourcePromotionForm* form=nullptr;if(auto result=PendingPromotionUnit(unit,form);!result.ok)return result;
    auto& pending=*state_.pendingPartyPromotion;
    if(pending.stage!=SourcePromotionStage::GrowthReady || pending.growthIndex>=5 || pending.receipt)
        return No("No original growth call is ready to prepare");
    SourcePromotionReceipt receipt;receipt.index=pending.growthIndex;receipt.sid=490+static_cast<int>(receipt.index);receipt.wordOffset=GrowthOffsets[receipt.index];
    std::uint32_t before=0;if(ReadMemory(PartyBuffer+static_cast<std::uint32_t>(pending.member.value)*80+receipt.wordOffset,2,before)!=VmMemoryResult::Handled)
        return No("Original promotion growth word is unavailable");
    receipt.before=static_cast<int>(before);const auto range=Ranges(*form)[receipt.index];
    receipt.gain=range.minimum+RandomModulo(game_->state_.rng,range.maximumExclusive-range.minimum);
    BindGlobal(0x3ae1,4,static_cast<std::uint32_t>(receipt.gain)); //1BCA2 also writes zero
    if(receipt.gain && pending.row==3){receipt.scroll=true;--pending.row;} //1BCAF/B0
    receipt.row=pending.row;pending.receipt=receipt;pending.stage=SourcePromotionStage::GrowthPrepared;
    ++game_->state_.revision;return Yes();
}
CommandResult SourceRuntimeContext::CommitPartyPromotionGrowth(){
    Unit* unit=nullptr;const SourcePromotionForm* form=nullptr;if(auto result=PendingPromotionUnit(unit,form);!result.ok)return result;
    auto& pending=*state_.pendingPartyPromotion;
    if(pending.stage!=SourcePromotionStage::GrowthPrepared || !pending.receipt)return No("No prepared promotion growth text has returned");
    const auto receipt=*pending.receipt;
    if(receipt.gain){
        std::uint32_t amount=0,current=0;const auto address=PartyBuffer+static_cast<std::uint32_t>(pending.member.value)*80+receipt.wordOffset;
        Number wideBefore=0;ReadProgressionNumber(address,2,wideBefore);
        if(!ReadGlobal(0x3ae1,2,amount).ok || ReadMemory(address,2,current)!=VmMemoryResult::Handled ||
            !WriteUnitBytes(true,static_cast<std::uint32_t>(pending.member.value),receipt.wordOffset,2,static_cast<std::uint16_t>(current+amount)))
            return No("Original promotion growth word commit is unavailable"); //1BCF3 reads the shared amount after text
        if(unit->unrestrictedProgression){
            // The receipt retains the original word for DOS presentation; the
            // canonical number is read before the legacy write below.
            WriteProgressionNumber(address,2,wideBefore+amount);
        }
        ++pending.row;
    }
    ++pending.growthIndex;pending.receipt.reset();
    pending.stage=pending.growthIndex==5?SourcePromotionStage::MoveReady:SourcePromotionStage::GrowthReady;
    ++game_->state_.revision;return Yes();
}
CommandResult SourceRuntimeContext::PreparePartyPromotionMove(){
    Unit* unit=nullptr;const SourcePromotionForm* form=nullptr;if(auto result=PendingPromotionUnit(unit,form);!result.ok)return result;
    auto& pending=*state_.pendingPartyPromotion;
    if(pending.stage!=SourcePromotionStage::MoveReady || pending.receipt)return No("Original promotion movement bonus is not ready");
    SourcePromotionReceipt receipt;receipt.index=5;receipt.sid=596;receipt.gain=form->moveBonus;receipt.row=pending.row;
    receipt.wordOffset=0x3b;receipt.width=1;receipt.before=unit->move;
    if(receipt.gain)BindGlobal(0x3ae1,4,static_cast<std::uint32_t>(receipt.gain)); //zero284D1 skips this write and text
    pending.receipt=receipt;pending.stage=SourcePromotionStage::MovePrepared;++game_->state_.revision;return Yes();
}
CommandResult SourceRuntimeContext::CommitPartyPromotionMove(){
    Unit* unit=nullptr;const SourcePromotionForm* form=nullptr;if(auto result=PendingPromotionUnit(unit,form);!result.ok)return result;
    auto& pending=*state_.pendingPartyPromotion;
    if(pending.stage!=SourcePromotionStage::MovePrepared || !pending.receipt)return No("No promotion movement text/wait has returned");
    if(pending.receipt->gain){std::uint32_t amount=0;
        if(!ReadGlobal(0x3ae1,1,amount).ok)return No("Original promotion movement bonus is unavailable");
        const bool written=unit->unrestrictedProgression?
            WriteProgressionNumber(PartyBuffer+pending.member.value*80+0x3b,1,Number(unit->move)+amount):
            WriteUnitBytes(true,static_cast<std::uint32_t>(pending.member.value),0x3b,1,static_cast<std::uint8_t>(unit->move+amount));
        if(!written)return No("Original promotion movement byte commit is unavailable");}
    pending.receipt.reset();pending.stage=SourcePromotionStage::ResultsComplete;++game_->state_.revision;return Yes();
}
CommandResult SourceRuntimeContext::RecalculatePartyPromotionResults(){
    Unit* unit=nullptr;const SourcePromotionForm* form=nullptr;if(auto result=PendingPromotionUnit(unit,form);!result.ok)return result;
    auto& pending=*state_.pendingPartyPromotion;
    if(pending.stage!=SourcePromotionStage::ResultsComplete)return No("Promotion results still have unreturned text");
    game_->Recalculate(*unit);pending.stage=SourcePromotionStage::AwaitingRestore;++game_->state_.revision;return Yes(); //28528 before240DE
}
CommandResult SourceRuntimeContext::CompletePartyPromotion(){
    Unit* unit=nullptr;const SourcePromotionForm* form=nullptr;if(auto result=PendingPromotionUnit(unit,form);!result.ok)return result;
    const auto pending=*state_.pendingPartyPromotion;
    if(pending.stage!=SourcePromotionStage::AwaitingRestore)return No("Promotion has not reached original screen-restore return");
    const auto member=static_cast<std::uint32_t>(pending.member.value);
    if(!WriteUnitBytes(true,member,0x21,1,1) || !WriteUnitBytes(true,member,0x3c,1,0) ||
        !WriteUnitBytes(true,member,0x40,2,static_cast<std::uint32_t>(unit->maxHp)) || !WriteUnitBytes(true,member,0x44,2,static_cast<std::uint32_t>(unit->maxMp)))
        return No("Original promotion final unit writes are unavailable");
    if(unit->unrestrictedProgression){WriteProgressionNumber(PartyBuffer+member*80+0x40,2,unit->maxHp);WriteProgressionNumber(PartyBuffer+member*80+0x44,2,unit->maxMp);}
    state_.pendingPartyPromotion.reset();return Yes();
}
CommandResult SourceRuntimeContext::PromoteParty(PartyIndex member){
    if(auto result=BeginPartyPromotion(member);!result.ok)return result;
    if(auto result=CommitPartyPromotionForm();!result.ok)return result;
    for(unsigned i=0;i<5;++i){if(auto result=PreparePartyPromotionGrowth();!result.ok)return result;
        if(auto result=CommitPartyPromotionGrowth();!result.ok)return result;}
    if(auto result=PreparePartyPromotionMove();!result.ok)return result;
    if(auto result=CommitPartyPromotionMove();!result.ok)return result;
    if(auto result=RecalculatePartyPromotionResults();!result.ok)return result;
    return CompletePartyPromotion();
}
} // namespace fd2
