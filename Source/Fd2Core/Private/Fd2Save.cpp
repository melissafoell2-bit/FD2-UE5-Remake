#include "Fd2Core.h"

#include <algorithm>
#include <limits>
#include <type_traits>

namespace fd2 {
namespace {
constexpr std::uint32_t SaveVersion = 11;
constexpr std::size_t MaximumSaveBytes = 16 * 1024 * 1024;
constexpr std::uint64_t FnvOffset = 14695981039346656037ull;
std::uint64_t Checksum(std::string_view data) {
    std::uint64_t hash=FnvOffset;
    for (const auto byte:data) { hash^=static_cast<unsigned char>(byte);hash*=1099511628211ull; }
    return hash;
}

template<class A, class T> void Fields(A& a, T& object);
struct Writer {
    static constexpr bool Reading=false;
    std::string bytes;
    bool valid=true;
    std::uint32_t schema=SaveVersion;
    template<class... T> void operator()(T&... values) { (Transfer(values),...); }
    template<class T> void Transfer(T& value) {
        if constexpr (std::is_same_v<T,bool>) bytes.push_back(value?1:0);
        else if constexpr (std::is_enum_v<T>) { auto raw=static_cast<std::underlying_type_t<T>>(value);Transfer(raw); }
        else if constexpr (std::is_integral_v<T>) {
            auto bits=static_cast<std::make_unsigned_t<T>>(value);
            for (std::size_t i=0;i<sizeof(T);++i) bytes.push_back(static_cast<char>((bits>>(i*8))&0xff));
        } else Fields(*this,value);
    }
    void Transfer(std::string& value) {
        auto length=static_cast<std::uint32_t>(value.size());Transfer(length);bytes.append(value);
    }
    template<class T> void Transfer(std::vector<T>& values) {
        auto length=static_cast<std::uint32_t>(values.size());Transfer(length);
        for (auto& value:values) Transfer(value);
    }
    template<class T,std::size_t N> void Transfer(std::array<T,N>& values) { for (auto& value:values) Transfer(value); }
    template<class T,class U> void Transfer(std::pair<T,U>& value) { (*this)(value.first,value.second); }
    template<class Tag> void Transfer(Id<Tag>& value) { Transfer(value.value); }
};

struct Reader {
    static constexpr bool Reading=true;
    std::string_view bytes;
    std::size_t cursor=0;
    bool valid=true;
    std::uint32_t schema=SaveVersion;
    template<class... T> void operator()(T&... values) { (Transfer(values),...); }
    template<class T> void Transfer(T& value) {
        if (!valid) return;
        if constexpr (std::is_same_v<T,bool>) {
            std::uint8_t raw=0;Transfer(raw);if (raw>1) valid=false;value=raw!=0;
        } else if constexpr (std::is_enum_v<T>) {
            std::underlying_type_t<T> raw{};Transfer(raw);value=static_cast<T>(raw);
        } else if constexpr (std::is_integral_v<T>) {
            if constexpr(std::is_signed_v<T> && sizeof(T)==8) {
                if(schema<=10){std::int32_t legacy=0;Transfer(legacy);value=legacy;return;}
            }
            if (cursor+sizeof(T)>bytes.size()) {valid=false;return;}
            std::make_unsigned_t<T> bits=0;
            for (std::size_t i=0;i<sizeof(T);++i) bits|=static_cast<std::make_unsigned_t<T>>(static_cast<unsigned char>(bytes[cursor++]))<<(i*8);
            if constexpr (std::is_signed_v<T>) {
                // No implementation-defined unsigned-to-signed conversion for high-bit saves.
                constexpr auto maximum=static_cast<std::make_unsigned_t<T>>(std::numeric_limits<T>::max());
                value=bits<=maximum?static_cast<T>(bits):static_cast<T>(-1-static_cast<T>(~bits));
            } else value=bits;
        } else Fields(*this,value);
    }
    void Transfer(std::string& value) {
        std::uint32_t length=0;Transfer(length);
        if (!valid || length>1024*1024 || cursor+length>bytes.size()) {valid=false;return;}
        value.assign(bytes.substr(cursor,length));cursor+=length;
    }
    template<class T> void Transfer(std::vector<T>& values) {
        std::uint32_t length=0;Transfer(length);
        if (!valid || length>65536 || length>bytes.size()-Min(cursor,bytes.size())) {valid=false;return;}
        values.resize(length);
        for (auto& value:values) Transfer(value);
    }
    template<class T,std::size_t N> void Transfer(std::array<T,N>& values) { for (auto& value:values) Transfer(value); }
    template<class T,class U> void Transfer(std::pair<T,U>& value) { (*this)(value.first,value.second); }
    template<class Tag> void Transfer(Id<Tag>& value) { Transfer(value.value); }
};

template<class A, class T> void Fields(A& a,T& v) {
    if constexpr (std::is_same_v<T,Cell>) a(v.x,v.y);
    else if constexpr (std::is_same_v<T,GrowthRange>) a(v.minimum,v.maximumExclusive);
    else if constexpr (std::is_same_v<T,Growth>) a(v.attack,v.defense,v.dexterity,v.hp,v.mp,v.learning);
    else if constexpr (std::is_same_v<T,InventorySlot>) a(v.flags,v.item);
    else if constexpr (std::is_same_v<T,Unit>) {
        a(v.character,v.slot,v.sourceRecord,v.name,v.camp,v.cell,v.form,v.sourceIdentityByte8,v.job,v.race,v.facing,
          v.level,v.experience,v.hp,v.maxHp,v.mp,v.maxMp,v.baseAttack,v.baseDefense,v.baseDexterity,
          v.attack,v.defense,v.hit,v.evade,v.move,v.expPerLevel,v.inventory,v.spellMask,v.status,
          v.dead,v.acted,v.retired,v.aiMode,v.deathEvent,v.dropItem,v.dropGold,v.growth);
    } else if constexpr (std::is_same_v<T,Event>) a(v.kind,v.actor,v.target,v.cell,v.value,v.detail,v.critical);
    else if constexpr (std::is_same_v<T,StrikeResult>) a(v.hit,v.critical,v.killed,v.doubleStrike,v.damage,v.experience,v.poisonRounds);
    else if constexpr (std::is_same_v<T,PhysicalStepState>) {
        a(v.active,v.actor,v.target);
        std::uint32_t cursor=static_cast<std::uint32_t>(v.stepCursor);a(cursor);
        if constexpr (A::Reading) v.stepCursor=cursor;
        a(v.initialHp,v.hitCount,v.hitsApplied,v.result);
    }
    else if constexpr (std::is_same_v<T,PhysicalSeriesState>) a(v.active,v.weaponDoubleAdded,v.actor,v.target,v.kind,v.extraStrikes);
    else if constexpr (std::is_same_v<T,FieldPhysicalState>) {
        a(v.active,v.seriesActive,v.stage,v.actor,v.target);std::uint32_t cursor=static_cast<std::uint32_t>(v.stepCursor);a(cursor);
        if constexpr(A::Reading)v.stepCursor=cursor;
        a(v.extraStrikes,v.strikeIndex,v.weaponStyle,v.weapon,v.initialHp,v.finalHp,v.maxHp,v.attack,v.defense,v.accuracy,v.criticalChance,v.result);
    }
    else if constexpr (std::is_same_v<T,PhysicalCleanupState>) a(v.stage,v.recipient,v.deaths,v.rewardBytes);
    else if constexpr (std::is_same_v<T,SpellStepState>) {
        a(v.active,v.miss,v.actor,v.target);std::uint32_t cursor=static_cast<std::uint32_t>(v.stepCursor);a(cursor);
        if constexpr(A::Reading)v.stepCursor=cursor;
        a(v.initialHp,v.finalHp,v.hitCount,v.hitsApplied,v.lastShakeX,v.rolledDamage,v.hitMarkers);
    }
    else if constexpr (std::is_same_v<T,BladeTargetState>)
        a(v.prepared,v.target,v.initialHp,v.rawDamage,v.displayDamage,v.experienceDelta,v.divisor,v.hitOrdinal);
    else if constexpr (std::is_same_v<T,SpecialCastState>) {
        a(v.active,v.kind,v.stage,v.actor,v.spell,v.targets);
        std::uint32_t targetIndex=static_cast<std::uint32_t>(v.targetIndex);a(targetIndex);
        if constexpr(A::Reading)v.targetIndex=targetIndex;
        a(v.scaledAttack,v.costMpBefore,v.costMpAfter,v.costMarkers,v.blade);
    }
    else if constexpr (std::is_same_v<T,FieldEffectReceipt>)
        a(v.target,v.numberKind,v.amount,v.glyphBase,v.hpBefore,v.hpAfter,v.mpBefore,v.mpAfter,
          v.statusIndex,v.statusBefore,v.statusAfter,v.experienceDelta,v.origin,v.destination);
    else if constexpr (std::is_same_v<T,FieldEffectState>) {
        a(v.active,v.caller,v.stage,v.costBoundary,v.literalCostSpell,v.effectSpell,v.sourceStyle,v.itemEffectKind,
          v.costMpBefore,v.costMpAfter,v.savedMoveExperience,v.costCommitted,v.singleTarget);
        std::uint32_t begin=static_cast<std::uint32_t>(v.groupBegin),end=static_cast<std::uint32_t>(v.groupEnd);a(begin,end);
        if constexpr(A::Reading){v.groupBegin=begin;v.groupEnd=end;}
        a(v.targets,v.receipts);
    }
    else if constexpr (std::is_same_v<T,PendingStep>) a(v.kind,v.actor,v.target,v.detail);
    else if constexpr (std::is_same_v<T,PendingAction>) {
        a(v.command,v.actor,v.center,v.destination,v.sourceId,v.inventoryIndex,v.steps);
        std::uint32_t cursor=static_cast<std::uint32_t>(v.cursor);a(cursor);
        if constexpr (A::Reading) v.cursor=cursor;
        a(v.experienceLedger,v.earnedExperience,v.physical,v.physicalSeries,v.waitSourceStage);
    } else if constexpr (std::is_same_v<T,MovePreview>) a(v.active,v.actor,v.origin,v.destination);
    else if constexpr (std::is_same_v<T,StoryState>)
        a(v.flags,v.consumedEvents,v.pendingEvents,v.vmStack,v.vmFunction,v.vmInstruction);
    else if constexpr (std::is_same_v<T,GameState>) {
        a(v.chapter,v.map,v.turn,v.phase,v.sourcePhaseStage,v.outcome,v.rng,v.gold,v.units,v.party,v.collectedTreasures,
          v.activatedSpawns,v.movePreview,v.pending,v.story,v.events,v.revision);
        std::uint32_t aiCursor=static_cast<std::uint32_t>(v.sourceAiSlotCursor);a(aiCursor);
        if constexpr(A::Reading)v.sourceAiSlotCursor=aiCursor;
        if(a.schema>=5)a(v.pending.spell,v.pending.deferredSpellDeaths); // append-only extension; save4 payload remains intact
        if(a.schema>=6)a(v.pending.deferAiCompletion);
        if(a.schema>=7)a(v.pending.field);
        if(a.schema>=8)a(v.pending.fieldPhysical,v.pending.cleanup);
        if(a.schema>=9)a(v.pending.special);
        if(a.schema>=11)a(v.difficulty,v.difficultyRulesVersion,v.easyStartingGoldGranted);
    }
}
} // namespace

std::string Game::Serialize() const {
    if (!databaseLoaded_ || !CurrentMap()) return {};
    Writer writer;
    writer.bytes="FD2S";
    auto version=SaveVersion;
    auto source=database_.sourceVariant;
    auto copy=state_;
    writer(version,source,copy);
    auto checksum=Checksum(writer.bytes);
    writer(checksum);
    return writer.bytes;
}

CommandResult Game::Deserialize(std::string_view bytes) {
    if (!databaseLoaded_) return {false,"Load the matching resource database before loading a save"};
    if (bytes.size()<20 || bytes.size()>MaximumSaveBytes || bytes.substr(0,4)!="FD2S") return {false,"Not an FD2 DOS Unreal save"};
    Reader checksumReader{bytes.substr(bytes.size()-8)};
    std::uint64_t expected=0;checksumReader(expected);
    if (!checksumReader.valid || Checksum(bytes.substr(0,bytes.size()-8))!=expected) return {false,"Save checksum mismatch"};
    Reader reader{bytes.substr(4,bytes.size()-12)};
    std::uint32_t version=0;
    std::string variant;
    reader(version,variant);
    if (!reader.valid || (version<4 || version>SaveVersion)) return {false,"Unsupported save schema"};
    reader.schema=version;
    if (variant!=database_.sourceVariant) return {false,"Save resource variant does not match the loaded database"};
    GameState candidate;
    reader(candidate);
    if (!reader.valid || reader.cursor!=reader.bytes.size()) return {false,"Save is truncated or has unexpected payload"};
    const auto* chapter=FindChapter(candidate.chapter);
    const Map* map=nullptr;
    for (const auto& m:database_.maps) if (m.id==candidate.map) map=&m;
    if (!chapter || !map || chapter->map!=candidate.map || candidate.turn<1 || candidate.turn>100000 ||
        static_cast<int>(candidate.phase)>2 || candidate.sourcePhaseStage>SourcePhaseStage::Gate || static_cast<int>(candidate.outcome)>2 || candidate.gold<0 ||
        candidate.units.size()>512 || candidate.party.size()>128 || candidate.sourceAiSlotCursor>512) return {false,"Invalid save campaign state"};
    if(!IsValidDifficulty(candidate.difficulty) || candidate.difficultyRulesVersion!=DifficultyRulesVersion ||
       (candidate.difficulty!=Difficulty::Easy && candidate.easyStartingGoldGranted))return {false,"Unsupported difficulty rules"};
    for(auto* units:{&candidate.units,&candidate.party})for(auto& unit:*units)
        unit.unrestrictedProgression=candidate.difficulty==Difficulty::Easy && unit.camp==Camp::Friend;
    const bool easy=candidate.difficulty==Difficulty::Easy;
    const auto validUnit=[&](const Unit& unit,bool deployed) {
        const bool wide=candidate.difficulty==Difficulty::Easy && unit.camp==Camp::Friend;
        const bool sourceVacancy=deployed && !unit.character.Valid() && !unit.sourceRecord.Valid() &&
            unit.sourceIdentityByte8==0 && unit.form==ResourceIndex(0) && unit.dead && unit.level==0 && unit.hp==0 && unit.maxHp==0 &&
            std::all_of(unit.inventory.begin(),unit.inventory.end(),[](const InventorySlot& item){return item.flags==0 && item.item==ItemId(0);});
        if (static_cast<int>(unit.camp)>2 || unit.level<(sourceVacancy?0:1) || (!wide && unit.level>255) || unit.experience<0 ||
            unit.maxHp<(sourceVacancy?0:1) || (!wide && unit.maxHp>65535) || unit.maxMp<0 || (!wide && unit.maxMp>65535) ||
            unit.move<0 || (!wide && unit.move>255) || unit.job<0 || unit.job>28 || unit.race<0 || unit.race>255 ||
            unit.hp<0 || unit.mp<0 || (deployed && (!unit.slot.Valid() || (!map->Contains(unit.cell) &&
                (unit.cell.x<0 || unit.cell.x>255 || unit.cell.y<0 || unit.cell.y>255))))) return false;
        if(!sourceVacancy)for (const auto& slot:unit.inventory) if (!slot.Empty() && !FindItem(slot.item)) return false;
        for (const auto counter:unit.status) if (counter>255) return false;
        return true;
    };
    std::vector<int> slots;
    for (const auto& unit:candidate.units) {
        if (!validUnit(unit,true) || std::find(slots.begin(),slots.end(),unit.slot.value)!=slots.end()) return {false,"Invalid or duplicated runtime unit slot"};
        slots.push_back(unit.slot.value);
    }
    for (const auto& unit:candidate.party) if (!validUnit(unit,false)) return {false,"Invalid saved party member"};
    const auto validSlot=[&](RuntimeSlot slot) { return std::find(slots.begin(),slots.end(),slot.value)!=slots.end(); };
    if (candidate.movePreview.active && (!validSlot(candidate.movePreview.actor) || !map->Contains(candidate.movePreview.origin) || !map->Contains(candidate.movePreview.destination)))
        return {false,"Invalid saved move preview"};
    if(version<8 && candidate.pending.Active() && candidate.pending.command==CommandKind::Attack) {
        auto& legacy=candidate.pending;
        for(const auto& step:legacy.steps)if(step.kind==StepKind::Physical || step.kind==StepKind::Counter) {
            for(const auto slot:{step.actor,step.target}) {
                const auto unit=std::find_if(candidate.units.begin(),candidate.units.end(),[&](const Unit& u){return u.slot==slot;});
                if(unit==candidate.units.end() || unit->dead)
                    return {false,"Legacy active physical save already crossed its old early-death boundary"};
            }
        }
        const auto finish=std::find_if(legacy.steps.begin(),legacy.steps.end(),[](const PendingStep& step){return step.kind==StepKind::Finish;});
        if(finish==legacy.steps.end() || legacy.steps.empty())return {false,"Legacy physical action lacks its source caller"};
        legacy.steps.insert(finish,{StepKind::PhysicalCleanup,legacy.actor,legacy.steps.front().target});
    }
    if(version<9 && candidate.pending.Active() && candidate.pending.command==CommandKind::Cast){
        auto& legacy=candidate.pending;
        if((legacy.sourceId==24 || legacy.sourceId>=28) && legacy.cursor!=0)
            return {false,"Legacy special cast has already crossed an unrecorded original prefix/target boundary"};
        for(const auto& step:legacy.steps)if(step.kind==StepKind::SpellTarget){
            const auto unit=std::find_if(candidate.units.begin(),candidate.units.end(),[&](const Unit& u){return u.slot==step.target;});
            if(unit==candidate.units.end() || unit->dead)return {false,"Legacy active spell already crossed its old early-death boundary"};
        }
        const auto finish=std::find_if(legacy.steps.begin(),legacy.steps.end(),[](const PendingStep& step){return step.kind==StepKind::Finish;});
        if(finish==legacy.steps.end())return {false,"Legacy spell lacks its source cleanup caller"};
        legacy.steps.insert(finish,{StepKind::SpellCleanup,legacy.actor,{}});legacy.deferredSpellDeaths=true;
    }
    if(version<10 && candidate.pending.Active() && candidate.pending.command==CommandKind::Item){
        auto& legacy=candidate.pending;
        if(legacy.cursor && !legacy.field.active)return {false,"Legacy generic item already crossed an unrecorded effect/death boundary"};
        for(const auto& step:legacy.steps)if(step.kind==StepKind::ItemTarget){
            const auto unit=std::find_if(candidate.units.begin(),candidate.units.end(),[&](const Unit& u){return u.slot==step.target;});
            if(unit==candidate.units.end() || unit->dead)return {false,"Legacy item already crossed its early death/reward boundary"};
        }
        const auto finish=std::find_if(legacy.steps.begin(),legacy.steps.end(),[](const PendingStep& step){return step.kind==StepKind::Finish;});
        if(finish==legacy.steps.end())return {false,"Legacy item lacks a final source caller"};
        legacy.steps.insert(finish,{StepKind::ItemCleanup,legacy.actor,{}});legacy.deferredSpellDeaths=true;
    }
    const auto& pending=candidate.pending;
    if (pending.command>CommandKind::SourceAttack || pending.cursor>pending.steps.size() || pending.steps.size()>2048 ||
        (pending.Active() && !validSlot(pending.actor))) return {false,"Invalid pending action"};
    for (const auto& step:pending.steps) if (step.kind>StepKind::ItemCleanup || !validSlot(step.actor) ||
        ((step.kind==StepKind::Physical || step.kind==StepKind::Counter || step.kind==StepKind::SpellTarget || step.kind==StepKind::ItemTarget || step.kind==StepKind::PhysicalCleanup) && !validSlot(step.target)))
        return {false,"Invalid action step reference"};
    if(pending.deferAiCompletion && (pending.command!=CommandKind::Cast || !validSlot(pending.actor) || candidate.phase==Camp::Friend))
        return {false,"Source AI continuation requires its spell action receipt"};
    if(pending.waitSourceStage>WaitSourceStage::Complete || (pending.waitSourceStage!=WaitSourceStage::None &&
        (!pending.Active() || pending.command!=CommandKind::Wait || pending.steps[pending.cursor].kind!=StepKind::Finish)))
        return {false,"Invalid source treasure Wait continuation"};
    if (pending.physical.active) {
        const auto& p=pending.physical;
        if (!pending.Active() || (pending.command!=CommandKind::Attack && pending.command!=CommandKind::SourceAttack) || p.stepCursor!=pending.cursor ||
            p.initialHp<1 || (!easy && p.initialHp>65535) || p.hitCount<1 || p.hitCount>65535 || p.hitsApplied<0 || p.hitsApplied>p.hitCount ||
            p.result.damage<0 || p.result.experience<0 || (p.result.poisonRounds!=0 && (p.result.poisonRounds<2 || p.result.poisonRounds>5)))
            return {false,"Invalid prepared physical result"};
        const auto& step=pending.steps[pending.cursor];
        if ((step.kind!=StepKind::Physical && step.kind!=StepKind::Counter) || step.actor!=p.actor || step.target!=p.target ||
            (!p.result.hit && (p.result.damage || p.result.critical || p.result.experience))) return {false,"Prepared physical result does not match its source step"};
        const Number expectedHp=Max(0,p.initialHp-(p.result.damage*p.hitsApplied)/p.hitCount);
        const auto target=std::find_if(candidate.units.begin(),candidate.units.end(),[&](const Unit& u){return u.slot==p.target;});
        if (target==candidate.units.end() || target->hp!=expectedHp) return {false,"Prepared physical HP progress is inconsistent"};
    }
    if (pending.physicalSeries.active) {
        const auto& s=pending.physicalSeries;
        if (!pending.Active() || (pending.command!=CommandKind::Attack && pending.command!=CommandKind::SourceAttack) || s.extraStrikes<0 || s.extraStrikes>2 ||
            !validSlot(s.actor) || !validSlot(s.target)) return {false,"Invalid physical series continuation"};
        const auto& step=pending.steps[pending.cursor];
        if ((s.kind!=StepKind::Physical && s.kind!=StepKind::Counter) || step.kind!=s.kind || step.actor!=s.actor || step.target!=s.target)
            return {false,"Physical series does not match its pending step"};
    } else if (pending.physical.active) return {false,"Prepared strike has no source series"};
    if(pending.fieldPhysical.active) {
        const auto& f=pending.fieldPhysical;
        if(!pending.Active() || pending.command!=CommandKind::Attack || pending.physical.active || pending.physicalSeries.active || pending.field.active ||
           candidate.phase==Camp::Friend || f.stage>FieldPhysicalStage::Complete || f.extraStrikes<0 || f.extraStrikes>1 || f.strikeIndex<0 || f.strikeIndex>2 ||
           f.stepCursor>=pending.steps.size() || f.result.damage<0 || f.result.experience<0)
            return {false,"Invalid original field physical continuation"};
        const auto caller=std::find_if(candidate.units.begin(),candidate.units.end(),[&](const Unit& u){return u.slot==pending.actor;});
        if(caller==candidate.units.end() || caller->camp==Camp::Friend)return {false,"Field physical has no AI caller"};
        if(f.stage==FieldPhysicalStage::PoisonFlash || f.stage==FieldPhysicalStage::CriticalFlash || f.stage==FieldPhysicalStage::Impact) {
            const auto& step=pending.steps[pending.cursor];
            if(f.stepCursor!=pending.cursor || step.actor!=f.actor || step.target!=f.target ||
               (step.kind!=StepKind::Physical && step.kind!=StepKind::Counter) || !f.seriesActive || !validSlot(f.actor) || !validSlot(f.target) ||
               f.initialHp<1 || (!easy && f.initialHp>65535) || f.finalHp<0 || (!easy && f.finalHp>65535) || f.maxHp<1 || (!easy && f.maxHp>65535) || !f.weapon.Valid() ||
               (f.result.poisonRounds!=0 && (f.result.poisonRounds<2 || f.result.poisonRounds>5)))
                return {false,"Field physical mutation state disagrees with its source strike"};
            const auto target=std::find_if(candidate.units.begin(),candidate.units.end(),[&](const Unit& u){return u.slot==f.target;});
            if(target==candidate.units.end() || target->dead || target->hp!=f.finalHp ||
               f.finalHp!=(f.stage==FieldPhysicalStage::Impact?Max(0,f.initialHp-f.result.damage):f.initialHp))
                return {false,"Field physical HP boundary is inconsistent"};
            if(f.stage==FieldPhysicalStage::PoisonFlash && (!f.result.poisonRounds || f.result.hit || f.result.damage || f.result.critical))
                return {false,"Poison flash crossed the original accuracy boundary"};
            if(f.stage==FieldPhysicalStage::CriticalFlash && (!f.result.critical || !f.result.hit || f.result.damage))
                return {false,"Critical flash crossed the original damage boundary"};
        }
        if(f.stage==FieldPhysicalStage::Complete && pending.steps[pending.cursor].kind!=StepKind::PhysicalCleanup &&
           !(pending.cleanup.stage==PhysicalCleanupStage::Complete && pending.steps[pending.cursor].kind==StepKind::Finish))
            return {false,"Completed field physical has no post-battle caller"};
    }
    if(pending.cleanup.stage>PhysicalCleanupStage::Complete)return {false,"Unknown physical cleanup boundary"};
    if(pending.cleanup.stage!=PhysicalCleanupStage::None) {
        const auto& cleanup=pending.cleanup;
        const bool returnedAiSpell=pending.deferAiCompletion && pending.command==CommandKind::Cast && !pending.Active() &&
            cleanup.stage==PhysicalCleanupStage::Complete && pending.cursor==pending.steps.size();
        if((!pending.Active() && !returnedAiSpell) || (pending.command!=CommandKind::Attack && pending.command!=CommandKind::Cast && pending.command!=CommandKind::Item) || pending.physical.active || pending.physicalSeries.active ||
           (!returnedAiSpell && pending.steps[pending.cursor].kind!=(cleanup.stage==PhysicalCleanupStage::Complete?StepKind::Finish:
               pending.command==CommandKind::Cast?StepKind::SpellCleanup:pending.command==CommandKind::Item?StepKind::ItemCleanup:StepKind::PhysicalCleanup)) ||
           cleanup.deaths.size()>96 || cleanup.rewardBytes.size()>288 || cleanup.rewardBytes.size()%3)
            return {false,"Invalid source physical cleanup continuation"};
        const auto cleanupActor=std::find_if(candidate.units.begin(),candidate.units.end(),[&](const Unit& u){return u.slot==pending.actor;});
        bool aiTextOnly=pending.command==CommandKind::Cast && cleanupActor!=candidate.units.end() && cleanupActor->camp!=Camp::Friend;
        for(std::size_t i=0;i<cleanup.rewardBytes.size();i+=3)aiTextOnly=aiTextOnly&&cleanup.rewardBytes[i]==3;
        // The AI spell caller retains3C4B across fields, but18165's empty
        // return and type3 text records do not read that unit. Other callers
        // and reward kinds still require an actual recipient.
        if(cleanup.stage>=PhysicalCleanupStage::AwaitingDeathSweep && !aiTextOnly && !validSlot(cleanup.recipient))return {false,"Physical cleanup recipient is absent"};
        std::vector<int> deceased;
        for(const auto slot:cleanup.deaths){if(!validSlot(slot) || std::find(deceased.begin(),deceased.end(),slot.value)!=deceased.end())return {false,"Invalid collected death slot"};deceased.push_back(slot.value);}
        for(std::size_t i=0;i<cleanup.rewardBytes.size();i+=3)if(cleanup.rewardBytes[i]==255)return {false,"Absent reward must not enter source18DFF records"};
    }
    if(pending.deferredSpellDeaths && !pending.field.active &&
       ((pending.command!=CommandKind::Cast && pending.command!=CommandKind::Item) ||
        (pending.command==CommandKind::Cast && (pending.sourceId<0 || pending.sourceId>35)) ||
        (pending.command==CommandKind::Item && !FindItem(ItemId(pending.sourceId)))))
        return {false,"Deferred source spell death sweep has no matching cast"};
    if(pending.special.active){const auto& special=pending.special;
        if(!pending.Active() || pending.command!=CommandKind::Cast || special.actor!=pending.actor || special.spell!=SpellId(pending.sourceId) ||
           special.kind>SpecialCastKind::Summon || special.stage>SpecialCastStage::Finished || special.targets.empty() || special.targets.size()>96 ||
           special.targetIndex>special.targets.size() || special.costMarkers>255 || special.costMpBefore<0 || (!easy && special.costMpBefore>65535) ||
           special.costMpAfter<0 || (!easy && special.costMpAfter>65535) || (!easy && special.scaledAttack<-65536) || (!easy && special.scaledAttack>65534) ||
           (special.kind==SpecialCastKind::Blade)!=(pending.sourceId==24 || (pending.sourceId>=28 && pending.sourceId<=31)) ||
           (special.kind==SpecialCastKind::Summon && (pending.sourceId<32 || pending.sourceId>35)) || pending.physical.active || pending.spell.active)
            return {false,"Invalid source special-cast continuation"};
        std::vector<RuntimeSlot> expectedTargets;
        if(pending.steps.size()>1){const int first=pending.steps[1].detail;
            for(std::size_t i=1;i<pending.steps.size() && pending.steps[i].kind==StepKind::SpellTarget && pending.steps[i].detail==first;++i)
                expectedTargets.push_back(pending.steps[i].target);}
        if(special.targets!=expectedTargets)return {false,"Special cast target order disagrees with source steps"};
        if(special.stage==SpecialCastStage::Casting && (pending.cursor!=1 || special.targetIndex || special.blade.prepared))
            return {false,"Special casting prefix crossed a target boundary"};
        if(special.kind==SpecialCastKind::Blade){
            if(special.stage==SpecialCastStage::AwaitingSummonTail || special.stage==SpecialCastStage::SummonTail || pending.field.active ||
               ((special.stage==SpecialCastStage::AwaitingBladeTarget || special.stage==SpecialCastStage::BladeTarget) &&
                (special.targetIndex>=special.targets.size() || pending.cursor!=special.targetIndex+1)) ||
               (special.blade.prepared!=(special.stage==SpecialCastStage::BladeTarget)))return {false,"Invalid source blade stage"};
            if(special.blade.prepared){const auto& blade=special.blade;
                if(blade.target!=special.targets[special.targetIndex] || (!easy && blade.initialHp<-32768) || (!easy && blade.initialHp>32767) ||
                   blade.divisor!=(pending.sourceId==28?8:1) || blade.displayDamage!=Min(blade.rawDamage,blade.initialHp))
                    return {false,"Prepared blade receipt does not match its source interpolation"};
                const auto target=std::find_if(candidate.units.begin(),candidate.units.end(),[&](const Unit& unit){return unit.slot==blade.target;});
                const Number expectedBladeHp=target==candidate.units.end()?0:StatWord(*target,blade.initialHp-blade.displayDamage*blade.hitOrdinal/blade.divisor);
                if(target==candidate.units.end() || target->hp!=expectedBladeHp)return {false,"Saved blade HP disagrees with its consumed markers"};
            }
        }else if(special.stage==SpecialCastStage::AwaitingBladeTarget || special.stage==SpecialCastStage::BladeTarget || special.blade.prepared || special.targetIndex ||
                 (special.stage==SpecialCastStage::SummonTail && (!pending.field.active || pending.field.caller!=FieldEffectCaller::SummonTail)))
            return {false,"Invalid original summon-tail continuation"};
        if((special.stage==SpecialCastStage::AwaitingReturn || special.stage==SpecialCastStage::Finished) &&
           pending.steps[pending.cursor].kind!=StepKind::SpellCleanup &&
           !(special.stage==SpecialCastStage::Finished && pending.cleanup.stage==PhysicalCleanupStage::Complete && pending.steps[pending.cursor].kind==StepKind::Finish))
            return {false,"Special spell lacks its final original caller boundary"};
    }
    if(pending.spell.active){const auto& s=pending.spell;
        if(!pending.Active() || !pending.deferredSpellDeaths || s.stepCursor!=pending.cursor || (!easy && s.initialHp<-32768) || (!easy && s.initialHp>32767) ||
            s.initialHp==0 || (!easy && s.finalHp<-32768) || (!easy && s.finalHp>32767) || s.hitCount<1 || s.hitCount>65535 || s.hitsApplied<0 ||
            s.hitsApplied>s.hitCount || s.hitMarkers<static_cast<unsigned>(s.hitsApplied) || s.lastShakeX<-1 || s.lastShakeX>1 || s.rolledDamage<0)
            return {false,"Invalid prepared source spell target"};
        if(s.miss && (s.initialHp!=s.finalHp || s.hitsApplied!=0 || s.hitMarkers!=0 || s.lastShakeX!=0 || s.rolledDamage!=0))
            return {false,"Source MISS has no HP interpolation or shake markers"};
        const auto& step=pending.steps[pending.cursor];
        if(step.kind!=StepKind::SpellTarget || step.detail<0 || step.detail>9 || step.actor!=s.actor || step.target!=s.target || pending.physical.active)
            return {false,"Prepared source spell does not match current target step"};
        const auto target=std::find_if(candidate.units.begin(),candidate.units.end(),[&](const Unit& unit){return unit.slot==s.target;});
        const Number expectedHp=target==candidate.units.end()?0:StatWord(*target,s.initialHp-(s.initialHp-s.finalHp)*s.hitsApplied/s.hitCount);
        if(target==candidate.units.end() || target->hp!=expectedHp || target->dead)return {false,"Prepared spell HP progress is inconsistent"};
    }
    if(pending.field.active){const auto& field=pending.field;
        if((pending.command!=CommandKind::Cast && pending.command!=CommandKind::Item) ||
            (!pending.deferredSpellDeaths && !(field.stage==FieldEffectStage::Finished && pending.cleanup.stage==PhysicalCleanupStage::Complete)) ||
            pending.physical.active || pending.spell.active || field.caller>FieldEffectCaller::SummonTail ||
            field.stage>FieldEffectStage::Finished || field.costBoundary>FieldCostBoundary::AfterVisual ||
            !field.groupBegin || field.groupEnd<=field.groupBegin || field.groupEnd>=pending.steps.size() ||
            field.targets.size()!=field.groupEnd-field.groupBegin || field.receipts.size()>field.targets.size() ||
            field.savedMoveExperience<-1 || field.savedMoveExperience>255 || field.costMpBefore<0 || (!easy && field.costMpBefore>65535) ||
            field.costMpAfter<0 || (!easy && field.costMpAfter>65535) || (field.caller==FieldEffectCaller::Item)!=(pending.command==CommandKind::Item))
            return {false,"Invalid prepared source field group"};
        const bool tail=field.caller==FieldEffectCaller::SummonTail;
        if(tail && (pending.sourceId<32 || pending.sourceId>35))return {false,"Source field tail has no matching summon"};
        if(field.caller==FieldEffectCaller::PlayerSpell && ResolveSourceSpellRoute(field.caller,SpellId(pending.sourceId),false)!=SourceSpellRoute::Field)
            return {false,"Player spell does not belong to the original field table"};
        if(field.caller==FieldEffectCaller::AiSpell && (pending.sourceId<0 || pending.sourceId>27))return {false,"AI field spell exceeds the original table"};
        Game probe=*this;probe.state_=candidate;probe.state_.pending.cursor=field.groupBegin;
        if(!probe.ConfigureFieldEffectGroup().ok)return {false,"Source field group cannot be reconstructed from its source steps"};
        const auto& rebuilt=probe.state_.pending.field;
        if(field.targets!=rebuilt.targets || field.groupEnd!=rebuilt.groupEnd || field.effectSpell!=rebuilt.effectSpell ||
            field.sourceStyle!=rebuilt.sourceStyle || field.itemEffectKind!=rebuilt.itemEffectKind || field.singleTarget!=rebuilt.singleTarget)
            return {false,"Source field descriptor disagrees with its action steps"};
        int literal=tail?-1:pending.command==CommandKind::Item?(field.itemEffectKind==23?23:-1):pending.sourceId;
        if(!tail && pending.command==CommandKind::Cast){if(literal==17)literal=18;else if(literal==24)literal=16;}
        const auto boundary=literal<0?FieldCostBoundary::None:(literal<10 || (literal>=13 && literal<=16)?FieldCostBoundary::AfterVisual:FieldCostBoundary::BeforeVisual);
        if(field.literalCostSpell!=literal || field.costBoundary!=boundary || (literal<0 && !field.costCommitted) ||
            (literal>=0 && !FindSpell(SpellId(literal))) || (field.itemEffectKind==19)!=(field.savedMoveExperience>=0))
            return {false,"Invalid literal source field cost or permanent-item continuation"};
        if(literal>=0 && field.costCommitted && field.costMpAfter!=static_cast<std::uint16_t>(field.costMpBefore-FindSpell(SpellId(literal))->mpCost))
            return {false,"Source field MP receipt does not match its literal subtraction"};
        if(field.stage==FieldEffectStage::AwaitingCost){
            if(field.costCommitted || literal<0 || pending.cursor!=field.groupBegin || !field.receipts.empty())return {false,"Invalid uncommitted source field cost stage"};
        }else if(!field.costCommitted)return {false,"Source field target advanced before MP boundary"};
        const bool committed=field.stage==FieldEffectStage::TargetCommitted || field.stage==FieldEffectStage::TeleportReady || field.stage==FieldEffectStage::TeleportDeparted;
        if(field.stage==FieldEffectStage::AwaitingTarget && (pending.cursor<field.groupBegin || pending.cursor>=field.groupEnd ||
            field.receipts.size()!=pending.cursor-field.groupBegin || (field.singleTarget && !field.receipts.empty())))
            return {false,"Source field next-target cursor is inconsistent"};
        if(committed && (pending.cursor<field.groupBegin || pending.cursor>=field.groupEnd || field.receipts.size()!=pending.cursor-field.groupBegin+1))
            return {false,"Source field committed-target cursor is inconsistent"};
        if(field.stage==FieldEffectStage::AwaitingPresentationEnd || field.stage==FieldEffectStage::Finished){
            std::size_t expectedCursor=field.groupEnd;
            bool finishedBoundary=true;
            if(field.stage==FieldEffectStage::Finished){
                if(pending.command==CommandKind::Cast || pending.command==CommandKind::Item){
                    if(pending.steps[field.groupEnd].kind!=(pending.command==CommandKind::Cast?StepKind::SpellCleanup:StepKind::ItemCleanup))finishedBoundary=false;
                    if(pending.cleanup.stage==PhysicalCleanupStage::Complete)++expectedCursor;
                    if(pending.deferAiCompletion && !pending.Active())++expectedCursor;
                }else {++expectedCursor;finishedBoundary=pending.deferAiCompletion && !pending.Active();}
            }
            if(!finishedBoundary || pending.cursor!=expectedCursor || field.receipts.size()!=(field.singleTarget?1u:field.targets.size()))
                return {false,"Source field group has an invalid presentation/Finish boundary"};
        }
        if((field.stage==FieldEffectStage::TeleportReady || field.stage==FieldEffectStage::TeleportDeparted) && field.effectSpell!=23)
            return {false,"Non-teleport field effect has a teleport continuation"};
        for(std::size_t index=0;index<field.receipts.size();++index){const auto& receipt=field.receipts[index];
            if(receipt.target!=field.targets[index] || receipt.numberKind>FieldNumberKind::Miss || (receipt.glyphBase!=94 && receipt.glyphBase!=105) ||
                receipt.hpBefore<0 || (!easy && receipt.hpBefore>65535) || receipt.hpAfter<0 || (!easy && receipt.hpAfter>65535) ||
                receipt.mpBefore<0 || (!easy && receipt.mpBefore>65535) || receipt.mpAfter<0 || (!easy && receipt.mpAfter>65535) ||
                receipt.statusIndex<-1 || receipt.statusIndex>5 || receipt.statusBefore<0 || receipt.statusBefore>255 || receipt.statusAfter<0 || receipt.statusAfter>255)
                return {false,"Invalid source field number or mutation receipt"};
        }
        if(committed){const auto& receipt=field.receipts.back();const auto target=std::find_if(candidate.units.begin(),candidate.units.end(),[&](const Unit& u){return u.slot==receipt.target;});
            if(target==candidate.units.end() || target->hp!=receipt.hpAfter || target->mp!=receipt.mpAfter ||
                (receipt.statusIndex>=0 && target->status[receipt.statusIndex]!=receipt.statusAfter))return {false,"Source field target mutation does not match its committed receipt"};
            if(field.effectSpell==23){const Cell expectedCell=field.stage==FieldEffectStage::TeleportReady?receipt.origin:
                    field.stage==FieldEffectStage::TeleportDeparted?Cell{255,255}:receipt.destination;
                if(target->cell!=expectedCell || receipt.destination!=pending.destination || !map->Contains(receipt.destination))
                    return {false,"Source teleport byte-write progress is inconsistent"};}
        }
    }
    if (candidate.sourcePhaseStage!=SourcePhaseStage::None && ((pending.Active() && pending.command!=CommandKind::SourceAttack) || candidate.movePreview.active))
        return {false,"Source phase boundary overlaps a tactical action"};
    for (const auto& event:candidate.events) if (event.kind>EventKind::ExperienceReceived) return {false,"Unknown presentation event"};
    state_=std::move(candidate);
    RefreshDifficultyUnits(); // no partial mutation on any failure above
    return {true,{}};
}

std::string Game::EncodeSourceActionFrame(const PendingAction& action,const MovePreview& preview) const {
    Writer writer;auto actionCopy=action;auto previewCopy=preview;writer(actionCopy,previewCopy);
    std::uint32_t extension=0x39504644u;writer(extension,actionCopy.spell,actionCopy.deferredSpellDeaths,actionCopy.deferAiCompletion,
        actionCopy.field,actionCopy.fieldPhysical,actionCopy.cleanup,actionCopy.special);return writer.bytes;
}
CommandResult Game::DecodeSourceActionFrame(std::string_view bytes,PendingAction& action,MovePreview& preview) const {
    Reader reader{bytes};PendingAction parsedAction;MovePreview parsedPreview;reader(parsedAction,parsedPreview);
    if(reader.valid && reader.cursor<reader.bytes.size()) {
        std::uint32_t extension=0;reader(extension);
        if(extension!=0x38504644u && extension!=0x39504644u)return {false,"Unknown source action frame extension"};
        reader(parsedAction.spell,parsedAction.deferredSpellDeaths,parsedAction.deferAiCompletion,parsedAction.field,parsedAction.fieldPhysical,parsedAction.cleanup);
        if(extension==0x39504644u)reader(parsedAction.special);
    }
    if(!reader.valid || reader.cursor!=reader.bytes.size())return {false,"Malformed source action frame"};
    // Reuse the single rules-state validator without retaining or restoring any
    // world snapshot. Only the suspended action/preview fields are transferred.
    Game candidate=*this;candidate.state_.pending=parsedAction;candidate.state_.movePreview=parsedPreview;
    if(const auto checked=candidate.Deserialize(candidate.Serialize());!checked.ok)return checked;
    action=std::move(parsedAction);preview=parsedPreview;return {true,{}};
}

} // namespace fd2
