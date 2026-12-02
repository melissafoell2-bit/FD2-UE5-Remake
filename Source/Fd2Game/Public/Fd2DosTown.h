#pragma once

#include "CoreMinimal.h"
#include "Fd2DosAssets.h"
#include "Fd2Core.h"
#include "InputCoreTypes.h"

class FFd2DosStory;

struct FFd2TownSaveSlot
{
    bool Occupied=false;
    int32 Chapter=-1; // one-based public chapter ID
};

enum class EFd2TownRequest : uint8 { None, Save, Load, ContinueIntro, ExitGame };
struct FFd2TownRequest
{
    EFd2TownRequest Kind=EFd2TownRequest::None;
    int32 Value=0; // save slot0..3
};

// The caller retains the native glyph renderer and disk/audio ownership.
struct FFd2TownCallbacks
{
    TFunction<void(FFd2IndexedCanvas&,const TArray<int32>&,int32,int32,int32,uint8,int32,bool)> DrawTokens;
    // Original271FA: foreground plus shadow76, transparent bg0, pitch0.
    TFunction<void(FFd2IndexedCanvas&,const TArray<int32>&,int32,int32,uint8)> DrawSaveSlotTokens;
    TFunction<TArray<FFd2TownSaveSlot>()> SaveSlots;
    TFunction<void(FName)> PresentationCue; // optional observer; never a transaction
    TFunction<bool(TArray<FColor>&,FString&)> ReadSourcePaletteBase;
    TFunction<void(TArray<FColor>&)> ReadCurrentPalette;
    TFunction<void(const TArray<FColor>&)> WriteSourcePalette;
    TFunction<double()> SourceSeconds;
    TFunction<bool(int32,int32,double,FString&)> RequestMusic; // synchronous230BF before the next allocation
};

