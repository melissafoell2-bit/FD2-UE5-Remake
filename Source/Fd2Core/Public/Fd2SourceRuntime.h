#pragma once

#include "Fd2ScriptVm.h"
#include "Fd2SourceTarget.h"
#include <optional>
#include <functional>
#include <span>

namespace fd2 {

enum class SourcePlayerInventoryCommand : std::uint8_t { Use, Give, Equip, Discard };

enum class SourceDispatchKind : std::uint8_t { Intro, Gate, Event, Outro };
struct SourceDispatchRequest {
    SourceDispatchKind kind=SourceDispatchKind::Intro;
    ChapterId chapter=ChapterId(1);
    int event=-1;
    RuntimeSlot actor=RuntimeSlot(0); // C and D receive this as the sole cdecl argument
    bool deferGateOutcome=false; // real callers finish status or pending D after C returns
    bool directTreasure=false; // 167F4 calls D directly, preserving pending cell event1A8F
};
struct SourceDispatch {
    SourceDispatchRequest request;
    std::uint32_t entry=0;
    VmInitialRegisters registers;
    std::vector<std::uint32_t> arguments;
};
struct SourceDispatchCompletion {
    std::optional<SourceDispatchRequest> next;
    bool battleReady=false, campaignEnded=false;
    bool requiresInterchapterMenu=false; // source caller 23572 invokes 2389A between A and B
    bool requiresCallerCompletion=false;
    BattleOutcome outcome=BattleOutcome::Ongoing;
};
struct SourcePhaseMusicRequest {
    std::uint32_t sourcePc=0;
    int track=0,loopCount=0;
};
struct SourcePhaseMusicTables { std::span<const std::uint8_t> player,enemy; };
using SourcePhaseMusicConsumer=std::function<CommandResult(const SourcePhaseMusicRequest&)>;
enum class SourcePhasePreludeStage : std::uint8_t { Banner,Turn,Faulted };
struct SourcePhasePrelude {
    Camp camp=Camp::Enemy;
    int turn=0;
    SourcePhasePreludeStage stage=SourcePhasePreludeStage::Banner;
    bool actedCleared=false;
};
struct SourceFieldData {
    MapId map;
    int width=0,height=0;
    std::vector<std::uint8_t> control; // original FDFIELD control_raw bytes, mutable at runtime
    std::vector<std::uint8_t> cells; // original field header + four-byte cells, if supplied
    std::vector<std::uint8_t> shapeControls; // original four-byte control records, if supplied
};
struct SourcePromotionForm {
    ResourceIndex form;
    int job=-1,moveBonus=0;
    Growth growth;
};
struct SourceRuntimeData {
    std::array<std::uint32_t,30> introEntries{},outroEntries{},gateEntries{};
    std::array<std::uint32_t,90> eventEntries{};
    std::vector<SourceFieldData> fields;
    std::vector<Unit> characterTemplates; // raw named-character constructor results for E9ED
    std::vector<int> revivalCoefficients; // signed word table DS2397, empty means unbound
    std::vector<SourcePromotionForm> promotionForms; // source4BF25 new job/move and4BF69 growth
    std::vector<ItemId> specialPromotionItems; // source DS23D5 indexed by old form,255 means absent
};
enum class SourceTreasureStage : std::uint8_t { ConfirmOpen, FoundItem, ConfirmExchange, ChooseExchange, Result, Script };
struct SourceTreasureState {
    SourceTreasureStage stage=SourceTreasureStage::ConfirmOpen;
    RuntimeSlot actor;
    Cell cell;
    int plane=-1,kind=-1,content=-1;
    bool hidden=false;
    int message=421; // original chunk0 text index; item placeholders use source globals3AD9/3ADD
    ItemId exchangedItem;
};
struct SourceAiChoice {
    CommandKind command=CommandKind::None;
    Cell destination,center;
    RuntimeSlot target;
    int sourceId=-1,score=0;
};
struct SourceAiEvaluation {
    SourceAiChoice physical,spell,item;
    Number physicalValue=0;
    std::vector<Cell> physicalPath; // winning source movement path retained with its selected destination
};
struct SourceAiArrival {RuntimeSlot actor;Cell destination;int mode=0,objective=-1;};
enum class SourceMoveCaller : std::uint8_t { AiPhysical, AiWait, March, PlayerPreview };
struct SourceMoveState {
    SourceMoveCaller caller=SourceMoveCaller::AiWait;
    RuntimeSlot actor,target;
    std::vector<Cell> path; // includes origin; each subsequent cell commits once after its six source phases
    std::size_t nextCell=1;
    unsigned actorFocusCount=0; // original caller104C3 calls, including a zero-step physical route
    int cursorAfterMove=-1; // original1A83 assignment after122C0, -1 preserves it
    bool playerFacingsReset=false; // player161A2 reset has run; host still owns its20ms delay
    std::optional<SourceAiArrival> arrival;
};
struct SourcePlayerMoveCancel {
    RuntimeSlot actor;
    Cell focus;
    bool focusRequired=false; // moved cancel restores coordinates, then10432 focuses origin
    bool actionCommitted=false; // source3C53 from successful Give/Exchange prevents rollback
};
struct SourcePartyRevivalState {
    PartyIndex member;
    int cost=0,goldBefore=0,goldAfter=0; // original24314 commits cash before27D5F/27D67
};
enum class SourcePromotionStage : std::uint8_t { AwaitingForm, GrowthReady, GrowthPrepared, MoveReady, MovePrepared, ResultsComplete, AwaitingRestore };
struct SourcePromotionReceipt {
    unsigned index=0; //0..4 growth,5 movement
    int sid=0,gain=0;
    unsigned row=1,wordOffset=0,width=2;
    bool scroll=false; //1BCB0 before the nonzero growth text, never for movement
    int before=0;
};
struct SourcePartyPromotionState {
    PartyIndex member;
    ResourceIndex originalForm,targetForm;
    int originalJob=0,targetJob=0;
    ItemId consumedItem;
    int consumedInventory=-1;
    SourcePromotionStage stage=SourcePromotionStage::AwaitingForm;
    unsigned growthIndex=0,row=1;
    std::optional<SourcePromotionReceipt> receipt;
};
struct SourceMarchState {
    Cell destination;
    std::size_t nextSlot=0;
    RuntimeSlot actor={}; // valid until movement's pending D returns and CompleteMarchActor runs
    bool awaitingPhase=false; // original17A53 returns only after the automatic camps finish
};
struct SourceBattleState {
    RuntimeSlot actor,target;
    PendingAction suspendedAction;
    MovePreview suspendedMove;
};
enum class SourceCinematicStage : std::uint8_t { AwaitingStrike, PlayingStrike, Finished };
struct SourceCinematicBattleState {
    RuntimeSlot actor,target; // original2B9F8 arguments; side1 attacks target -> actor
    int sourceMode=0; // incoming4133, retained when original2BE7D changes the live global to1
    int background=0,secondaryBackground=0,platform=0; // BG.DAT main/remote and TAI.DAT IDs
    SourceCinematicStage stage=SourceCinematicStage::AwaitingStrike;
    unsigned side=0,strikeIndex=0,repeatRemaining=0;
    unsigned hitCount=0,hitsApplied=0;
    bool seriesPrepared=false,stopAfterLastHit=false;
    std::uint16_t seriesRandom=0; // one actual4C32B draw per2C329 invocation, including mode1
    std::uint32_t sourceHpScratch=0x000af8c0u; // previous original2C0F0/F5F8 saved VGA-row destination
};
struct SourceRuntimeState {
    MapId field; // original tactical/control/actor owner
    MapId cellResourceMap,shapeResourceMap; // independently replaced by original A22 resources
    bool usesCoreUnits=false;
    bool partyAllocationBound=false; // actual live DS:3BF7 A00; absent bytes remain unknown
    std::map<std::uint32_t,std::uint8_t> globals; // only explicitly bound/written source bytes
    std::vector<std::uint8_t> control,cells,shapeControls;
    std::array<std::uint8_t,32> flags{};
    std::map<std::uint32_t,std::uint8_t> unitExtensions;
    std::optional<SourceDispatchRequest> active;
    std::optional<SourceDispatchRequest> pendingDispatch;
    std::optional<SourceDispatchRequest> pendingGateCaller;
    std::optional<SourceTreasureState> pendingTreasure;
    bool awaitingInterchapterMenu=false,campaignEnded=false;
    VmInitialRegisters callerRegisters;
    // Native phase raster owns in-flight buffers/timing. A Context-only save
    // during this continuation is explicitly unsupported; idle bytes stay exact.
    std::optional<SourcePhasePrelude> phasePrelude;
    std::size_t phaseEventCursor=16;
    Camp phaseEventCamp=Camp::Friend;
    int phaseEventTurn=1;
    unsigned aiPass=0; // enemy1B002 priority pass then remaining-actor pass; NPC uses only0
    std::optional<SourceAiArrival> aiArrival;
    std::optional<SourceMarchState> march;
    std::optional<SourceBattleState> sourceBattle;
    std::optional<SourceCinematicBattleState> cinematicBattle; // ending2EC71 nonzero4133, independent of tactical actions
    std::optional<SourceMoveState> pendingSourceMove;
    std::optional<SourcePartyRevivalState> pendingPartyRevival;
    std::optional<SourcePartyPromotionState> pendingPartyPromotion;
    std::optional<RuntimeSlot> aiContinuation; // mode11: first spell, then re-evaluate physical/move using live state
};

// The UE story host owns a single ScriptVm and delegates source state to this
// context. Scene actors on maps 31/32 remain host-owned: usesCoreUnits=false
// leaves their unit bytes unmapped for the host's explicit presentation view.
class FD2CORE_API SourceRuntimeContext : public VmHost,public SourceFieldView {
public:
    static constexpr std::uint32_t UnitBuffer=0x40000000u;
    static constexpr std::uint32_t PartyBuffer=0x40010000u;
    static constexpr std::uint32_t ControlBuffer=0x40020000u;
    static constexpr std::uint32_t FlagBuffer=0x40030000u;
    static constexpr std::uint32_t CellBuffer=0x40040000u;
    static constexpr std::uint32_t ShapeBuffer=0x40080000u;
    CommandResult Configure(Game& game,SourceRuntimeData data);
    CommandResult ResetNewGame();
    CommandResult BindInitialPartyAllocation(std::span<const std::uint8_t> bytes,std::span<const std::uint8_t> known);
    CommandResult BindSourceMemoryPointer(std::uint32_t sourceGlobal,std::uint32_t pointer); // Story validates live heap role; zero detaches
    CommandResult SnapshotSourceMemory(std::uint32_t sourceGlobal,std::uint32_t& pointer,std::vector<std::uint8_t>& bytes,std::vector<std::uint8_t>& known) const;
    bool TranslateSourceMemory(std::uint32_t address,unsigned width,std::uint32_t& logical) const; // only current Core-owned physical ranges
    CommandResult ReloadField(MapId map,bool usesCoreUnits,std::span<const std::uint8_t> allocation={},std::span<const std::uint8_t> known={});
    CommandResult LoadEndingField(std::span<const std::uint8_t> allocation={},std::span<const std::uint8_t> known={}); // original DFD5(30)
    CommandResult ConstructSourceRosterRecord(Unit prototype,std::span<const std::uint8_t> raw26,std::uint8_t cacheSlot,
        std::span<const std::uint8_t> allocation80,std::span<const std::uint8_t> known80,
        std::vector<std::uint8_t>& bytes80,std::vector<std::uint8_t>& mask80) const;
    CommandResult ActivateSourceGroup(int group,std::span<const Unit> prototypes={}); // E296 appends E398 records in the same live1E00 owner
    CommandResult BindFieldIconCacheSlot(RuntimeSlot slot,std::uint8_t cacheSlot); // source sprite-cache byte+2 only; never mutates Game during candidate restore
    CommandResult ReplaceFieldCells(MapId resourceMap); // original E902 field pointer swap, preserves source3ACx and actors
    CommandResult ReplaceShapeControls(MapId resourceMap); // original E902 shape control pointer swap, no reload/reset
    CommandResult BeginFieldEffect(FieldEffectCaller caller); // reads actual source byte3AF9 before choosing caller route
    CommandResult PendingSpellRoute(SourceSpellRoute& route) const;
    CommandResult BeginSpecialCast(); //source1AB3B cursor0, typed outer special caller
    CommandResult CompleteSpecialCast(); //keeps source cleanup/presentation boundary
    CommandResult BeginItemCleanup(); //1E78E XP clear, then18DFF raw rewards before death sweep
    CommandResult CompleteItemDeathSweep();
    CommandResult CompleteItemCleanup(); //18165 return, playeracted / AIreset, XP discard; release Finish
    CommandResult BeginSpellCleanup(); //player18DFF / AI18D9B type3; same raw reward buffer
    CommandResult CompleteSpellDeathSweep(); //after original1B2AD before18165
    CommandResult CompleteSpellCleanup(); //after18165; player acted/level-divide/cap XP, AI clears XP

