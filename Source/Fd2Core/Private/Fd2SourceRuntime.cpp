#include "Fd2SourceRuntime.h"

#include <algorithm>
#include <bit>
#include <cmath>
#include <limits>

namespace fd2 {
namespace {
CommandResult Yes(){return {true,{}};}
CommandResult No(std::string message){return {false,std::move(message)};}
VmCallResult Done(){return {VmCallDisposition::Completed,false,0,{}};}
VmCallResult Value(std::uint32_t value){return {VmCallDisposition::Completed,true,value,{}};}
VmCallResult Bad(std::string message){return {VmCallDisposition::Fault,false,0,std::move(message)};}
std::uint8_t RawCamp(Camp camp){return camp==Camp::Friend?2:camp==Camp::Npc?1:0;}
bool ProjectTypedSourceUnit(const Unit& unit,unsigned offset,std::uint8_t rawFlags,std::uint8_t& value){
    auto word=[&](unsigned start,Number v){value=static_cast<std::uint8_t>(static_cast<std::uint32_t>(v)>>((offset-start)*8));return true;};
    if(offset==0)return word(0,unit.cell.x);
    if(offset==1)return word(1,unit.cell.y);
    if(offset==3)return word(3,unit.facing);
    if(offset==5){value=rawFlags&0x7e;value|=(unit.dead?1:0)|(unit.acted?0x80:0);return true;}
    if(offset==6)return word(6,RawCamp(unit.camp));
    if(offset==7)return unit.form.Valid() && word(7,unit.form.value);
    if(offset==8)return unit.sourceIdentityByte8>=0 && word(8,unit.sourceIdentityByte8);
    if(offset>=0xa && offset<0x1a){const auto& slot=unit.inventory[(offset-0xa)/2];return word(offset,(offset&1)?slot.item.value:slot.flags);}
    if(offset>=0x1a && offset<0x1f){value=static_cast<std::uint8_t>(unit.spellMask>>((offset-0x1a)*8));return true;} //199B1 scans five bytes
    if(offset==0x1f)return word(offset,unit.race);
    if(offset==0x20)return word(offset,unit.job);
    if(offset==0x21)return word(offset,unit.level);
    if(offset>=0x22 && offset<0x28)return word(offset,unit.status[offset-0x22]);
    if(offset>=0x37 && offset<0x39)return word(0x37,unit.baseAttack);
    if(offset>=0x39 && offset<0x3b)return word(0x39,unit.baseDefense);
    if(offset==0x3b)return word(offset,unit.move);
    if(offset==0x3c)return word(offset,unit.experience);
    if(offset>=0x3e && offset<0x40)return word(0x3e,unit.baseDexterity);
    for(const auto& [start,number]:std::initializer_list<std::pair<unsigned,Number>>{{0x40,unit.hp},{0x42,unit.maxHp},{0x44,unit.mp},{0x46,unit.maxMp},{0x48,unit.attack},{0x4a,unit.defense},{0x4c,unit.hit},{0x4e,unit.evade}})
        if(offset>=start && offset<start+2)return word(start,number);
    return false;
}
Camp CoreCamp(unsigned camp){return camp==2?Camp::Friend:camp==1?Camp::Npc:Camp::Enemy;}
bool Width(unsigned width){return width==1 || width==2 || width==4;}
void ClearFieldScratch(std::vector<std::uint8_t>& cells){
    for(std::size_t at=4;at+3<cells.size();at+=4){cells[at+1]&=3;cells[at+2]&=31;cells[at+3]=255;}
}
bool Within(std::uint32_t address,unsigned width,std::uint32_t base,std::size_t length){
    return address>=base && std::uint64_t(address)+width<=std::uint64_t(base)+length;
}
std::uint64_t Digest(std::string_view data){std::uint64_t value=14695981039346656037ull;for(unsigned char byte:data){value^=byte;value*=1099511628211ull;}return value;}
struct Writer {
    std::string data;
    void Byte(std::uint8_t v){data.push_back(static_cast<char>(v));}
    void U32(std::uint32_t v){for(unsigned i=0;i<4;++i)Byte(static_cast<std::uint8_t>(v>>(i*8)));}
    void U64(std::uint64_t v){for(unsigned i=0;i<8;++i)Byte(static_cast<std::uint8_t>(v>>(i*8)));}
    void Bytes(const std::vector<std::uint8_t>& v){U32(static_cast<std::uint32_t>(v.size()));for(auto b:v)Byte(b);}
    void Text(std::string_view v){U32(static_cast<std::uint32_t>(v.size()));data.append(v);}
};
struct Reader {
    std::string_view data;std::size_t cursor=0;bool good=true;
    std::uint8_t Byte(){if(cursor>=data.size()){good=false;return 0;}return static_cast<std::uint8_t>(data[cursor++]);}
    std::uint32_t U32(){std::uint32_t v=0;for(unsigned i=0;i<4;++i)v|=std::uint32_t(Byte())<<(i*8);return v;}
    std::uint64_t U64(){std::uint64_t v=0;for(unsigned i=0;i<8;++i)v|=std::uint64_t(Byte())<<(i*8);return v;}
    std::vector<std::uint8_t> Bytes(){auto n=U32();if(n>1024*1024 || n>data.size()-Min(cursor,data.size())){good=false;return {};}
        std::vector<std::uint8_t> v;v.reserve(n);while(n--)v.push_back(Byte());return v;}
    std::string Text(){auto v=Bytes();return {v.begin(),v.end()};}
};
void SaveRequest(Writer& w,const SourceDispatchRequest& r){w.Byte(static_cast<std::uint8_t>(r.kind));w.U32(r.chapter.value);w.U32(r.event);w.U32(r.actor.value);w.Byte(r.deferGateOutcome);w.Byte(r.directTreasure);}
SourceDispatchRequest LoadRequest(Reader& r){SourceDispatchRequest v;v.kind=static_cast<SourceDispatchKind>(r.Byte());v.chapter=ChapterId(static_cast<int>(r.U32()));v.event=static_cast<int>(r.U32());v.actor=RuntimeSlot(static_cast<int>(r.U32()));auto defer=r.Byte(),treasure=r.Byte();if(defer>1 || treasure>1)r.good=false;v.deferGateOutcome=defer;v.directTreasure=treasure;return v;}
}

CommandResult SourceRuntimeContext::Configure(Game& game,SourceRuntimeData data){
    if(game.Data().sourceVariant.empty())return No("Source runtime requires a loaded variant-bound database");
    for(const auto* table:{&data.introEntries,&data.outroEntries,&data.gateEntries})
        for(auto entry:*table)if(!entry)return No("Source chapter dispatch table has an absent entry");
    for(auto entry:data.eventEntries)if(!entry)return No("Source event dispatch table has an absent entry");
    for(std::size_t i=0;i<data.fields.size();++i){const auto& field=data.fields[i];
        if(!field.map.Valid() || field.control.size()<0x83 || field.width<=0 || field.height<=0)return No("Malformed source field binding");
        for(std::size_t j=0;j<i;++j)if(data.fields[j].map==field.map)return No("Duplicate source field binding");
    }
    Writer seal;seal.Text(game.Data().sourceVariant);
    for(const auto* table:{&data.introEntries,&data.outroEntries,&data.gateEntries})for(auto entry:*table)seal.U32(entry);
    for(auto entry:data.eventEntries)seal.U32(entry);
    for(const auto& field:data.fields){seal.U32(field.map.value);seal.U32(field.width);seal.U32(field.height);seal.Bytes(field.control);seal.Bytes(field.cells);seal.Bytes(field.shapeControls);}
    seal.U32(static_cast<std::uint32_t>(data.revivalCoefficients.size()));for(int coefficient:data.revivalCoefficients)seal.U32(coefficient);
    seal.U32(static_cast<std::uint32_t>(data.specialPromotionItems.size()));for(auto item:data.specialPromotionItems)seal.U32(item.value);
    seal.U32(static_cast<std::uint32_t>(data.promotionForms.size()));for(const auto& form:data.promotionForms){
        seal.U32(form.form.value);seal.U32(form.job);seal.U32(form.moveBonus);
        for(const auto range:{form.growth.attack,form.growth.defense,form.growth.dexterity,form.growth.hp,form.growth.mp}){seal.U32(range.minimum);seal.U32(range.maximumExclusive);}
        seal.U32(static_cast<std::uint32_t>(form.growth.learning.size()));for(auto [level,spell]:form.growth.learning){seal.U32(level);seal.U32(spell.value);}
    }
    game_=&game;game_->SetSourcePartyManaged(true);game_->SetSourceFieldView(this);data_=std::move(data);state_={};sourcePointerCacheValid_=false;dataDigest_=Digest(seal.data);
    BindGlobal(0x3af9,1,0); // LE initialized byte at file78B0D, original simplified-battle-effects setting
    BindGlobal(0x3c4b,4,0); // initialized Object2 bytes at file78C5F; preserved between AI evaluations
    BindGlobal(0x4133,4,0); // LE Object2 initialized bytes[0,4000), virtual_size56B0:4133 is startup zero BSS
    ++fieldRevision_;return Yes();
}
CommandResult SourceRuntimeContext::PendingSpellRoute(SourceSpellRoute& route)const{
    route=SourceSpellRoute::Invalid;
    if(!game_ || game_->State().pending.command!=CommandKind::Cast)return No("No pending source spell caller");
    const auto* actor=game_->FindUnit(game_->State().pending.actor);if(!actor)return No("Source spell actor is absent");
    std::uint32_t simplified=0;if(!ReadGlobal(0x3af9,1,simplified).ok)return No("Source simplified-battle byte3AF9 is unbound");
    route=ResolveSourceSpellRoute(actor->camp==Camp::Friend?FieldEffectCaller::PlayerSpell:FieldEffectCaller::AiSpell,
        SpellId(game_->State().pending.sourceId),simplified!=0);
    return route==SourceSpellRoute::Invalid?No("Source AI spell is outside the28-entry field table"):Yes();
}
CommandResult SourceRuntimeContext::BeginFieldEffect(FieldEffectCaller caller){
    if(!game_ || !state_.usesCoreUnits || state_.field!=game_->State().map || state_.cinematicBattle || state_.sourceBattle)
        return No("Source field effect requires the current tactical unit owner");
    std::uint32_t simplified=0;if(!ReadGlobal(0x3af9,1,simplified).ok)return No("Source simplified-battle byte3AF9 is unbound");
    const auto result=game_->BeginFieldEffect(caller,simplified!=0);
    if(result.ok){
        if(caller==FieldEffectCaller::PlayerSpell || caller==FieldEffectCaller::AiSpell)BindGlobal(0x1a83,4,0); //1AB3B/12B12
        else if(caller==FieldEffectCaller::Item){const auto* actor=game_->FindUnit(game_->State().pending.actor);
            BindGlobal(0x1a83,4,actor && actor->camp==Camp::Friend?1:0);} //194B4/129D7
        // Summon tails inherit the outer2D649 caller; neither branch changes1AAC/1AAB.
    }
    return result;
}
CommandResult SourceRuntimeContext::CompleteFieldEffect(){
    if(!game_ || !game_->State().pending.field.active)return No("No source field group to return from");
    const auto& action=game_->State().pending;const auto caller=action.field.caller;
    const bool finalGroup=action.cursor<action.steps.size() && action.steps[action.cursor].kind==StepKind::Finish; // Cast cleanup owns1A83 after18165
    const int ledger=game_->State().pending.command==CommandKind::Item?0:game_->State().pending.experienceLedger;
    const auto result=game_->CompleteFieldEffect();
    if(result.ok){BindGlobal(0x3ec8,4,static_cast<std::uint32_t>(ledger));
        if(finalGroup && caller==FieldEffectCaller::PlayerSpell)BindGlobal(0x1a83,4,1); //1ABF9 after helper return/death sweep
        else if(finalGroup && caller==FieldEffectCaller::AiSpell)BindGlobal(0x1a83,4,0); //12BBC
    }
    return result;
}
CommandResult SourceRuntimeContext::BindGlobal(std::uint32_t address,unsigned width,std::uint32_t value){
    if(!Width(width) || std::uint64_t(address)+width>0x100000000ull)return No("Invalid source global binding");
    for(const std::uint32_t pointer:{0x3bf7u,0x3a45u,0x3a51u,0x3a55u,0x3a69u,0x3ad5u})
        if(std::uint64_t(address)<std::uint64_t(pointer)+4 && std::uint64_t(pointer)<std::uint64_t(address)+width)
            sourcePointerCacheValid_=false;
    auto gold=game_?static_cast<std::uint32_t>(game_->State().gold):0;
    bool writesGold=false;
    for(unsigned i=0;i<width;++i){const auto at=address+i;const auto byte=static_cast<std::uint8_t>(value>>(i*8));state_.globals[at]=byte;
        if(game_ && (game_->State().pending.field.active || game_->State().pending.special.active ||
            ((game_->State().pending.command==CommandKind::Cast || game_->State().pending.command==CommandKind::Item) && game_->State().pending.cleanup.stage!=PhysicalCleanupStage::None)) && at>=0x3ec8 && at<0x3ecc){const unsigned shift=(at-0x3ec8)*8;
            game_->state_.pending.experienceLedger=static_cast<int>((static_cast<std::uint32_t>(game_->state_.pending.experienceLedger)&~(0xffu<<shift))|(std::uint32_t(byte)<<shift));}
        if(game_ && at>=0x3bf3 && at<0x3bf7){const unsigned shift=(at-0x3bf3)*8;gold=(gold&~(0xffu<<shift))|(std::uint32_t(byte)<<shift);writesGold=true;}}
    if(writesGold){game_->state_.gold=static_cast<int>(gold);++game_->state_.revision;}return Yes();
}
CommandResult SourceRuntimeContext::ReadGlobal(std::uint32_t address,unsigned width,std::uint32_t& value)const{
    if(!Width(width) || std::uint64_t(address)+width>0x100000000ull)return No("Invalid source global span");value=0;
    if(game_ && (game_->State().pending.field.active || game_->State().pending.special.active ||
            ((game_->State().pending.command==CommandKind::Cast || game_->State().pending.command==CommandKind::Item) && game_->State().pending.cleanup.stage!=PhysicalCleanupStage::None)) && Within(address,width,0x3ec8,4)){
        value=static_cast<std::uint32_t>(game_->State().pending.experienceLedger)>>((address-0x3ec8)*8);
        if(width<4)value&=(1u<<(width*8))-1;return Yes();}

    for(unsigned i=0;i<width;++i){const auto at=address+i;auto it=state_.globals.find(at);if(it==state_.globals.end())return No("Unbound source global");
        const auto byte=game_ && at>=0x3bf3 && at<0x3bf7?static_cast<std::uint8_t>(static_cast<std::uint32_t>(game_->State().gold)>>((at-0x3bf3)*8)):it->second;
        value|=std::uint32_t(byte)<<(i*8);}return Yes();
}
CommandResult SourceRuntimeContext::ReadSourceSampleGate(bool& allowed)const{
    allowed=false;std::uint32_t value=0;
    if(!ReadGlobal(0x3ef1,1,value).ok)return No("Source sample driver-ready byte3EF1 is unbound");
    if(!value)return Yes();
    if(!ReadGlobal(0x1e62,1,value).ok)return No("Source sample enable byte1E62 is unbound");
    if(!value)return Yes();
    if(!ReadGlobal(0x4133,4,value).ok)return No("Source sample mode dword4133 is unbound");
    allowed=value==0;return Yes();
}
CommandResult SourceRuntimeContext::ResetNewGame(){
    if(!game_ || game_->HasPendingAction() || NativeContinuationPending())return No("Source new game requires an idle rules owner");
    state_={};sourcePointerCacheValid_=false;game_->state_.party.clear();game_->state_.units.clear();game_->state_.activatedSpawns.clear();
    game_->state_.movePreview={};game_->state_.sourcePhaseStage=SourcePhaseStage::None;game_->state_.sourceAiSlotCursor=0;
    game_->state_.outcome=BattleOutcome::Ongoing;game_->state_.events.clear();
    BindGlobal(0x3c03,4,0);BindGlobal(0x3bfb,4,0);BindGlobal(0x3afb,4,0);BindGlobal(0x1aac,1,0);
    BindGlobal(0x4133,4,0);BindGlobal(0x3af9,1,0);BindGlobal(0x3c4b,4,0);
    ++game_->state_.revision;return Yes();
}
CommandResult SourceRuntimeContext::BindInitialPartyAllocation(std::span<const std::uint8_t> bytes,std::span<const std::uint8_t> known){
    std::uint32_t count=0;
    if(!game_ || !game_->State().party.empty() || !game_->State().units.empty() || state_.field.Valid() ||
        state_.active || game_->HasPendingAction() || NativeContinuationPending() ||
        !ReadGlobal(0x3bfb,4,count).ok || count)
        return No("Bind the live original party allocation after ResetNewGame and before E9ED");
    if(bytes.size()!=0xa00 || known.size()!=bytes.size() ||
        std::any_of(known.begin(),known.end(),[](std::uint8_t value){return value>1;}))
        return No("Original party allocation requires its complete A00 bytes and byte-known mask");
    for(std::size_t i=0;i<bytes.size();++i){const auto address=PartyBuffer+static_cast<std::uint32_t>(i);
        if(known[i])state_.unitExtensions[address]=bytes[i];else state_.unitExtensions.erase(address);}
    state_.partyAllocationBound=true;return Yes();
}
bool SourceRuntimeContext::SourceMemoryRange(std::uint32_t sourceGlobal,std::uint32_t& logical,std::size_t& size) const{
    size=0;logical=0;
    switch(sourceGlobal){
    case 0x3bf7:logical=PartyBuffer;size=0xa00;return state_.partyAllocationBound;
    case 0x3a45:logical=UnitBuffer;size=0x1e00;return state_.field.Valid() && state_.usesCoreUnits;
    case 0x3a51:logical=CellBuffer;size=state_.cells.size();break;
    case 0x3a55:logical=ControlBuffer;size=state_.control.size();break;
    case 0x3a69:logical=ShapeBuffer;size=state_.shapeControls.size();break;
    case 0x3ad5:logical=FlagBuffer;size=state_.flags.size();break;
    default:return false;
    }
    return state_.field.Valid() && size!=0;
}
CommandResult SourceRuntimeContext::BindSourceMemoryPointer(std::uint32_t sourceGlobal,std::uint32_t pointer){
    if(!game_)return No("A source memory pointer requires its configured rules owner");
    switch(sourceGlobal){case 0x3bf7:case 0x3a45:case 0x3a51:case 0x3a55:case 0x3a69:case 0x3ad5:break;
    default:return No("This source pointer has no Core projection owner");}
    std::uint32_t logical=0;std::size_t size=0;
    if(SourceMemoryRange(sourceGlobal,logical,size) && pointer && std::uint64_t(pointer)+size>0x100000000ull)
        return No("Source allocation projection exceeds its flat32 address space");
    return BindGlobal(sourceGlobal,4,pointer);
}
bool SourceRuntimeContext::TranslateSourceMemory(std::uint32_t address,unsigned width,std::uint32_t& logical) const{
    constexpr std::array<std::uint32_t,6> sourceGlobals{0x3bf7u,0x3a45u,0x3a51u,0x3a55u,0x3a69u,0x3ad5u};
    if(!sourcePointerCacheValid_){
        for(std::size_t i=0;i<sourceGlobals.size();++i){std::uint32_t pointer=0;
            sourcePointerCache_[i]=ReadGlobal(sourceGlobals[i],4,pointer).ok?pointer:0;}
        sourcePointerCacheValid_=true;
    }
    for(std::size_t i=0;i<sourceGlobals.size();++i){
        std::uint32_t base=0;std::size_t size=0;const auto pointer=sourcePointerCache_[i];
        if(!pointer || !SourceMemoryRange(sourceGlobals[i],base,size) || pointer==base)continue;
        if(Within(address,width,pointer,size)){logical=base+(address-pointer);return true;}
    }
    return false;
}
CommandResult SourceRuntimeContext::SnapshotSourceMemory(std::uint32_t sourceGlobal,std::uint32_t& pointer,
    std::vector<std::uint8_t>& bytes,std::vector<std::uint8_t>& known) const{
    std::uint32_t logical=0,current=0;std::size_t size=0;
    if(!game_ || !SourceMemoryRange(sourceGlobal,logical,size) || !ReadGlobal(sourceGlobal,4,current).ok ||
        !current || current==logical || std::uint64_t(current)+size>0x100000000ull)
        return No("Source snapshot requires its current bound physical allocation");
    std::vector<std::uint8_t> result(size,0),mask(size,0);
    if(sourceGlobal==0x3bf7 || sourceGlobal==0x3a45){
        for(std::size_t i=0;i<size;++i){std::uint8_t value=0;
            if(ReadUnitByte(sourceGlobal==0x3bf7,static_cast<std::uint32_t>(i/80),i%80,value)){result[i]=value;mask[i]=1;}}
    }else{
        switch(sourceGlobal){
        case 0x3a51:result=state_.cells;break;case 0x3a55:result=state_.control;break;
        case 0x3a69:result=state_.shapeControls;break;case 0x3ad5:result.assign(state_.flags.begin(),state_.flags.end());break;
        default:return No("Unknown projected source allocation");}
        std::fill(mask.begin(),mask.end(),1);
    }
    pointer=current;bytes=std::move(result);known=std::move(mask);return Yes();
}
CommandResult SourceRuntimeContext::SeedSourceFieldAllocation(std::span<const std::uint8_t> allocation,
    std::span<const std::uint8_t> known,std::map<std::uint32_t,std::uint8_t>& extensions) const{
    if(allocation.empty() && known.empty())return Yes(); // old explicit unbound fixtures/save contexts
    if(!state_.partyAllocationBound || allocation.size()!=0x1e00 || known.size()!=allocation.size() ||
        std::any_of(known.begin(),known.end(),[](std::uint8_t value){return value>1;}))
        return No("Source field allocation requires the current complete1E00 bytes and known mask after startup");
    for(std::size_t i=0;i<allocation.size();++i)if(known[i])extensions[UnitBuffer+static_cast<std::uint32_t>(i)]=allocation[i];
    return Yes();
}
CommandResult SourceRuntimeContext::PrepareSourceRosterUnits(std::span<Unit> units,std::span<const std::uint8_t> control,
    std::map<std::uint32_t,std::uint8_t>& extensions) const{
    // Validate every inherited typed byte before changing any constructor.
    for(const auto& unit:units){
        if(!unit.sourceRecord.Valid())continue;
        if(!unit.slot.Valid() || unit.slot.value>=96)return No("Source E398 destination leaves its1E00 allocation");
        const auto record=0x83+26*std::size_t(unit.sourceRecord.value);
        if(record+26>control.size())return No("Source E398 roster record leaves the current control allocation");
        if(control[record+5]==255 && !extensions.contains(UnitBuffer+std::uint32_t(unit.slot.value)*80+0x0d))
            return No("Original E398 empty second equipment slot inherits an unknown allocation byte0D");
    }
    for(auto& unit:units){
        if(!unit.sourceRecord.Valid())continue;
        const auto record=0x83+26*std::size_t(unit.sourceRecord.value);
        const auto address=UnitBuffer+std::uint32_t(unit.slot.value)*80;
        const auto inherited=control[record+5]==255?extensions.at(address+0x0d):0;
        // The independent original instruction proof includes the18E98 tail:
        // only28..30 and conditional0D remain unwritten. Cache2 is E761's
        // actual result and is admitted separately by the source host.
        for(unsigned offset=0;offset<80;++offset){
            if((offset>=0x28 && offset<=0x30) || (offset==0x0d && control[record+5]==255))continue;
            extensions.erase(address+offset);
        }
        if(control[record+5]!=255){
            unit.inventory[0]={0x40,ItemId(control[record+5])};
            unit.inventory[1]={0x40,ItemId(control[record+6])};
        }else{
            unit.inventory[0]={0x40,ItemId(control[record+6])};
            unit.inventory[1]={0x80,ItemId(inherited)};
        }
        for(unsigned slot=2;slot<8;++slot){const auto item=control[record+5+slot];
            unit.inventory[slot]={std::uint8_t(item==255?0x80:0),ItemId(item)};}
        unit.dead=false;unit.acted=false;unit.retired=false;
        unit.facing=0;unit.experience=unit.camp==Camp::Friend?0:255;unit.status.fill(0);
        extensions[address+4]=0;extensions[address+5]=0;extensions[address+9]=0;
        for(unsigned offset=0x34;offset<=0x36;++offset)extensions[address+offset]=control[record+0x11+offset-0x34];
        extensions[address+0x3d]=control[record+2];extensions[address+0x31]=control[record+22];
        extensions[address+0x32]=control[record+23];extensions[address+0x33]=control[record+24];
        unit.aiMode=control[record+0x11]&15;
        unit.unrestrictedProgression=game_->IsEasy() && unit.camp==Camp::Friend;
        game_->Recalculate(unit);
    }
    return Yes();
}
CommandResult SourceRuntimeContext::ConstructSourceRosterRecord(Unit prototype,std::span<const std::uint8_t> raw26,
    std::uint8_t cacheSlot,std::span<const std::uint8_t> allocation80,std::span<const std::uint8_t> known80,
    std::vector<std::uint8_t>& bytes80,std::vector<std::uint8_t>& mask80) const{
    if(!game_ || raw26.size()!=26 || allocation80.size()!=80 || known80.size()!=80 ||
        std::any_of(known80.begin(),known80.end(),[](std::uint8_t value){return value>1;}))
        return No("Source E398 requires a configured rules owner, exact26-byte row and80-byte allocation with known mask");
    // The caller supplies the actual original named/monster table projection,
    // destination cell and E761 result. Only local copies are constructed here.
    prototype.slot=RuntimeSlot(0);prototype.sourceRecord=RosterRecordIndex(0);
    std::vector<std::uint8_t> control(0x83+26,0);
    std::copy(raw26.begin(),raw26.end(),control.begin()+0x83);
    std::map<std::uint32_t,std::uint8_t> extensions;
    for(unsigned at=0;at<80;++at)if(known80[at])extensions[UnitBuffer+at]=allocation80[at];
    const auto prepared=PrepareSourceRosterUnits(std::span<Unit>(&prototype,1),control,extensions);
    if(!prepared.ok)return prepared;
    extensions[UnitBuffer+2]=cacheSlot;
    std::vector<std::uint8_t> bytes(allocation80.begin(),allocation80.end()),mask(80,0);
    for(unsigned at=0;at<80;++at){std::uint8_t value=0;
        const auto extension=extensions.find(UnitBuffer+at);
        if(ProjectTypedSourceUnit(prototype,at,0,value)){bytes[at]=value;mask[at]=1;}
        else if(extension!=extensions.end()){bytes[at]=extension->second;mask[at]=1;}}
    bytes80=std::move(bytes);mask80=std::move(mask);return Yes();
}
CommandResult SourceRuntimeContext::ActivateSourceGroup(int group,std::span<const Unit> prototypes){
    if(!game_ || !state_.usesCoreUnits || !state_.field.Valid())return No("Source E296 requires the current tactical owner");
    std::uint32_t physical=0;
    const bool bound=state_.partyAllocationBound && ReadGlobal(0x3a45,4,physical).ok && physical && physical!=UnitBuffer;
    if(!bound && prototypes.empty())return game_->ActivateSourceGroup(group);
    if(!bound)return No("Actual E296 prototypes require the current bound1E00 allocation");
    std::uint32_t width=0,height=0,direct=0;
    if(!ReadGlobal(0x3ac1,4,width).ok || !ReadGlobal(0x3ac5,4,height).ok || !ReadGlobal(0x3afa,1,direct).ok ||
        !width || !height || state_.cells.size()!=4+4*std::uint64_t(width)*height ||
        state_.control.size()<0x83 || state_.control.size()<0x83+26*std::size_t(state_.control[2]))
        return No("Source E398 insertion requires its current source dimensions, cell scratch, control and3AFA");
    std::vector<Unit> fallback;
    if(prototypes.empty()){
        const auto* chapter=game_->FindChapter(game_->state_.chapter);if(!chapter)return No("Source E296 has no chapter prototype binding");
        for(const auto& spawn:chapter->spawns)fallback.push_back(spawn.unit);
        prototypes=fallback;
    }
    // Construct into local owners so an unknown inherited byte/position never
    // partially changes the live source allocation or gameplay state.
    auto units=game_->state_.units;auto extensions=state_.unitExtensions;auto cells=state_.cells;
    auto activated=game_->state_.activatedSpawns;const auto first=units.size();
    for(std::size_t slot=0;slot<units.size();++slot)if(units[slot].slot.value!=static_cast<int>(slot))
        return No("Source E398 count must address consecutive original80-byte records");
    for(unsigned record=0;record<state_.control[2];++record){
        const auto at=0x83+26*record;if(state_.control[at+21]!=group)continue;
        if(units.size()>=96)return No("Source E398 append leaves its current1E00 allocation");
        const auto prototype=std::find_if(prototypes.begin(),prototypes.end(),[&](const Unit& unit){return unit.sourceRecord.value==static_cast<int>(record);});
        if(prototype==prototypes.end())return No("Current source E398 row has no original named/monster prototype");
        Unit unit=*prototype;unit.slot=RuntimeSlot(static_cast<int>(units.size()));
        if(unit.cell.x<0 || unit.cell.x>255 || unit.cell.y<0 || unit.cell.y>255)
            return No("Source insertion requires the original positions bytes");
        // 11D15(0)+(1) tests the raw dead bit, not HP or typed Alive().
        // Its adjacent0x80 marks do not exclude a candidate and are cleared by
        // the following4B694. Existing0x40 scratch still excludes a cell.
        for(const auto& current:units)if(!current.dead){
            const auto index=std::int64_t(current.cell.y)*width+current.cell.x;
            if(index>=0 && static_cast<std::uint64_t>(index)<std::uint64_t(width)*height)
                cells[6+4*static_cast<std::size_t>(index)]|=0x40;
        }
        if(!direct){
            int best=255;std::optional<Cell> chosen;
            for(std::uint32_t y=0;y<height;++y)for(std::uint32_t x=0;x<width;++x){
                if(cells[6+4*(std::size_t(y)*width+x)]&0x40)continue;
                const int distance=std::abs(static_cast<int>(x)-unit.cell.x)+std::abs(static_cast<int>(y)-unit.cell.y);
                if(distance<=best){best=distance;chosen=Cell{static_cast<int>(x),static_cast<int>(y)};}
            }
            if(!chosen)return No("Original E398 insertion coordinates remain unknown: no eligible cell within255");
            unit.cell=*chosen;
        }
        ClearFieldScratch(cells);
        const auto prepared=PrepareSourceRosterUnits(std::span<Unit>(&unit,1),state_.control,extensions);
        if(!prepared.ok)return prepared;
        units.push_back(std::move(unit));activated.push_back(RosterRecordIndex(static_cast<int>(record)));
    }
    game_->state_.units=std::move(units);game_->state_.activatedSpawns=std::move(activated);
    state_.unitExtensions=std::move(extensions);state_.cells=std::move(cells);
    for(std::size_t slot=first;slot<game_->state_.units.size();++slot){const auto& unit=game_->state_.units[slot];
        game_->Emit({EventKind::Spawned,unit.slot,{},unit.cell});}
    return Yes();
}
CommandResult SourceRuntimeContext::BuildSourceParty(MapId map,const std::vector<Cell>& starts,std::vector<Unit>& units,
    std::map<std::uint32_t,std::uint8_t>& extensions)const{
    if(!game_ || starts.size()>96 || std::any_of(starts.begin(),starts.end(),[](Cell cell){return cell.x<0 || cell.x>255 || cell.y<0 || cell.y>255;}))
        return No("Invalid original party deployment binding");
    units.clear(); // incoming extensions may own the actual new1E00 payload
    for(const auto& [address,byte]:state_.unitExtensions)
        if(Within(address,1,PartyBuffer,0x1e00))extensions.emplace(address,byte);
    std::size_t memberIndex=0,positionIndex=0;
    for(std::size_t slot=0;slot<starts.size();++slot){
        bool present=memberIndex<game_->State().party.size();
        if(present && map.value<13 && slot==6){
            std::uint8_t identity=0;
            if(!ReadUnitByte(true,static_cast<std::uint32_t>(memberIndex),8,identity))return No("Source slot6 deployment identity is unbound");
            present=identity==2; // E229..E25F: vacancy consumes neither party nor source position
        }
        const auto address=UnitBuffer+static_cast<std::uint32_t>(slot)*80;
        // The entire source80-byte memcpy/memset replaces the previous payload,
        // including unknown source bytes; old allocation data cannot fill holes.
        for(unsigned offset=0;offset<80;++offset)extensions.erase(address+offset);
        Unit unit;
        if(present){
            unit=game_->State().party[memberIndex];
            for(unsigned offset=0;offset<80;++offset){std::uint8_t byte=0;
                if(ReadUnitByte(true,static_cast<std::uint32_t>(memberIndex),offset,byte))extensions.emplace(address+offset,byte);}
            // The source copies all80 bytes, including a dead member. Only the
            // documented DFD5 initialization writes below replace those bytes.
            unit.sourceRecord={};unit.slot=RuntimeSlot(static_cast<int>(slot));unit.cell=starts[positionIndex++];
            unit.camp=Camp::Friend;unit.facing=0;unit.status.fill(0);unit.retired=false;
            unit.dropItem={};unit.dropGold=0;unit.deathEvent=-1;
            extensions.erase(address+2); // E761 returns a newly allocated sprite-cache index; host binds it
            extensions[address+3]=0;extensions[address+4]=0;extensions[address+0x31]=255;
            unit.unrestrictedProgression=game_->IsEasy() && unit.camp==Camp::Friend;
        game_->Recalculate(unit);++memberIndex;
        }else{
            // E253 memset80 followed by flags=1. Zero-level/zero-HP vacancies
            // remain dead source records, not invented living party members.
            unit.slot=RuntimeSlot(static_cast<int>(slot));unit.form=ResourceIndex(0);unit.sourceIdentityByte8=0;
            unit.camp=Camp::Enemy;unit.level=unit.job=unit.move=unit.hp=unit.maxHp=unit.expPerLevel=0;unit.dead=true;
            for(auto& item:unit.inventory){item.flags=0;item.item=ItemId(0);}
            for(unsigned offset=0;offset<80;++offset)extensions[address+offset]=offset==5?1:0;
        }
        units.push_back(std::move(unit));
    }
    return Yes();
}
CommandResult SourceRuntimeContext::ReloadField(MapId map,bool usesCoreUnits,std::span<const std::uint8_t> allocation,std::span<const std::uint8_t> known){
    if(!game_ || game_->HasPendingAction() || state_.sourceBattle || state_.cinematicBattle || state_.aiContinuation || NativeContinuationPending())return No("Source reload requires an idle rules owner");
    const auto found=std::find_if(data_.fields.begin(),data_.fields.end(),[&](const SourceFieldData& f){return f.map==map;});
    if(found==data_.fields.end())return No("Source field data is absent");
    std::vector<Unit> party;std::map<std::uint32_t,std::uint8_t> extensions;
    if(!usesCoreUnits && (!allocation.empty() || !known.empty()))return No("Scene unit allocations are source-host owned");
    const auto seeded=SeedSourceFieldAllocation(allocation,known,extensions);if(!seeded.ok)return seeded;
    if(usesCoreUnits){
        const auto chapter=std::find_if(game_->Data().chapters.begin(),game_->Data().chapters.end(),[&](const Chapter& c){return c.map==map;});
        if(chapter==game_->Data().chapters.end())return No("Source gameplay field has no chapter binding");
        const auto fieldMap=std::find_if(game_->Data().maps.begin(),game_->Data().maps.end(),[&](const Map& m){return m.id==map;});
        const auto& starts=fieldMap!=game_->Data().maps.end() && !fieldMap->sourcePlayerStarts.empty()?fieldMap->sourcePlayerStarts:chapter->playerStarts;
        if(starts.size()!=found->control[1] || chapter->playerStarts.size()!=starts.size())return No("Source party slots do not match the original field control");
        const auto deployed=BuildSourceParty(map,starts,party,extensions);if(!deployed.ok)return deployed;
        // EC4E is the source checkpoint producer. Do not copy old active units
        // back over that party checkpoint when the next field is materialized.
        std::optional<GameState> before;if(!allocation.empty())before=game_->state_;
        game_->state_.units.clear();
        const auto loaded=game_->LoadChapter(chapter->id,true,false);
        if(!loaded.ok){if(before)game_->state_=std::move(*before);return loaded;}
        for(std::size_t slot=0;slot<party.size();++slot)game_->state_.units[slot]=std::move(party[slot]);
        if(before){
            // DFD5 reserves/copies party records first. The source host performs
            // their real E761 cache/file calls before E286 invokes E296(0).
            game_->state_.units.resize(party.size());game_->state_.activatedSpawns.clear();
        }
    }else{
        for(const auto& [address,byte]:state_.unitExtensions)
            if(Within(address,1,PartyBuffer,0x1e00))extensions.emplace(address,byte);
    }
    state_.field=state_.cellResourceMap=state_.shapeResourceMap=map;state_.usesCoreUnits=usesCoreUnits;state_.control=found->control;
    state_.cells=found->cells;state_.shapeControls=found->shapeControls;state_.flags.fill(0);state_.unitExtensions=std::move(extensions);
    ClearFieldScratch(state_.cells); // originalDFD5:E0C2 invokes4B694 on freshly loaded raw cells
    BindGlobal(0x3c03,4,map.value);BindGlobal(0x3a45,4,UnitBuffer);BindGlobal(0x3bf7,4,PartyBuffer);
    BindGlobal(0x3a55,4,ControlBuffer);BindGlobal(0x3ad5,4,FlagBuffer);
    if(!state_.cells.empty())BindGlobal(0x3a51,4,CellBuffer);
    if(!state_.shapeControls.empty())BindGlobal(0x3a69,4,ShapeBuffer);
    BindGlobal(0x3ac1,4,found->width);BindGlobal(0x3ac5,4,found->height);
    BindGlobal(0x3be7,4,state_.control[1]);BindGlobal(0x3be3,4,state_.control[2]);
    BindGlobal(0x3beb,4,usesCoreUnits?static_cast<std::uint32_t>(game_->State().units.size()):state_.control[1]);
    BindGlobal(0x3bfb,4,static_cast<std::uint32_t>(game_->State().party.size()));
    BindGlobal(0x1a83,4,1);BindGlobal(0x3ecc,4,0);BindGlobal(0x3bef,4,1);BindGlobal(0x1a8f,4,255);
    for(auto address:{0x3aa9u,0x3aadu,0x3ab1u,0x3ab5u,0x3ab9u,0x3abdu})BindGlobal(address,4,0);
    state_.phaseEventCursor=16;state_.aiPass=0;state_.aiArrival.reset();state_.march.reset();state_.aiContinuation.reset();++fieldRevision_;return Yes();
}

CommandResult SourceRuntimeContext::BindFieldIconCacheSlot(RuntimeSlot slot,std::uint8_t cacheSlot){
    if(!game_ || !state_.usesCoreUnits || !game_->FindUnit(slot))return No("Source icon cache binding requires an existing active-unit slot");
    state_.unitExtensions[UnitBuffer+static_cast<std::uint32_t>(slot.value)*80+2]=cacheSlot;return Yes();
}
CommandResult SourceRuntimeContext::LoadEndingField(std::span<const std::uint8_t> allocation,std::span<const std::uint8_t> known){
    if(!game_ || !state_.active || state_.active->kind!=SourceDispatchKind::Outro || game_->HasPendingAction() ||
        state_.sourceBattle || state_.cinematicBattle || state_.aiContinuation || state_.pendingTreasure || state_.pendingGateCaller)
        return No("Original DFD5(30) requires its active ending caller with no unfinished action");
    std::uint32_t sourceMap=0;
    if(!ReadGlobal(0x3c03,4,sourceMap).ok ||
        !((state_.active->chapter==ChapterId(30) && sourceMap==30 && game_->State().map==MapId(29)) ||
          (state_.active->chapter==ChapterId(27) && sourceMap==26 && game_->State().map==MapId(26))))
        return No("Ending DFD5 requires the original A26/source26 or A29/source30 caller");
    const auto field=std::find_if(data_.fields.begin(),data_.fields.end(),[](const SourceFieldData& f){return f.map==MapId(30);});
    const auto map=std::find_if(game_->Data().maps.begin(),game_->Data().maps.end(),[](const Map& m){return m.id==MapId(30);});
    if(field==data_.fields.end() || map==game_->Data().maps.end() || map->sourcePlayerStarts.size()!=field->control[1] ||
        field->cells.size()!=4+4*std::size_t(field->width)*field->height || field->shapeControls.empty() ||
        field->control.size()<0x83+26*std::size_t(field->control[2]))return No("Original ending field and party positions are absent or malformed");
    // The same-source map30 has one regular record, group255. E296(0)
    // therefore appends no record, including A26: its reloaded map26 position
    // block is never consumed by E398. Preserve source3C03 instead of forcing30.
    for(unsigned record=0;record<field->control[2];++record)
        if(field->control[0x83+26*record+21]==0)return No("Ending group0 requires an explicit source unit constructor binding");
    std::vector<Unit> units;std::map<std::uint32_t,std::uint8_t> extensions;
    const auto seeded=SeedSourceFieldAllocation(allocation,known,extensions);if(!seeded.ok)return seeded;
    const auto deployed=BuildSourceParty(MapId(30),map->sourcePlayerStarts,units,extensions);if(!deployed.ok)return deployed;
    game_->state_.units=std::move(units);game_->state_.activatedSpawns.clear();
    // A completed native receipt refers to the freed old runtime array. It is
    // execution bookkeeping, not an original DOS global or suspended action.
    game_->state_.pending={};game_->state_.movePreview={};
    state_.field=state_.cellResourceMap=state_.shapeResourceMap=MapId(30);state_.usesCoreUnits=true;
    state_.control=field->control;state_.cells=field->cells;state_.shapeControls=field->shapeControls;
    state_.unitExtensions=std::move(extensions);ClearFieldScratch(state_.cells);
    BindGlobal(0x3a45,4,UnitBuffer);BindGlobal(0x3a55,4,ControlBuffer);BindGlobal(0x3a51,4,CellBuffer);BindGlobal(0x3a69,4,ShapeBuffer);
    BindGlobal(0x3a59,4,0);BindGlobal(0x3bdf,4,0);BindGlobal(0x3ac1,4,field->width);BindGlobal(0x3ac5,4,field->height);
    BindGlobal(0x3be7,4,field->control[1]);BindGlobal(0x3be3,4,field->control[2]);BindGlobal(0x3beb,4,static_cast<std::uint32_t>(game_->State().units.size()));
    state_.phaseEventCursor=16;state_.aiPass=0;state_.aiArrival.reset();state_.march.reset();
    ++game_->state_.revision;++fieldRevision_;return Yes();
}


CommandResult SourceRuntimeContext::ReplaceFieldCells(MapId resourceMap){
    if(!game_ || !state_.active || !state_.field.Valid() || state_.sourceBattle || state_.cinematicBattle || game_->HasPendingAction())
        return No("Source field resource replacement requires an active script with no unfinished battle/action");
    const auto found=std::find_if(data_.fields.begin(),data_.fields.end(),[&](const SourceFieldData& field){return field.map==resourceMap;});
    if(found==data_.fields.end() || found->cells.size()!=4+4*std::size_t(found->width)*found->height)
        return No("Original replacement field cells are absent or malformed");
    state_.cells=found->cells;state_.cellResourceMap=resourceMap;BindGlobal(0x3a51,4,CellBuffer);
    // A22:22193 replaces only3A51. Source3AC1/3AC5 keep the original field
    // dimensions; the later4B694 caller clears scratch using the new header.
    ++fieldRevision_;return Yes();
}
CommandResult SourceRuntimeContext::ReplaceShapeControls(MapId resourceMap){
    if(!game_ || !state_.active || !state_.field.Valid() || state_.sourceBattle || state_.cinematicBattle || game_->HasPendingAction())
        return No("Source shape resource replacement requires an active script with no unfinished battle/action");
    const auto found=std::find_if(data_.fields.begin(),data_.fields.end(),[&](const SourceFieldData& field){return field.map==resourceMap;});
    if(found==data_.fields.end() || found->shapeControls.empty() || found->shapeControls.size()%4)
        return No("Original replacement shape controls are absent or malformed");
    state_.shapeControls=found->shapeControls;state_.shapeResourceMap=resourceMap;BindGlobal(0x3a69,4,ShapeBuffer);
    ++fieldRevision_;return Yes();
}

CommandResult SourceRuntimeContext::BeginDispatch(const SourceDispatchRequest& request,SourceDispatch& dispatch){
    if(!game_ || state_.active || state_.aiContinuation || NativeContinuationPending())return No("Source dispatcher is unavailable or has an unfinished actor/script");
    if(state_.awaitingInterchapterMenu || state_.campaignEnded)return No("Source caller is waiting for its interchapter menu or has ended");
    if(state_.pendingGateCaller && request.kind!=SourceDispatchKind::Event)return No("Finish the source C caller before another dispatch family");
    if(request.chapter.value<1 || request.chapter.value>30)return No("Source chapter index is outside the 30-entry table");
    if(request.kind>SourceDispatchKind::Outro)return No("Unknown source dispatch family");
    if(request.directTreasure && (request.kind!=SourceDispatchKind::Event || !state_.pendingTreasure ||
        state_.pendingTreasure->stage!=SourceTreasureStage::Script || state_.pendingTreasure->content!=request.event ||
        state_.pendingTreasure->actor!=request.actor))return No("Direct treasure D has no matching suspended Wait");
    if(state_.pendingTreasure && !request.directTreasure)return No("Finish the source treasure caller before another dispatch");
    if(request.kind==SourceDispatchKind::Event && (request.event<0 || request.event>=90 || !request.actor.Valid()))return No("Invalid D-table source argument");
    if(request.kind==SourceDispatchKind::Gate && (!state_.usesCoreUnits || state_.field!=game_->State().map || game_->HasPendingAction()))
        return No("Gate needs the active gameplay field after all action steps");
    if(state_.pendingDispatch){const auto& next=*state_.pendingDispatch;
        if(next.kind!=request.kind || next.chapter!=request.chapter || next.event!=request.event || next.actor!=request.actor || next.deferGateOutcome!=request.deferGateOutcome || next.directTreasure!=request.directTreasure)return No("Source caller requires its pending dispatch first");}
    dispatch={};dispatch.request=request;dispatch.registers=state_.callerRegisters;
    const auto chapter=static_cast<std::size_t>(request.chapter.value-1);
    switch(request.kind){
    case SourceDispatchKind::Intro:dispatch.entry=data_.introEntries[chapter];BindGlobal(0x3c03,4,static_cast<std::uint32_t>(chapter));break;
    case SourceDispatchKind::Outro:dispatch.entry=data_.outroEntries[chapter];break;
    case SourceDispatchKind::Gate:dispatch.entry=data_.gateEntries[chapter];dispatch.arguments.push_back(request.actor.value);BindGlobal(0x3beb,4,static_cast<std::uint32_t>(game_->State().units.size()));BindGlobal(0x3bef,4,game_->State().turn);break;
    case SourceDispatchKind::Event:dispatch.entry=data_.eventEntries[request.event];dispatch.arguments.push_back(request.actor.value);if(!request.directTreasure)BindGlobal(0x1a8f,4,request.event);break;
    }
    state_.pendingDispatch.reset();state_.active=request;return Yes();
}
CommandResult SourceRuntimeContext::CompleteDispatch(const VmState& vm,SourceDispatchCompletion& completion){
    if(!game_ || !state_.active || state_.sourceBattle || state_.cinematicBattle)return No("No source dispatch is ready to complete");
    if(!vm.halted || vm.yielded || vm.faulted)return No("Source dispatch has not returned normally");
    completion={};const auto request=*state_.active;
    state_.callerRegisters.values=vm.registers;state_.callerRegisters.dsBase=vm.dsBase;state_.callerRegisters.esBase=vm.esBase;state_.callerRegisters.ssBase=vm.ssBase;
    std::uint32_t outcome=0,map=0;
    if(!ReadGlobal(0x3c03,4,map).ok)return No("Source dispatch returned without its map global");
    if(request.kind==SourceDispatchKind::Gate){
        if(!ReadGlobal(0x3ecc,4,outcome).ok || outcome>2)return No("Gate returned an unknown source outcome");
        if(request.deferGateOutcome){state_.pendingGateCaller=request;completion.requiresCallerCompletion=true;}
        else {
            if(outcome==1)completion.outcome=BattleOutcome::Defeat;
            if(outcome==2){completion.outcome=BattleOutcome::Victory;completion.next=SourceDispatchRequest{SourceDispatchKind::Outro,request.chapter,-1,RuntimeSlot(0)};}
            if(outcome){const auto applied=game_->ResolveStoryOutcome(completion.outcome);if(!applied.ok)return applied;}
        }
    }else if(request.kind==SourceDispatchKind::Intro){
        if(map>=30 || state_.field.value!=static_cast<int>(map) || !state_.usesCoreUnits)return No("Intro returned without its gameplay field");
        BindGlobal(0x3ecc,4,0);BindGlobal(0x1aac,1,1);completion.battleReady=true;
    }else if(request.kind==SourceDispatchKind::Outro){
        // Actual A handlers own index changes, including map30 ending reload.
        if((map==30 && request.chapter==ChapterId(30)) || (map==26 && request.chapter==ChapterId(27)))
            return No("Original ending caller reaches a terminal self-loop, not RET; use CompleteEndingTerminal");
        if(map<30){completion.next=SourceDispatchRequest{SourceDispatchKind::Intro,ChapterId(static_cast<int>(map)+1),-1,RuntimeSlot(0)};completion.requiresInterchapterMenu=true;}
        else return No("Outro returned an unbound next chapter index");
    }else if(!request.directTreasure)BindGlobal(0x1a8f,4,255);
    state_.active.reset();state_.pendingDispatch=completion.next;state_.awaitingInterchapterMenu=completion.requiresInterchapterMenu;state_.campaignEnded=completion.campaignEnded;
    if(request.directTreasure)return FinishTreasure();return Yes();
}
CommandResult SourceRuntimeContext::CompleteEndingTerminal(const VmState& vm,SourceDispatchCompletion& completion){
    if(!game_ || !state_.active || state_.active->kind!=SourceDispatchKind::Outro || !state_.usesCoreUnits ||
        state_.field!=MapId(30) || state_.cellResourceMap!=MapId(30) || state_.shapeResourceMap!=MapId(30) ||
        state_.sourceBattle || state_.cinematicBattle || state_.aiContinuation || state_.aiArrival || state_.march ||
        state_.pendingTreasure || state_.pendingGateCaller || state_.pendingDispatch || state_.awaitingInterchapterMenu ||
        state_.campaignEnded || game_->State().pending.command!=CommandKind::None || game_->State().movePreview.active ||
        game_->State().sourcePhaseStage!=SourcePhaseStage::None || vm.halted || vm.yielded || vm.faulted ||
        vm.returnAddresses.size()!=1 || vm.returnAddresses.front()!=0xffffffffu || vm.pendingCall.address)
        return No("Original ending terminal has unfinished source work or no live outer frame");
    std::uint32_t map=0;if(!ReadGlobal(0x3c03,4,map).ok)return No("Ending source chapter byte is unbound");
    const auto chapter=state_.active->chapter;
    const bool alternate=chapter==ChapterId(27) && map==26 && vm.pc==0x22baau && game_->State().map==MapId(26);
    const bool normal=chapter==ChapterId(30) && map==30 && vm.pc==0x230bdu && game_->State().map==MapId(29);
    if((!alternate && !normal) || game_->State().chapter!=chapter)return No("VM has not reached this original ending's exact terminal loop");
    // These source PCs each contain EB FE. The source never unwinds its A frame.
    // Mark host dispatch completion without modifying VM registers, stack or PC.
    state_.callerRegisters.values=vm.registers;state_.callerRegisters.dsBase=vm.dsBase;
    state_.callerRegisters.esBase=vm.esBase;state_.callerRegisters.ssBase=vm.ssBase;
    state_.active.reset();state_.campaignEnded=true;completion={};completion.campaignEnded=true;return Yes();
}
CommandResult SourceRuntimeContext::CompleteCallerBoundary(SourceDispatchCompletion& completion){
    if(!game_ || state_.active || !state_.pendingGateCaller || game_->HasPendingAction() ||
        game_->State().sourcePhaseStage!=SourcePhaseStage::None)return No("Source C caller has unfinished action, D, or phase work");
    std::uint32_t outcome=0;
    if(!ReadGlobal(0x3ecc,4,outcome).ok || outcome>2)return No("Source caller returned an unknown outcome");
    completion={};
    if(outcome==1)completion.outcome=BattleOutcome::Defeat;
    if(outcome==2){completion.outcome=BattleOutcome::Victory;completion.next=SourceDispatchRequest{SourceDispatchKind::Outro,state_.pendingGateCaller->chapter,-1,RuntimeSlot(0)};}
    if(outcome){const auto result=game_->ResolveStoryOutcome(completion.outcome);if(!result.ok)return result;}
    state_.pendingGateCaller.reset();state_.pendingDispatch=completion.next;return Yes();
}
CommandResult SourceRuntimeContext::ResumeInterchapterDispatch(SourceDispatchRequest& request){
    if(state_.active || NativeContinuationPending() || !state_.awaitingInterchapterMenu || !state_.pendingDispatch || state_.pendingDispatch->kind!=SourceDispatchKind::Intro)
        return No("No source intro is waiting after an interchapter menu");
    request=*state_.pendingDispatch;state_.awaitingInterchapterMenu=false;return Yes();
}
CommandResult SourceRuntimeContext::PartyCommandUnit(PartyIndex index,Unit*& unit){
    unit=nullptr;
    if(!game_ || state_.active || NativeContinuationPending() || !state_.awaitingInterchapterMenu || game_->HasPendingAction())return No("Party command requires the source interchapter menu");
    if(index.value<0 || static_cast<std::size_t>(index.value)>=game_->State().party.size())return No("Invalid persistent party index");
    unit=&game_->state_.party[static_cast<std::size_t>(index.value)];return Yes();
}
CommandResult SourceRuntimeContext::BuyParty(PartyIndex member,ItemId id){
    Unit* unit=nullptr;if(auto result=PartyCommandUnit(member,unit);!result.ok)return result;
    const auto* item=game_->FindItem(id);
    if(!item || (IsEasyPill(id.value) && !game_->IsEasy()) || item->price<0 || game_->state_.gold<item->price)return No("Item unavailable or insufficient gold");
    if(item->type>=1 && item->type<=31){
        if(unit->job<0 || unit->job>=29)return No("Unbound source equipment class");
        const auto& types=game_->Data().equipTypes[unit->job];
        if(std::find(types.begin(),types.end(),item->type)==types.end())return No("Class cannot buy this equipment");
    }
    if(game_->AddItem(*unit,id)<0)return No("Persistent party inventory is full");
    game_->state_.gold-=item->price;++game_->state_.revision;return Yes();
}
CommandResult SourceRuntimeContext::SellParty(PartyIndex member,int index){
    Unit* unit=nullptr;if(auto result=PartyCommandUnit(member,unit);!result.ok)return result;
    if(index<0 || index>=8 || unit->inventory[index].Empty())return No("Invalid persistent inventory slot");
    const auto* item=game_->FindItem(unit->inventory[index].item);if(!item || item->price<0)return No("Unbound source item price");
    const int price=static_cast<int>((static_cast<std::int64_t>(item->price)*3)/4); // 26581..26599
    game_->RemoveItem(*unit,index);game_->state_.gold+=price;game_->Recalculate(*unit);++game_->state_.revision;return Yes();
}
CommandResult SourceRuntimeContext::EquipParty(PartyIndex member,int index){
    Unit* unit=nullptr;if(auto result=PartyCommandUnit(member,unit);!result.ok)return result;
    if(index<0 || index>=8 || unit->inventory[index].Empty())return No("Invalid persistent inventory slot");
    const auto* item=game_->FindItem(unit->inventory[index].item);
    if(!item || item->type<1 || item->type>31 || unit->job<0 || unit->job>=29)return No("Item cannot be equipped");
    if(!game_->CanEquip(*unit,item->id))return No("Class cannot equip this item type");
    for(auto& slot:unit->inventory)if(slot.Equipped() && (slot.item.value<128)==(item->id.value<128))slot.flags=0;
    unit->inventory[index].flags=0x40;game_->Recalculate(*unit);++game_->state_.revision;return Yes();
}
CommandResult SourceRuntimeContext::GivePartyItem(PartyIndex from,int index,PartyIndex to,int exchange){
    Unit* src=nullptr;Unit* dst=nullptr;
    if(auto result=PartyCommandUnit(from,src);!result.ok)return result;if(auto result=PartyCommandUnit(to,dst);!result.ok)return result;
    if(src==dst || index<0 || index>=8 || src->inventory[index].Empty())return No("Invalid persistent item transfer");
    const auto item=src->inventory[index].item;
    const bool space=std::any_of(dst->inventory.begin(),dst->inventory.end(),[](const InventorySlot& s){return s.Empty();});
    if(space){game_->AddItem(*dst,item);game_->RemoveItem(*src,index);}
    else {
        if(exchange<0 || exchange>=8 || dst->inventory[exchange].Empty())return No("Recipient inventory full; choose a source exchange slot");
        const auto returned=dst->inventory[exchange].item;
        game_->RemoveItem(*dst,exchange);game_->AddItem(*dst,item);game_->RemoveItem(*src,index);game_->AddItem(*src,returned);
    }
    game_->Recalculate(*src);game_->Recalculate(*dst);++game_->state_.revision;return Yes();
}
CommandResult SourceRuntimeContext::ReorderParty(const std::vector<PartyIndex>& order){
    if(!game_ || state_.active || NativeContinuationPending() || !state_.awaitingInterchapterMenu || game_->HasPendingAction())return No("Deployment order requires the source interchapter menu");
    if(order.size()!=game_->State().party.size())return No("Source deployment order must retain every persistent party record");
    std::vector<bool> used(order.size(),false);std::vector<Unit> reordered;reordered.reserve(order.size());
    for(auto index:order){if(index.value<0 || static_cast<std::size_t>(index.value)>=order.size() || used[index.value])return No("Invalid or duplicate party deployment index");
        used[index.value]=true;reordered.push_back(game_->State().party[index.value]);}
    // Reorder the same80B source records as their typed members. Keep unused
    // allocation bytes in place: a later E9ED still inherits that live tail.
    auto extensions=state_.unitExtensions;
    for(std::size_t slot=0;slot<order.size();++slot)for(unsigned offset=0;offset<80;++offset){
        const auto destination=PartyBuffer+static_cast<std::uint32_t>(slot)*80+offset;std::uint8_t byte=0;
        if(ReadUnitByte(true,static_cast<std::uint32_t>(order[slot].value),offset,byte))extensions[destination]=byte;
        else extensions.erase(destination);
    }
    game_->state_.party=std::move(reordered);state_.unitExtensions=std::move(extensions);++game_->state_.revision;return Yes();
}
CommandResult SourceRuntimeContext::PartyRevivalCost(PartyIndex member,int& cost) const {
    cost=0;if(!game_ || member.value<0 || static_cast<std::size_t>(member.value)>=game_->State().party.size())return No("Invalid persistent party index");
    const auto& unit=game_->State().party[member.value];
    if(unit.job<0 || static_cast<std::size_t>(unit.job)>=data_.revivalCoefficients.size())return No("Source revival price coefficient is not bound");
    const auto price=static_cast<std::int64_t>(data_.revivalCoefficients[unit.job])*unit.level;
    if(price<0 || price>0x7fffffff)return No("Source revival price is outside supported cash domain");
    cost=static_cast<int>(price);return Yes();
}
CommandResult SourceRuntimeContext::BeginPartyRevival(PartyIndex member){
    Unit* unit=nullptr;if(auto result=PartyCommandUnit(member,unit);!result.ok)return result;
    if(!unit->dead)return No("Party member is already alive");
    int cost=0;if(auto result=PartyRevivalCost(member,cost);!result.ok)return result;
    if(game_->state_.gold<cost)return No("Insufficient gold for source revival");
    SourcePartyRevivalState revival;revival.member=member;revival.cost=cost;revival.goldBefore=game_->state_.gold;
    game_->state_.gold-=cost;revival.goldAfter=game_->state_.gold;state_.pendingPartyRevival=revival;
    ++game_->state_.revision;return Yes(); //24314 precedes every cash-scroll wait and both unit writes
}
CommandResult SourceRuntimeContext::CompletePartyRevival(){
    if(!game_ || !state_.pendingPartyRevival || state_.active || !state_.awaitingInterchapterMenu || game_->HasPendingAction())
        return No("No paid original party revival is awaiting cash-scroll return");
    const auto revival=*state_.pendingPartyRevival;
    if(revival.member.value<0 || static_cast<std::size_t>(revival.member.value)>=game_->state_.party.size() || game_->state_.gold!=revival.goldAfter)
        return No("Pending source revival party/cash state changed");
    const auto& unit=game_->state_.party[revival.member.value];if(!unit.dead)return No("Pending source revival unit is already alive");
    const auto member=static_cast<std::uint32_t>(revival.member.value);const auto hp=unit.maxHp;
    if(!WriteUnitBytes(true,member,5,1,0) || !WriteUnitBytes(true,member,0x40,2,hp))return No("Original revival unit writes are unavailable");
    if(game_->IsEasy())WriteProgressionNumber(PartyBuffer+member*80+0x40,2,hp);
    state_.pendingPartyRevival.reset();return Yes(); //27D5F complete flags0,27D67 HP=maxHP; no MP write
}
CommandResult SourceRuntimeContext::ReviveParty(PartyIndex member){
    const auto begun=BeginPartyRevival(member);return begun.ok?CompletePartyRevival():begun;
}

CommandResult SourceRuntimeContext::PartyPromotionTarget(PartyIndex member,ResourceIndex& target)const{
    target={};if(!game_ || member.value<0 || static_cast<std::size_t>(member.value)>=game_->State().party.size())return No("Invalid persistent party index");
    const auto& unit=game_->State().party[member.value];const int form=unit.form.value;
    if(unit.level<20 || form<0 || form>=18 || form==7)return No("Party member is outside the source promotion conditions");
    if(static_cast<std::size_t>(form)>=data_.specialPromotionItems.size())return No("Source special-promotion item table is not bound");
    const auto owns=[&](ItemId id){return id.Valid() && id.value!=255 && std::any_of(unit.inventory.begin(),unit.inventory.end(),[&](const InventorySlot& s){return !s.Empty() && s.item==id;});};
    target=ResourceIndex(form+(owns(data_.specialPromotionItems[form])?50:32));
    if(form==9 && owns(ItemId(90)))target=ResourceIndex(52);
    if(std::none_of(data_.promotionForms.begin(),data_.promotionForms.end(),[&](const SourcePromotionForm& f){return f.form==target;}))return No("Source promotion form/job/growth is not bound");
    return Yes();
}
CommandResult SourceRuntimeContext::BeginSourceBattle(RuntimeSlot attacker,RuntimeSlot defender,int sourceMode){
    if(!game_ || (!state_.active && game_->State().pending.cleanup.stage!=PhysicalCleanupStage::AwaitingRewards) ||
       state_.sourceBattle || state_.cinematicBattle || !state_.usesCoreUnits || state_.field!=game_->State().map)
        return No("Source battle requires a live source script and matching rules field");
    if(sourceMode!=0)return No("Use the separate source cinematic continuation for nonzero4133");
    std::uint32_t boundMode=0;if(!ReadGlobal(0x4133,4,boundMode).ok || boundMode!=static_cast<std::uint32_t>(sourceMode))
        return No("Source battle mode must match the bound4133 value");
    const auto* a=game_->FindUnit(attacker);const auto* d=game_->FindUnit(defender);
    if(attacker==defender || !a || !d || !a->Alive() || !d->Alive() || !game_->Weapon(*a))
        return No("Source physical battle participants or weapon are unavailable");
    int terrain=0;if(!game_->TerrainAt(a->cell,terrain) || !game_->TerrainAt(d->cell,terrain))return No("Source battle terrain is unbound");
    const auto& outer=game_->state_.pending;
    if(outer.command!=CommandKind::None && !(outer.command==CommandKind::Wait && outer.Active() && outer.waitSourceStage==WaitSourceStage::AwaitingTreasure) &&
       !((outer.command==CommandKind::Attack || outer.command==CommandKind::Cast || outer.command==CommandKind::Item) && outer.Active() && outer.cleanup.stage==PhysicalCleanupStage::AwaitingRewards && (outer.steps[outer.cursor].kind==StepKind::PhysicalCleanup || outer.steps[outer.cursor].kind==StepKind::SpellCleanup || outer.steps[outer.cursor].kind==StepKind::ItemCleanup)))
        return No("Source battle cannot overwrite an unrelated unfinished tactical action");
    SourceBattleState frame;frame.actor=attacker;frame.target=defender;frame.suspendedAction=outer;frame.suspendedMove=game_->state_.movePreview;
    PendingAction action;action.command=CommandKind::SourceAttack;action.actor=attacker;action.center=d->cell;
    action.steps={{StepKind::Begin,attacker,defender},{StepKind::Physical,attacker,defender}};
    if(const auto* counter=game_->Weapon(*d);Manhattan(a->cell,d->cell)==1 && !d->status[4] && counter && counter->rangeMin==1)
        action.steps.push_back({StepKind::Counter,defender,attacker});
    action.steps.push_back({StepKind::Finish,attacker,{}});
    state_.sourceBattle=std::move(frame);game_->state_.pending=std::move(action);game_->state_.movePreview={};++game_->state_.revision;return Yes();
}
CommandResult SourceRuntimeContext::CompleteSourceBattle(){
    if(!game_ || !state_.sourceBattle || game_->State().pending.command!=CommandKind::SourceAttack || game_->HasPendingAction())
        return No("No completed source physical battle is awaiting its caller");
    const auto& outer=state_.sourceBattle->suspendedAction;
    const bool cleanupCaller=(outer.command==CommandKind::Attack || outer.command==CommandKind::Cast || outer.command==CommandKind::Item) && outer.Active() &&
        (outer.steps[outer.cursor].kind==StepKind::PhysicalCleanup || outer.steps[outer.cursor].kind==StepKind::SpellCleanup || outer.steps[outer.cursor].kind==StepKind::ItemCleanup) && outer.cleanup.stage==PhysicalCleanupStage::AwaitingRewards;
    if(!state_.active && !cleanupCaller)return No("Completed source battle has no original script or physical reward caller");
    const auto& receipts=game_->State().pending.earnedExperience;
    if(!receipts.empty())BindGlobal(0x3ec8,4,static_cast<std::uint32_t>(receipts.back().second));
    std::uint32_t sourceLedger=0;const bool hasLedger=ReadGlobal(0x3ec8,4,sourceLedger).ok;
    auto frame=std::move(*state_.sourceBattle);state_.sourceBattle.reset();
    game_->state_.pending=std::move(frame.suspendedAction);game_->state_.movePreview=frame.suspendedMove;
    if(hasLedger)BindGlobal(0x3ec8,4,sourceLedger); // D55 shares the original global, including an outer Cast receipt
    ++game_->state_.revision;return Yes();
}
CommandResult SourceRuntimeContext::BeginCinematicBattle(RuntimeSlot actor,RuntimeSlot target,int sourceMode){
    if(!game_ || !state_.active || state_.active->kind!=SourceDispatchKind::Outro || !state_.usesCoreUnits ||
        state_.field!=MapId(30) || state_.sourceBattle || state_.cinematicBattle || state_.aiContinuation || state_.aiArrival ||
        state_.march || state_.pendingTreasure || state_.pendingGateCaller || state_.pendingDispatch || state_.awaitingInterchapterMenu ||
        state_.campaignEnded || game_->State().pending.command!=CommandKind::None || game_->State().movePreview.active ||
        game_->State().sourcePhaseStage!=SourcePhaseStage::None)
        return No("Source cinematic battle requires its ending field30 caller without tactical work");
    std::uint32_t mode=0,map=0;
    if(sourceMode<1 || sourceMode>255 || !ReadGlobal(0x4133,4,mode).ok || mode!=static_cast<std::uint32_t>(sourceMode) ||
        !ReadGlobal(0x3c03,4,map).ok ||
        !((map==30 && state_.active->chapter==ChapterId(30)) || (map==26 && state_.active->chapter==ChapterId(27))))
        return No("Source cinematic mode/map must match the actual A26 or A29 caller globals");
    const auto* a=game_->FindUnit(actor);const auto* d=game_->FindUnit(target);
    if(!a || !d || actor==target || !a->form.Valid() || !d->form.Valid())return No("Source cinematic actors are absent");
    // 2BAE5/2BAE9: the secondary terrain belongs to the opposite pointer
    // from the raw-camp0 side, not necessarily to the original defender.
    const auto* secondary=RawCamp(a->camp)==0?d:a;
    std::uint32_t width=0,height=0;
    if(!ReadGlobal(0x3ac1,4,width).ok || !ReadGlobal(0x3ac5,4,height).ok || secondary->cell.x<0 || secondary->cell.y<0 ||
        static_cast<unsigned>(secondary->cell.x)>=width || static_cast<unsigned>(secondary->cell.y)>=height)
        return No("Cinematic secondary source terrain is outside the bound field");
    const auto at=4+4*(std::size_t(secondary->cell.y)*width+secondary->cell.x);
    if(at+4>state_.cells.size())return No("Cinematic secondary source cell bytes are absent");
    const unsigned shape=state_.cells[at]|((state_.cells[at+1]&3u)<<8);
    if(shape*4+4>state_.shapeControls.size())return No("Cinematic secondary shape control is absent");
    SourceCinematicBattleState battle;battle.actor=actor;battle.target=target;battle.sourceMode=sourceMode;
    battle.background=sourceMode;battle.platform=(a->form.value==26 || a->form.value==54 || d->form.value==55)?3:sourceMode;
    // 2470[26] is0, which forces cell terrain even for a flying actor. Map30
    // reads the next byte, ASCII'B'=66 from BG.DAT, after the30-entry array.
    battle.secondaryBackground=IsFlying(*secondary) && map==30?66:state_.shapeControls[shape*4+2];
    battle.stopAfterLastHit=sourceMode==1;state_.cinematicBattle=battle;return Yes();
}
CommandResult SourceRuntimeContext::PrepareCinematicStrike(unsigned hitCount){
    if(!game_ || !state_.cinematicBattle || state_.cinematicBattle->stage!=SourceCinematicStage::AwaitingStrike || hitCount<1 || hitCount>255)
        return No("No cinematic strike is awaiting its original nonzero marker count");
    auto& battle=*state_.cinematicBattle;std::uint32_t mode=0;
    if(!ReadGlobal(0x4133,4,mode).ok || mode!=static_cast<std::uint32_t>(battle.side?1:battle.sourceMode))
        return No("Cinematic source4133 changed outside its original caller boundary");
    if(battle.seriesPrepared && hitCount!=battle.hitCount)return No("Repeated cinematic strike changed its source FIGANI marker count");
    if(!battle.seriesPrepared){
        battle.seriesRandom=NextRandom(game_->state_.rng);battle.repeatRemaining=battle.seriesRandom%100<3?1:0;
        battle.seriesPrepared=true;++game_->state_.revision;
    }
    battle.hitCount=hitCount;battle.hitsApplied=0;battle.stage=SourceCinematicStage::PlayingStrike;return Yes();
}
CommandResult SourceRuntimeContext::AdvanceCinematicHit(){
    if(!game_ || !state_.cinematicBattle || state_.cinematicBattle->stage!=SourceCinematicStage::PlayingStrike ||
        state_.cinematicBattle->hitsApplied>=state_.cinematicBattle->hitCount)return No("No cinematic source hit marker is pending");
    auto& battle=*state_.cinematicBattle;const auto defender=battle.side?battle.actor:battle.target;
    // Nonzero4133 skips2CEFE and zeros its six result words.2C6E6 still
    // stores the low16 bits of local+50. The original2C0F0 entrance leaves
    // F5F8/34E64's final VGA row destination0xAF8C0 in that stack slot.
    // This is a scene-buffer byte store, not damage or a death/XP action.
    if(!WriteUnitBytes(false,static_cast<std::uint32_t>(defender.value),0x40,2,battle.sourceHpScratch))
        return No("Cinematic source scene HP destination disappeared");
    ++battle.hitsApplied;return Yes();
}
CommandResult SourceRuntimeContext::CompleteCinematicStrike(){
    if(!game_ || !state_.cinematicBattle || state_.cinematicBattle->stage!=SourceCinematicStage::PlayingStrike ||
        state_.cinematicBattle->hitsApplied!=state_.cinematicBattle->hitCount)return No("Cinematic source strike has unfinished hit markers");
    auto& battle=*state_.cinematicBattle;
    // Called after the entire final marker frame latency in mode1.2CAB3
    // returns before remaining frames, repeat allowance and remote reset.
    if(!battle.stopAfterLastHit && battle.repeatRemaining){
        --battle.repeatRemaining;++battle.strikeIndex;battle.hitsApplied=0;battle.stage=SourceCinematicStage::AwaitingStrike;return Yes();
    }
    if(battle.side){battle.stage=SourceCinematicStage::Finished;return Yes();}
    BindGlobal(0x4133,4,1); // original2BE7D precedes the forced opposite-side2C329
    battle.side=1;battle.strikeIndex=0;battle.repeatRemaining=0;battle.hitCount=0;battle.hitsApplied=0;
    battle.seriesPrepared=false;battle.seriesRandom=0;battle.stopAfterLastHit=true;battle.stage=SourceCinematicStage::AwaitingStrike;return Yes();
}
CommandResult SourceRuntimeContext::CompleteCinematicBattle(){
    if(!game_ || !state_.active || !state_.cinematicBattle || state_.cinematicBattle->stage!=SourceCinematicStage::Finished)
        return No("No completed source cinematic battle is awaiting its caller");
    state_.cinematicBattle.reset();return Yes();
}
CommandResult SourceRuntimeContext::BeginTreasure(RuntimeSlot actor){
    if(!game_ || state_.active || state_.pendingTreasure || !state_.usesCoreUnits || state_.field!=game_->State().map ||
        game_->State().pending.actor!=actor || game_->State().pending.command!=CommandKind::Wait ||
        game_->State().pending.waitSourceStage!=WaitSourceStage::AwaitingTreasure)return No("No source Wait treasure boundary for this actor");
    const auto* unit=game_->FindUnit(actor);if(!unit || unit->camp!=Camp::Friend || !unit->Alive())return No("Source treasure actor is unavailable");
    std::uint32_t width=0,height=0;if(!ReadGlobal(0x3ac1,4,width).ok || !ReadGlobal(0x3ac5,4,height).ok || unit->cell.x<0 ||
        unit->cell.y<0 || unsigned(unit->cell.x)>=width || unsigned(unit->cell.y)>=height)return No("Source treasure cell is outside its live field");
    const auto offset=4+4*(std::size_t(unit->cell.y)*width+unit->cell.x);
    if(state_.cells.size()<offset+4)return No("Source treasure cell bytes are unbound");
    const unsigned shape=state_.cells[offset]|((state_.cells[offset+1]&3u)<<8),plane=state_.cells[offset+2]&31u;
    if(state_.shapeControls.size()<shape*4+4)return No("Source treasure shape control is unbound");
    const unsigned flags=state_.shapeControls[shape*4];
    if(!(flags&0x60) || state_.flags[plane])return FinishTreasure();
    if(plane>=16 || state_.control.size()<0x56+3*plane)return No("Source treasure plane exceeds the original16 slots");
    SourceTreasureState treasure;treasure.actor=actor;treasure.cell=unit->cell;treasure.plane=static_cast<int>(plane);
    treasure.kind=state_.control[0x53+3*plane];treasure.content=state_.control[0x54+3*plane]|(state_.control[0x55+3*plane]<<8);
    treasure.hidden=!(flags&0x20);treasure.message=treasure.hidden?428:421;
    state_.pendingTreasure=treasure;BindGlobal(0x3ab1,4,unit->cell.x);BindGlobal(0x3ab5,4,unit->cell.y);return Yes();
}
CommandResult SourceRuntimeContext::ConfirmTreasure(bool accept,std::optional<SourceDispatchRequest>& dispatch){
    dispatch.reset();if(!game_ || state_.active || !state_.pendingTreasure)return No("No source treasure question is pending");
    auto& treasure=*state_.pendingTreasure;
    if(treasure.stage==SourceTreasureStage::ConfirmExchange){
        treasure.stage=accept?SourceTreasureStage::ChooseExchange:SourceTreasureStage::Result;treasure.message=accept?-1:424;return Yes();
    }
    if(treasure.stage!=SourceTreasureStage::ConfirmOpen)return No("Source treasure is not awaiting a yes/no choice");
    if(!accept){treasure.stage=SourceTreasureStage::Result;treasure.message=412;return Yes();}
    auto* unit=game_->MutableUnit(treasure.actor);if(!unit)return No("Source treasure actor disappeared");
    if(treasure.kind==0){
        if(!game_->FindItem(ItemId(treasure.content)))return No("Source treasure item is absent from the original item database");
        BindGlobal(0x3ad9,4,treasure.content+0xb5);
        treasure.stage=SourceTreasureStage::FoundItem;treasure.message=treasure.hidden?429:422;
        if(game_->AddItem(*unit,ItemId(treasure.content))>=0){
            state_.flags[treasure.plane]=1;++fieldRevision_;++game_->state_.revision;
            game_->Emit({EventKind::ItemReceived,treasure.actor,{},treasure.cell,1,treasure.content});
        }else game_->Emit({EventKind::InventoryFull,treasure.actor,{},treasure.cell,1,treasure.content});
    }else if(treasure.kind==1){
        if(treasure.content)BindGlobal(0x3ae1,4,game_->GoldReward(treasure.content)); // original zero branch preserves this source global
        treasure.stage=SourceTreasureStage::Result;
        treasure.message=treasure.content?(treasure.hidden?430:426):(treasure.hidden?431:427);
    }else{
        if(treasure.content<0 || treasure.content>=90)return No("Source special treasure references an invalid D-table handler");
        treasure.stage=SourceTreasureStage::Script;treasure.message=-1;
        dispatch=SourceDispatchRequest{SourceDispatchKind::Event,game_->State().chapter,treasure.content,treasure.actor,false,true};
    }return Yes();
}
CommandResult SourceRuntimeContext::AcknowledgeTreasure(){
    if(!game_ || state_.active || !state_.pendingTreasure)return No("No source treasure result is pending");
    auto& treasure=*state_.pendingTreasure;
    if(treasure.stage==SourceTreasureStage::FoundItem){
        if(!state_.flags[treasure.plane]){treasure.stage=SourceTreasureStage::ConfirmExchange;treasure.message=423;return Yes();}
        if(auto result=RefreshOpenedTreasureCells();!result.ok)return result;return FinishTreasure();
    }
    if(treasure.stage!=SourceTreasureStage::Result)return No("Source treasure is not displaying an acknowledged result");
    if(treasure.kind==1 && treasure.message!=412){
        std::uint32_t amount=0,gold=0;
        if(!ReadGlobal(0x3ae1,4,amount).ok || !ReadGlobal(0x3bf3,4,gold).ok)return No("Source gold treasure requires its actual3AE1/3BF3 globals");
        if(auto result=RefreshOpenedTreasureCells();!result.ok)return result; // reject missing field bytes before any cash mutation
        BindGlobal(0x3bf3,4,gold+amount);state_.flags[treasure.plane]=1;++fieldRevision_;
        game_->Emit({EventKind::GoldReceived,treasure.actor,{},treasure.cell,static_cast<int>(amount)});
        if(auto result=RefreshOpenedTreasureCells();!result.ok)return result;
    }
    return FinishTreasure();
}
CommandResult SourceRuntimeContext::ChooseTreasureExchange(int index){
    if(!game_ || state_.active || !state_.pendingTreasure || state_.pendingTreasure->stage!=SourceTreasureStage::ChooseExchange)
        return No("No source treasure inventory selector is pending");
    auto& treasure=*state_.pendingTreasure;
    if(index==-1){treasure.stage=SourceTreasureStage::Result;treasure.message=424;return Yes();}
    auto* unit=game_->MutableUnit(treasure.actor);
    if(!unit || index<0 || index>=8 || unit->inventory[index].Empty())return No("Invalid source treasure exchange item");
    treasure.exchangedItem=unit->inventory[index].item;
    game_->RemoveItem(*unit,index);game_->AddItem(*unit,ItemId(treasure.content));game_->Recalculate(*unit);
    const auto at=0x54+3*treasure.plane;state_.control[at]=static_cast<std::uint8_t>(treasure.exchangedItem.value);
    state_.control[at+1]=static_cast<std::uint8_t>(treasure.exchangedItem.value>>8);
    BindGlobal(0x3add,4,treasure.exchangedItem.value+0xb5);treasure.stage=SourceTreasureStage::Result;treasure.message=425;
    ++fieldRevision_;++game_->state_.revision;game_->Emit({EventKind::ItemReceived,treasure.actor,{},treasure.cell,1,treasure.content});return Yes();
}
CommandResult SourceRuntimeContext::FinishTreasure(){
    if(!game_ || state_.active || game_->State().pending.command!=CommandKind::Wait ||
        game_->State().pending.waitSourceStage!=WaitSourceStage::AwaitingTreasure)return No("Source treasure return has no suspended Wait");
    state_.pendingTreasure.reset();game_->state_.pending.waitSourceStage=WaitSourceStage::Complete;++game_->state_.revision;return Yes();
}
CommandResult SourceRuntimeContext::RefreshOpenedTreasureCells(){
    std::uint32_t width=0,height=0;
    if(!ReadGlobal(0x3ac1,4,width).ok || !ReadGlobal(0x3ac5,4,height).ok || !width || !height ||
        std::uint64_t(width)*height*4+4>state_.cells.size())return No("Source F9AB field bytes are unbound");
    // Validate first, then perform the same visible-box word increment and plane clear as FA15/FA18.
    std::vector<std::size_t> opened;
    for(std::size_t n=0;n<std::size_t(width)*height;++n){const auto at=4+4*n;
        const unsigned shape=state_.cells[at]|((state_.cells[at+1]&3u)<<8),plane=state_.cells[at+2]&31u;
        if(shape*4+4>state_.shapeControls.size())return No("Source F9AB shape control is unbound");
        if((state_.shapeControls[shape*4]&0x60)==0x20 && state_.flags[plane])opened.push_back(at);
    }
    for(auto at:opened){const unsigned word=(state_.cells[at]|(state_.cells[at+1]<<8))+1;
        state_.cells[at]=static_cast<std::uint8_t>(word);state_.cells[at+1]=static_cast<std::uint8_t>(word>>8);state_.cells[at+2]=0;}
    if(!opened.empty())++fieldRevision_;return Yes();
}
CommandResult SourceRuntimeContext::BeginPhaseEvents(Camp camp,int turn){
    if(!game_ || state_.field!=game_->State().map || state_.control.size()<0x33 || state_.active || state_.aiArrival || NativeContinuationPending() || turn<0 || turn>255)return No("Invalid source phase-event boundary");
    state_.phaseEventCamp=camp;state_.phaseEventTurn=turn;state_.phaseEventCursor=0;state_.aiPass=0;BindGlobal(0x3bef,4,turn);return Yes();
}
CommandResult SourceRuntimeContext::NextPhaseEvent(std::optional<SourceDispatchRequest>& request){
    request.reset();if(!game_ || state_.active || state_.phasePrelude)return No("Finish the source program and phase prelude before scanning the next slot");
    while(state_.phaseEventCursor<16){const auto offset=3+3*state_.phaseEventCursor++;
        if(state_.control[offset]==state_.phaseEventTurn && state_.control[offset+2]==RawCamp(state_.phaseEventCamp)){
            const auto id=state_.control[offset+1];if(id>=90)return No("Live source turn slot references an invalid event");
            request=SourceDispatchRequest{SourceDispatchKind::Event,game_->State().chapter,id,RuntimeSlot(0)};break;
        }
    }return Yes();
}
CommandResult SourceRuntimeContext::CellEvent(Cell cell,int mode,RuntimeSlot actor,std::optional<SourceDispatchRequest>& request){
    request.reset();if(!game_ || state_.field!=game_->State().map || state_.active || mode<0 || mode>2 || !actor.Valid())return No("Invalid source cell-event boundary");
    std::uint32_t width=0,height=0;if(!ReadGlobal(0x3ac1,4,width).ok || !ReadGlobal(0x3ac5,4,height).ok || cell.x<0 || cell.y<0 || unsigned(cell.x)>=width || unsigned(cell.y)>=height)return No("Source event cell is outside the field");
    const std::size_t offset=4+4*(std::size_t(cell.y)*width+cell.x);
    if(state_.cells.size()<offset+4)return No("Source event plane bytes are unavailable");
    const unsigned shape=state_.cells[offset]|((state_.cells[offset+1]&3)<<8);
    if(state_.shapeControls.size()<shape*4+4)return No("Source shape control bytes are unavailable");
    if(state_.shapeControls[shape*4]&0x60)return Yes();
    const unsigned plane=state_.cells[offset+2]&0x1f;if(!plane)return Yes();
    if(plane>16)return No("Source event plane selector exceeds 16 bindings");
    const auto binding=0x33+2*(plane-1);const int id=state_.control[binding];
    if(id!=255 && state_.control[binding+1]==mode){if(id>=90)return No("Source event plane references an invalid D handler");
        BindGlobal(0x1a8f,4,id);request=SourceDispatchRequest{SourceDispatchKind::Event,game_->State().chapter,id,actor};}
    return Yes();
}
bool SourceRuntimeContext::TerrainAt(MapId map,Cell cell,int& terrain)const{
    terrain=-1;if(!state_.usesCoreUnits || map!=state_.field)return false;
    std::uint32_t width=0,height=0;
    if(!ReadGlobal(0x3ac1,4,width).ok || !ReadGlobal(0x3ac5,4,height).ok || cell.x<0 || cell.y<0 ||
        static_cast<unsigned>(cell.x)>=width || static_cast<unsigned>(cell.y)>=height)return false;
    const std::size_t offset=4+4*(std::size_t(cell.y)*width+cell.x);
    if(state_.cells.size()<offset+4)return false;
    const unsigned shape=state_.cells[offset]|((state_.cells[offset+1]&3u)<<8);
    if(state_.shapeControls.size()<shape*4+4)return false;
    terrain=state_.shapeControls[shape*4+1];return terrain>=0 && terrain<6;
}

bool SourceRuntimeContext::ReadUnitByte(bool party,std::uint32_t index,unsigned offset,std::uint8_t& value)const{
    if(!game_ || offset>=80 || (!party && !state_.usesCoreUnits))return false;
    const Unit* unit=party?(index<game_->State().party.size()?&game_->State().party[index]:nullptr):game_->FindUnit(RuntimeSlot(static_cast<int>(index)));
    const auto address=(party?PartyBuffer:UnitBuffer)+index*80+offset;
    const auto extension=state_.unitExtensions.find(address);
    // E9ED leaves coordinates and facing untouched. These bytes can be outside
    // typed gameplay ranges until DFD5 copies the record and writes deployment.
    // EC4E later copies the current field values back into this same raw owner.
    if(party && state_.partyAllocationBound && (!unit || offset==0 || offset==1 || offset==3)){
        if(index*80+offset>=0xa00 || extension==state_.unitExtensions.end())return false;
        value=extension->second;return true;
    }
    if(!unit){
        if(!party && state_.partyAllocationBound && index*80+offset<0x1e00 && extension!=state_.unitExtensions.end()){
            value=extension->second;return true;
        }
        return false;
    }
    if(ProjectTypedSourceUnit(*unit,offset,extension==state_.unitExtensions.end()?0:extension->second,value))return true;
    auto word=[&](unsigned start,Number v){value=static_cast<std::uint8_t>(static_cast<std::uint32_t>(v)>>((offset-start)*8));return true;};
    if(extension!=state_.unitExtensions.end()){value=extension->second;return true;}
    if(offset==9 || (offset==4 && (!party || !state_.partyAllocationBound)))return word(offset,0);
    // E9ED never initializes +4. Only old unbound contexts keep their previous
    // projection; DFD5 independently writes zero to deployed field records.
    if(!party && unit->sourceRecord.Valid()){
        const std::size_t record=0x83+26*std::size_t(unit->sourceRecord.value);
        if(record+26>state_.control.size())return false;
        if(offset==0x34 || offset==0x35 || offset==0x36)return word(offset,state_.control[record+0x11+offset-0x34]);
        if(offset==0x3d)return word(offset,state_.control[record+2]);
        if(offset==0x31)return word(offset,state_.control[record+22]);
        if(offset==0x32 || offset==0x33)return word(offset,state_.control[record+23+offset-0x32]);
    }
    // E9ED:EB19 writes FF for persistent named records. DFD5:E1F9
    // independently writes FF to every deployed party slot after copying80B.
    // Older checkpoints omitted this raw extension even after later schema
    // saves. Project only this proven initializer for the reserved party-slot
    // domain; explicit source writes above and roster reward data stay first.
    const bool deployedParty=!party && !unit->sourceRecord.Valid() &&
        state_.control.size()>1 && index<state_.control[1];
    if(offset==0x31 && (party || deployedParty))return word(offset,255);
    return false;
}

bool SourceRuntimeContext::WriteUnitBytes(bool party,std::uint32_t index,unsigned offset,unsigned width,std::uint32_t value){
    if(!game_ || !Width(width) || offset+width>80 || (!party && !state_.usesCoreUnits))return false;
    Unit* unit=party?(index<game_->state_.party.size()?&game_->state_.party[index]:nullptr):game_->MutableUnit(RuntimeSlot(static_cast<int>(index)));
    if(!unit){
        if(party || !state_.partyAllocationBound || index*80+offset+width>0x1e00)return false;
        for(unsigned i=0;i<width;++i)state_.unitExtensions[UnitBuffer+index*80+offset+i]=static_cast<std::uint8_t>(value>>(i*8));
        return true;
    }
    Unit changed=*unit;
    auto updateWord=[&](Number& field,unsigned start,unsigned at,std::uint8_t byte){const unsigned shift=(at-start)*8;field=static_cast<int>((static_cast<std::uint16_t>(field)&~(0xffu<<shift))|(std::uint32_t(byte)<<shift));};
    for(unsigned i=0;i<width;++i){const unsigned at=offset+i;const auto byte=static_cast<std::uint8_t>(value>>(i*8));
        switch(at){
        case 0:changed.cell.x=byte;break;case 1:changed.cell.y=byte;break;
        case 3:
            if(party && state_.partyAllocationBound){if(byte<=3)changed.facing=byte;}
            else changed.facing=byte; // Original10DB2 drama24 writes raw pose5; movement APIs still accept directions0..3.
            break;
        case 5:changed.dead=byte&1;changed.acted=byte&0x80;break;
        case 6:if(byte>2)return false;changed.camp=CoreCamp(byte);break;
        case 7:changed.form=ResourceIndex(byte);break;
        case 8:changed.sourceIdentityByte8=byte;break;
        case 0x1f:changed.race=byte;break;case 0x20:changed.job=byte;break;case 0x21:changed.level=byte;break;
        case 0x3b:changed.move=byte;break;
        case 0x3c:changed.experience=byte;break;
        case 0x34:changed.aiMode=byte&15;break;
        default:
            if(at>=0xa && at<0x1a){auto& slot=changed.inventory[(at-0xa)/2];if(at&1)slot.item=ItemId(byte);else slot.flags=byte;}
            else if(at>=0x1a && at<0x1f){const unsigned shift=(at-0x1a)*8;changed.spellMask=(changed.spellMask&~(std::uint64_t(0xff)<<shift))|(std::uint64_t(byte)<<shift);}
            else if(at>=0x22 && at<0x28)changed.status[at-0x22]=byte;
            else if(at>=0x37 && at<0x39)updateWord(changed.baseAttack,0x37,at,byte);
            else if(at>=0x39 && at<0x3b)updateWord(changed.baseDefense,0x39,at,byte);
            else if(at>=0x3e && at<0x40)updateWord(changed.baseDexterity,0x3e,at,byte);
            else for(const auto& [start,field]:std::initializer_list<std::pair<unsigned,Number*>>{{0x40,&changed.hp},{0x42,&changed.maxHp},{0x44,&changed.mp},{0x46,&changed.maxMp},{0x48,&changed.attack},{0x4a,&changed.defense},{0x4c,&changed.hit},{0x4e,&changed.evade}})
                if(at>=start && at<start+2){updateWord(*field,start,at,byte);break;}
        }
    }
    changed.unrestrictedProgression=game_->IsEasy() && changed.camp==Camp::Friend;
    *unit=std::move(changed);
    for(unsigned i=0;i<width;++i)state_.unitExtensions[(party?PartyBuffer:UnitBuffer)+index*80+offset+i]=static_cast<std::uint8_t>(value>>(i*8));
    ++game_->state_.revision;return true;
}

namespace {
Number* ProgressionField(Unit& unit,unsigned offset,unsigned width) {
    if(offset==0x21 && width==1)return &unit.level;
    if(offset==0x3c && width==1)return &unit.experience;
    if(width!=2)return nullptr;
    switch(offset){case 0x37:return &unit.baseAttack;case 0x39:return &unit.baseDefense;case 0x3e:return &unit.baseDexterity;
    case 0x40:return &unit.hp;case 0x42:return &unit.maxHp;case 0x44:return &unit.mp;case 0x46:return &unit.maxMp;
    case 0x48:return &unit.attack;case 0x4a:return &unit.defense;case 0x4c:return &unit.hit;case 0x4e:return &unit.evade;default:return nullptr;}
}
}
bool SourceRuntimeContext::ReadProgressionNumber(std::uint32_t address,unsigned width,Number& value) {
    if(!game_ || !game_->IsEasy())return false;
    std::uint32_t logical=0;if(TranslateSourceMemory(address,width,logical))address=logical;
    for(bool party:{false,true}) {const auto base=party?PartyBuffer:UnitBuffer;if(!Within(address,width,base,0x1e00))continue;
        const auto index=(address-base)/80,offset=(address-base)%80;
        Unit* u=party?(index<game_->state_.party.size()?&game_->state_.party[index]:nullptr):game_->MutableUnit(RuntimeSlot(static_cast<int>(index)));
        if(!u || u->camp!=Camp::Friend)return false;
        if(offset==0x3b && width==1){value=u->move;return true;}
        if(auto* field=ProgressionField(*u,offset,width)){value=*field;return true;}
    }
    return false;
}
bool SourceRuntimeContext::WriteProgressionNumber(std::uint32_t address,unsigned width,Number value) {
    if(!game_ || !game_->IsEasy())return false;
    std::uint32_t logical=0;if(TranslateSourceMemory(address,width,logical))address=logical;
    for(bool party:{false,true}) {const auto base=party?PartyBuffer:UnitBuffer;if(!Within(address,width,base,0x1e00))continue;
        const auto index=(address-base)/80,offset=(address-base)%80;
        Unit* u=party?(index<game_->state_.party.size()?&game_->state_.party[index]:nullptr):game_->MutableUnit(RuntimeSlot(static_cast<int>(index)));
        if(!u || u->camp!=Camp::Friend)return false;
        if(offset==0x3b && width==1){u->move=static_cast<int>(std::clamp<Number>(value,0,INT32_MAX));++game_->state_.revision;return true;}
        if(auto* field=ProgressionField(*u,offset,width)){*field=Max<Number,Number>(0,value);u->unrestrictedProgression=true;++game_->state_.revision;return true;}
    }
    return false;
}

VmMemoryResult SourceRuntimeContext::ReadMemory(std::uint32_t address,unsigned width,std::uint32_t& value){
    if(!game_ || !Width(width) || std::uint64_t(address)+width>0x100000000ull)return VmMemoryResult::Unmapped;
    std::uint32_t logical=0;if(TranslateSourceMemory(address,width,logical))address=logical;
    if(ReadGlobal(address,width,value).ok)return VmMemoryResult::Handled;
    const auto& cleanup=game_->State().pending.cleanup;
    if(cleanup.stage>=PhysicalCleanupStage::AwaitingDeathSweep && Within(address,width,PhysicalRewardBuffer,cleanup.rewardBytes.size())) {
        value=0;for(unsigned i=0;i<width;++i)value|=std::uint32_t(cleanup.rewardBytes[address-PhysicalRewardBuffer+i])<<(i*8);
        return VmMemoryResult::Handled;
    }
    for(const auto& [base,bytes]:std::initializer_list<std::pair<std::uint32_t,const std::vector<std::uint8_t>*>>{{ControlBuffer,&state_.control},{CellBuffer,&state_.cells},{ShapeBuffer,&state_.shapeControls}})
        if(Within(address,width,base,bytes->size())){value=0;for(unsigned i=0;i<width;++i)value|=std::uint32_t((*bytes)[address-base+i])<<(i*8);return VmMemoryResult::Handled;}
    if(Within(address,width,FlagBuffer,32)){value=0;for(unsigned i=0;i<width;++i)value|=std::uint32_t(state_.flags[address-FlagBuffer+i])<<(i*8);return VmMemoryResult::Handled;}
    for(bool party:{false,true}){const auto base=party?PartyBuffer:UnitBuffer;
        if(!Within(address,width,base,0x1e00))continue;
        const auto relative=address-base;value=0;
        for(unsigned i=0;i<width;++i){std::uint8_t byte=0;if(!ReadUnitByte(party,(relative+i)/80,(relative+i)%80,byte))return VmMemoryResult::Unmapped;value|=std::uint32_t(byte)<<(i*8);}return VmMemoryResult::Handled;
    }
    for(const auto& [base,entries]:std::initializer_list<std::pair<std::uint32_t,const std::array<std::uint32_t,30>*>>{{0x1b19,&data_.gateEntries},{0x1d71,&data_.introEntries},{0x1de9,&data_.outroEntries}})
        if(Within(address,width,base,120)){value=0;for(unsigned i=0;i<width;++i){const auto p=address-base+i;value|=(((*entries)[p/4]>>(p%4*8))&255)<<(i*8);}return VmMemoryResult::Handled;}
    if(Within(address,width,0x1b91,360)){value=0;for(unsigned i=0;i<width;++i){const auto p=address-0x1b91+i;value|=((data_.eventEntries[p/4]>>(p%4*8))&255)<<(i*8);}return VmMemoryResult::Handled;}
    return VmMemoryResult::Unmapped;
}
VmMemoryResult SourceRuntimeContext::WriteMemory(std::uint32_t address,unsigned width,std::uint32_t value){
    if(!game_ || !Width(width) || std::uint64_t(address)+width>0x100000000ull)return VmMemoryResult::Unmapped;
    std::uint32_t logical=0;const bool physical=TranslateSourceMemory(address,width,logical);if(physical)address=logical;
    // Explicit globals have the same ownership priority as ReadMemory. Check
    // the entire byte span before writing: bound BSS (e.g.4132) is writable,
    // while a partial or unknown BSS span cannot acquire invented bytes.
    bool bound=true;for(unsigned i=0;i<width;++i)if(!state_.globals.contains(address+i)){bound=false;break;}
    if(bound)return BindGlobal(address,width,value).ok?VmMemoryResult::Handled:VmMemoryResult::Unmapped;
    for(const auto& [base,bytes]:std::initializer_list<std::pair<std::uint32_t,std::vector<std::uint8_t>*>>{{ControlBuffer,&state_.control},{CellBuffer,&state_.cells},{ShapeBuffer,&state_.shapeControls}})
        if(Within(address,width,base,bytes->size())){for(unsigned i=0;i<width;++i)(*bytes)[address-base+i]=static_cast<std::uint8_t>(value>>(i*8));++fieldRevision_;return VmMemoryResult::Handled;}
    if(Within(address,width,FlagBuffer,32)){for(unsigned i=0;i<width;++i)state_.flags[address-FlagBuffer+i]=static_cast<std::uint8_t>(value>>(i*8));++fieldRevision_;return VmMemoryResult::Handled;}
    for(bool party:{false,true}){const auto base=party?PartyBuffer:UnitBuffer;
        if(Within(address,width,base,0x1e00)){const auto relative=address-base;
            if(WriteUnitBytes(party,relative/80,relative%80,width,value))return VmMemoryResult::Handled;
            return physical?VmMemoryResult::Fault:VmMemoryResult::Unmapped;}}
    // Actual source globals are low DS offsets. Writes initialize only the
    // touched bytes; subsequent unwritten reads still remain unmapped.
    if(Within(address,width,0x1a00,0x2600)){BindGlobal(address,width,value);return VmMemoryResult::Handled;}
    return VmMemoryResult::Unmapped;
}

bool SourceRuntimeContext::OwnsCall(std::uint32_t address)const{
    switch(address){case 0x34777:case 0x34e64:case 0x35058:case 0x4c32b:case 0x3523c:case 0x3a31d:case 0x3a330:case 0x10580:case 0x31fdc:case 0x30be1:case 0xe9ed:case 0x18e6a:case 0x18fee:case 0x192d4:case 0x18e98:case 0xeba2:case 0xec4e:return true;default:return false;}
}
VmCallResult SourceRuntimeContext::Call(ScriptVm& vm,const VmCall& call){
    if(!game_)return Bad("Source rules owner is absent");
    std::uint32_t a=0,b=0;
    auto argument=[&](unsigned n,std::uint32_t& value){return vm.ReadArgument(n,value);};
    switch(call.address){
    case 0x4c32b:{const auto value=NextRandom(game_->state_.rng);++game_->state_.revision;return Value(value);}
    case 0x3523c:{if(const auto rounded=vm.RoundFpuToInteger(3);!rounded.ok)return Bad(rounded.message);return Done();}
    case 0x3a31d:case 0x3a330:{
        if(!argument(0,a) || !argument(1,b))return Bad("Source double trigonometric argument is absent");
        const double angle=std::bit_cast<double>(std::uint64_t(a)|(std::uint64_t(b)<<32));
        if(!std::isfinite(angle) || std::fabs(angle)>8.)return Bad("Source trigonometric argument is outside the audited effect range");
        const auto bits=std::bit_cast<std::uint64_t>(call.address==0x3a31d?std::cos(angle):std::sin(angle));
        vm.SetRegister(VmRegister::Edx,static_cast<std::uint32_t>(bits>>32));return Value(static_cast<std::uint32_t>(bits));}
    case 0x34777:{if(!argument(0,a))return Bad("Stack probe argument missing");auto result=Done();result.calleeStackCleanup=4;return result;}
    case 0x10580:{
        std::uint32_t out=0,width=0,height=0,cellBase=0,shapeBase=0,shape=0,plane=0;
        if(!argument(0,a) || !argument(1,b) || !argument(2,out) || !vm.ReadMemory(0x3ac1,4,width) || !vm.ReadMemory(0x3ac5,4,height) ||
            a>=width || b>=height || !vm.ReadMemory(0x3a51,4,cellBase) || !vm.ReadMemory(0x3a69,4,shapeBase))return Bad("Source10580 field arguments are unbound");
        const auto cell=cellBase+4+4*(b*width+a);
        if(!vm.ReadMemory(cell,2,shape) || !vm.ReadMemory(cell+2,1,plane))return Bad("Source10580 cell bytes are unbound");
        shape&=1023;const auto control=shapeBase+4*shape;std::uint32_t data=0;
        if(!vm.ReadMemory(control,4,data) || !vm.WriteMemory(out,2,shape) || !vm.WriteMemory(out+2,2,plane&31u) || !vm.WriteMemory(out+4,4,data))return Bad("Source10580 control or output bytes are unbound");
        return Value((control&0xffffff00u)|(data>>24));}
    case 0x35058:{
        std::uint32_t count=0;if(!argument(0,a) || !argument(1,b) || !argument(2,count) || count>16*1024*1024 ||
            std::uint64_t(a)+count>0x100000000ull)return Bad("Source memset arguments are invalid");
        for(std::uint32_t n=0;n<count;++n)if(!vm.WriteMemory(a+n,1,b&255u))return Bad("Source memset writes unmapped bytes");
        return Value(a);}
    case 0x34e64:{
        std::uint32_t count=0;if(!argument(0,a) || !argument(1,b) || !argument(2,count) || count>16*1024*1024 ||
            std::uint64_t(a)+count>0x100000000ull || std::uint64_t(b)+count>0x100000000ull)return Bad("Source memmove arguments are invalid");
        // Actual Watcom34E64 handles overlap in both directions and returns dest.
        if(a!=b){std::vector<std::uint8_t> bytes;bytes.reserve(count);
            for(std::uint32_t n=0;n<count;++n){std::uint32_t byte=0;if(!vm.ReadMemory(b+n,1,byte))return Bad("Source memmove reads unmapped bytes");bytes.push_back(static_cast<std::uint8_t>(byte));}
            for(std::uint32_t n=0;n<count;++n)if(!vm.WriteMemory(a+n,1,bytes[n]))return Bad("Source memmove writes unmapped bytes");}
        return Value(a);}
    case 0x18e6a:{
        std::uint32_t base=0,item=0;if(!argument(0,a) || !argument(1,b) || a>=96 || b>=8 ||
            !vm.ReadMemory(0x3a45,4,base) || !vm.ReadMemory(base+a*80+b*2+0xb,1,item))return Bad("Source inventory accessor references unbound bytes");
        return Value(item);}
    case 0x31fdc:
        if(!argument(0,a) || a>=96 || !vm.ReadMemory(UnitBuffer+a*80+5,1,b))return Bad("Source is_dead references an unbound runtime slot");return Value(b&1);
    case 0x30be1:
        if(!argument(0,a))return Bad("Source party-identity argument missing");
        for(const auto& unit:game_->State().party){if(unit.sourceIdentityByte8<0)return Bad("Persistent party source identity byte8 is unresolved");if(unsigned(unit.sourceIdentityByte8)==a)return Value(1);}return Value(0);
    case 0xe9ed:{
        if(!argument(0,a))return Bad("Source named-unit constructor argument missing");
        auto found=std::find_if(data_.characterTemplates.begin(),data_.characterTemplates.end(),[&](const Unit& u){return u.character.value==static_cast<int>(a);});
        if(found==data_.characterTemplates.end())return Bad("Source named-unit constructor template is absent");
        Unit member=*found;member.sourceIdentityByte8=static_cast<int>(a);member.form=ResourceIndex(static_cast<int>(a));member.dead=false;member.acted=false;member.retired=false;member.camp=Camp::Friend;
        const auto destination=PartyBuffer+static_cast<std::uint32_t>(game_->state_.party.size())*80;
        if(state_.partyAllocationBound){
            // EA D9/DD writes only the empty flags, not item bytes17/19. Keep
            // those old IDs in typed inventory too, so later source compaction
            // retains them. An unknown ID cannot be invented as FF.
            const auto first=state_.unitExtensions.find(destination+0x17),second=state_.unitExtensions.find(destination+0x19);
            if(first==state_.unitExtensions.end() || second==state_.unitExtensions.end())
                return Bad("Original E9ED empty inventory tail inherits unknown allocation bytes17/19");
            member.inventory[6]={0x80,ItemId(first->second)};member.inventory[7]={0x80,ItemId(second->second)};
        }
        state_.unitExtensions[destination+5]=0; // EA7F resets the whole flags byte
        state_.unitExtensions[destination+9]=0; // EA91, unlike inherited +4
        state_.unitExtensions[destination+0x31]=255; // EB19 no source drop
        game_->state_.party.push_back(std::move(member));BindGlobal(0x3bfb,4,static_cast<std::uint32_t>(game_->state_.party.size()));++game_->state_.revision;return Done();}
    case 0x18fee:{
        if(!argument(0,a))return Bad("Source inventory count argument missing");const auto* unit=game_->FindUnit(RuntimeSlot(static_cast<int>(a)));
        if(!state_.usesCoreUnits || !unit)return Bad("Source inventory is not available for this actor");unsigned count=0;for(const auto& slot:unit->inventory)count+=!slot.Empty();return Value(count);}
    case 0x192d4:{
        if(!argument(0,a) || !argument(1,b))return Bad("Source give-item arguments missing");auto* unit=game_->MutableUnit(RuntimeSlot(static_cast<int>(a)));
        if(!state_.usesCoreUnits || !unit || !game_->FindItem(ItemId(static_cast<int>(b))))return Bad("Source give-item actor or item is unresolved");
        if(game_->AddItem(*unit,ItemId(static_cast<int>(b)))<0)return Value(0xffffffffu);++game_->state_.revision;return Value(1);}
    case 0x18e98:case 0xeba2:{
        if(!argument(0,a))return Bad("Source stat rebuild argument missing");Unit* unit=nullptr;
        if(call.address==0xeba2){if(a<game_->state_.party.size())unit=&game_->state_.party[a];}
        else if(state_.usesCoreUnits)unit=game_->MutableUnit(RuntimeSlot(static_cast<int>(a)));
        if(!unit)return Bad("Source stat rebuild actor is unresolved");game_->Recalculate(*unit);++game_->state_.revision;return Done();}
    case 0xec4e:{
        if(!state_.usesCoreUnits)return Bad("Source party checkpoint requires a gameplay field");
        for(const auto& active:game_->State().units)for(std::size_t index=0;index<game_->state_.party.size();++index){
            auto& member=game_->state_.party[index];
            if(active.sourceIdentityByte8<0 || member.sourceIdentityByte8<0)return Bad("Source checkpoint identity byte8 is unresolved");
            if(active.sourceIdentityByte8!=member.sourceIdentityByte8 || (member.sourceIdentityByte8==0 && active.dead))continue;
            const auto destination=PartyBuffer+static_cast<std::uint32_t>(index)*80;
            for(unsigned offset=0;offset<80;++offset){std::uint8_t byte=0;state_.unitExtensions.erase(destination+offset);
                if(ReadUnitByte(false,static_cast<std::uint32_t>(active.slot.value),offset,byte))state_.unitExtensions[destination+offset]=byte;}
            member=active;member.status.fill(0);member.acted=false;if(!member.dead)member.hp=member.maxHp;member.mp=member.maxMp;game_->Recalculate(member);
            state_.unitExtensions[destination+5]=member.dead?1:0; // source ECD6 AND flags,1
        }
        ++game_->state_.revision;return Done();}
    default:return {};
    }
}

std::string SourceRuntimeContext::Serialize()const{
    // Version16 has the same byte-map layout as15 and denotes an actual A00
    // party owner. Old unbound saves stay15; they never acquire fresh heap data.
    if(!game_ || state_.phasePrelude)return {};Writer w;w.data="F2SC";w.U32(state_.partyAllocationBound?16:15);w.Text(game_->Data().sourceVariant);w.U64(dataDigest_);
    w.U32(state_.field.value);w.Byte(state_.usesCoreUnits);w.Bytes(state_.control);w.Bytes(state_.cells);w.Bytes(state_.shapeControls);
    for(auto byte:state_.flags)w.Byte(byte);
    for(const auto* values:{&state_.globals,&state_.unitExtensions}){w.U32(static_cast<std::uint32_t>(values->size()));for(const auto& [address,byte]:*values){w.U32(address);
        w.Byte(values==&state_.globals && address>=0x3bf3 && address<0x3bf7?static_cast<std::uint8_t>(static_cast<std::uint32_t>(game_->State().gold)>>((address-0x3bf3)*8)):byte);}}
    w.Byte(state_.active.has_value());if(state_.active)SaveRequest(w,*state_.active);
    w.Byte(state_.pendingDispatch.has_value());if(state_.pendingDispatch)SaveRequest(w,*state_.pendingDispatch);w.Byte(state_.awaitingInterchapterMenu);w.Byte(state_.campaignEnded);
    w.Byte(state_.pendingGateCaller.has_value());if(state_.pendingGateCaller)SaveRequest(w,*state_.pendingGateCaller);
    w.Byte(state_.pendingTreasure.has_value());if(state_.pendingTreasure){const auto& t=*state_.pendingTreasure;
        w.Byte(static_cast<std::uint8_t>(t.stage));w.U32(t.actor.value);w.U32(t.cell.x);w.U32(t.cell.y);w.U32(t.plane);w.U32(t.kind);w.U32(t.content);
        w.Byte(t.hidden);w.U32(t.message);w.U32(t.exchangedItem.value);}
    for(auto reg:state_.callerRegisters.values)w.U32(reg);w.U32(state_.callerRegisters.dsBase);w.U32(state_.callerRegisters.esBase);w.U32(state_.callerRegisters.ssBase);
    w.U32(static_cast<std::uint32_t>(state_.phaseEventCursor));w.Byte(static_cast<std::uint8_t>(state_.phaseEventCamp));w.U32(state_.phaseEventTurn);
    w.U32(state_.aiPass);w.Byte(state_.aiArrival.has_value());if(state_.aiArrival){const auto& a=*state_.aiArrival;w.U32(a.actor.value);w.U32(a.destination.x);w.U32(a.destination.y);w.U32(a.mode);w.U32(a.objective);}
    w.Byte(state_.march.has_value());if(state_.march){const auto& m=*state_.march;w.U32(m.destination.x);w.U32(m.destination.y);w.U32(static_cast<std::uint32_t>(m.nextSlot));w.U32(m.actor.value);w.Byte(m.awaitingPhase);}
    w.Byte(state_.sourceBattle.has_value());if(state_.sourceBattle){const auto& battle=*state_.sourceBattle;
        w.U32(battle.actor.value);w.U32(battle.target.value);w.Text(game_->EncodeSourceActionFrame(battle.suspendedAction,battle.suspendedMove));}
    w.U32(state_.cellResourceMap.value);w.U32(state_.shapeResourceMap.value);
    w.Byte(state_.aiContinuation.has_value());if(state_.aiContinuation)w.U32(state_.aiContinuation->value);
    w.Byte(state_.cinematicBattle.has_value());if(state_.cinematicBattle){const auto& c=*state_.cinematicBattle;
        w.U32(c.actor.value);w.U32(c.target.value);w.U32(c.sourceMode);w.U32(c.background);w.U32(c.secondaryBackground);w.U32(c.platform);
        w.Byte(static_cast<std::uint8_t>(c.stage));w.U32(c.side);w.U32(c.strikeIndex);w.U32(c.repeatRemaining);w.U32(c.hitCount);w.U32(c.hitsApplied);
        w.Byte(c.seriesPrepared);w.Byte(c.stopAfterLastHit);w.U32(c.seriesRandom);w.U32(c.sourceHpScratch);}
    w.Byte(state_.pendingSourceMove.has_value());if(state_.pendingSourceMove){const auto& move=*state_.pendingSourceMove;
        w.Byte(static_cast<std::uint8_t>(move.caller));w.U32(move.actor.value);w.U32(move.target.value);w.U32(static_cast<std::uint32_t>(move.path.size()));
        for(auto cell:move.path){w.U32(cell.x);w.U32(cell.y);}w.U32(static_cast<std::uint32_t>(move.nextCell));w.U32(move.actorFocusCount);w.U32(move.cursorAfterMove);w.Byte(move.playerFacingsReset);
        w.Byte(move.arrival.has_value());if(move.arrival){const auto& arrival=*move.arrival;w.U32(arrival.actor.value);w.U32(arrival.destination.x);w.U32(arrival.destination.y);w.U32(arrival.mode);w.U32(arrival.objective);}}
    w.Byte(state_.pendingPartyRevival.has_value());if(state_.pendingPartyRevival){const auto& revival=*state_.pendingPartyRevival;
        w.U32(revival.member.value);w.U32(revival.cost);w.U32(revival.goldBefore);w.U32(revival.goldAfter);}
    w.Byte(state_.pendingPartyPromotion.has_value());if(state_.pendingPartyPromotion){const auto& p=*state_.pendingPartyPromotion;
        w.U32(p.member.value);w.U32(p.originalForm.value);w.U32(p.targetForm.value);w.U32(p.originalJob);w.U32(p.targetJob);
        w.U32(p.consumedItem.value);w.U32(p.consumedInventory);w.Byte(static_cast<std::uint8_t>(p.stage));w.U32(p.growthIndex);w.U32(p.row);
        w.Byte(p.receipt.has_value());if(p.receipt){const auto& receipt=*p.receipt;
            w.U32(receipt.index);w.U32(receipt.sid);w.U32(receipt.gain);w.U32(receipt.row);w.U32(receipt.wordOffset);w.U32(receipt.width);w.Byte(receipt.scroll);w.U32(receipt.before);}}
    w.U64(Digest(w.data));return w.data;
}
CommandResult SourceRuntimeContext::Deserialize(std::string_view bytes){
    if(!game_ || bytes.size()<24 || bytes.size()>4*1024*1024 || bytes.substr(0,4)!="F2SC")return No("Invalid source context save header");
    Reader tail{bytes.substr(bytes.size()-8)};if(tail.U64()!=Digest(bytes.substr(0,bytes.size()-8)))return No("Source context save checksum mismatch");
    Reader r{bytes.substr(4,bytes.size()-12)};const auto version=r.U32();
    if((version<4 || version>16) || r.Text()!=game_->Data().sourceVariant || r.U64()!=dataDigest_)return No("Source context save version or source data mismatch");
    SourceRuntimeState next;next.partyAllocationBound=version>=16;next.field=MapId(static_cast<int>(r.U32()));auto uses=r.Byte();if(uses>1)return No("Invalid source field owner");next.usesCoreUnits=uses;
    next.control=r.Bytes();next.cells=r.Bytes();next.shapeControls=r.Bytes();for(auto& byte:next.flags)byte=r.Byte();
    for(auto* values:{&next.globals,&next.unitExtensions}){const auto count=r.U32();if(count>65536)return No("Oversized source memory map");for(std::uint32_t i=0;i<count;++i){const auto address=r.U32();const auto byte=r.Byte();if(!values->emplace(address,byte).second)return No("Duplicate source byte in save");}}
    const auto active=r.Byte();if(active>1)return No("Invalid source dispatch marker");if(active){next.active=LoadRequest(r);if(next.active->kind>SourceDispatchKind::Outro || next.active->chapter.value<1 || next.active->chapter.value>30)return No("Invalid active source dispatch");}
    const auto pending=r.Byte();if(pending>1)return No("Invalid pending source dispatch marker");if(pending){next.pendingDispatch=LoadRequest(r);
        if(next.pendingDispatch->kind>SourceDispatchKind::Outro || next.pendingDispatch->chapter.value<1 || next.pendingDispatch->chapter.value>30)return No("Invalid pending source dispatch");}
    const auto awaiting=r.Byte(),ended=r.Byte();if(awaiting>1 || ended>1 || (awaiting && (next.active || !next.pendingDispatch || next.pendingDispatch->kind!=SourceDispatchKind::Intro)) || (ended && (active || pending)))return No("Invalid source caller continuation");
    next.awaitingInterchapterMenu=awaiting;next.campaignEnded=ended;
    const auto gate=r.Byte();if(gate>1)return No("Invalid source gate caller marker");if(gate){next.pendingGateCaller=LoadRequest(r);
        if(next.pendingGateCaller->kind!=SourceDispatchKind::Gate || !next.pendingGateCaller->deferGateOutcome || next.pendingGateCaller->chapter.value<1 || next.pendingGateCaller->chapter.value>30 || pending || awaiting || ended || (active && next.active->kind!=SourceDispatchKind::Event))return No("Invalid deferred source gate caller");}
    const auto treasure=r.Byte();if(treasure>1)return No("Invalid source treasure continuation marker");if(treasure){SourceTreasureState t;
        t.stage=static_cast<SourceTreasureStage>(r.Byte());t.actor=RuntimeSlot(static_cast<int>(r.U32()));t.cell.x=static_cast<int>(r.U32());t.cell.y=static_cast<int>(r.U32());
        t.plane=static_cast<int>(r.U32());t.kind=static_cast<int>(r.U32());t.content=static_cast<int>(r.U32());const auto hidden=r.Byte();t.hidden=hidden;
        t.message=static_cast<int>(r.U32());t.exchangedItem=ItemId(static_cast<int>(r.U32()));
        if(t.stage>SourceTreasureStage::Script || hidden>1 || t.plane<0 || t.plane>=16 || t.kind<0 || t.kind>255 || t.content<0 || t.content>65535 ||
            pending || gate || awaiting || ended ||
            (active && (!next.active->directTreasure || t.stage!=SourceTreasureStage::Script)))return No("Invalid source treasure continuation");
        next.pendingTreasure=t;}
    for(auto& reg:next.callerRegisters.values)reg=r.U32();next.callerRegisters.dsBase=r.U32();next.callerRegisters.esBase=r.U32();next.callerRegisters.ssBase=r.U32();
    next.phaseEventCursor=r.U32();next.phaseEventCamp=static_cast<Camp>(r.Byte());next.phaseEventTurn=static_cast<int>(r.U32());
    if(version>=5){next.aiPass=r.U32();const auto arrival=r.Byte();if(next.aiPass>1 || arrival>1)return No("Invalid source AI caller stage");
        if(arrival){SourceAiArrival a;a.actor=RuntimeSlot(static_cast<int>(r.U32()));a.destination.x=static_cast<int>(r.U32());a.destination.y=static_cast<int>(r.U32());a.mode=static_cast<int>(r.U32());a.objective=static_cast<int>(r.U32());
            if(!game_->FindUnit(a.actor) || (a.mode!=5 && a.mode!=7) || a.objective<0 || a.objective>=32)return No("Invalid source AI arrival continuation");next.aiArrival=a;}}
    if(version>=6){const auto march=r.Byte();if(march>1)return No("Invalid source March marker");if(march){SourceMarchState m;
        m.destination.x=static_cast<int>(r.U32());m.destination.y=static_cast<int>(r.U32());m.nextSlot=r.U32();m.actor=RuntimeSlot(static_cast<int>(r.U32()));const auto awaitingPhase=r.Byte();m.awaitingPhase=awaitingPhase;
        if(!next.usesCoreUnits || !game_->CurrentMap() || !game_->CurrentMap()->Contains(m.destination) || m.nextSlot>512 || awaitingPhase>1 ||
            next.campaignEnded ||
            (m.actor.Valid() && (!game_->FindUnit(m.actor) || m.awaitingPhase)) ||
            (!m.awaitingPhase && (next.pendingTreasure || next.pendingGateCaller || next.pendingDispatch || next.awaitingInterchapterMenu || next.aiArrival ||
                game_->State().phase!=Camp::Friend || (game_->HasPendingAction() && (!m.actor.Valid() || game_->State().pending.command!=CommandKind::March || game_->State().pending.actor!=m.actor)))))
            return No("Invalid source March continuation");
        next.march=m;}}
    if(version>=7){const auto battle=r.Byte();if(battle>1)return No("Invalid source battle continuation marker");if(battle){SourceBattleState b;
        b.actor=RuntimeSlot(static_cast<int>(r.U32()));b.target=RuntimeSlot(static_cast<int>(r.U32()));const auto frame=r.Text();
        if(!next.usesCoreUnits || !game_->FindUnit(b.actor) || !game_->FindUnit(b.target) || b.actor==b.target ||
            game_->State().pending.command!=CommandKind::SourceAttack || game_->State().pending.actor!=b.actor ||
            !game_->DecodeSourceActionFrame(frame,b.suspendedAction,b.suspendedMove).ok)
            return No("Invalid suspended source battle caller");
        const bool cleanupFrame=(b.suspendedAction.command==CommandKind::Attack || b.suspendedAction.command==CommandKind::Cast || b.suspendedAction.command==CommandKind::Item) && b.suspendedAction.Active() &&
            (b.suspendedAction.steps[b.suspendedAction.cursor].kind==StepKind::PhysicalCleanup || b.suspendedAction.steps[b.suspendedAction.cursor].kind==StepKind::SpellCleanup || b.suspendedAction.steps[b.suspendedAction.cursor].kind==StepKind::ItemCleanup) && b.suspendedAction.cleanup.stage==PhysicalCleanupStage::AwaitingRewards;
        if((!next.active && !cleanupFrame) || (b.suspendedAction.command!=CommandKind::None && !cleanupFrame &&
            (b.suspendedAction.command!=CommandKind::Wait || b.suspendedAction.waitSourceStage!=WaitSourceStage::AwaitingTreasure)))
            return No("Source battle has no original script or physical reward caller");
        next.sourceBattle=std::move(b);}}
    if(version>=8){next.cellResourceMap=MapId(static_cast<int>(r.U32()));next.shapeResourceMap=MapId(static_cast<int>(r.U32()));}
    else next.cellResourceMap=next.shapeResourceMap=next.field; // old code could only load the same resource set
    if(version>=9){const auto continuation=r.Byte();if(continuation>1)return No("Invalid source AI continuation marker");
        if(continuation){const auto actor=RuntimeSlot(static_cast<int>(r.U32()));const auto* unit=game_->FindUnit(actor);
            if(!next.usesCoreUnits || !unit || !unit->Alive() || unit->acted || unit->camp!=game_->State().phase || game_->State().phase==Camp::Friend ||
                next.active || next.pendingDispatch || next.pendingGateCaller || next.pendingTreasure || next.aiArrival || next.march || next.sourceBattle ||
                next.awaitingInterchapterMenu || next.campaignEnded || game_->State().sourcePhaseStage!=SourcePhaseStage::None ||
                game_->State().outcome!=BattleOutcome::Ongoing || game_->State().pending.command!=CommandKind::Cast ||
                game_->State().pending.actor!=actor || !game_->State().pending.deferAiCompletion)return No("Invalid mode11 spell continuation");
            next.aiContinuation=actor;}}
    if(version>=10){const auto cinematic=r.Byte();if(cinematic>1)return No("Invalid cinematic continuation marker");
        if(cinematic){SourceCinematicBattleState c;c.actor=RuntimeSlot(static_cast<int>(r.U32()));c.target=RuntimeSlot(static_cast<int>(r.U32()));
            c.sourceMode=static_cast<int>(r.U32());c.background=static_cast<int>(r.U32());c.secondaryBackground=static_cast<int>(r.U32());c.platform=static_cast<int>(r.U32());
            c.stage=static_cast<SourceCinematicStage>(r.Byte());c.side=r.U32();c.strikeIndex=r.U32();c.repeatRemaining=r.U32();c.hitCount=r.U32();c.hitsApplied=r.U32();
            const auto prepared=r.Byte(),stop=r.Byte();const auto random=r.U32();c.seriesPrepared=prepared;c.stopAfterLastHit=stop;c.seriesRandom=static_cast<std::uint16_t>(random);c.sourceHpScratch=r.U32();
            const auto* actor=game_->FindUnit(c.actor);const auto* target=game_->FindUnit(c.target);
            if(!next.active || next.active->kind!=SourceDispatchKind::Outro || !next.usesCoreUnits || next.field!=MapId(30) ||
                next.sourceBattle || next.aiContinuation || next.aiArrival || next.march || next.pendingTreasure || next.pendingGateCaller || next.pendingDispatch ||
                next.awaitingInterchapterMenu || next.campaignEnded || game_->State().pending.command!=CommandKind::None || game_->State().movePreview.active ||
                game_->State().sourcePhaseStage!=SourcePhaseStage::None || !actor || !target || c.actor==c.target ||
                c.sourceMode<1 || c.sourceMode>255 || c.background!=c.sourceMode || c.secondaryBackground<0 || c.secondaryBackground>255 ||
                c.platform!=((actor->form.value==26 || actor->form.value==54 || target->form.value==55)?3:c.sourceMode) ||
                c.stage>SourceCinematicStage::Finished || c.side>1 || c.strikeIndex>1 || c.repeatRemaining>1 || c.hitCount>255 || c.hitsApplied>c.hitCount ||
                prepared>1 || stop>1 || random>65535 || c.stopAfterLastHit!=(c.side==1 || c.sourceMode==1) || c.sourceHpScratch!=0xaf8c0u)
                return No("Invalid source cinematic owner or source result");
            std::uint32_t savedMode=0;for(unsigned byte=0;byte<4;++byte){const auto bound=next.globals.find(0x4133+byte);
                if(bound==next.globals.end())return No("Cinematic4133 is unbound");savedMode|=std::uint32_t(bound->second)<<(byte*8);}
            if(savedMode!=static_cast<std::uint32_t>(c.side?1:c.sourceMode))return No("Cinematic side disagrees with source4133");
            if(!c.seriesPrepared){
                if(c.stage!=SourceCinematicStage::AwaitingStrike || c.strikeIndex || c.repeatRemaining || c.hitCount || c.hitsApplied || c.seriesRandom)
                    return No("Invalid unprepared cinematic series");
            }else{
                const auto allowance=c.strikeIndex?0u:(c.seriesRandom%100<3?1u:0u);
                if(!c.hitCount || c.repeatRemaining!=allowance || (c.strikeIndex && (c.side || c.sourceMode==1 || c.seriesRandom%100>=3)) ||
                    (c.stage==SourceCinematicStage::AwaitingStrike && (c.strikeIndex!=1 || c.hitsApplied)) ||
                    (c.stage==SourceCinematicStage::Finished && (!c.side || c.hitsApplied!=c.hitCount)))
                    return No("Invalid cinematic strike continuation");
            }
            if(c.hitsApplied){const auto* defender=c.side?actor:target;if(defender->hp!=static_cast<int>(c.sourceHpScratch&65535u))
                return No("Cinematic scene HP does not match its saved source marker");}
            next.cinematicBattle=c;
        }}
    if(version>=13){const auto moving=r.Byte();if(moving>1)return No("Invalid original source move marker");
        if(moving){SourceMoveState move;move.caller=static_cast<SourceMoveCaller>(r.Byte());move.actor=RuntimeSlot(static_cast<int>(r.U32()));move.target=RuntimeSlot(static_cast<int>(r.U32()));
            const auto count=r.U32();if(!count || count>65536)return No("Invalid source move path length");
            for(std::uint32_t i=0;i<count;++i)move.path.push_back({static_cast<int>(r.U32()),static_cast<int>(r.U32())});
            move.nextCell=r.U32();move.actorFocusCount=r.U32();move.cursorAfterMove=static_cast<int>(r.U32());
            if(version>=14){const auto reset=r.Byte();if(reset>1)return No("Invalid player facing-reset marker");move.playerFacingsReset=reset;}
            const auto arrival=r.Byte();if(arrival>1)return No("Invalid move arrival marker");
            if(arrival){SourceAiArrival arrived;arrived.actor=RuntimeSlot(static_cast<int>(r.U32()));arrived.destination={static_cast<int>(r.U32()),static_cast<int>(r.U32())};arrived.mode=static_cast<int>(r.U32());arrived.objective=static_cast<int>(r.U32());move.arrival=arrived;}
            const auto* unit=game_->FindUnit(move.actor);const auto* map=game_->CurrentMap();
            if(!next.usesCoreUnits || next.field!=game_->State().map || !unit || !unit->Alive() || unit->acted || unit->camp!=game_->State().phase || !map ||
                move.caller>(version>=14?SourceMoveCaller::PlayerPreview:SourceMoveCaller::March) || move.nextCell<1 || move.nextCell>move.path.size() || move.path.size()>static_cast<std::size_t>(map->width*map->height) ||
                move.actorFocusCount>3 || move.cursorAfterMove<-1 || move.cursorAfterMove>1 || unit->cell!=move.path[move.nextCell-1] ||
                next.active || next.pendingDispatch || next.pendingGateCaller || next.pendingTreasure || next.aiArrival || next.aiContinuation || next.sourceBattle || next.cinematicBattle ||
                next.awaitingInterchapterMenu || next.campaignEnded || game_->State().pending.command!=CommandKind::None || game_->State().movePreview.active ||
                game_->State().sourcePhaseStage!=SourcePhaseStage::None || game_->State().outcome!=BattleOutcome::Ongoing)
                return No("Invalid retained original source move continuation");
            for(std::size_t i=0;i<move.path.size();++i)if(!map->Contains(move.path[i]) || (i && std::abs(move.path[i].x-move.path[i-1].x)+std::abs(move.path[i].y-move.path[i-1].y)!=1))
                return No("Saved source move path is not contiguous");
            if(move.caller==SourceMoveCaller::AiPhysical && (!game_->FindUnit(move.target) || move.actorFocusCount!=1 || move.cursorAfterMove!=1))return No("Source physical walking has no original target/focus caller");
            if(move.caller==SourceMoveCaller::March){if(!next.march || next.march->actor!=move.actor || game_->State().phase!=Camp::Friend || move.arrival)return No("Source March path lost its outer caller");}
            else if(move.caller==SourceMoveCaller::PlayerPreview){
                if(next.march || game_->State().phase!=Camp::Friend || move.target.Valid() || move.arrival || move.actorFocusCount!=1 || move.cursorAfterMove!=1 ||
                    (move.playerFacingsReset && (move.path.size()<2 || move.nextCell!=move.path.size())))return No("Invalid original player movement-menu continuation");
                std::uint32_t lock=0;for(unsigned byte=0;byte<4;++byte){const auto found=next.globals.find(0x3c53+byte);
                    if(found==next.globals.end())return No("Saved player walking cancellation lock is unbound");lock|=std::uint32_t(found->second)<<(8*byte);}
                if(lock)return No("Player walking cannot start after a committed Give");
            }else if(next.march || game_->State().phase==Camp::Friend)return No("Source AI walking belongs to another caller");
            if(move.caller!=SourceMoveCaller::PlayerPreview && move.playerFacingsReset)return No("Non-player walking has a player-menu reset");
            if(move.arrival && (move.caller!=SourceMoveCaller::AiWait || move.arrival->actor!=move.actor || (move.arrival->mode!=5 && move.arrival->mode!=7) ||
                move.arrival->objective<0 || move.arrival->objective>=32))return No("Invalid deferred source thief/retire arrival");
            next.pendingSourceMove=std::move(move);}
        const auto reviving=r.Byte();if(reviving>1)return No("Invalid paid source revival marker");
        if(reviving){SourcePartyRevivalState revival;revival.member=PartyIndex(static_cast<int>(r.U32()));revival.cost=static_cast<int>(r.U32());revival.goldBefore=static_cast<int>(r.U32());revival.goldAfter=static_cast<int>(r.U32());
            const auto index=revival.member.value;
            if(index<0 || static_cast<std::size_t>(index)>=game_->State().party.size() || !game_->State().party[index].dead || revival.cost<0 || revival.goldBefore<revival.cost ||
                revival.goldAfter!=revival.goldBefore-revival.cost || game_->State().gold!=revival.goldAfter || !next.awaitingInterchapterMenu || next.active ||
                next.pendingSourceMove || next.sourceBattle || next.cinematicBattle || next.aiArrival || next.aiContinuation || next.march || next.pendingTreasure || next.pendingGateCaller || game_->HasPendingAction())
                return No("Invalid paid original party revival continuation");
            int sourceCost=0;if(!PartyRevivalCost(revival.member,sourceCost).ok || sourceCost!=revival.cost)
                return No("Paid source revival does not match its original party price");
            next.pendingPartyRevival=revival;}}
    if(version>=15){const auto promoting=r.Byte();if(promoting>1)return No("Invalid church promotion marker");
        if(promoting){SourcePartyPromotionState p;p.member=PartyIndex(static_cast<int>(r.U32()));p.originalForm=ResourceIndex(static_cast<int>(r.U32()));
            p.targetForm=ResourceIndex(static_cast<int>(r.U32()));p.originalJob=static_cast<int>(r.U32());p.targetJob=static_cast<int>(r.U32());
            p.consumedItem=ItemId(static_cast<int>(r.U32()));p.consumedInventory=static_cast<int>(r.U32());p.stage=static_cast<SourcePromotionStage>(r.Byte());
            p.growthIndex=r.U32();p.row=r.U32();const auto receipt=r.Byte();if(receipt>1)return No("Invalid church growth receipt marker");
            if(receipt){SourcePromotionReceipt prepared;prepared.index=r.U32();prepared.sid=static_cast<int>(r.U32());prepared.gain=static_cast<int>(r.U32());
                prepared.row=r.U32();prepared.wordOffset=r.U32();prepared.width=r.U32();const auto scroll=r.Byte();if(scroll>1)return No("Invalid church scroll marker");
                prepared.scroll=scroll;prepared.before=static_cast<int>(r.U32());p.receipt=prepared;}
            next.pendingPartyPromotion=p;}}
    if(auto validated=ValidatePromotionState(next);!validated.ok)return validated;
    if(game_->State().pending.deferAiCompletion && !next.aiContinuation)return No("Source AI spell receipt has no saved actor continuation");
    if(next.pendingTreasure){const auto& action=next.sourceBattle?next.sourceBattle->suspendedAction:game_->State().pending;
        if(action.command!=CommandKind::Wait || action.waitSourceStage!=WaitSourceStage::AwaitingTreasure || action.actor!=next.pendingTreasure->actor)
            return No("Source treasure is missing its suspended Wait action");}
    if(!next.sourceBattle && game_->State().pending.command==CommandKind::SourceAttack)return No("Source battle has no saved source caller");
    if(version==4 && (game_->State().phase!=Camp::Friend || game_->HasPendingAction() || game_->State().movePreview.active ||
        game_->State().sourcePhaseStage!=SourcePhaseStage::None || game_->State().outcome!=BattleOutcome::Ongoing ||
        next.active || next.pendingDispatch || next.pendingGateCaller || next.pendingTreasure || next.awaitingInterchapterMenu || next.campaignEnded || next.phaseEventCursor!=16))
        return No("Source save4 can upgrade only at idle player input with no action, phase or dispatch work");
    if(version==4){std::uint32_t event=0;for(unsigned byte=0;byte<4;++byte){const auto found=next.globals.find(0x1a8f+byte);
            if(found==next.globals.end())return No("Source save4 pending-event register is unbound");event|=std::uint32_t(found->second)<<(byte*8);}
        if(event!=255 || std::any_of(game_->State().events.begin(),game_->State().events.end(),[](const Event& e){return e.kind==EventKind::ActionComplete || e.kind==EventKind::AiBoundary || e.kind==EventKind::TreasureCheck;}))
            return No("Source save4 still has pending source event work");}
    if(!r.good || r.cursor!=r.data.size() || next.phaseEventCursor>16 || next.phaseEventCamp>Camp::Enemy || next.phaseEventTurn<0 || next.phaseEventTurn>255)return No("Malformed source context save");
    if(next.field.Valid()){
        const auto field=std::find_if(data_.fields.begin(),data_.fields.end(),[&](const SourceFieldData& f){return f.map==next.field;});
        const auto cells=std::find_if(data_.fields.begin(),data_.fields.end(),[&](const SourceFieldData& f){return f.map==next.cellResourceMap;});
        const auto shapes=std::find_if(data_.fields.begin(),data_.fields.end(),[&](const SourceFieldData& f){return f.map==next.shapeResourceMap;});
        if(field==data_.fields.end() || cells==data_.fields.end() || shapes==data_.fields.end() || field->control.size()!=next.control.size() ||
            cells->cells.size()!=next.cells.size() || shapes->shapeControls.size()!=next.shapeControls.size())return No("Source field resource save shape mismatch");
        if(next.usesCoreUnits && game_->State().map!=next.field){
            std::uint32_t sourceMap=0;bool mapBound=true;
            for(unsigned byte=0;byte<4;++byte){const auto value=next.globals.find(0x3c03+byte);
                if(value==next.globals.end()){mapBound=false;break;}sourceMap|=std::uint32_t(value->second)<<(byte*8);}
            const bool normal=sourceMap==30 && game_->State().map==MapId(29) && game_->State().chapter==ChapterId(30);
            const bool alternate=sourceMap==26 && game_->State().map==MapId(26) && game_->State().chapter==ChapterId(27);
            const bool endingOwner=next.field==MapId(30) && next.cellResourceMap==MapId(30) && next.shapeResourceMap==MapId(30) &&
                mapBound && (normal || alternate) &&
                ((next.active && next.active->kind==SourceDispatchKind::Outro && next.active->chapter==game_->State().chapter) || next.campaignEnded) &&
                !next.pendingDispatch && !next.pendingGateCaller && !next.pendingTreasure && !next.sourceBattle &&
                !next.aiArrival && !next.aiContinuation && !next.march && !next.awaitingInterchapterMenu &&
                !game_->HasPendingAction() && !game_->State().movePreview.active && game_->State().sourcePhaseStage==SourcePhaseStage::None;
            if(!endingOwner)return No("Restore matching Game state before source context; only original ending field30 has a separate actor owner");
        }
    }
    unsigned modeBytes=0;for(unsigned byte=0;byte<4;++byte)modeBytes+=next.globals.contains(0x4133+byte)?1u:0u;
    if(modeBytes!=4){
        const bool completedTown=version>=5 && next.awaitingInterchapterMenu && next.pendingDispatch &&
            next.pendingDispatch->kind==SourceDispatchKind::Intro && game_->State().outcome==BattleOutcome::Victory;
        if(modeBytes || version>=7 || game_->State().phase!=Camp::Friend || game_->HasPendingAction() || game_->State().movePreview.active ||
            game_->State().sourcePhaseStage!=SourcePhaseStage::None || next.active || (next.pendingDispatch && !completedTown) || next.pendingGateCaller || next.pendingTreasure ||
            next.march || next.aiArrival || (next.awaitingInterchapterMenu && !completedTown) || next.campaignEnded || next.phaseEventCursor!=16)
            return No("Missing legacy4133 BSS can upgrade only at idle player input or completed interchapter caller");
        // This is the proven loader initialization, never a fallback at the call
        // site. Preserve every already-bound byte, including nonzero writes.
        for(unsigned byte=0;byte<4;++byte)next.globals.emplace(0x4133+byte,0);
    }
    if(!next.globals.contains(0x3af9)){
        if(version>=11)return No("Source simplified-battle byte3AF9 is absent from the saved startup state");
        // Old hosts did not expose this initialized source byte. An explicit old
        // write is already in globals and is retained; only the absent initializer migrates.
        next.globals.emplace(0x3af9,0);
    }
    unsigned recipientBytes=0;for(unsigned byte=0;byte<4;++byte)recipientBytes+=next.globals.contains(0x3c4b+byte)?1u:0u;
    if(recipientBytes!=4){
        if(recipientBytes || version>=12)return No("Source AI recipient3C4B initializer is absent or partial");
        // Old evaluation/script writes already lived in globals. Only its
        // previously unexposed LE initializer migrates; explicit values survive.
        for(unsigned byte=0;byte<4;++byte)next.globals.emplace(0x3c4b+byte,0);
    }
    // Older development hosts never projected source scratch plane3. At actual
    // idle player input the original160DB/16154 has already reset4B694; preserve
    // all suspended script/action snapshots, whose scratch may still be in use.
    if(version<=6 && next.usesCoreUnits && !next.active && !next.pendingDispatch && !next.pendingGateCaller && !next.pendingTreasure && !next.march &&
        game_->State().phase==Camp::Friend && game_->State().sourcePhaseStage==SourcePhaseStage::None && !game_->HasPendingAction() && !game_->State().movePreview.active)
        ClearFieldScratch(next.cells);
    state_=std::move(next);sourcePointerCacheValid_=false;++fieldRevision_;return Yes();
}

} // namespace fd2