class FD2GAME_API FFd2DosTown
{
public:
    const fd2::Unit* InformationUnit() const {return (bActive&&(Page==EPage::InfoItems||Page==EPage::InfoSpells||Page==EPage::InfoStats))?PartyUnit(Member):nullptr;}
    bool Initialize(FFd2DosAssets& InAssets,fd2::Game& InGame,FFd2DosStory& InStory,
                    FFd2TownCallbacks InCallbacks,FString& Error);
    bool Begin(const FFd2IndexedCanvas& PreviousScreen,FString& Error);
    void Close();
    bool Active() const { return bActive; }
    void Advance(double Seconds);
    void Render(FFd2IndexedCanvas& Canvas);
    bool HandleKey(const FKey& Key,bool Shift=false,bool Ctrl=false,bool Alt=false);
    bool HandlePointer(FIntPoint Pixel,bool Click);
    bool DrainRequest(FFd2TownRequest& Request);
    void CompleteExternalRequest(bool Success,const FString& Error=FString());
    TSharedPtr<FJsonObject> StateJson() const;
    FString LastError() const { return ErrorText; }
    bool PresentationActive() const { return RevivalActive||CashActive||PromotionActive||PromotionFlow!=EPromotionFlow::None; }
    uint64 PresentationRevision() const { return VisualRevision; }

private:
    friend class FFd2NativeProgressionUiTest;
    friend class FFd2DifficultyRulesTest;
    friend class FFd2OriginalTownRevivalTest;
    friend class FFd2OriginalTownCashTest;
    friend class FFd2OriginalTownPromotionTest;
    friend class FFd2OriginalTownPromotionFlowTest;
    friend class FBatch162KailasChurchPromotionFixTest;
    friend class FFd2NativeEarlySaveLabelsTest;
    friend class FFd2OriginalDeploymentOrderTest;
    enum class EPage : uint8 { Outer,Interior,Stock,Party,Inventory,Recipient,Exchange,Revive,Promote,SaveSlots,Deploy,Confirm,Message,External,InfoItems,InfoSpells,RevivalPresentation,CashPresentation,PromotionPresentation,InfoStats };
    enum class EAction : uint8 { None,Buy,Sell,Equip,Give,Info,Revive,Promote,Save,Load,Exit,Leave,SkipSave,BuyEquip };
    FFd2DosAssets* Assets=nullptr;
    fd2::Game* Game=nullptr;
    FFd2DosStory* Story=nullptr;
    FFd2TownCallbacks Callbacks;
    FFd2IndexedCanvas Previous;
    TSharedPtr<FJsonObject> Ui,Town,Interior,Shop,Backdrop;
    EPage Page=EPage::Outer,ReturnPage=EPage::Interior,StatsReturn=EPage::InfoItems;
    EAction Action=EAction::None,ConfirmAction=EAction::None;
    bool bActive=false,bSkipTown=false,bSavingBeforeIntro=false;
    bool bDeploymentCommitted=false; //28837 already reordered the persistent80B records.
    int32 TownOption=0,MenuIndex=0,Index=0,FirstVisible=0,Member=-1,Recipient=-1,InventorySlot=-1,ItemId=-1;
    int32 ConfirmationIndex=0,MessageId=-1,NameSid=-1,SecondarySid=-1,NumberValue=0;
    int32 DeploymentCount=0,SourceChapterIndex=-1;
    TArray<int32> Choices;
    TArray<bool> DeploymentSelected;
    TArray<FFd2TownRequest> Requests;
    double CashDuration=0;
    double Time=0.,ExitAt=-1.;
    FString ErrorText;
    enum class ERevivalStage : uint8 { InitialWait,Frames,FadeUp,Peak,FadeDown,FinalWait };
    bool RevivalActive=false;
    ERevivalStage RevivalStage=ERevivalStage::InitialWait;
    int32 RevivalIndex=0,RevivalFrameCount=0,RevivalPaletteWrites=0;
    double RevivalStarted=0.,RevivalElapsed=0.,RevivalRemaining=0.;
    uint64 VisualRevision=0;
    FFd2IndexedCanvas RevivalCanvas;
    TArray<FColor> RevivalBasePalette;
    TSharedPtr<FJsonObject> RevivalVisual;
    bool CashActive=false,CashRevivalTransaction=false;
    int32 CashSubframe=0,CashFrameCount=0,CashDrawCount=0;
    double CashStarted=0.,CashElapsed=0.,CashRemaining=0.;
    TArray<int32> CashDigits,CashTarget,CashOffsets;
    FFd2IndexedCanvas CashCanvas;
    TSharedPtr<FJsonObject> CashVisual;
    enum class EPromotionStage : uint8 { InitialFade,InitialWait,OldIdle,WhiteFade,NewIdle,FinalFade,Restore };
    bool PromotionActive=false;
    EPromotionStage PromotionStage=EPromotionStage::InitialFade;
    int32 PromotionIndex=0,PromotionFrame=0,PromotionLatency=0,PromotionBackground=0;
    int32 PromotionDrawCount=0,PromotionPaletteWrites=0;
    double PromotionStarted=0.,PromotionElapsed=0.,PromotionRemaining=0.;
    FFd2IndexedCanvas PromotionCanvas,PromotionPrevious;
    TArray<FColor> PromotionBasePalette;
    TSharedPtr<FJsonObject> PromotionVisual,PromotionOldAnimation,PromotionNewAnimation;
    enum class EPromotionFlow : uint8 { None,GreetingText,GreetingWait,ConfirmationText,Visual,IntroText,GrowthText,MoveText,MoveWait,Fault };
    EPromotionFlow PromotionFlow=EPromotionFlow::None;
    bool PromotionConfirmationReady=false;
    // Retained already-consumed lines for the external renderer; no new text,
    // substitutions, random draws or result transactions are performed here.
    TArray<TArray<int32>> PromotionTextHistory;
    int32 PromotionString=-1,PromotionTextCalls=0,PromotionScrollCalls=0,PromotionRestoreCopies=0;
    double PromotionCursorSeconds=0.;
    FFd2IndexedCanvas PromotionReturnCanvas;
    bool ResolvePromotionTarget(int32 PartyIdx,fd2::ResourceIndex& OutTarget) const;
    bool PreparePromotionVisual(int32 OldForm,int32 NewForm,TArray<FColor>& Base,TArray<FColor>& Current);
    void StartPromotionVisual(const FFd2IndexedCanvas& Screen,const TArray<FColor>& Base,double SourceTime);
    double AdvancePromotion(double Seconds);
    void AdvancePromotionFlow(double Seconds);
    bool PromotionResult(const fd2::CommandResult& Result);
    bool PromotionText(int32 Sid,uint32 Destination,bool FlushKeys);
    bool PromotionPortrait(int32 Form,double SourceTime);
    void RestorePromotionDialog();
    void DrawPromotionDialogRestoreStep(const FFd2IndexedCanvas& Dialog,int32 Top);
    void PrepareNextPromotionResult();
    void OpenPromotionSelection(double SourceTime=-1.);
    void OpenPromotionConfirmation();
    bool FinishPromotionConfirmation();
    void StepPromotion();
    void WritePromotionPalette(int32 Level,bool Add,double Wait);
    void DrawPromotionScene(bool NewForm,int32 Background,int32 Frame,int32 Offset=0);
    void DrawPromotionIdle(bool NewForm);
    void PromotionWaitBios(int32 Ticks);
    bool PrepareRevivalCash();
    void StartCash(const FFd2IndexedCanvas& Screen,int32 Before,int32 After,double SourceTime);
    bool StepCashDigits();
    void DrawCashFrame();
    double AdvanceCash(double Seconds);
    void FinishCash();
    bool PrepareRevival(TArray<FColor>& Base,TArray<FColor>& Current);
    void StartRevival(const FFd2IndexedCanvas& Screen,const TArray<FColor>& Base,double SourceTime);
    void AdvanceRevival(double Seconds);
    void StepRevival();
    void RevivalWaitBios(int32 Ticks);
    void DrawRevivalPose(int32 Pose);
    void DrawRevivalFrame();
    void WriteRevivalFade();
    void OpenRevivalSelection();
    bool RequestMusic(int32 Track,int32 LoopCount,double SourceSeconds=-1.);
    void Queue(EFd2TownRequest Kind,int32 Value=0);
    void OpenInterior(int32 Option);
    void OpenParty(EAction Purpose);
    void OpenInventory(EAction Purpose,int32 PartyIndex);
    void OpenStock();
    void OpenRecipients();
    void OpenDeployment();
    void CommitDeploymentSelection();
    bool ReorderDeployment(const std::vector<fd2::PartyIndex>& Order);
    bool MoveDeploymentIdentityFirst(int32 Identity);
    void FinishDeployment(bool Continue);
    void Ask(EAction Purpose,int32 StringId,EPage Back);
    void Message(int32 StringId,EPage Back);
    void Choose();
    void Cancel();
    void Confirm(bool Yes);
    void Execute(EAction Purpose);
    bool Accept(const fd2::CommandResult& Result,int32 FailureString=504);
    void MoveChoice(int32 Delta,bool Wrap=false);
    int32 Selected() const;
    int32 Frame(int32 Ticks=5) const;
    int32 Phase() const;
    const fd2::Unit* PartyUnit(int32 PartyIndex) const;
    TArray<int32> Tokens(int32 StringId,int32 Depth=0) const;
    void DrawString(FFd2IndexedCanvas& Canvas,int32 Sid,int32 X,int32 Y,uint8 Color=205,int32 Width=304,bool Shadow=true);
    void DrawName(FFd2IndexedCanvas& Canvas,const TCHAR* Table,int32 Id,int32 X,int32 Y,uint8 Color=205);
    void DrawNumber(FFd2IndexedCanvas& Canvas,fd2::Number Value,int32 X,int32 Y,int32 Bank,int32 Digits);
    void DrawImage(FFd2IndexedCanvas& Canvas,const FString& Key,int32 X,int32 Y,bool Mirror=false,int32 Color=-1);
    void DrawOuter(FFd2IndexedCanvas& Canvas);
    void DrawInterior(FFd2IndexedCanvas& Canvas,bool Menu);
    void DrawList(FFd2IndexedCanvas& Canvas);
    void DrawDeployment(FFd2IndexedCanvas& Canvas);
    void DrawPrompt(FFd2IndexedCanvas& Canvas,bool Confirmation,bool ShowWaitArrow=true);
    void DrawPartyInfo(FFd2IndexedCanvas& Canvas,bool Spells);
    void DrawPartyHeader(FFd2IndexedCanvas& Canvas,const fd2::Unit& Unit);
    void DrawBar(FFd2IndexedCanvas& Canvas,int32 X,int32 Y,fd2::Number Value,fd2::Number Maximum,int32 Bank);
};