    CommandResult PendingPhysicalRoute(SourcePhysicalRoute& route) const;
    CommandResult FacePhysicalUnit(RuntimeSlot actor,RuntimeSlot target); // original1C792, presentation caller owns its exact boundary
    CommandResult ResetPhysicalFacings(); // original10C2C writes; host waits20ms separately
    CommandResult BeginFieldPhysical();
    CommandResult AdvanceFieldPhysicalRule();
    CommandResult CompleteFieldPhysicalStrike();
    static constexpr std::uint32_t PhysicalRewardBuffer=0x40200000u;
    CommandResult BeginPhysicalCleanup(); // original18DFF before death flags; captures raw3B records
    CommandResult CompletePhysicalDeathSweep(); // after Story1B2AD, before actual18165
    CommandResult CompletePhysicalCleanup(); // after18165 returns, consumes live3EC8 then releases Cleanup only
    CommandResult CompleteFieldEffect(); // preserves original3EC8 after Game releases its final pending action
    CommandResult BindGlobal(std::uint32_t address,unsigned width,std::uint32_t value);
    CommandResult ReadGlobal(std::uint32_t address,unsigned width,std::uint32_t& value) const;
    CommandResult ReadSourceSampleGate(bool& allowed) const; //231DE/2328D: byte3EF1, byte1E62, dword4133
    CommandResult BeginDispatch(const SourceDispatchRequest& request,SourceDispatch& dispatch);
    CommandResult CompleteDispatch(const VmState& vm,SourceDispatchCompletion& completion);
    CommandResult CompleteEndingTerminal(const VmState& vm,SourceDispatchCompletion& completion); // original A26:22BAA / A29:230BD self-loops; preserves VM stack/PC
    CommandResult CompleteCallerBoundary(SourceDispatchCompletion& completion);
    CommandResult ResumeInterchapterDispatch(SourceDispatchRequest& request);
    CommandResult BuyParty(PartyIndex member,ItemId item);
    CommandResult SellParty(PartyIndex member,int inventoryIndex);
    CommandResult EquipParty(PartyIndex member,int inventoryIndex);
    CommandResult GivePartyItem(PartyIndex from,int inventoryIndex,PartyIndex to,int exchangeIndex=-1);
    CommandResult ReorderParty(const std::vector<PartyIndex>& order);
    CommandResult PartyRevivalCost(PartyIndex member,int& cost) const;
    CommandResult ReviveParty(PartyIndex member); // synchronous legacy combination of both original boundaries
    CommandResult BeginPartyRevival(PartyIndex member); //24314 one cash subtraction, unit unchanged
    CommandResult CompletePartyRevival(); //after242D9 RET: whole flags byte0, HP=maxHP, MP unchanged
    CommandResult PartyPromotionTarget(PartyIndex member,ResourceIndex& target) const;
    CommandResult PromoteParty(PartyIndex member); // synchronous composition; presentation callers use stages below
    CommandResult BeginPartyPromotion(PartyIndex member); //282FB consumes the chosen special item only
    CommandResult CommitPartyPromotionForm(); //28336/3D after2D274 RET: new job/form
    CommandResult PreparePartyPromotionGrowth(); //1BC71 draw and3AE1 before text, receipt0..4
    CommandResult CommitPartyPromotionGrowth(); //1BCFD after136CC RET; gain0 completes without word write
    CommandResult PreparePartyPromotionMove(); //284D3 before SID596, no new random draw
    CommandResult CommitPartyPromotionMove(); //28521 after1439F RET, source3AE1 low byte
    CommandResult RecalculatePartyPromotionResults(); //28528 before240DE screen restore
    CommandResult CompletePartyPromotion(); //28535..49 after240DE: level1/XP0/HPMP full

