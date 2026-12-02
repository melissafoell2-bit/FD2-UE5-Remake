#pragma once

#include <array>
#include <algorithm>
#include <cstdint>
#include <type_traits>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#ifndef FD2CORE_API
#define FD2CORE_API
#endif

namespace fd2 {

using Number = std::int64_t;
template<class A,class B> constexpr auto Min(A a,B b) { using T=std::common_type_t<A,B>;return std::min<T>(a,b); }
template<class A,class B> constexpr auto Max(A a,B b) { using T=std::common_type_t<A,B>;return std::max<T>(a,b); }
// Explicit values preserve existing Normal0 / Easy1 saves.
enum class Difficulty : std::uint8_t { Normal = 0, Easy = 1, Beginner = 2 };
inline constexpr bool IsValidDifficulty(Difficulty value) {
    return value==Difficulty::Normal || value==Difficulty::Easy || value==Difficulty::Beginner;
}
inline constexpr const char* DifficultyName(Difficulty value) {
    return value==Difficulty::Easy?"easy":value==Difficulty::Beginner?"beginner":"normal";
}
inline constexpr int BeginnerExperienceMultiplier = 3;
inline constexpr std::uint32_t DifficultyRulesVersion = 1;
inline constexpr int EasyMultiplier = 15;
inline constexpr int EasyStartingGold = 200000;
// Easy extension: retain every original item0..214 and the byte-sized inventory.
inline constexpr int EasyExperiencePillId = 215;
inline constexpr int EasyExperiencePillEffect = 25;
inline constexpr int EasyExperiencePillAmount = 20000;
inline constexpr int EasyExperiencePillPrice = 10;
inline constexpr int EasyRunningPillId = 216;
inline constexpr int EasyRunningPillEffect = 26;
inline constexpr int EasyRunningPillAmount = 10;
inline constexpr int EasyRunningPillPrice = 10;
inline bool IsEasyPill(int id) { return id==EasyExperiencePillId || id==EasyRunningPillId; }
inline constexpr std::array<int,15> EasyEquipment{11,29,43,42,51,61,71,75,130,143,155,163,171,177,191};
inline constexpr std::array<int,7> EasyPromotionItems{88,89,90,91,92,93,205};

// Id domains intentionally do not convert to each other or to integers implicitly.
template <class Tag> struct Id {
    int value = -1;
    constexpr Id() = default;
    constexpr explicit Id(int v) : value(v) {}
    constexpr bool operator==(const Id&) const = default;
    constexpr bool Valid() const { return value >= 0; }
};
using CharacterId = Id<struct CharacterTag>;
using RuntimeSlot = Id<struct SlotTag>;
using PartyIndex = Id<struct PartyIndexTag>;
using RosterRecordIndex = Id<struct RosterTag>;
using ResourceIndex = Id<struct ResourceTag>;
using ChapterId = Id<struct ChapterTag>;
using MapId = Id<struct MapTag>;
using ItemId = Id<struct ItemTag>;
using SpellId = Id<struct SpellTag>;

struct Cell { int x = 0; int y = 0; bool operator==(const Cell&) const = default; };
enum class Camp : std::uint8_t { Friend = 0, Npc = 1, Enemy = 2 };
enum class Status : std::uint8_t { Attack, Defense, Speed, Poison, Paralyze, Forbid };
enum class BattleOutcome : std::uint8_t { Ongoing, Victory, Defeat };
class FD2CORE_API SourceFieldView {
public:
    virtual ~SourceFieldView()=default;
    virtual bool TerrainAt(MapId map,Cell cell,int& terrain) const=0;
    virtual bool NativeContinuationPending() const { return false; }
};
// 0..3 preserve the DOS selector: enemy / non-enemy / NPC / player.
// AI transforms 0 -> 1 and nonzero -> 0 before collection.
enum class TargetKind : std::uint8_t { Hostile = 0, Friendly = 1, NpcOnly = 2, PlayerOnly = 3, Any = 4, Self = 5 };

struct InventorySlot {
    std::uint8_t flags = 0x80; // original bit7 empty, bit6 equipped
    ItemId item;
    bool Empty() const { return (flags & 0x80) != 0; }
    bool Equipped() const { return !Empty() && (flags & 0x40) != 0; }
};

struct GrowthRange { int minimum = 0; int maximumExclusive = 0; };
struct Growth {
    GrowthRange attack, defense, dexterity, hp, mp;
    std::vector<std::pair<int, SpellId>> learning;
};

struct Item {
    ItemId id;
    std::string name;
    int type = 32;
    int attack = 0, defense = 0, hit = 0, evade = 0;
    int special = 0, specialChance = 0;
    int rangeMin = 1, rangeMax = 1;
    int effectKind = 0, effectAmount = 0;
    int useDistance = 0, useArea = 0;
    bool useLine = false;
    TargetKind target = TargetKind::Friendly;
    int price = 0;
    bool consumable = true;
};

inline Item MakeEasyExperiencePill() {
    Item item;item.id=ItemId(EasyExperiencePillId);item.name="經驗丸";
    item.effectKind=EasyExperiencePillEffect;item.effectAmount=EasyExperiencePillAmount;
    // The DOS player selector accepts only0..3; range0/area0 selects the user.
    item.price=EasyExperiencePillPrice;item.target=TargetKind::PlayerOnly;return item;
}

inline Item MakeEasyRunningPill() {
    Item item;item.id=ItemId(EasyRunningPillId);item.name="跑步丸";
    item.effectKind=EasyRunningPillEffect;item.effectAmount=EasyRunningPillAmount;
    item.price=EasyRunningPillPrice;item.target=TargetKind::PlayerOnly;return item;
}

struct Spell {
    SpellId id;
    std::string name;
    int damage = 0, hitRate = 100, distance = 0, area = 0, mpCost = 0;
    bool line = false, reserved = false;
    TargetKind target = TargetKind::Hostile;
};

struct Unit {
    CharacterId character;
    RuntimeSlot slot;
    RosterRecordIndex sourceRecord;
    std::string name;
    Camp camp = Camp::Friend;
    Cell cell;
    ResourceIndex form;
    int sourceIdentityByte8 = -1; // retain raw +8 independently until producer mapping is proven
    int job = 1, race = 0, facing = 0;
    Number level = 1, experience = 0;
    Number hp = 1, maxHp = 1, mp = 0, maxMp = 0;
    Number baseAttack = 0, baseDefense = 0, baseDexterity = 0;
    Number attack = 0, defense = 0, hit = 0, evade = 0;
    int move = 4;
    bool unrestrictedProgression = false; // derived from campaign difficulty and camp, never a save authority
    int expPerLevel = 30;
    std::array<InventorySlot, 8> inventory{};
    std::uint64_t spellMask = 0;
    std::array<std::uint8_t, 6> status{};
    bool dead = false, acted = false, retired = false;
    int aiMode = 0;
    int deathEvent = -1;
    ItemId dropItem;
    int dropGold = 0;
    Growth growth;
    bool Alive() const { return !dead && !retired && hp > 0; }
};

struct Treasure {
    int sourceIndex = -1;
    Cell cell;
    ItemId item;
    int gold = 0;
    int event = -1;
};

struct Map {
    MapId id;
    int width = 0, height = 0;
    std::vector<std::uint8_t> terrain; // row-major, source movement type 0..5
    std::vector<int> tileEvents; // row-major original event ids, -1 if absent
    std::vector<Treasure> treasures;
    std::vector<Cell> sourcePlayerStarts; // original post-roster positions, including presentation map30
    bool Contains(Cell p) const { return p.x >= 0 && p.y >= 0 && p.x < width && p.y < height; }
};

struct TurnEvent { int turn = 1; Camp camp = Camp::Friend; int event = -1; };
struct Spawn {
    Unit unit;
    int activationEvent = -1;
    int entryTurn = 1;
    int retirementTurn = -1;
    bool requiredForVictory = true;
    int activationGroup = -1; // raw roster group is not a turn or event id
    bool startsActive = false;
};
struct Chapter {
    ChapterId id;
    MapId map;
    std::string name;
    std::vector<Cell> playerStarts;
    std::vector<Unit> initialParty;
    std::vector<Spawn> spawns;
    std::vector<TurnEvent> turnEvents;
    std::vector<CharacterId> defeatOnDeath;
    std::vector<CharacterId> victoryOnDeath;
    bool victoryWhenEnemiesGone = true;
    ChapterId next;
};

struct FD2CORE_API Database {
    std::string sourceVariant;
    std::vector<std::string> unresolvedRules;
    std::vector<Item> items;
    std::vector<Spell> spells;
    std::vector<Map> maps;
    std::vector<Chapter> chapters;
    std::array<std::array<int, 6>, 29> moveCosts{};
    std::array<std::array<int, 6>, 29> equipTypes{};
    std::array<int, 28> magicResistance{}; // source multiplier /10, job-1
    std::array<int, 24> criticalPercent{};
    std::vector<Unit> initialParty;
    int initialGold = 0;
    Database();
};

enum class EventKind : std::uint8_t {
    MovePreview, MoveCancelled, MoveCommitted, ActionBegan, PhysicalHit, SpellHit,
    Miss, Healed, ManaRestored, StatusApplied, StatusExpired, PoisonTick, Death,
    ItemReceived, GoldReceived, InventoryFull, ItemConsumed, Equipped, LevelUp,
    LearnedSpell, ActionComplete, PhaseChanged, ChapterComplete, BattleDefeat,
    StoryTrigger, Spawned, Teleported, Rested, AiBoundary, TreasureCheck, MarchArrived, SourceBattleComplete, AiSubactionComplete, PhysicalCleanupRequested, SpellCleanupRequested, ItemCleanupRequested, ExperienceReceived
};

struct Event {
    EventKind kind = EventKind::StoryTrigger;
    RuntimeSlot actor, target;
    Cell cell;
    Number value = 0;
    int detail = -1; // damage/gold/etc; spell/item/status/event source id
    bool critical = false;
};

enum class StepKind : std::uint8_t { Begin, Physical, Counter, SpellTarget, ItemTarget, Finish, PhysicalCleanup, SpellCleanup, ItemCleanup };
struct PendingStep { StepKind kind = StepKind::Begin; RuntimeSlot actor, target; int detail = -1; };
enum class CommandKind : std::uint8_t { None, Attack, Cast, Item, Wait, March, SourceAttack };
struct StrikeResult { bool hit = false, critical = false, killed = false, doubleStrike = false; Number damage = 0, experience = 0; int poisonRounds = 0; };
struct PhysicalStepState {
    bool active=false;
    RuntimeSlot actor,target;
    std::size_t stepCursor=0;
    Number initialHp=0;
    int hitCount=1,hitsApplied=0;
    StrikeResult result;
};
struct PhysicalSeriesState {
    bool active=false,weaponDoubleAdded=false;
    RuntimeSlot actor,target;
    StepKind kind=StepKind::Physical;
    int extraStrikes=0;
};
enum class SourcePhysicalRoute : std::uint8_t { Invalid, Battle, Field };
enum class FieldPhysicalStage : std::uint8_t { AwaitingStrike, PoisonFlash, CriticalFlash, Impact, Complete };
struct FieldPhysicalState {
    bool active=false,seriesActive=false;
    FieldPhysicalStage stage=FieldPhysicalStage::AwaitingStrike;
    RuntimeSlot actor,target;
    std::size_t stepCursor=0;
    int extraStrikes=0,strikeIndex=0,weaponStyle=-1;
    ItemId weapon;
    Number initialHp=0,finalHp=0,maxHp=0;
    Number attack=0,defense=0,accuracy=0;
    int criticalChance=0;
    StrikeResult result;
};
enum class PhysicalCleanupStage : std::uint8_t { None, Requested, AwaitingDeathSweep, AwaitingRewards, Complete };
struct PhysicalCleanupState {
    PhysicalCleanupStage stage=PhysicalCleanupStage::None;
    RuntimeSlot recipient; // player attacker or original AI defender, exactly as18165/1B9DA
    std::vector<RuntimeSlot> deaths; // original18DFF scan order, HP0 with dead bit still clear
    std::vector<std::uint8_t> rewardBytes; // frozen original type:u8,value:u16 records, not derived generic drops
};
// Original2A678 and2AF55 outer caller state; presentation keeps only its frame clock.
enum class SpecialCastKind : std::uint8_t { Blade, Summon };
enum class SpecialCastStage : std::uint8_t {
    Casting, AwaitingBladeTarget, BladeTarget, AwaitingSummonTail, SummonTail, AwaitingReturn, Finished
};
struct BladeTargetState {
    bool prepared=false;
    RuntimeSlot target;
    Number initialHp=0,rawDamage=0,displayDamage=0,experienceDelta=0;
    int divisor=1;
    std::uint8_t hitOrdinal=0; // original2ACA1 increments a byte, independently of fixed divisor
};
struct SpecialCastState {
    bool active=false;
    SpecialCastKind kind=SpecialCastKind::Blade;
    SpecialCastStage stage=SpecialCastStage::Casting;
    RuntimeSlot actor;
    SpellId spell;
    std::vector<RuntimeSlot> targets; // original selected byte-list order; one list across summon passes
    std::size_t targetIndex=0;
    Number scaledAttack=0,costMpBefore=0,costMpAfter=0;
    std::uint32_t costMarkers=0;
    BladeTargetState blade;
};
struct SpellStepState {
    bool active=false,miss=false;
    RuntimeSlot actor,target;
    std::size_t stepCursor=0;
    Number initialHp=0,finalHp=0; // Normal retains the original signed16 interpolation
    int hitCount=0,hitsApplied=0,lastShakeX=0;
    Number rolledDamage=0;
    std::uint32_t hitMarkers=0;
};
// The original caller chooses the presentation table; table24 is only an AI-side alias.
enum class FieldEffectCaller : std::uint8_t { PlayerSpell, AiSpell, Item, SummonTail };
enum class SourceSpellRoute : std::uint8_t { Invalid, Battle, Field };
FD2CORE_API SourceSpellRoute ResolveSourceSpellRoute(FieldEffectCaller caller,SpellId spell,bool simplifiedBattleEffects);
enum class FieldCostBoundary : std::uint8_t { None, BeforeVisual, AfterVisual };
enum class FieldEffectStage : std::uint8_t {
    AwaitingCost, AwaitingTarget, TargetCommitted, TeleportReady, TeleportDeparted, AwaitingPresentationEnd, Finished
};
enum class FieldNumberKind : std::uint8_t { None, Number, Miss };
struct FieldEffectReceipt {
    RuntimeSlot target;
    FieldNumberKind numberKind=FieldNumberKind::None;
    Number amount=0;
    int glyphBase=105; // original 1B823 glyph base: damage94, recovery105; MISS116,117,118,118
    Number hpBefore=0,hpAfter=0,mpBefore=0,mpAfter=0;
    int statusIndex=-1,statusBefore=0,statusAfter=0;
    Number experienceDelta=0;
    Cell origin,destination;
};
struct FieldEffectState {
    bool active=false;
    FieldEffectCaller caller=FieldEffectCaller::PlayerSpell;
    FieldEffectStage stage=FieldEffectStage::AwaitingTarget;
    FieldCostBoundary costBoundary=FieldCostBoundary::None;
    int literalCostSpell=-1,effectSpell=-1,sourceStyle=-1,itemEffectKind=-1;
    Number costMpBefore=0,costMpAfter=0;
    int savedMoveExperience=-1;
    bool costCommitted=false,singleTarget=false;
    std::size_t groupBegin=0,groupEnd=0;
    std::vector<RuntimeSlot> targets; // complete source visual list, even first-target-only helpers
    std::vector<FieldEffectReceipt> receipts; // source number queue for this whole visual group
};
enum class WaitSourceStage : std::uint8_t { None, AwaitingTreasure, Complete };
struct PendingAction {
    CommandKind command = CommandKind::None;
    RuntimeSlot actor;
    Cell center, destination;
    int sourceId = -1, inventoryIndex = -1;
    std::vector<PendingStep> steps;
    std::size_t cursor = 0;
    Number experienceLedger = 0;
    std::vector<std::pair<RuntimeSlot, Number>> earnedExperience;
    PhysicalStepState physical;
    PhysicalSeriesState physicalSeries;
    FieldPhysicalState fieldPhysical;
    PhysicalCleanupState cleanup;
    WaitSourceStage waitSourceStage=WaitSourceStage::None;
    SpellStepState spell;
    SpecialCastState special;
    bool deferredSpellDeaths=false;
    FieldEffectState field;
    bool deferAiCompletion=false; // original mode11 continues after spell before acted/D/C
    bool Active() const { return command != CommandKind::None && cursor < steps.size(); }
};

struct MovePreview { bool active = false; RuntimeSlot actor; Cell origin, destination; };
struct StoryState {
    std::vector<std::pair<int, int>> flags;
    std::vector<int> consumedEvents;
    std::vector<int> pendingEvents;
    std::vector<int> vmStack;
    int vmFunction = -1, vmInstruction = 0;
};
enum class SourcePhaseStage : std::uint8_t { None, TurnEvents, Gate };
struct GameState {
    Difficulty difficulty = Difficulty::Normal;
    std::uint32_t difficultyRulesVersion = DifficultyRulesVersion;
    bool easyStartingGoldGranted = false;
    ChapterId chapter;
    MapId map;
    int turn = 1;
    Camp phase = Camp::Friend;
    SourcePhaseStage sourcePhaseStage=SourcePhaseStage::None;
    std::size_t sourceAiSlotCursor=0;
    BattleOutcome outcome = BattleOutcome::Ongoing;
    std::uint16_t rng = 0;
    int gold = 0;
    std::vector<Unit> units; // slot identities never shift when a unit dies
    std::vector<Unit> party;
    std::vector<int> collectedTreasures;
    std::vector<RosterRecordIndex> activatedSpawns;
    MovePreview movePreview;
    PendingAction pending;
    StoryState story;
    std::vector<Event> events;
    std::uint64_t revision = 0;
};

struct CommandResult {
    bool ok = false;
    std::string message;
    explicit operator bool() const { return ok; }
};

struct ReachableCell { Cell cell; int remaining = 0; bool canStop = true; std::vector<Cell> path; };

FD2CORE_API std::uint16_t NextRandom(std::uint16_t& state);
FD2CORE_API int RandomModulo(std::uint16_t& state, Number divisor);
FD2CORE_API int Manhattan(Cell a, Cell b);
FD2CORE_API bool Hostile(Camp a, Camp b);
FD2CORE_API bool IsFlying(const Unit& unit);
FD2CORE_API Number TerrainAttack(Number attack, int terrain);
FD2CORE_API Number TerrainDefense(Number defense, int terrain);
FD2CORE_API Number SpellJitter(Number amount, std::uint16_t& state);
FD2CORE_API Number StatWord(const Unit& unit, Number value);
FD2CORE_API Number SignedStatWord(const Unit& unit, Number value);
FD2CORE_API StrikeResult PhysicalStrike(Unit& attacker, Unit& defender, const Item* weapon,
    std::uint16_t& rng, int attackerTerrain, int defenderTerrain, int baseCriticalPercent);

class FD2CORE_API Game {
public:
    CommandResult LoadDatabase(Database database);
    CommandResult NewGame(std::uint16_t seed = 0, ChapterId chapter = ChapterId(1), Difficulty difficulty = Difficulty::Normal);
    bool IsEasy() const { return state_.difficulty==Difficulty::Easy; }
    Number ExperienceReward(const Unit& recipient, Number base) const;
    int GoldReward(int base) const;
    void CompleteNewGameInitialization();
    void RefreshDifficultyUnits();
    CommandResult LoadChapter(ChapterId chapter, bool preserveParty = true, bool activateSourceDefaults = true);
    const GameState& State() const { return state_; }
    const Database& Data() const { return database_; }
    const Map* CurrentMap() const;
    bool TerrainAt(Cell cell,int& terrain) const;
    const Unit* FindUnit(RuntimeSlot slot) const;
    const Unit* UnitAt(Cell cell) const;
    const Item* FindItem(ItemId id) const;
    bool CanEquip(const Unit& unit, ItemId item) const;
    const Spell* FindSpell(SpellId id) const;
    bool CanAct(RuntimeSlot slot) const;
    bool CanCast(RuntimeSlot slot, SpellId spell) const;
    std::vector<ReachableCell> Movement(RuntimeSlot slot) const;
    std::vector<Cell> TargetCenters(RuntimeSlot actor, int distance, bool line = false) const;
    std::vector<RuntimeSlot> Targets(RuntimeSlot actor, Cell center, int area, TargetKind kind) const;
    std::vector<RuntimeSlot> RayTargets(RuntimeSlot actor,Cell directionCell,int length) const; //12140 source beam collector, nearest first
    CommandResult Move(RuntimeSlot actor, Cell destination); // preview, cancellable
    CommandResult CancelMove();
    CommandResult Attack(RuntimeSlot actor, RuntimeSlot target);
    CommandResult Cast(RuntimeSlot actor, SpellId spell, Cell center, Cell teleportDestination = Cell{-1,-1});
    CommandResult ValidateTeleportDestination(RuntimeSlot target,Cell destination) const; // original ECFE selector6, includes target current cell
    CommandResult ValidateTeleportItemTarget(RuntimeSlot actor,int inventorySlot,Cell center,RuntimeSlot& target) const; // original19514 identity/maxMP and non-self center
    CommandResult UseItem(RuntimeSlot actor, int inventoryIndex, Cell center, Cell teleportDestination = Cell{-1,-1});
    CommandResult Wait(RuntimeSlot actor);
    bool AdvanceAction(); // one source-ordered step; UI calls this at the corresponding animation boundary
    CommandResult BeginFieldPhysical(); // AI1BF9E continuation; source Context validates3AF9/caller
    CommandResult AdvanceFieldPhysicalRule(); // next poison/critical flash or committed Impact boundary
    CommandResult CompleteFieldPhysicalStrike(); // after original impact frames and bar interpolation
    CommandResult PreparePhysicalStep(int sourceHitCount); // computes RNG/result now; poison may apply, HP is unchanged
    CommandResult AdvancePhysicalHit(); // HP = initialHP - trunc(totalDamage * ordinal / hitCount)
    CommandResult CompletePhysicalStep(); // closes prepared step after its hit markers, once animation finishes
    CommandResult PrepareSpellTarget(int sourceHitCount); // original2D649 offensive0..9: calculate once, restore initial HP
    CommandResult AdvanceSpellHit(); // non-MISS mode5==1: HP, then shared shake RNG (even extra markers); MISS rejects
    CommandResult CompleteSpellTarget(); // MISS needs no markers; advances target only, death sweep follows all targets at Finish
    CommandResult BeginSpecialCast(); //2A678/2AF55 entry: commit move/cache AP, no MP/RNG
    CommandResult CommitSpecialCastCost(); //each original2E5E5 prefix hit==1 -> literal1A1D1
    CommandResult CompleteSpecialCastCasting(); //after the prefix's actual header[2] frames
    CommandResult PrepareBladeTarget(); //19F67 RNG/XP once, restore source initial HP
    CommandResult AdvanceBladeHit(); //2ACD9 low16 HP write; no RNG or early death
    CommandResult CompleteBladeTarget(); //after all suffix frames, even if no hit marker
    CommandResult CompleteSpecialCast(); //after full field return, or summon tail1AC3E; requests SpellCleanup
    CommandResult BeginFieldEffect(FieldEffectCaller caller,bool simplifiedBattleEffects=false); // consumes pending Begin, defers source MP; SummonTail enters after outer Begin
    CommandResult CommitFieldEffectCost(); // literal 1A1D1 boundary once; no target RNG
    CommandResult CommitFieldEffectTarget(); // one source post-visual mutator/receipt, no acted/death/XP award
    CommandResult CompleteFieldEffectTarget(); // next target only; complete group numbers stay readable
    CommandResult CommitFieldTeleportDeparture(); // first 1F99B byte write, source cell FF/FF
    CommandResult CommitFieldTeleportArrival(); // second 1F99B byte write, selected destination
    CommandResult CompleteFieldEffect(); // after group floating numbers; next summon pass or original cleanup caller
    void ResolvePending(); // synchronous native stepping; source cleanup still requires its real host continuation
    bool HasPendingAction() const { return state_.pending.Active(); }
    CommandResult EndPhase();
    CommandResult ApplySourcePhasePoison(); // after the complete source D turn-event scan, before C(actor0)
    CommandResult CompleteSourcePhaseStatus(); // after C returns, before evaluating the caller's outcome
    CommandResult StepAi(); // submits one legal action; never edits enemy HP to force a result
    CommandResult Equip(RuntimeSlot actor, int inventoryIndex);
    CommandResult GiveItem(RuntimeSlot actor, int inventoryIndex, RuntimeSlot recipient, int exchangeIndex = -1);
    CommandResult DiscardItem(RuntimeSlot actor, int inventoryIndex);
    CommandResult Buy(RuntimeSlot actor, ItemId item);
    CommandResult Sell(RuntimeSlot actor, int inventoryIndex);
    CommandResult Rest(int cost = 0);
    CommandResult ActivateEvent(int eventId);
    CommandResult ActivateSourceGroup(int group);
    CommandResult Relocate(RuntimeSlot slot, Cell destination);
    CommandResult SetSourceCell(RuntimeSlot slot, Cell destination);
    CommandResult SetSourceDeath(RuntimeSlot slot);
    CommandResult SetFacing(RuntimeSlot slot, int facing);
    CommandResult Recruit(CharacterId character, Camp camp = Camp::Friend);
    CommandResult Retire(RuntimeSlot slot);
    CommandResult DeployParty(const std::vector<CharacterId>& order);
    CommandResult ResolveStoryOutcome(BattleOutcome outcome);
    void SetSourceOutcomeManaged(bool enabled) { sourceOutcomeManaged_=enabled; }
    void SetSourcePartyManaged(bool enabled) { sourcePartyManaged_=enabled; }
    void SetSourcePhaseManaged(bool enabled) { sourcePhaseManaged_=enabled; }
    void SetSourceFieldView(const SourceFieldView* view) { sourceFieldView_=view; } // non-owning, source host lifetime
    void SetStoryFlag(int id, int value);
    int StoryFlag(int id) const;
    void SetStoryCursor(int function, int instruction, std::vector<int> stack);
    std::vector<Event> DrainEvents();
    std::string Serialize() const; // versioned binary, includes pending steps and presentation event queue
    CommandResult Deserialize(std::string_view bytes); // validates before replacing live state

private:
    friend class SourceRuntimeContext; // source VM memory writes still use this sole tactical state owner
    Database database_;
    GameState state_;
    bool databaseLoaded_ = false;
    bool sourceOutcomeManaged_ = false; // host binding, not mutable gameplay save data
    bool sourcePartyManaged_ = false;
    bool sourcePhaseManaged_ = false;
    const SourceFieldView* sourceFieldView_=nullptr;
    Unit* MutableUnit(RuntimeSlot slot);
    const Chapter* FindChapter(ChapterId id) const;
    const Item* Weapon(const Unit& unit) const;
    CommandResult CheckActor(RuntimeSlot actor) const;
    void Emit(Event event);
    void Recalculate(Unit& unit);
    bool ApplyStatus(Unit& unit, Status status, RuntimeSlot source);
    void AwardExperience(Unit& unit, Number amount, bool applyRewardMultiplier=true);
    void FinalizeDeath(Unit& unit, RuntimeSlot killer);
    void RecordPhysicalExperience(RuntimeSlot actor,RuntimeSlot target,const StrikeResult& result);
    CommandResult CompletePhysicalCleanupRules(Number experience);
    CommandResult CompleteSpellCleanupRules(Number experience);
    CommandResult CompleteItemCleanupRules(); //19324 acted then167B3 clear XP; no item XP award
    void EvaluateOutcome();
    void StartPhase(Camp camp,bool initial=false);
    void PhasePoison();
    void PhaseCountdowns();
    CommandResult SubmitAiAction(RuntimeSlot slot);
    void CommitMove(RuntimeSlot actor);
    void CollectTreasure(Unit& unit);
    void TriggerEvent(int eventId);
    void ApplySpellTarget(Unit& caster, Unit& target, const Spell& spell,bool finalizeDeath=true);
    void ApplyItemTarget(Unit& caster, Unit& target, const Item& item);
    CommandResult ConfigureFieldEffectGroup();
    int AddItem(Unit& unit, ItemId item);
    void RemoveItem(Unit& unit, int index);
    void SyncParty();
    std::string EncodeSourceActionFrame(const PendingAction& action,const MovePreview& preview) const;
    CommandResult DecodeSourceActionFrame(std::string_view bytes,PendingAction& action,MovePreview& preview) const;
};

} // namespace fd2
