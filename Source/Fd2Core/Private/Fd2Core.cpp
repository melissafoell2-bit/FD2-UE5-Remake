#include "Fd2Core.h"
#include "Fd2GridInternal.h"
#include "Fd2PhysicalInternal.h"

#include <algorithm>
#include <cmath>
#include <deque>
#include <limits>
#include <type_traits>
#include <utility>

namespace fd2 {
namespace {
constexpr std::array<int, 6> AttackTerrain{5, 0, -5, -5, -5, 0};
constexpr std::array<int, 6> DefenseTerrain{0, 0, 10, 10, -5, 0};
constexpr std::array<int, 24> SourceCritical{5,3,3,5,3,3,0,18,5,3,3,12,3,3,12,10,6,3,3,7,3,3,30,18};
constexpr std::array<int, 28> SourceResistance{10,10,10,10,7,7,10,10,10,10,9,10,5,5,8,10,6,8,10,9,5,5,10,8,8,4,10,7};
CommandResult Success() { return {true, {}}; }
CommandResult Failure(const char* message) { return {false, message}; }
Number WrapWord(Number value) {
    return static_cast<int>(static_cast<std::uint16_t>(value));
}
Number SignedWord(Number value) {
    const auto word = WrapWord(value);
    return word < 0x8000 ? word : word - 65536;
}
Number Percent(Number value, int percentage) {
    return (value * percentage) / 100;
}
bool Includes(const std::vector<int>& values, int value) {
    return std::find(values.begin(), values.end(), value) != values.end();
}
bool IsBlade(int id) { return id == 24 || id == 28 || id == 29 || id == 30; }
bool IsHealing(int id) { return id >= 13 && id <= 16; }
Number TargetLevel(const Unit& u) { return u.level + (u.job > 8 && u.job < 25 ? 30 : 0); }
Number CasterLevel(const Unit& u) { return Max(1, u.level + (u.job > 8 ? 30 : 0)); }
int ItemSpell(int effect) {
    switch (effect) {
    case 12: return 19; case 13: return 13; case 14: return 27; case 15: return 18;
    case 16: return 17; case 22: return 22; case 23: return 23;
    default: return -1;
    }
}
bool SupportedItem(int kind) { return kind >= 5 && kind <= EasyRunningPillEffect; }
} // namespace

Number StatWord(const Unit& unit,Number value) {
    return unit.unrestrictedProgression?Max<Number,Number>(0,value):WrapWord(value);
}
Number SignedStatWord(const Unit& unit,Number value) {
    return unit.unrestrictedProgression?value:SignedWord(value);
}

Number Game::ExperienceReward(const Unit& recipient,Number base) const {
    if(recipient.camp!=Camp::Friend || base<=0)return base;
    const int multiplier=IsEasy()?EasyMultiplier:state_.difficulty==Difficulty::Beginner?BeginnerExperienceMultiplier:1;
    return base*multiplier;
}
int Game::GoldReward(int base) const {
    if(!IsEasy() || base<=0)return base;
    return static_cast<int>(Min<Number,Number>(Number(base)*EasyMultiplier,Max(0,99999999-state_.gold)));
}
void Game::CompleteNewGameInitialization() {
    if(IsEasy() && !state_.easyStartingGoldGranted) {
        state_.gold+=EasyStartingGold;state_.easyStartingGoldGranted=true;++state_.revision;
    }
}
void Game::RefreshDifficultyUnits() {
    for(auto* units:{&state_.units,&state_.party})for(auto& u:*units)
        u.unrestrictedProgression=IsEasy() && u.camp==Camp::Friend;
}

Database::Database() {
    for (auto& row : moveCosts) row = {1,20,1,2,2,20};
    moveCosts[0] = {1,1,1,1,1,1};
    moveCosts[3] = moveCosts[11] = {1,20,2,3,3,20};
    moveCosts[15] = moveCosts[19] = {1,1,1,1,1,20};
    moveCosts[28] = {20,20,20,20,1,20};
    magicResistance = SourceResistance;
    criticalPercent = SourceCritical;
    for (auto& row : equipTypes) row.fill(-1);
}

std::uint16_t NextRandom(std::uint16_t& state) {
    const auto sum = static_cast<std::uint16_t>(state + 0x9014u);
    state = static_cast<std::uint16_t>((static_cast<std::uint32_t>(sum) << 3u) | (sum >> 13u));
    return state;
}
int RandomModulo(std::uint16_t& state, Number divisor) {
    return divisor > 0 ? static_cast<int>(NextRandom(state)) % divisor : 0;
}
int Manhattan(Cell a, Cell b) { return std::abs(a.x - b.x) + std::abs(a.y - b.y); }
bool Hostile(Camp a, Camp b) { return (a == Camp::Enemy) != (b == Camp::Enemy); }
bool IsFlying(const Unit& u) { return u.form.value != 28 && (u.job == 19 || u.race == 4 || u.race == 5); }
Number TerrainAttack(Number value, int terrain) {
    return value + Percent(value, terrain >= 0 && terrain < 6 ? AttackTerrain[terrain] : 0);
}
Number TerrainDefense(Number value, int terrain) {
    return value + Percent(value, terrain >= 0 && terrain < 6 ? DefenseTerrain[terrain] : 0);
}
Number SpellJitter(Number amount, std::uint16_t& state) {
    // 0x19F67: one draw even when amount is zero/small/negative; both IDIVs chop.
    return (amount * 9) / 10 + (Number(RandomModulo(state, 100)) * amount) / 1000;
}

StrikeResult PhysicalStrike(Unit& a, Unit& d, const Item* weapon, std::uint16_t& rng,
    int attackerTerrain, int defenderTerrain, int criticalPercent) {
    StrikeResult result;
    const auto inputs=physical_detail::Read(a,d,weapon,attackerTerrain,defenderTerrain,criticalPercent);
    physical_detail::Poison(d,weapon,rng,result);
    physical_detail::Accuracy(inputs,rng,result);
    physical_detail::Critical(inputs,rng,result);
    physical_detail::Damage(a,d,inputs,rng,result);
    return result;
}

CommandResult Game::LoadDatabase(Database database) {
    if (database.sourceVariant.empty()) return Failure("Source variant is required");
    for (const auto& m : database.maps) {
        if (!m.id.Valid() || m.width <= 0 || m.height <= 0 || m.width > 512 || m.height > 512 ||
            m.terrain.size() != static_cast<std::size_t>(m.width * m.height))
            return Failure("Invalid map dimensions or terrain plane");
        if (!m.tileEvents.empty() && m.tileEvents.size() != m.terrain.size()) return Failure("Invalid map event plane");
    }
    for (const auto& c : database.chapters) {
        if (!c.id.Valid() || std::none_of(database.maps.begin(), database.maps.end(),
            [&](const Map& m) { return m.id == c.map; })) return Failure("Chapter references a missing map");
    }
    database_ = std::move(database);
    databaseLoaded_ = true;
    state_ = {};
    return Success();
}
const Chapter* Game::FindChapter(ChapterId id) const {
    for (const auto& c : database_.chapters) if (c.id == id) return &c;
    return nullptr;
}
const Map* Game::CurrentMap() const {
    for (const auto& m : database_.maps) if (m.id == state_.map) return &m;
    return nullptr;
}
bool Game::TerrainAt(Cell cell,int& terrain) const {
    terrain=-1;
    if(sourceOutcomeManaged_ || sourcePhaseManaged_)
        return sourceFieldView_ && sourceFieldView_->TerrainAt(state_.map,cell,terrain);
    const auto* map=CurrentMap();if(!map || !map->Contains(cell))return false;
    terrain=map->terrain[static_cast<std::size_t>(cell.y*map->width+cell.x)];return terrain>=0 && terrain<6;
}
const Unit* Game::FindUnit(RuntimeSlot slot) const {
    for (const auto& u : state_.units) if (u.slot == slot) return &u;
    return nullptr;
}
Unit* Game::MutableUnit(RuntimeSlot slot) {
    for (auto& u : state_.units) if (u.slot == slot) return &u;
    return nullptr;
}
const Unit* Game::UnitAt(Cell cell) const {
    for (const auto& u : state_.units) if (u.Alive() && u.cell == cell) return &u;
    return nullptr;
}
const Item* Game::FindItem(ItemId id) const {
    for (const auto& item : database_.items) if (item.id == id) return &item;
    return nullptr;
}
const Spell* Game::FindSpell(SpellId id) const {
    for (const auto& spell : database_.spells) if (spell.id == id) return &spell;
    return nullptr;
}
const Item* Game::Weapon(const Unit& u) const {
    for (const auto& slot : u.inventory) if (slot.Equipped()) {
        if (const auto* item = FindItem(slot.item); item && item->type >= 1 && item->type <= 20) return item;
    }
    return nullptr;
}
void Game::Emit(Event event) { state_.events.push_back(std::move(event)); ++state_.revision; }

CommandResult Game::NewGame(std::uint16_t seed, ChapterId chapter, Difficulty difficulty) {
    if (!databaseLoaded_) return Failure("Database has not been loaded");
    if (!FindChapter(chapter)) return Failure("Unknown chapter");
    if(!IsValidDifficulty(difficulty))return Failure("Unknown difficulty");
    state_ = {};
    state_.difficulty=difficulty;
    state_.rng = seed;
    state_.gold = database_.initialGold;
    state_.party = database_.initialParty;
    RefreshDifficultyUnits();
    return LoadChapter(chapter, true);
}

void Game::SyncParty() {
    if (sourcePartyManaged_) return;
    for (const auto& unit : state_.units) {
        if (unit.camp != Camp::Friend || !unit.character.Valid()) continue;
        auto it = std::find_if(state_.party.begin(), state_.party.end(),
            [&](const Unit& u) { return u.character == unit.character; });
        if (it == state_.party.end()) state_.party.push_back(unit); else *it = unit;
    }
}

CommandResult Game::LoadChapter(ChapterId chapterId, bool preserveParty, bool activateSourceDefaults) {
    const auto* chapter = FindChapter(chapterId);
    if (!chapter) return Failure("Unknown chapter");
    if (state_.pending.Active()) return Failure("Finish the current action before changing chapter");
    if (preserveParty) SyncParty();
    else state_.party = chapter->initialParty.empty() ? database_.initialParty : chapter->initialParty;
    if (state_.party.empty()) state_.party = chapter->initialParty;
    RefreshDifficultyUnits();
    state_.chapter = chapter->id;
    state_.map = chapter->map;
    state_.turn = 1;
    state_.phase = Camp::Friend;
    state_.outcome = BattleOutcome::Ongoing;
    state_.units.clear();
    state_.activatedSpawns.clear();
    state_.collectedTreasures.clear();
    state_.pending = {};
    state_.movePreview = {};
    state_.events.clear();
    // Chapter event ids are reused between maps; campaign variables are separate.
    state_.story.consumedEvents.clear();
    state_.story.pendingEvents.clear();
    state_.story.vmFunction = -1;
    state_.story.vmInstruction = 0;
    state_.story.vmStack.clear();
    std::size_t nextStart = 0;
    for (const auto& member : state_.party) {
        if (!member.Alive()) continue;
        if (nextStart >= chapter->playerStarts.size()) break;
        Unit unit = member;
        unit.slot = RuntimeSlot(static_cast<int>(state_.units.size()));
        unit.camp = Camp::Friend;
        unit.cell = chapter->playerStarts[nextStart++];
        unit.acted = false;
        Recalculate(unit);
        state_.units.push_back(std::move(unit));
    }
    // 0xDFD5 loader reserves every max-party slot before group append; vacancies retain dead slots.
    while (nextStart<chapter->playerStarts.size()) {
        Unit vacant;vacant.slot=RuntimeSlot(static_cast<int>(state_.units.size()));
        vacant.cell=chapter->playerStarts[nextStart++];vacant.hp=0;vacant.dead=true;vacant.acted=true;
        state_.units.push_back(std::move(vacant));
    }
    for (const auto& spawn : chapter->spawns) {
        if (!activateSourceDefaults && spawn.activationGroup>0) continue;
        if (!spawn.startsActive && (spawn.activationGroup>=0 || spawn.activationEvent>=0 || spawn.entryTurn>1 || spawn.entryTurn<0)) continue;
        Unit unit = spawn.unit;
        if (unit.camp == Camp::Friend && unit.character.Valid() &&
            std::any_of(state_.units.begin(), state_.units.end(),
                [&](const Unit& u) { return u.character == unit.character; })) continue;
        unit.slot = RuntimeSlot(static_cast<int>(state_.units.size()));
        unit.acted = false;
        Recalculate(unit);
        state_.units.push_back(std::move(unit));
        state_.activatedSpawns.push_back(spawn.unit.sourceRecord);
    }
    StartPhase(Camp::Friend,true);
    return Success();
}

CommandResult Game::CheckActor(RuntimeSlot slot) const {
    if(sourceFieldView_ && sourceFieldView_->NativeContinuationPending())return Failure("Original source movement or party transaction is still in progress");
    if (state_.sourcePhaseStage!=SourcePhaseStage::None) return Failure("Source phase events and status are still pending");
    if (state_.outcome != BattleOutcome::Ongoing) return Failure("Battle has ended");
    if (state_.pending.Active()) return Failure("An action is still in progress");
    const auto* u = FindUnit(slot);
    if (!u || !u->Alive()) return Failure("Unit is unavailable");
    if (!CurrentMap() || !CurrentMap()->Contains(u->cell)) return Failure("Source actor is outside the tactical field");
    if (u->camp != state_.phase) return Failure("It is another camp's phase");
    if (u->acted || u->status[static_cast<int>(Status::Paralyze)]) return Failure("Unit cannot act");
    if (state_.movePreview.active && state_.movePreview.actor != slot) return Failure("Resolve the selected unit's move first");
    return Success();
}
bool Game::CanAct(RuntimeSlot actor) const { return CheckActor(actor).ok; }
bool Game::CanCast(RuntimeSlot actor, SpellId spell) const {
    if (!CanAct(actor)) return false;
    const auto* u = FindUnit(actor); const auto* s = FindSpell(spell);
    return u && s && !s->reserved && spell.value >= 0 && spell.value < 64 &&
        (u->spellMask & (std::uint64_t{1} << spell.value)) && u->mp >= s->mpCost &&
        !u->status[static_cast<int>(Status::Forbid)];
}

std::vector<ReachableCell> Game::Movement(RuntimeSlot slot) const {
    std::vector<ReachableCell> cells;
    const auto* u = FindUnit(slot); const auto* map = CurrentMap();
    if (!u || !u->Alive() || !map) return cells;
    const Cell origin = state_.movePreview.active && state_.movePreview.actor == slot ? state_.movePreview.origin : u->cell;
    const int size = map->width * map->height;
    int job = IsFlying(*u) ? 19 : u->job;
    if (u->camp==Camp::Friend && u->form.value == 28) job = 16; // player16041; AI1197F does not use this override
    if (job < 0 || job >= 29) return cells;
    std::vector<int> costs(static_cast<std::size_t>(size),255);
    std::vector<unsigned> flags(static_cast<std::size_t>(size),0);
    for(int index=0;index<size;++index){
        const Cell p{index%map->width,index/map->width};int terrain=-1;
        if(TerrainAt(p,terrain))costs[index]=database_.moveCosts[job][terrain];
        // Easy movement bonuses must not turn the original blocked terrain20
        // into walkable terrain merely because the movement budget exceeds20.
        if(IsEasy() && u->camp==Camp::Friend && (costs[index]==20 || costs[index]==255))costs[index]=-1;
        for(const auto& enemy:state_.units)if(enemy.Alive() && Hostile(u->camp,enemy.camp)){
            if(enemy.cell==p)flags[index]|=0x40;
            else if(Manhattan(p,enemy.cell)==1)flags[index]|=0x80;
        }
    }
    const auto flood=internal::SourceFlood(map->width,map->height,origin,u->move,costs,flags);
    const auto& remaining=flood.remaining;
    for (int i = 0; i < size; ++i) {
        if (remaining[i] < 0) continue;
        ReachableCell r;
        r.cell = {i % map->width, i / map->width}; r.remaining = remaining[i];
        const auto* occupied = UnitAt(r.cell);
        r.canStop = !occupied || occupied->slot == slot || r.cell == origin;
        r.path=internal::SourcePath(map->width,map->height,origin,r.cell,u->move,0,costs,flags).path;
        cells.push_back(std::move(r));
    }
    return cells;
}

std::vector<Cell> Game::TargetCenters(RuntimeSlot actor, int distance, bool line) const {
    std::vector<Cell> result;
    const auto* unit = FindUnit(actor); const auto* map = CurrentMap();
    if (!unit || !map || distance < 0) return result;
    for (int y = Max(0, unit->cell.y-distance); y <= Min(map->height-1,unit->cell.y+distance); ++y)
        for (int x = Max(0,unit->cell.x-distance); x <= Min(map->width-1,unit->cell.x+distance); ++x) {
            const Cell cell{x,y};
            if (Manhattan(unit->cell, cell) <= distance && (!line || x == unit->cell.x || y == unit->cell.y)) result.push_back(cell);
        }
    return result;
}
std::vector<RuntimeSlot> Game::Targets(RuntimeSlot actor, Cell center, int area, TargetKind kind) const {
    std::vector<RuntimeSlot> result; const auto* source = FindUnit(actor);
    if (!source) return result;
    if (source->camp==Camp::Enemy && static_cast<int>(kind)<=3)
        kind=kind==TargetKind::Hostile?TargetKind::Friendly:TargetKind::Hostile;
    for (const auto& unit : state_.units) {
        if (!unit.Alive() || Manhattan(unit.cell, center) > area) continue;
        if (kind == TargetKind::Self && unit.slot != actor) continue;
        if (kind == TargetKind::Friendly && unit.camp==Camp::Enemy) continue;
        if (kind == TargetKind::Hostile && unit.camp!=Camp::Enemy) continue;
        if (kind == TargetKind::NpcOnly && unit.camp!=Camp::Npc) continue;
        if (kind == TargetKind::PlayerOnly && unit.camp!=Camp::Friend) continue;
        result.push_back(unit.slot);
    }
    return result;
}

std::vector<RuntimeSlot> Game::RayTargets(RuntimeSlot actor,Cell directionCell,int length)const{
    std::vector<RuntimeSlot> result;const auto* unit=FindUnit(actor);const auto* map=CurrentMap();
    if(!unit || !map || length<1 || directionCell==unit->cell || (directionCell.x!=unit->cell.x && directionCell.y!=unit->cell.y))return result;
    const int dx=(directionCell.x>unit->cell.x)-(directionCell.x<unit->cell.x),dy=(directionCell.y>unit->cell.y)-(directionCell.y<unit->cell.y);
    for(int n=1;n<=length;++n){const Cell cell{unit->cell.x+n*dx,unit->cell.y+n*dy};if(!map->Contains(cell))continue;
        if(const auto* target=UnitAt(cell);target && Hostile(unit->camp,target->camp))result.push_back(target->slot);
    }return result;
}
CommandResult Game::Move(RuntimeSlot actor, Cell destination) {
    if (const auto check = CheckActor(actor); !check.ok) return check;
    const auto reachable = Movement(actor);
    if (std::none_of(reachable.begin(), reachable.end(), [&](const ReachableCell& r) { return r.cell == destination && r.canStop; }))
        return Failure("Destination is not a legal stopping cell");
    auto* u = MutableUnit(actor);
    const auto origin = state_.movePreview.active ? state_.movePreview.origin : u->cell;
    state_.movePreview = {true, actor, origin, destination};
    u->cell = destination;
    Emit({EventKind::MovePreview, actor, {}, destination});
    return Success();
}
CommandResult Game::CancelMove() {
    if (state_.pending.Active()) return Failure("Action already committed");
    if (!state_.movePreview.active) return Failure("There is no move to cancel");
    const auto preview = state_.movePreview;
    if (auto* u = MutableUnit(preview.actor)) u->cell = preview.origin;
    state_.movePreview = {};
    Emit({EventKind::MoveCancelled, preview.actor, {}, preview.origin});
    return Success();
}
void Game::CommitMove(RuntimeSlot actor) {
    if (state_.movePreview.active && state_.movePreview.actor == actor) {
        Emit({EventKind::MoveCommitted, actor, {}, state_.movePreview.destination});
        state_.movePreview = {};
    }
}

CommandResult Game::Attack(RuntimeSlot actor, RuntimeSlot target) {
    if (const auto check = CheckActor(actor); !check.ok) return check;
    const auto* a = FindUnit(actor); const auto* d = FindUnit(target); const auto* w = Weapon(*a);
    if (!d || !d->Alive() || !Hostile(a->camp,d->camp)) return Failure("Choose a living hostile target");
    if (!w) return Failure("Unit has no equipped weapon");
    const int distance = Manhattan(a->cell,d->cell);
    if (distance < w->rangeMin || distance > w->rangeMax) return Failure("Target is outside weapon range");
    PendingAction action;
    action.command = CommandKind::Attack; action.actor = actor; action.center = d->cell;
    action.steps = {{StepKind::Begin,actor,target}, {StepKind::Physical,actor,target}};
    // 1C824: adjacent, not paralysed, equipped weapon whose minimum range is one.
    // Series repeat rolls and special3 additions happen at 2C329 execution time.
    if (const auto* counter=Weapon(*d); distance==1 && !d->status[4] && counter && counter->rangeMin==1)
        action.steps.push_back({StepKind::Counter,target,actor});
    action.steps.push_back({StepKind::PhysicalCleanup,actor,target});
    action.steps.push_back({StepKind::Finish,actor,{}});
    state_.pending = std::move(action);
    return Success();
}

CommandResult Game::Cast(RuntimeSlot actor, SpellId spellId, Cell center, Cell destination) {
    if (const auto check = CheckActor(actor); !check.ok) return check;
    if (!CanCast(actor, spellId)) return Failure("Spell unavailable, forbidden, reserved, or insufficient MP");
    const auto* spell = FindSpell(spellId);
    const auto centers = TargetCenters(actor,spell->distance,spell->line);
    if (std::find(centers.begin(),centers.end(),center) == centers.end()) return Failure("Spell center outside range");
    std::vector<RuntimeSlot> targets;
    if (spellId.value==30 && FindUnit(actor)->camp==Camp::Friend) {
        if(std::none_of(state_.units.begin(),state_.units.end(),[&](const Unit& candidate){
            return !candidate.dead && candidate.camp==Camp::Enemy && candidate.cell==center;
        }))return Failure("No valid targets in spell area"); // original ECFE0/11E8A confirmation
        // Player1AAA4 calls12140, not11F60's area collector.10355 chooses
        // the first raw-not-dead runtime slot at each successive ray cell.
        const Cell origin=FindUnit(actor)->cell;
        const Cell direction=center.x==origin.x?Cell{0,center.y<origin.y?-1:1}:Cell{center.x<origin.x?-1:1,0};
        for(int distance=1;distance<=spell->distance;++distance){
            const Cell cell{origin.x+direction.x*distance,origin.y+direction.y*distance};
            if(!CurrentMap()->Contains(cell))continue;
            const Unit* first=nullptr;
            for(const auto& candidate:state_.units)
                if(!candidate.dead && candidate.cell==cell && (!first || candidate.slot.value<first->slot.value))first=&candidate;
            if(first && first->camp==Camp::Enemy)targets.push_back(first->slot);
        }
    } else targets=Targets(actor,center,spell->area,spell->target);
    if (spellId.value==23) targets.erase(std::remove(targets.begin(),targets.end(),actor),targets.end());
    if (targets.empty()) return Failure("No valid targets in spell area");
    if (spellId.value == 23) {
        if (targets.size()!=1) return Failure("Choose one original teleport target");
        if (const auto valid=ValidateTeleportDestination(targets.front(),destination);!valid.ok)return valid;
    }
    PendingAction action;
    action.command=CommandKind::Cast; action.actor=actor; action.sourceId=spellId.value; action.center=center; action.destination=destination;
    action.deferredSpellDeaths=true;
    action.steps.push_back({StepKind::Begin,actor,{}});
    if (spellId.value==34 || spellId.value==35) {
        // 0x2B593/5B1/5CF and 0x2B5F0/612/634 are whole-target passes.
        const std::array<int,3> passes=spellId.value==34?std::array<int,3>{17,18,19}:std::array<int,3>{26,22,27};
        for (const int pass:passes) for (const auto target:targets)
            action.steps.push_back({StepKind::SpellTarget,actor,target,pass});
    } else for (const auto target : targets) action.steps.push_back({StepKind::SpellTarget,actor,target,spellId.value});
    action.steps.push_back({StepKind::SpellCleanup,actor,{}});
    action.steps.push_back({StepKind::Finish,actor,{}});
    state_.pending=std::move(action);
    return Success();
}

CommandResult Game::ValidateTeleportDestination(RuntimeSlot slot,Cell destination) const {
    const auto* target=FindUnit(slot);const auto* map=CurrentMap();
    if(!target || !target->Alive() || !map || !map->Contains(destination))return Failure("Teleport destination is outside the source field");
    // ECFE:EDAC excludes the transported actor itself; an unchanged destination is legal.
    for(const auto& unit:state_.units)if(unit.slot!=slot && !unit.dead && unit.cell==destination)
        return Failure("Teleport destination is occupied");
    int job=target->form.value==28?1:target->job; //EE07 override precedes1C8CB flying test
    if(IsFlying(*target))job=19;
    int terrain=-1;if(job<0 || job>=29 || !TerrainAt(destination,terrain) || terrain<0 || terrain>=6)
        return Failure("Source teleport movement table or terrain is unbound");
    if(database_.moveCosts[job][terrain]==20)return Failure("Teleport destination is impassable"); //EE4E equality
    return Success();
}
CommandResult Game::ValidateTeleportItemTarget(RuntimeSlot actor,int index,Cell center,RuntimeSlot& target) const {
    target={};if(const auto check=CheckActor(actor);!check.ok)return check;
    const auto* unit=FindUnit(actor);
    if(index<0 || index>=8 || unit->inventory[index].Empty())return Failure("Invalid teleport inventory slot");
    const auto* item=FindItem(unit->inventory[index].item);
    if(!item || item->effectKind!=23)return Failure("Item is not the original teleport caller");
    if(unit->camp==Camp::Friend && (unit->sourceIdentityByte8!=24 || unit->maxMp<20))
        return Failure("Source teleport item requires identity24 and maximum MP20");
    const auto centers=TargetCenters(actor,item->useDistance,item->useLine);
    if(center==unit->cell || std::find(centers.begin(),centers.end(),center)==centers.end())return Failure("Teleport item center is outside its non-self range");
    auto targets=Targets(actor,center,item->useArea,item->target);
    targets.erase(std::remove(targets.begin(),targets.end(),actor),targets.end());
    if(targets.size()!=1)return Failure("Choose one original teleport item target");
    target=targets.front();return Success();
}
CommandResult Game::UseItem(RuntimeSlot actor, int index, Cell center, Cell destination) {
    if (const auto check = CheckActor(actor); !check.ok) return check;
    const auto* u = FindUnit(actor);
    if (index < 0 || index >= 8 || u->inventory[index].Empty()) return Failure("Invalid inventory slot");
    const auto* item = FindItem(u->inventory[index].item);
    if (!item || !SupportedItem(item->effectKind)) return Failure("Item has no supported use effect");
    if(item->effectKind==EasyExperiencePillEffect && (!IsEasy() || u->camp!=Camp::Friend || item->id.value!=EasyExperiencePillId))
        return Failure("Experience pill requires an Easy player character");
    if(item->effectKind==EasyRunningPillEffect && (!IsEasy() || u->camp!=Camp::Friend || item->id.value!=EasyRunningPillId || u->move>INT32_MAX-item->effectAmount))
        return Failure("Running pill cannot be used by this character");
    const auto centers = TargetCenters(actor,item->useDistance,item->useLine);
    if (std::find(centers.begin(),centers.end(),center) == centers.end()) return Failure("Item center outside range");
    // 1948B uses the distance plane to select the center;194DB collects a fresh area around it,
    // and 12140/12FC8 ray items (useLine=true, e.g. Ch27 Item 79 laser beam) collect along the ray.
    auto targets = item->useLine ? RayTargets(actor,center,item->useDistance) : Targets(actor,center,item->useArea,item->target);
    if (item->effectKind==23 && u->camp==Camp::Friend && (u->sourceIdentityByte8!=24 || u->maxMp<20))
        return Failure("Source teleport item requires identity24 and maximum MP20"); //19514..19526, not current MP
    if (item->effectKind==23) targets.erase(std::remove(targets.begin(),targets.end(),actor),targets.end());
    // 19324/11F60 retains every living camp/range target; cure helpers queue MISS for absent status.
    if (targets.empty()) return Failure("No affected living targets in item area");
    if (item->effectKind == 23) {
        RuntimeSlot transported;const auto chosen=ValidateTeleportItemTarget(actor,index,center,transported);if(!chosen.ok)return chosen;
        if(const auto valid=ValidateTeleportDestination(transported,destination);!valid.ok)return valid;
    }
    if ((item->effectKind == 20 || item->effectKind == 21 || item->effectKind == 24) && !FindSpell(SpellId(item->effectAmount)))
        return Failure("Item references an unknown spell");
    PendingAction action;
    action.command=CommandKind::Item; action.actor=actor; action.sourceId=item->id.value; action.inventoryIndex=index; action.center=center; action.destination=destination;
    action.deferredSpellDeaths=true;
    action.steps.push_back({StepKind::Begin,actor,{}});
    for (const auto target : targets) action.steps.push_back({StepKind::ItemTarget,actor,target,item->id.value});
    action.steps.push_back({StepKind::ItemCleanup,actor,{}});
    action.steps.push_back({StepKind::Finish,actor,{}});
    state_.pending=std::move(action);
    return Success();
}

CommandResult Game::Wait(RuntimeSlot actor) {
    if (const auto check = CheckActor(actor); !check.ok) return check;
    PendingAction action;
    action.command=CommandKind::Wait; action.actor=actor;
    action.center=state_.movePreview.active?state_.movePreview.origin:FindUnit(actor)->cell;
    action.destination=FindUnit(actor)->cell;
    action.steps={{StepKind::Begin,actor,{}},{StepKind::Finish,actor,{}}};
    state_.pending=std::move(action);
    return Success();
}

CommandResult Game::PreparePhysicalStep(int sourceHitCount) {
    if (state_.pending.fieldPhysical.active) return Failure("Field physical uses its original on-field consumer");
    if (!state_.pending.Active() || sourceHitCount<0 || sourceHitCount>65535) return Failure("Invalid physical step or source hit count");
    const auto& step=state_.pending.steps[state_.pending.cursor];
    if (step.kind!=StepKind::Physical && step.kind!=StepKind::Counter) return Failure("Current action step is not physical");
    const int count=Max(1,sourceHitCount); // original count helper substitutes one for a zero divisor
    if (state_.pending.physical.active) {
        return state_.pending.physical.stepCursor==state_.pending.cursor && state_.pending.physical.hitCount==count?
            Success():Failure("Physical result is already prepared for another hit sequence");
    }
    auto* actor=MutableUnit(step.actor);auto* target=MutableUnit(step.target);
    if (!actor || !actor->Alive() || !target || !target->Alive()) return Failure("Physical participants are unavailable");
    const auto* weapon=Weapon(*actor);
    if (!weapon) return Failure("Physical actor has no source weapon");
    int actorTerrain=-1,targetTerrain=-1;
    if(!TerrainAt(actor->cell,actorTerrain) || !TerrainAt(target->cell,targetTerrain))return Failure("Source physical terrain is not bound");
    auto& series=state_.pending.physicalSeries;
    if (!series.active) {
        series.active=true;series.actor=step.actor;series.target=step.target;series.kind=step.kind;
        // 2C3F6 consumes the same RNG once per attacking or countering series.
        series.extraStrikes=RandomModulo(state_.rng,100)<3?1:0;
    } else if (series.actor!=step.actor || series.target!=step.target || series.kind!=step.kind)
        return Failure("Physical series does not match the current step");
    PhysicalStepState prepared;prepared.active=true;prepared.actor=step.actor;prepared.target=step.target;
    prepared.stepCursor=state_.pending.cursor;prepared.initialHp=target->hp;prepared.hitCount=count;
    Unit projected=*target;
    const int critical=actor->job>=1 && actor->job<=24?database_.criticalPercent[actor->job-1]:0;
    prepared.result=PhysicalStrike(*actor,projected,weapon,state_.rng,actorTerrain,targetTerrain,critical);
    if (prepared.result.doubleStrike && !series.weaponDoubleAdded) {
        series.weaponDoubleAdded=true;++series.extraStrikes; // 2C45C..475, at most once per series, including MISS
    }
    // 2CEFE writes poison immediately, even when accuracy later reports MISS.
    // Its projected damage result is retained; real HP commits happen at 2C6E6.
    if (prepared.result.poisonRounds) {
        target->status[static_cast<unsigned>(Status::Poison)]=projected.status[static_cast<unsigned>(Status::Poison)];
        Emit({EventKind::StatusApplied,actor->slot,target->slot,target->cell,prepared.result.poisonRounds,3});
    }
    state_.pending.physical=prepared;++state_.revision;return Success();
}
CommandResult Game::AdvancePhysicalHit() {
    auto& prepared=state_.pending.physical;
    if (!prepared.active || prepared.stepCursor!=state_.pending.cursor || prepared.hitsApplied>=prepared.hitCount)
        return Failure("No unconsumed physical hit marker");
    auto* actor=MutableUnit(prepared.actor);auto* target=MutableUnit(prepared.target);
    if (!actor || !target) return Failure("Prepared physical participants are absent");
    const Number before=target->hp;
    ++prepared.hitsApplied;
    const Number accumulated=(prepared.result.damage*prepared.hitsApplied)/prepared.hitCount;
    target->hp=Max(0,prepared.initialHp-accumulated);
    const auto kind=state_.pending.steps[state_.pending.cursor].kind;
    Emit({prepared.result.hit?EventKind::PhysicalHit:EventKind::Miss,prepared.actor,prepared.target,target->cell,
        before-target->hp,kind==StepKind::Counter?1:0,prepared.result.critical});
    return Success();
}
CommandResult Game::CompletePhysicalStep() {
    const auto prepared=state_.pending.physical;
    if (!prepared.active || prepared.stepCursor!=state_.pending.cursor || prepared.hitsApplied!=prepared.hitCount)
        return Failure("Physical animation has unconsumed source hit markers");
    auto* actor=MutableUnit(prepared.actor);auto* target=MutableUnit(prepared.target);
    if (!actor || !target) return Failure("Prepared physical participants are absent");
    // Both original physical consumers leave HP0 alive until their outer
    //18DFF collection and1B2AD sweep. The shared Cleanup step owns that boundary.
    RecordPhysicalExperience(actor->slot,target->slot,prepared.result);
    auto& series=state_.pending.physicalSeries;
    if (target->hp>0 && series.extraStrikes>0) {
        const PendingStep next{series.kind,series.actor,series.target};
        --series.extraStrikes;
        state_.pending.steps.insert(state_.pending.steps.begin()+static_cast<std::ptrdiff_t>(state_.pending.cursor+1),next);
    } else series={}; // 2CAD8 kills the remainder when target HP reaches zero
    state_.pending.physical={};++state_.pending.cursor;++state_.revision;return Success();
}

CommandResult Game::PrepareSpellTarget(int sourceHitCount){
    if(!state_.pending.Active() || state_.pending.command!=CommandKind::Cast || sourceHitCount<1 || sourceHitCount>65535)
        return Failure("Invalid source spell target or original hit-count table value");
    const auto& step=state_.pending.steps[state_.pending.cursor];
    if(step.kind!=StepKind::SpellTarget || step.detail<0 || step.detail>9)return Failure("Source fullscreen hit consumer supports offensive spell0..9");
    if(state_.pending.spell.active)return state_.pending.spell.stepCursor==state_.pending.cursor && state_.pending.spell.hitCount==sourceHitCount?
        Success():Failure("Source spell result is already prepared with another hit count");
    auto* actor=MutableUnit(step.actor);auto* target=MutableUnit(step.target);const auto* spell=FindSpell(SpellId(step.detail));
    if(!actor || !actor->Alive() || !target || !target->Alive() || !spell)return Failure("Source spell participants or definition are unavailable");
    SpellStepState prepared;prepared.active=true;prepared.actor=step.actor;prepared.target=step.target;prepared.stepCursor=state_.pending.cursor;
    prepared.initialHp=SignedStatWord(*target,target->hp);prepared.hitCount=sourceHitCount;
    const auto eventsBefore=state_.events.size();const Number originalHp=target->hp;
    ApplySpellTarget(*actor,*target,*spell,false); // source19EA6 mutates HP/XP;2E0C6 restores only HP, keeping RNG/XP
    prepared.finalHp=SignedStatWord(*target,target->hp);prepared.miss=true;
    for(std::size_t n=eventsBefore;n<state_.events.size();++n)if(state_.events[n].kind==EventKind::SpellHit){
        prepared.rolledDamage=state_.events[n].value;prepared.miss=prepared.rolledDamage==0;}
    target->hp=originalHp;state_.events.resize(eventsBefore);
    state_.pending.spell=prepared;state_.pending.deferredSpellDeaths=true;++state_.revision;return Success();
}
CommandResult Game::AdvanceSpellHit(){
    auto& prepared=state_.pending.spell;
    if(!prepared.active || prepared.stepCursor!=state_.pending.cursor || prepared.hitMarkers==std::numeric_limits<std::uint32_t>::max())
        return Failure("No prepared source spell hit marker");
    if(prepared.miss)return Failure("Source2DEED ignores MISS mode5 returns; no HP or shake RNG marker exists");
    auto* target=MutableUnit(prepared.target);if(!target)return Failure("Prepared source spell target disappeared");
    if(prepared.hitsApplied<prepared.hitCount){
        const Number before=target->hp;++prepared.hitsApplied;
        const auto scaled=static_cast<std::int64_t>(prepared.initialHp-prepared.finalHp)*prepared.hitsApplied/prepared.hitCount;
        target->hp=StatWord(*target,prepared.initialHp-scaled); //2DE95 writes low16 with signed division and no extra clamp
        Emit({prepared.miss?EventKind::Miss:EventKind::SpellHit,prepared.actor,prepared.target,target->cell,before-target->hp,
            state_.pending.steps[state_.pending.cursor].detail});
    }
    ++prepared.hitMarkers;prepared.lastShakeX=1-RandomModulo(state_.rng,3); //2DECC runs even after all HP ordinals were applied
    ++state_.revision;return Success();
}
CommandResult Game::CompleteSpellTarget(){
    if(!state_.pending.spell.active || state_.pending.spell.stepCursor!=state_.pending.cursor ||
        (!state_.pending.spell.miss && state_.pending.spell.hitsApplied!=state_.pending.spell.hitCount))return Failure("Source spell animation has unconsumed HP markers");
    state_.pending.spell={};++state_.pending.cursor;++state_.revision;return Success();
}

bool Game::AdvanceAction() {
    if (!state_.pending.Active()) return false;
    if (state_.pending.waitSourceStage==WaitSourceStage::AwaitingTreasure) return false;
    if(state_.pending.special.active && state_.pending.special.stage!=SpecialCastStage::Finished)return false;
    if(state_.pending.fieldPhysical.active && state_.pending.fieldPhysical.stage!=FieldPhysicalStage::Complete)return false;
    if(state_.pending.field.active && state_.pending.field.stage!=FieldEffectStage::Finished)return false;
    if(state_.pending.spell.active){
        while(!state_.pending.spell.miss && state_.pending.spell.hitsApplied<state_.pending.spell.hitCount)if(!AdvanceSpellHit().ok)return false;
        return CompleteSpellTarget().ok;
    }
    const auto current=state_.pending.steps[state_.pending.cursor];
    if (current.kind==StepKind::Physical || current.kind==StepKind::Counter) {
        const auto* actor=FindUnit(current.actor);const auto* target=FindUnit(current.target);
        if (!state_.pending.physical.active && (!actor || !actor->Alive() || !target || !target->Alive())) {state_.pending.physicalSeries={};++state_.pending.cursor;return true;}
        const int count=state_.pending.physical.active?state_.pending.physical.hitCount:1;
        if (!PreparePhysicalStep(count).ok) return false;
        while (state_.pending.physical.hitsApplied<state_.pending.physical.hitCount) if (!AdvancePhysicalHit().ok) return false;
        return CompletePhysicalStep().ok;
    }
    if(current.kind==StepKind::PhysicalCleanup || current.kind==StepKind::SpellCleanup || current.kind==StepKind::ItemCleanup) {
        if(sourceOutcomeManaged_) {
            if(state_.pending.cleanup.stage==PhysicalCleanupStage::None) {
                state_.pending.cleanup.stage=PhysicalCleanupStage::Requested;
                Emit({current.kind==StepKind::SpellCleanup?EventKind::SpellCleanupRequested:current.kind==StepKind::ItemCleanup?EventKind::ItemCleanupRequested:EventKind::PhysicalCleanupRequested,state_.pending.actor,current.target,{}});
            }
            return false; // Context18DFF -> Story1B2AD ->18165 -> XP must complete first.
        }
        // Standalone owner has no source VM/presentation; keep the same post-series
        // death boundary, then use its explicitly generic reward policy once.
        for(auto& unit:state_.units)if(!unit.dead && !unit.retired && unit.hp==0) {
            RuntimeSlot killer=state_.pending.actor;
            for(auto it=state_.pending.steps.rbegin();it!=state_.pending.steps.rend();++it)
                if((it->kind==StepKind::Physical || it->kind==StepKind::Counter) && it->target==unit.slot){killer=it->actor;break;}
            FinalizeDeath(unit,killer);
        }
        ++state_.pending.cursor;++state_.revision;return true;
    }
    const auto step = state_.pending.steps[state_.pending.cursor++];
    auto* actor = MutableUnit(step.actor);
    auto* target = MutableUnit(step.target);
    if (!actor) { state_.pending={}; return false; }
    if (step.kind == StepKind::Begin) {
        CommitMove(step.actor);
        if (state_.pending.command == CommandKind::Cast) {
            if (const auto* spell=FindSpell(SpellId(state_.pending.sourceId))) actor->mp=StatWord(*actor,actor->mp-spell->mpCost);
        }
        Emit({EventKind::ActionBegan,step.actor,step.target,actor->cell,state_.pending.sourceId});
    } else if (step.kind == StepKind::SpellTarget && actor->Alive() && target && target->Alive()) {
        if (const auto* spell=FindSpell(SpellId(step.detail))) ApplySpellTarget(*actor,*target,*spell,!state_.pending.deferredSpellDeaths);
    } else if (step.kind == StepKind::ItemTarget && actor->Alive() && target && target->Alive()) {
        if (const auto* item=FindItem(ItemId(step.detail))) ApplyItemTarget(*actor,*target,*item);
    } else if (step.kind == StepKind::Finish) {
        if(state_.pending.command==CommandKind::SourceAttack){
            // 2B9F8 returns before caller1B2AD performs the death sweep. Retain
            // the completed receipt until Context restores its suspended caller.
            Emit({EventKind::SourceBattleComplete,actor->slot,{},actor->cell});++state_.revision;return true;
        }
        if(state_.pending.command==CommandKind::March){
            // Source14863 dispatches movement's pending D before10C5A; no Wait/rest or final-cell mode1 call.
            Emit({EventKind::MarchArrived,actor->slot,{},actor->cell});state_.pending={};++state_.revision;return true;
        }
        if (state_.pending.command == CommandKind::Wait && actor->Alive() && state_.pending.waitSourceStage==WaitSourceStage::None) {
            // Player167BF and AI111E7/122C0 skip rest after moving;1171C also checks poison/paralysis.
            if (state_.pending.center==state_.pending.destination && !actor->status[3] && !actor->status[4]) {
                const Number healed=Min(Max(0,actor->maxHp-actor->hp),actor->maxHp/5);
                actor->hp+=healed;
                if(healed)Emit({EventKind::Rested,actor->slot,actor->slot,actor->cell,healed});
            }
            if(sourceOutcomeManaged_ && actor->camp==Camp::Friend){
                // 167D3 opens the source treasure caller before10C5A marks acted and before caller C.
                state_.pending.waitSourceStage=WaitSourceStage::AwaitingTreasure;--state_.pending.cursor;
                Emit({EventKind::TreasureCheck,actor->slot,{},actor->cell});++state_.revision;return true;
            }
            CollectTreasure(*actor);
        }
        if (state_.pending.command==CommandKind::Item && !state_.pending.field.active) {
            // 0x1E46C/1E854: consume after effects. Reusable equipment/eyes are retained.
            if (const auto* item=FindItem(ItemId(state_.pending.sourceId)); item && item->consumable) {
                RemoveItem(*actor,state_.pending.inventoryIndex);
                Emit({EventKind::ItemConsumed,step.actor,{},actor->cell,1,item->id.value});
            }
        }
        if(state_.pending.deferredSpellDeaths){
            // Original1ABDF/12B8F calls1B2AD after the entire target/FX loop,
            // before the spell caller awards XP or marks the actor acted.
            for(auto& unit:state_.units)if(!unit.dead && !unit.retired && unit.hp==0)FinalizeDeath(unit,actor->slot);
        }
        if (actor->camp==Camp::Friend && state_.pending.command==CommandKind::Cast && state_.pending.cleanup.stage!=PhysicalCleanupStage::Complete && state_.pending.experienceLedger)
            AwardExperience(*actor,Min(99,state_.pending.experienceLedger/CasterLevel(*actor))); // player caller F0A1
        for (const auto& [slot,amount]:state_.pending.earnedExperience) if (auto* recipient=MutableUnit(slot);recipient && recipient->Alive())
            AwardExperience(*recipient,slot==state_.pending.actor?Min(99,amount):amount);
        if(state_.pending.deferAiCompletion){
            // Mode11:12A59 returns through1156C for a fresh physical evaluation.
            // Retain this completed action receipt until Context submits the
            // follow-up. The outer111E7 alone marks acted and enters D/C.
            Emit({EventKind::AiSubactionComplete,actor->slot,{},actor->cell});++state_.revision;return true;
        }
        actor->acted=true;
        Emit({EventKind::ActionComplete,actor->slot,{},actor->cell});
        state_.pending={};
        SyncParty();
        EvaluateOutcome();
    }
    return true;
}
void Game::ResolvePending() { while (state_.pending.Active() && AdvanceAction()) {} }

void Game::Recalculate(Unit& u) {
    Number attack=u.baseAttack, defense=u.baseDefense, hit=u.baseDexterity, evade=u.baseDexterity;
    for (const auto& slot:u.inventory) if (slot.Equipped()) if (const auto* item=FindItem(slot.item)) {
        attack+=item->attack; defense+=item->defense; hit+=item->hit; evade+=item->evade;
    }
    // Source x87 is configured PC=53; preserve distinct apply/rebuild roundoff paths.
    if (u.status[0]) attack=static_cast<Number>(static_cast<double>(attack)*1.15);
    if (u.status[1]) defense=static_cast<Number>(static_cast<double>(defense)*1.15);
    if (u.status[2]) { hit+=15; evade+=15; }
    u.attack=StatWord(u,attack); u.defense=StatWord(u,defense); u.hit=StatWord(u,hit); u.evade=StatWord(u,evade);
}
bool Game::ApplyStatus(Unit& u, Status status, RuntimeSlot source) {
    const auto index=static_cast<std::size_t>(status);
    if (u.status[index] || !u.Alive()) return false;
    u.status[index]=static_cast<std::uint8_t>(RandomModulo(state_.rng,4)+2);
    if (status==Status::Attack) u.attack=StatWord(u,u.attack+static_cast<Number>(static_cast<double>(u.attack)*0.15+1.0));
    else if (status==Status::Defense) u.defense=StatWord(u,u.defense+static_cast<Number>(static_cast<double>(u.defense)*0.15+1.0));
    else if (status==Status::Speed) { u.hit=StatWord(u,u.hit+15); u.evade=StatWord(u,u.evade+15); }
    Emit({EventKind::StatusApplied,source,u.slot,u.cell,u.status[index],static_cast<int>(index)});
    return true;
}

void Game::AwardExperience(Unit& u, Number amount, bool applyRewardMultiplier) {
    const bool mech=u.form.value==30 || u.form.value==31;
    const bool beginner=state_.difficulty==Difficulty::Beginner && u.camp==Camp::Friend;
    if (amount<=0 || (!u.unrestrictedProgression && (u.level==(mech?99:40) || (beginner && u.level>(mech?99:40))))) return;
    if(applyRewardMultiplier)amount=ExperienceReward(u,amount);
    if((IsEasy() || beginner) && u.camp==Camp::Friend)Emit({EventKind::ExperienceReceived,u.slot,u.slot,u.cell,amount,applyRewardMultiplier?-1:EasyExperiencePillId});
    Number total=u.experience+amount;
    while (total>=100) {
        ++u.level;
        const auto gain=[&](GrowthRange r) { return r.minimum+RandomModulo(state_.rng,r.maximumExclusive-r.minimum); };
        u.baseAttack=StatWord(u,u.baseAttack+Max(0,gain(u.growth.attack)));
        u.baseDefense=StatWord(u,u.baseDefense+Max(0,gain(u.growth.defense)));
        u.baseDexterity=StatWord(u,u.baseDexterity+Max(0,gain(u.growth.dexterity)));
        u.maxHp=StatWord(u,u.maxHp+Max(0,gain(u.growth.hp)));
        u.maxMp=StatWord(u,u.maxMp+Max(0,gain(u.growth.mp)));
        // Level gains increase maxima, not current HP/MP (0x1B9EB).
        for (const auto& [level,spell] : u.growth.learning) if (level==u.level && spell.value>=0 && spell.value<40) {
            const auto bit=std::uint64_t{1}<<spell.value;
            if (!(u.spellMask&bit)) { u.spellMask|=bit; Emit({EventKind::LearnedSpell,u.slot,u.slot,u.cell,spell.value}); }
        }
        Recalculate(u);
        Emit({EventKind::LevelUp,u.slot,u.slot,u.cell,u.level});
        total-=100;
        if (!u.unrestrictedProgression && ((mech && u.level==99) || (!mech && (u.level==30 || (beginner && u.level==40))))) total=0;
        // A multiplied award may cross more than one level. Beginner keeps the
        // original terminal40/99 and level30 XP reset; Easy remains unlimited.
    }
    u.experience=total;
}

void Game::ApplySpellTarget(Unit& caster, Unit& target, const Spell& spell,bool finalizeDeath) {
    const int id=spell.id.value;
    const auto heal=[&](Number amount) {
        const Number rolled=SpellJitter(amount,state_.rng);
        const Number actual=Min(rolled,target.maxHp-target.hp);
        target.hp=StatWord(target,target.hp+actual);
        Emit({EventKind::Healed,caster.slot,target.slot,target.cell,actual,id});
        return actual;
    };
    const auto cure=[&](int index) {
        if (target.status[index]) { target.status[index]=0; Emit({EventKind::StatusExpired,caster.slot,target.slot,target.cell,0,index}); }
    };
    if (IsHealing(id) || id==33) {
        if (id==33) { cure(3); cure(4); cure(5); }
        const Number amount=id==33 ? 800 : spell.damage;
        const Number healed=heal(amount);
        if (target.form.value<75) state_.pending.experienceLedger+=40*TargetLevel(target)*healed/Max(1,target.maxHp);
    } else if (id==17 || id==18 || id==19) {
        bool applied=false;
        for (int status=0;status<3;++status) if (id-17==status)
            applied=ApplyStatus(target,static_cast<Status>(status),caster.slot)||applied;
        if (applied) state_.pending.experienceLedger+=2*TargetLevel(target);
    } else if (id==20 || id==21) {
        const int status=id==20?3:4;
        if (target.status[status]) {
            const Number healed=heal(10);
            if (target.form.value<75) state_.pending.experienceLedger+=40*TargetLevel(target)*healed/Max(1,target.maxHp);
            cure(status);
            state_.pending.experienceLedger+=4*TargetLevel(target);
        }
    } else if (id==23) {
        target.cell=state_.pending.destination;
        Emit({EventKind::Teleported,caster.slot,target.slot,target.cell});
        state_.pending.experienceLedger+=10*TargetLevel(target);
    } else if (id==25) {
        if (target.acted) { target.acted=false;state_.pending.experienceLedger+=8*TargetLevel(target); }
    } else {
        const bool stateAttack=id==22 || id==26 || id==27;
        const int statusIndex=id==22?5:id==26?3:4;
        if (stateAttack && (target.status[statusIndex] || target.job==25 || target.job==26)) return;
        if (id>=10 && id<=12 && IsFlying(target)) return;
        Number amount=spell.damage;
        if (IsBlade(id)) {
            const int rate=id==24?15:id==28?20:id==29?12:18;
            amount=(SignedStatWord(caster,caster.attack)*rate)/10-SignedStatWord(target,target.defense);
        } else {
            if (RandomModulo(state_.rng,100)>=(stateAttack?50:spell.hitRate)) {
                Emit({EventKind::Miss,caster.slot,target.slot,target.cell,0,id}); return;
            }
            const int resistance=target.job>=1 && target.job<=28 ? database_.magicResistance[target.job-1] : 10;
            amount=stateAttack?10:static_cast<int>((static_cast<std::int64_t>(amount)*resistance)/10);
        }
        const Number damage=SpellJitter(amount,state_.rng);
        target.hp=StatWord(target,Max(0,target.hp-damage)); // negative blade damage intentionally has no max-HP cap
        Emit({EventKind::SpellHit,caster.slot,target.slot,target.cell,damage,id});
        if (target.form.value>=68) {
            Number experience=target.expPerLevel*target.level;
            if (target.hp>0) experience=experience*damage/Max(1,target.maxHp);
            state_.pending.experienceLedger+=experience;
        }
        if (stateAttack) {
            // 0x20535 has no HP test: duration draw/write and +8*raw level occur even on a lethal hit.
            target.status[statusIndex]=static_cast<std::uint8_t>(RandomModulo(state_.rng,4)+2);
            Emit({EventKind::StatusApplied,caster.slot,target.slot,target.cell,target.status[statusIndex],statusIndex});
            state_.pending.experienceLedger+=8*target.level;
        }
        if (target.hp<=0 && finalizeDeath) FinalizeDeath(target,caster.slot);
    }
}

void Game::ApplyItemTarget(Unit& caster, Unit& target, const Item& item) {
    const int kind=item.effectKind;
    if(kind==EasyRunningPillEffect) {
        target.move+=item.effectAmount;
        Emit({EventKind::Healed,caster.slot,target.slot,target.cell,item.effectAmount,item.id.value});
    } else if(kind==EasyExperiencePillEffect) {
        AwardExperience(target,item.effectAmount,false);
    } else if (kind==5 || kind==11) {
        const Number rolled=SpellJitter(item.effectAmount,state_.rng);
        Number& current=kind==5?target.hp:target.mp;
        const Number maximum=kind==5?target.maxHp:target.maxMp;
        const Number actual=Min(rolled,maximum-current);
        current=StatWord(target,current+actual);
        Emit({kind==5?EventKind::Healed:EventKind::ManaRestored,caster.slot,target.slot,target.cell,actual,item.id.value});
    } else if (kind==6 || kind==7) {
        const int index=kind==6?3:4;
        if (target.status[index]) {
            const Number healed=Min(SpellJitter(10,state_.rng),target.maxHp-target.hp);
            target.hp=StatWord(target,target.hp+healed);
            Emit({EventKind::Healed,caster.slot,target.slot,target.cell,healed,item.id.value});
        }
        target.status[index]=0;
        Emit({EventKind::StatusExpired,caster.slot,target.slot,target.cell,0,index});
    } else if ((kind>=8 && kind<=10) || (kind>=17 && kind<=19)) {
        Number* stat=kind==8?&target.baseAttack:kind==9?&target.baseDefense:kind==10?&target.baseDexterity:
            kind==17?&target.maxHp:kind==18?&target.maxMp:nullptr;
        if(stat)*stat=StatWord(target,*stat+item.effectAmount);
        else target.move=target.unrestrictedProgression?static_cast<int>(Min<Number,Number>(INT32_MAX,Number(target.move)+item.effectAmount)):static_cast<int>(WrapWord(target.move+item.effectAmount));
        Recalculate(target);
        Emit({EventKind::Healed,caster.slot,target.slot,target.cell,item.effectAmount,item.id.value});
    } else {
        const int sid=kind==20 || kind==21 || kind==24 ? item.effectAmount : ItemSpell(kind);
        if (const auto* source=FindSpell(SpellId(sid))) {
            Spell spell=*source;
            if (kind==13) spell.damage=item.effectAmount;
            ApplySpellTarget(caster,target,spell,!state_.pending.deferredSpellDeaths);
        }
    }
}

int Game::AddItem(Unit& unit, ItemId item) {
    for (int i=0;i<8;++i) if (unit.inventory[i].Empty()) { unit.inventory[i]={0,item}; return i; }
    return -1;
}
void Game::RemoveItem(Unit& unit, int index) {
    if (index<0 || index>=8) return;
    const auto tail=unit.inventory[7].item;
    for (int i=index;i<7;++i) unit.inventory[i]=unit.inventory[i+1];
    unit.inventory[7]={0x80,tail};
}
void Game::FinalizeDeath(Unit& unit, RuntimeSlot killer) {
    if (unit.dead) return;
    unit.hp=0; unit.dead=true;
    Emit({EventKind::Death,killer,unit.slot,unit.cell});
    if (unit.deathEvent>=0) TriggerEvent(unit.deathEvent);
    auto* recipient=MutableUnit(killer);
    if (!recipient || recipient->camp!=Camp::Friend) return;
    if (unit.dropGold>0) {
        const int amount=GoldReward(unit.dropGold);state_.gold+=amount;
        Emit({EventKind::GoldReceived,killer,unit.slot,unit.cell,amount});
    }
    if (unit.dropItem.Valid()) {
        if (AddItem(*recipient,unit.dropItem)>=0) Emit({EventKind::ItemReceived,killer,unit.slot,unit.cell,1,unit.dropItem.value});
        else Emit({EventKind::InventoryFull,killer,unit.slot,unit.cell,1,unit.dropItem.value});
    }
}
void Game::CollectTreasure(Unit& unit) {
    if (sourceOutcomeManaged_) return; // mutable flags/control + original confirmation caller owns source treasure
    if (unit.camp!=Camp::Friend || !CurrentMap()) return;
    for (const auto& treasure:CurrentMap()->treasures) {
        if (treasure.cell!=unit.cell || Includes(state_.collectedTreasures,treasure.sourceIndex)) continue;
        if (treasure.item.Valid()) {
            if (AddItem(unit,treasure.item)<0) { Emit({EventKind::InventoryFull,unit.slot,{},unit.cell,1,treasure.item.value}); continue; }
            Emit({EventKind::ItemReceived,unit.slot,{},unit.cell,1,treasure.item.value});
        }
        if (treasure.gold) { const int amount=GoldReward(treasure.gold); state_.gold+=amount; Emit({EventKind::GoldReceived,unit.slot,{},unit.cell,amount}); }
        if (treasure.event>=0) TriggerEvent(treasure.event);
        state_.collectedTreasures.push_back(treasure.sourceIndex);
    }
    const auto* map=CurrentMap();
    if (map->Contains(unit.cell) && !map->tileEvents.empty()) {
        const int event=map->tileEvents[static_cast<std::size_t>(unit.cell.y*map->width+unit.cell.x)];
        if (event>0) TriggerEvent(event);
    }
}
void Game::TriggerEvent(int event) {
    if (sourceOutcomeManaged_) return; // source 1A8F/C/D caller owns dispatch and may validly repeat D
    if (event<0 || Includes(state_.story.consumedEvents,event) || Includes(state_.story.pendingEvents,event)) return;
    state_.story.pendingEvents.push_back(event);
    Emit({EventKind::StoryTrigger,{},{},{},event});
}
CommandResult Game::ActivateEvent(int event) {
    if (Includes(state_.story.consumedEvents,event)) return Success();
    const auto* chapter=FindChapter(state_.chapter);
    if (chapter) for (const auto& spawn:chapter->spawns) {
        if (spawn.activationEvent==event &&
            std::find(state_.activatedSpawns.begin(),state_.activatedSpawns.end(),spawn.unit.sourceRecord)==state_.activatedSpawns.end() &&
            UnitAt(spawn.unit.cell)) return Failure("Spawn cell is occupied; event remains pending");
    }
    state_.story.consumedEvents.push_back(event);
    auto& pending=state_.story.pendingEvents;
    pending.erase(std::remove(pending.begin(),pending.end(),event),pending.end());
    if (chapter) for (const auto& spawn:chapter->spawns) {
        if (spawn.activationEvent!=event || std::find(state_.activatedSpawns.begin(),state_.activatedSpawns.end(),spawn.unit.sourceRecord)!=state_.activatedSpawns.end()) continue;
        Unit unit=spawn.unit;
        int nextSlot=0;
        for (const auto& current:state_.units) nextSlot=Max(nextSlot,current.slot.value+1);
        unit.slot=RuntimeSlot(nextSlot); unit.acted=false;unit.unrestrictedProgression=IsEasy()&&unit.camp==Camp::Friend; Recalculate(unit);
        state_.units.push_back(unit);
        state_.activatedSpawns.push_back(unit.sourceRecord);
        Emit({EventKind::Spawned,unit.slot,{},unit.cell});
    }
    SyncParty();
    return Success();
}

CommandResult Game::Recruit(CharacterId character, Camp camp) {
    if (!character.Valid()) return Failure("Recruit requires a character identity");
    auto current=std::find_if(state_.units.begin(),state_.units.end(),[&](const Unit& u){return u.character==character;});
    if (current==state_.units.end()) return Failure("Recruit character has not entered this map");
    current->camp=camp;current->unrestrictedProgression=IsEasy()&&camp==Camp::Friend; current->acted=false; current->retired=false;
    SyncParty();++state_.revision;
    return Success();
}
CommandResult Game::ActivateSourceGroup(int group) {
    const auto* chapter=FindChapter(state_.chapter);
    if (!chapter) return Failure("No active chapter");
    std::vector<const Spawn*> pending;
    for (const auto& spawn:chapter->spawns) if (spawn.activationGroup==group &&
        std::find(state_.activatedSpawns.begin(),state_.activatedSpawns.end(),spawn.unit.sourceRecord)==state_.activatedSpawns.end()) {
        if (!CurrentMap()->Contains(spawn.unit.cell)) return Failure("Source spawn position is unresolved");
        if (UnitAt(spawn.unit.cell)) return Failure("Source spawn position is occupied");
        pending.push_back(&spawn);
    }
    for (const auto* spawn:pending) {
        Unit unit=spawn->unit;int nextSlot=0;
        for (const auto& current:state_.units) nextSlot=Max(nextSlot,current.slot.value+1);
        unit.slot=RuntimeSlot(nextSlot);unit.acted=false;unit.unrestrictedProgression=IsEasy()&&unit.camp==Camp::Friend;Recalculate(unit);
        state_.units.push_back(unit);state_.activatedSpawns.push_back(unit.sourceRecord);
        Emit({EventKind::Spawned,unit.slot,{},unit.cell});
    }
    SyncParty();return Success();
}
CommandResult Game::Relocate(RuntimeSlot slot, Cell destination) {
    auto* unit=MutableUnit(slot);
    if (!unit || !CurrentMap() || !CurrentMap()->Contains(destination)) return Failure("Invalid script relocation");
    const auto* occupied=UnitAt(destination);
    if (occupied && occupied->slot!=slot) return Failure("Script destination is occupied");
    unit->cell=destination;
    Emit({EventKind::MoveCommitted,slot,{},destination});return Success();
}
CommandResult Game::SetSourceDeath(RuntimeSlot slot) {
    auto* unit=MutableUnit(slot);if(!unit)return Failure("Unknown source runtime slot");
    // 0x300BD writes the complete +5 flags byte to 1; it is not a combat death resolver.
    unit->dead=true;unit->acted=false;++state_.revision;return Success();
}
CommandResult Game::SetSourceCell(RuntimeSlot slot,Cell destination) {
    auto* unit=MutableUnit(slot);
    if(!unit || !CurrentMap() || !CurrentMap()->Contains(destination))return Failure("Invalid source cell");
    unit->cell=destination;++state_.revision;return Success();
}
CommandResult Game::SetFacing(RuntimeSlot slot,int facing) {
    auto* unit=MutableUnit(slot);if(!unit || facing<0 || facing>3)return Failure("Invalid source unit facing");
    unit->facing=facing;++state_.revision;return Success();
}
CommandResult Game::Retire(RuntimeSlot slot) {
    auto* unit=MutableUnit(slot);
    if (!unit) return Failure("Unknown runtime slot");
    unit->retired=true;unit->acted=true;++state_.revision;
    return Success();
}
CommandResult Game::DeployParty(const std::vector<CharacterId>& order) {
    if (state_.turn!=1 || state_.phase!=Camp::Friend || state_.pending.Active() || state_.movePreview.active ||
        std::any_of(state_.units.begin(),state_.units.end(),[](const Unit& u){return u.acted;}))
        return Failure("Deployment is available before the opening player action");
    const auto* chapter=FindChapter(state_.chapter);
    if (!chapter || order.empty() || order.size()>chapter->playerStarts.size()) return Failure("Invalid deployment count");
    SyncParty();
    std::vector<Unit> reordered;
    for (const auto character:order) {
        if (std::any_of(reordered.begin(),reordered.end(),[&](const Unit& u){return u.character==character;})) return Failure("Duplicate deployment character");
        const auto it=std::find_if(state_.party.begin(),state_.party.end(),[&](const Unit& u){return u.character==character && u.Alive();});
        if (it==state_.party.end()) return Failure("Character unavailable for deployment");
        reordered.push_back(*it);
    }
    for (const auto& u:state_.party) if (std::find(order.begin(),order.end(),u.character)==order.end()) reordered.push_back(u);
    state_.party=std::move(reordered);
    // The chosen prefix is explicit; unspecified living reserves remain undeployed.
    const auto result=LoadChapter(state_.chapter,true);
    if (!result.ok) return result;
    for (auto& u:state_.units) if (u.camp==Camp::Friend &&
        std::find(order.begin(),order.end(),u.character)==order.end()) u.retired=true;
    return Success();
}
CommandResult Game::ResolveStoryOutcome(BattleOutcome outcome) {
    if (state_.pending.Active()) return Failure("Finish the action before applying a story outcome");
    if (outcome==BattleOutcome::Ongoing) return Failure("Story outcome must end this battle");
    state_.outcome=outcome;
    const auto* chapter=FindChapter(state_.chapter);
    Emit({outcome==BattleOutcome::Victory?EventKind::ChapterComplete:EventKind::BattleDefeat,{},{},{},state_.chapter.value,chapter?chapter->next.value:-1});
    SyncParty();return Success();
}
void Game::EvaluateOutcome() {
    if (sourceOutcomeManaged_) return;
    if (state_.outcome!=BattleOutcome::Ongoing) return;
    const auto* chapter=FindChapter(state_.chapter); if (!chapter) return;
    bool friends=false,enemies=false,defeat=false,victory=false;
    for (const auto& unit:state_.units) {
        friends=friends||(unit.Alive() && unit.camp==Camp::Friend);
        enemies=enemies||(unit.Alive() && unit.camp==Camp::Enemy);
        if (unit.dead && std::find(chapter->defeatOnDeath.begin(),chapter->defeatOnDeath.end(),unit.character)!=chapter->defeatOnDeath.end()) defeat=true;
        if (unit.dead && std::find(chapter->victoryOnDeath.begin(),chapter->victoryOnDeath.end(),unit.character)!=chapter->victoryOnDeath.end()) victory=true;
    }
    bool mandatoryReinforcements=false;
    for (const auto& spawn:chapter->spawns) if (spawn.requiredForVictory && spawn.unit.camp==Camp::Enemy &&
        std::find(state_.activatedSpawns.begin(),state_.activatedSpawns.end(),spawn.unit.sourceRecord)==state_.activatedSpawns.end()) mandatoryReinforcements=true;
    if (!friends || defeat) {
        state_.outcome=BattleOutcome::Defeat; Emit({EventKind::BattleDefeat,{},{},{}});
    } else if (victory || (chapter->victoryWhenEnemiesGone && !enemies && !mandatoryReinforcements && state_.story.pendingEvents.empty())) {
        state_.outcome=BattleOutcome::Victory; Emit({EventKind::ChapterComplete,{},{},{},state_.chapter.value,chapter->next.value});
    }
}

void Game::StartPhase(Camp camp,bool initial) {
    state_.phase=camp;
    state_.sourcePhaseStage=SourcePhaseStage::None;
    state_.sourceAiSlotCursor=0;
    Emit({EventKind::PhaseChanged,{},{},{},static_cast<int>(camp),state_.turn});
    if (const auto* chapter=FindChapter(state_.chapter)) for (const auto& spawn:chapter->spawns) {
        const bool active=std::find(state_.activatedSpawns.begin(),state_.activatedSpawns.end(),spawn.unit.sourceRecord)!=state_.activatedSpawns.end();
        if (!active && spawn.activationGroup<0 && spawn.activationEvent<0 && spawn.entryTurn>=0 && spawn.entryTurn<=state_.turn && spawn.unit.camp==camp && !UnitAt(spawn.unit.cell)) {
            Unit unit=spawn.unit;
            int nextSlot=0;
            for (const auto& current:state_.units) nextSlot=Max(nextSlot,current.slot.value+1);
            unit.slot=RuntimeSlot(nextSlot);unit.acted=false;unit.unrestrictedProgression=IsEasy()&&unit.camp==Camp::Friend;Recalculate(unit);
            state_.units.push_back(unit);state_.activatedSpawns.push_back(unit.sourceRecord);
            Emit({EventKind::Spawned,unit.slot,{},unit.cell});
        }
        if (active && spawn.retirementTurn>0 && spawn.retirementTurn<=state_.turn)
            for (auto& unit:state_.units) if (unit.sourceRecord==spawn.unit.sourceRecord) {unit.retired=true;unit.acted=true;}
    }
    // Source17A53 clears ALL raw acted bits only at10C7E after the enemy or
    // friend card. NPC entry has no such clear. Preserve flags during the card.
    if(!sourcePhaseManaged_ || initial)
        for (auto& u:state_.units) if (u.camp==camp && u.Alive()) u.acted=false;
    if (sourcePhaseManaged_) {
        // B returns directly to player input. The first turn is not a phase transition.
        if (!initial) state_.sourcePhaseStage=SourcePhaseStage::TurnEvents;
        return;
    }
    if (const auto* chapter=FindChapter(state_.chapter)) for (const auto& event:chapter->turnEvents)
        if (event.turn==state_.turn && event.camp==camp) TriggerEvent(event.event);
    PhasePoison();PhaseCountdowns();
}
void Game::PhasePoison() {
    // 17FAE: whole-camp poison pass, then death processing and C, then countdowns.
    for (auto& u:state_.units) if (u.camp==state_.phase && u.Alive()) {
        if (u.status[3]) {
            const Number damage=u.maxHp/10; u.hp=Max(0,u.hp-damage);
            Emit({EventKind::PoisonTick,u.slot,u.slot,u.cell,damage,3});
            if (u.hp==0) FinalizeDeath(u,{});
        }
    }
}
void Game::PhaseCountdowns() {
    for (auto& u:state_.units) if (u.camp==state_.phase && u.Alive()) {
        for (int status=0;status<6;++status) if (u.status[status] && --u.status[status]==0) {
            Recalculate(u); Emit({EventKind::StatusExpired,u.slot,u.slot,u.cell,0,status});
        }
    }
}
CommandResult Game::ApplySourcePhasePoison() {
    if (state_.sourcePhaseStage!=SourcePhaseStage::TurnEvents || state_.pending.Active())
        return Failure("Source turn events have no pending poison boundary");
    PhasePoison();state_.sourcePhaseStage=SourcePhaseStage::Gate;++state_.revision;return Success();
}
CommandResult Game::CompleteSourcePhaseStatus() {
    if (state_.sourcePhaseStage!=SourcePhaseStage::Gate || state_.pending.Active())
        return Failure("Source C gate has no pending countdown boundary");
    PhaseCountdowns();state_.sourcePhaseStage=SourcePhaseStage::None;SyncParty();++state_.revision;return Success();
}
CommandResult Game::EndPhase() {
    if(sourceFieldView_ && sourceFieldView_->NativeContinuationPending())return Failure("Finish the original source continuation first");
    if(state_.pending.deferAiCompletion)return Failure("Source AI mode11 has an unfinished actor continuation");
    if (state_.sourcePhaseStage!=SourcePhaseStage::None) return Failure("Finish the source phase boundary first");
    if (state_.pending.Active()) return Failure("Finish the current action first");
    if (state_.movePreview.active) return Failure("Confirm or cancel the current move first");
    if (state_.outcome!=BattleOutcome::Ongoing) return Failure("Battle has ended");
    for (auto& unit:state_.units) if (unit.camp==state_.phase) {
        if(sourcePhaseManaged_){
            //17A53 tests raw flags81, not HP>0 or retired4. Only a wounded
            // eligible player receives10C5A; other camps/units keep their flags.
            if(state_.phase==Camp::Friend && !unit.dead && !unit.acted && !unit.status[3] && !unit.status[4] && unit.hp!=unit.maxHp){
                const Number before=unit.hp;unit.hp=Min(unit.maxHp,unit.hp+unit.maxHp/5);
                if(unit.hp!=before)Emit({EventKind::Rested,unit.slot,unit.slot,unit.cell,unit.hp-before});
                unit.acted=true;
            }
            continue;
        }
        // 17A53: ending the player phase rests unacted living friends with neither source status25 nor26.
        if(state_.phase==Camp::Friend && unit.Alive() && !unit.acted && !unit.status[3] && !unit.status[4]){
            const Number healed=Min(Max(0,unit.maxHp-unit.hp),unit.maxHp/5);unit.hp+=healed;
            if(healed)Emit({EventKind::Rested,unit.slot,unit.slot,unit.cell,healed});
        }
        unit.acted=true;
    }
    if (state_.phase==Camp::Friend) StartPhase(Camp::Npc);
    else if (state_.phase==Camp::Npc) StartPhase(Camp::Enemy);
    else { ++state_.turn; StartPhase(Camp::Friend); }
    SyncParty(); EvaluateOutcome();
    return Success();
}

CommandResult Game::StepAi() {
    if (state_.sourcePhaseStage!=SourcePhaseStage::None) return Failure("Source phase events and status are still pending");
    if (state_.phase==Camp::Friend) return Failure("Player phase uses player commands");
    if (state_.pending.Active()) return Failure("Finish the current action first");
    if (sourcePhaseManaged_) {
        // Preserve a C boundary for every stable slot, including other camps/dead/acted units.
        // Enemy priority passes inside 130D2/12DC6 remain a separate source-AI implementation.
        if (state_.sourceAiSlotCursor>=state_.units.size()) return EndPhase();
        const auto slot=state_.units[state_.sourceAiSlotCursor].slot;
        if (!CanAct(slot)) {
            ++state_.sourceAiSlotCursor;Emit({EventKind::AiBoundary,slot,{},{},0});return Success();
        }
        const auto submitted=SubmitAiAction(slot);
        if (submitted.ok) {++state_.sourceAiSlotCursor;++state_.revision;}
        return submitted;
    }
    RuntimeSlot slot;
    for (const auto& u:state_.units) if (u.camp==state_.phase && CanAct(u.slot)) { slot=u.slot; break; }
    if (!slot.Valid()) return EndPhase();
    return SubmitAiAction(slot);
}
CommandResult Game::SubmitAiAction(RuntimeSlot slot) {
    const auto* u=FindUnit(slot);
    if (u->hp<u->maxHp/2) {
        for (int i=0;i<8;++i) if (!u->inventory[i].Empty())
            if (const auto* item=FindItem(u->inventory[i].item); item && item->effectKind==5) return UseItem(slot,i,u->cell);
    }
    // Bounded, deterministic production AI. Exact DOS selection/tie-breaking remains to calibrate.
    for (const auto& spell:database_.spells) if (CanCast(slot,spell.id)) {
        const bool heal=IsHealing(spell.id.value);
        if (!(heal || spell.target==TargetKind::Hostile)) continue;
        for (const auto center:TargetCenters(slot,spell.distance,spell.line)) {
            const auto targets=Targets(slot,center,spell.area,spell.target);
            if (targets.empty()) continue;
            if (heal && std::none_of(targets.begin(),targets.end(),[&](RuntimeSlot s){ const auto* t=FindUnit(s);return t->hp<t->maxHp/2; })) continue;
            return Cast(slot,spell.id,center);
        }
    }
    const auto* weapon=Weapon(*u);
    if (!weapon) return Wait(slot);
    RuntimeSlot target;
    int nearest=std::numeric_limits<int>::max();
    for (const auto& candidate:state_.units) if (candidate.Alive() && Hostile(u->camp,candidate.camp)) {
        const int distance=Manhattan(u->cell,candidate.cell);
        if (distance<nearest) { nearest=distance; target=candidate.slot; }
    }
    if (!target.Valid()) return Wait(slot);
    const Cell targetCell=FindUnit(target)->cell;
    Cell best=u->cell; int score=std::numeric_limits<int>::max();
    for (const auto& reachable:Movement(slot)) if (reachable.canStop) {
        const int distance=Manhattan(reachable.cell,targetCell);
        const bool canAttack=distance>=weapon->rangeMin && distance<=weapon->rangeMax;
        const int candidateScore=canAttack?-1000-distance:distance;
        if (candidateScore<score) { score=candidateScore;best=reachable.cell; }
    }
    if (best!=u->cell) { const auto moved=Move(slot,best); if (!moved.ok) return moved; }
    const int distance=Manhattan(FindUnit(slot)->cell,targetCell);
    if (distance>=weapon->rangeMin && distance<=weapon->rangeMax) return Attack(slot,target);
    return Wait(slot);
}

bool Game::CanEquip(const Unit& unit, ItemId id) const {
    const auto* item=FindItem(id);
    if(!item || item->type<1 || item->type>31 || unit.job<0 || unit.job>=static_cast<int>(database_.equipTypes.size()))return false;
    const auto& types=database_.equipTypes[unit.job];
    return std::find(types.begin(),types.end(),item->type)!=types.end();
}
CommandResult Game::Equip(RuntimeSlot actor, int index) {
    if (state_.pending.Active() || (sourceFieldView_ && sourceFieldView_->NativeContinuationPending())) return Failure("Action is in progress");
    auto* u=MutableUnit(actor);
    if (!u || index<0 || index>=8 || u->inventory[index].Empty()) return Failure("Invalid inventory slot");
    const auto* item=FindItem(u->inventory[index].item);
    if (!item || item->type<1 || item->type>31 || u->job<0 || u->job>=29) return Failure("Item cannot be equipped");
    if (!CanEquip(*u,item->id)) return Failure("Class cannot equip this item type");
    for (auto& slot:u->inventory) if (slot.Equipped() && (slot.item.value<128)==(item->id.value<128)) slot.flags=0;
    u->inventory[index].flags=0x40;
    Recalculate(*u); SyncParty();
    Emit({EventKind::Equipped,actor,actor,u->cell,index,item->id.value});
    return Success();
}
CommandResult Game::GiveItem(RuntimeSlot actor, int index, RuntimeSlot recipient, int exchange) {
    if (state_.pending.Active() || (sourceFieldView_ && sourceFieldView_->NativeContinuationPending())) return Failure("Action is in progress");
    auto* src=MutableUnit(actor); auto* dst=MutableUnit(recipient);
    if (!src || !dst || src==dst || !dst->Alive() || index<0 || index>=8 || src->inventory[index].Empty()) return Failure("Invalid giver, recipient or item");
    if (Manhattan(src->cell,dst->cell)>1) return Failure("Recipient must be adjacent");
    const auto item=src->inventory[index].item;
    const bool space=std::any_of(dst->inventory.begin(),dst->inventory.end(),[](const InventorySlot& s){return s.Empty();});
    if (space) { AddItem(*dst,item); RemoveItem(*src,index); }
    else {
        if (exchange<0 || exchange>=8 || dst->inventory[exchange].Empty()) return Failure("Recipient inventory full; choose an exchange slot");
        const auto returned=dst->inventory[exchange].item;
        RemoveItem(*dst,exchange);AddItem(*dst,item);RemoveItem(*src,index);AddItem(*src,returned);
    }
    Recalculate(*src);SyncParty(); //196FA only rebuilds the giver, including a full-inventory exchange
    Emit({EventKind::ItemReceived,actor,recipient,dst->cell,1,item.value});
    return Success();
}
CommandResult Game::DiscardItem(RuntimeSlot actor, int index) {
    if (state_.pending.Active() || (sourceFieldView_ && sourceFieldView_->NativeContinuationPending())) return Failure("Action is in progress");
    auto* unit=MutableUnit(actor);
    if (!unit || index<0 || index>=8 || unit->inventory[index].Empty()) return Failure("Invalid inventory slot");
    RemoveItem(*unit,index);Recalculate(*unit);SyncParty();++state_.revision;
    return Success();
}
CommandResult Game::Buy(RuntimeSlot actor, ItemId id) {
    if (state_.pending.Active() || (sourceFieldView_ && sourceFieldView_->NativeContinuationPending())) return Failure("Action is in progress");
    auto* u=MutableUnit(actor);const auto* item=FindItem(id);
    if (!u || !item || (IsEasyPill(id.value) && !IsEasy()) || item->price<0 || state_.gold<item->price) return Failure("Item unavailable or insufficient gold");
    if(item->type>=1 && item->type<=31){
        if(u->job<0 || u->job>=29)return Failure("Unbound equipment class");
        const auto& types=database_.equipTypes[u->job];
        if(std::find(types.begin(),types.end(),item->type)==types.end())return Failure("Class cannot buy this equipment");
    }
    if (AddItem(*u,id)<0) return Failure("Inventory is full");
    state_.gold-=item->price;SyncParty();Emit({EventKind::ItemReceived,actor,actor,u->cell,1,id.value});
    return Success();
}
CommandResult Game::Sell(RuntimeSlot actor, int index) {
    if (state_.pending.Active() || (sourceFieldView_ && sourceFieldView_->NativeContinuationPending())) return Failure("Action is in progress");
    auto* u=MutableUnit(actor);
    if (!u || index<0 || index>=8 || u->inventory[index].Empty()) return Failure("Invalid inventory slot");
    const auto* item=FindItem(u->inventory[index].item);
    if (!item) return Failure("Unknown item");
    const int price=static_cast<int>((static_cast<std::int64_t>(item->price)*3)/4); // source26581..26599
    RemoveItem(*u,index);state_.gold+=price;Recalculate(*u);SyncParty();Emit({EventKind::GoldReceived,actor,actor,u->cell,price});
    return Success();
}
CommandResult Game::Rest(int cost) {
    if (state_.pending.Active() || state_.movePreview.active || (sourceFieldView_ && sourceFieldView_->NativeContinuationPending())) return Failure("Resolve current action before resting");
    if (cost<0 || state_.gold<cost) return Failure("Insufficient gold");
    state_.gold-=cost;
    for (auto& u:state_.units) if (u.camp==Camp::Friend && u.Alive()) {u.hp=u.maxHp;u.mp=u.maxMp;u.status.fill(0);Recalculate(u);}
    SyncParty();++state_.revision;return Success();
}
void Game::SetStoryFlag(int id, int value) {
    for (auto& flag:state_.story.flags) if (flag.first==id) {flag.second=value;++state_.revision;return;}
    state_.story.flags.emplace_back(id,value);++state_.revision;
}
int Game::StoryFlag(int id) const {
    for (const auto& flag:state_.story.flags) if (flag.first==id) return flag.second;
    return 0;
}
void Game::SetStoryCursor(int function, int instruction, std::vector<int> stack) {
    state_.story.vmFunction=function;state_.story.vmInstruction=instruction;state_.story.vmStack=std::move(stack);++state_.revision;
}
std::vector<Event> Game::DrainEvents() { auto events=std::move(state_.events);state_.events.clear();return events; }

} // namespace fd2