    CommandResult BeginTreasure(RuntimeSlot actor); // consume Game TreasureCheck, or release Wait if no unopened box
    CommandResult ConfirmTreasure(bool accept,std::optional<SourceDispatchRequest>& dispatch);
    CommandResult AcknowledgeTreasure(); // FoundItem -> full-inventory question or Wait completion; Result -> completion
    CommandResult ChooseTreasureExchange(int inventoryIndex); // -1 cancels, source leaves replaced item in unopened box
    CommandResult RefreshOpenedTreasureCells(); // original F9AB visible-box shape increment, live flags/cells
    CommandResult EvaluateAi(RuntimeSlot actor,SourceAiEvaluation& evaluation); // source1197F/130D2/12DC6 scores and shared3Cxx results
    CommandResult CommitSourceMoveCell(Cell expected); //after source six phases: actual cell write then1118C
    CommandResult CompleteSourceMove(); //after original return, submits retained action or player preview
    CommandResult BeginPlayerSelection(RuntimeSlot actor); //15FFB/16005 before movement selection
    CommandResult PreparePlayerTargetSelection(const SourcePlayerTargetRequest& request,SourceTargetSelection& selection);
    CommandResult TargetSelectionAccepts(const SourceTargetSelection& selection,Cell cursor,bool& accepts) const;
    CommandResult ClearSourceTargetRange(); // only original cell byte3; no globals/units/RNG
    CommandResult BeginPlayerMove(RuntimeSlot actor,Cell destination); // selected source4BC3E route
    CommandResult PreparePlayerMoveMenu(); //161A2 reset before host20ms; not used for zero steps
    CommandResult CancelPlayerInventory(RuntimeSlot actor,SourcePlayerInventoryCommand command); //Give/Discard cancellation18E98 only
    CommandResult GivePlayerItem(RuntimeSlot actor,int inventorySlot,RuntimeSlot recipient,int exchangeSlot=-1);
    CommandResult CancelPlayerMove(SourcePlayerMoveCancel& result);
    bool NativeContinuationPending() const override { return state_.pendingSourceMove.has_value() || state_.pendingPartyRevival.has_value() || state_.pendingPartyPromotion.has_value() || state_.phasePrelude.has_value(); }
    CommandResult StepAi(); // one source1AF53/1B002 slot, preserving D/C boundary between slots
    CommandResult ContinueAiActor(RuntimeSlot actor); // consume AiSubactionComplete before any outer D/C
    CommandResult CompleteAiAction(RuntimeSlot actor); // after movement/action, before the source cell/D/C caller
    CommandResult BeginMarch(Cell destination); // original147EC: eligible player slots, source122C0 paths
    CommandResult StepMarch(); // submit one March action; after all actors, EndPhase; resume on next player input
    CommandResult CompleteMarchActor(RuntimeSlot actor); // after MarchArrived -> pending D; no per-actor C/rest/treasure
    CommandResult BeginSourceBattle(RuntimeSlot attacker,RuntimeSlot defender,int sourceMode); // original2B9F8, suspends outer Wait/action
    CommandResult CompleteSourceBattle(); // after SourceBattleComplete; restore caller frame, leave death sweep/XP to source caller
    CommandResult BeginCinematicBattle(RuntimeSlot actor,RuntimeSlot target,int sourceMode); // source2EC71/2B9F8, field30 only
    CommandResult PrepareCinematicStrike(unsigned hitCount); // after entry transition; once per side consumes shared RNG
    CommandResult AdvanceCinematicHit(); // every nonzero marker writes only transient scene unit+40; no tactical damage
    CommandResult CompleteCinematicStrike(); // after the complete frame latency; mode1 stops immediately after its final marker
    CommandResult CompleteCinematicBattle(); // after Finished, return to the same suspended Story VM call
    // Production17A53 caller: source music requests are synchronous and owned
    // by the host230BF body; the legacy method below is the raw D-table scan.
    CommandResult BeginPhaseCaller(Camp camp,int turn,SourcePhaseMusicTables tables,const SourcePhaseMusicConsumer& consume);
    CommandResult ClearPhaseActedFlags(); // original10C7E: all runtime flags&=7F, no facing writes
    CommandResult CompletePhasePrelude(SourcePhaseMusicTables tables,const SourcePhaseMusicConsumer& consume);
    CommandResult CompletePhaseCaller(SourcePhaseMusicTables tables,const SourcePhaseMusicConsumer& consume,SourceDispatchCompletion& completion);
    CommandResult BeginPhaseEvents(Camp camp,int turn);
    CommandResult NextPhaseEvent(std::optional<SourceDispatchRequest>& request); // scans live mutable control slots in source order
    CommandResult CellEvent(Cell cell,int mode,RuntimeSlot actor,std::optional<SourceDispatchRequest>& request);
    bool TerrainAt(MapId map,Cell cell,int& terrain) const override;
    std::uint64_t FieldRevision() const { return fieldRevision_; }
    VmMemoryResult ReadMemory(std::uint32_t address,unsigned width,std::uint32_t& value) override;
    VmMemoryResult WriteMemory(std::uint32_t address,unsigned width,std::uint32_t value) override;
    bool ReadProgressionNumber(std::uint32_t address,unsigned width,Number& value) override;
    bool WriteProgressionNumber(std::uint32_t address,unsigned width,Number value) override;
    bool OwnsCall(std::uint32_t address) const override;
    VmCallResult Call(ScriptVm& vm,const VmCall& call) override;
    const SourceRuntimeState& State() const{return state_;}
    std::string Serialize() const;
    CommandResult Deserialize(std::string_view bytes);
private:
    Game* game_=nullptr;
    SourceRuntimeData data_;
    SourceRuntimeState state_;
    std::uint64_t dataDigest_=0;
    std::uint64_t fieldRevision_=0; // cache invalidation only, not a second world snapshot
    // Derived pointers only. Source bytes remain the owner; extents are read
    // live because field/party changes can alter them without pointer writes.
    mutable bool sourcePointerCacheValid_=false;
    mutable std::array<std::uint32_t,6> sourcePointerCache_{};
    bool SourceMemoryRange(std::uint32_t sourceGlobal,std::uint32_t& logical,std::size_t& size) const;
    bool ReadUnitByte(bool party,std::uint32_t index,unsigned offset,std::uint8_t& value) const;
    bool WriteUnitBytes(bool party,std::uint32_t index,unsigned offset,unsigned width,std::uint32_t value);
    CommandResult SeedSourceFieldAllocation(std::span<const std::uint8_t> allocation,std::span<const std::uint8_t> known,
        std::map<std::uint32_t,std::uint8_t>& extensions) const;
    CommandResult PrepareSourceRosterUnits(std::span<Unit> units,std::span<const std::uint8_t> control,
        std::map<std::uint32_t,std::uint8_t>& extensions) const;
    CommandResult BuildSourceParty(MapId map,const std::vector<Cell>& starts,std::vector<Unit>& units,
        std::map<std::uint32_t,std::uint8_t>& extensions) const;
    CommandResult PartyCommandUnit(PartyIndex index,Unit*& unit);
    CommandResult PendingPromotionUnit(Unit*& unit,const SourcePromotionForm*& form);
    CommandResult ValidatePromotionState(const SourceRuntimeState& state) const;
    CommandResult EvaluateAiParts(RuntimeSlot actor,SourceAiEvaluation& evaluation,unsigned parts); //1 spell,2 item,4 physical
    CommandResult SubmitAiAfterSpell(RuntimeSlot actor);
    CommandResult QueueSourceMove(SourceMoveCaller caller,RuntimeSlot actor,std::vector<Cell> path,RuntimeSlot target={},std::optional<SourceAiArrival> arrival={},unsigned actorFocusCount=0,int cursorAfterMove=-1);
    CommandResult FinishTreasure();
};

} // namespace fd2
