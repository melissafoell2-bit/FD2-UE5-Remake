#pragma once

#include "CoreMinimal.h"
#include "Fd2DosAssets.h"
#include "Fd2Core.h"
#include "InputCoreTypes.h"

enum class EFd2CommandGroup : uint8 { Field,Action,Item,System,Config };
enum class EFd2InventoryPurpose : uint8 { Use,Give,Equip,Discard,Exchange };
enum class EFd2MenuRequest : uint8 { Command,Inventory,Spell,Save,Load,Confirm,Cancel,ConfigChanged,MessageComplete };

struct FFd2MenuSaveSlot
{
    bool Occupied=false;
    int32 Chapter=-1; // one-based chapter, matching the host's four interchapter saves
    FString Modified;
    int32 Turn=0;
    FString Difficulty;
    FString Mode;
};
struct FFd2MenuRequest
{
    EFd2MenuRequest Kind=EFd2MenuRequest::Cancel;
    int32 Value=-1; // original command ID, actual inventory slot, spell ID, or save slot0..3
    int32 Detail=0; // inventory purpose; confirmation0/1; configuration's new raw0/1 value
    int32 RuntimeSlot=-1;
    EFd2CommandGroup Group=EFd2CommandGroup::Field;
};
struct FFd2MenuCallbacks
{
    TFunction<void(FFd2IndexedCanvas&,const TArray<int32>&,int32,int32,int32,uint8,int32,bool)> DrawTokens;
    // Original271FA: foreground plus shadow76, transparent bg0, pitch0.
    TFunction<void(FFd2IndexedCanvas&,const TArray<int32>&,int32,int32,uint8)> DrawSaveSlotTokens;
    TFunction<TArray<FFd2MenuSaveSlot>()> SaveSlots;
    TFunction<void(int32,int32)> PlaySourceSound; // FDOTHER chunk, subimage; host applies SFX setting
    TFunction<void(FFd2IndexedCanvas&)> DrawCommandCenterUnit; // source0x151D5 draws center unit after command images
    // Shared DS3C13/3C17. The owner supplies initialized/restored source globals;
    // opening a command or confirmation must not create a private clock.
    TFunction<bool(uint32& Phase,uint32& LastTick,FString& Error)> ReadSourceMenuClock;
    TFunction<bool(uint32 Phase,uint32 LastTick,FString& Error)> WriteSourceMenuClock;
    TFunction<double()> SourceSeconds;
    // Original no-key loop calls4BA64 before testing the menu clock. Field
    // redraw owns100C5/F636/FEF1 and optionally1843B, always WITHOUT FA24 cursor.
    TFunction<bool(FString& Error)> NoKeyLoop;
    TFunction<bool(bool MiniHud,FFd2IndexedCanvas& Destination,FString& Error)> FieldRedraw;
    TFunction<bool(uint32& Pointer,FString& Error)> ReadSourceFieldPointer; // DS3A51, >1 is a loaded field
    // Original command14B64/14F44/14DFC owns its memory, clock and copies.
    // All five are supplied together; other native menus keep their callers.
    TFunction<bool(const std::array<uint32,4>&,const std::array<uint32,4>&,int32,double,FString&)> BeginSourceCommandRing;
    TFunction<bool(double,int32,int32&,int32&,FString&)> ObserveSourceCommandRing;
    TFunction<bool(const std::array<uint32,4>&,const std::array<uint32,4>&,FString&)> ReconfigureSourceCommandRing;
    TFunction<bool(double,FString&)> CloseSourceCommandRing;
    TFunction<bool(FFd2IndexedCanvas&,FString&)> DrawSourceCommandRing;
    //149D4 commits each setting after14DFC and before reopening14B64.
    //The callback synchronously applies source globals, audio and host settings.
    TFunction<bool(int32 Index,int32 RawValue,double Seconds,FString& Error)> CommitSourceConfigChange;
};

// Source UI selection and indexed drawing only. The host executes rules and owns
// saves; compact display indexes never escape as inventory or runtime identities.
class FD2GAME_API FFd2DosMenus
{
public:
    const fd2::Unit* InformationUnit() const {return (Page==EPage::InfoItems||Page==EPage::InfoSpells||Page==EPage::InfoStats)?&Unit:nullptr;}
    bool Initialize(FFd2DosAssets& Assets,fd2::Game& Game,FFd2MenuCallbacks Callbacks,FString& Error);
    void OpenCommand(EFd2CommandGroup Group,FIntPoint CursorCellPixel,uint8 DisabledMask=0,
                     uint8 RawConfigValues=0,int32 RuntimeSlot=-1);
    void OpenInventory(const FFd2IndexedCanvas& Previous,const fd2::Unit& Unit,
                       EFd2InventoryPurpose Purpose,uint8 DisabledSlots=0);
    void OpenSpells(const FFd2IndexedCanvas& Previous,const fd2::Unit& Unit);
    void OpenUnitInfo(const FFd2IndexedCanvas& Previous,const fd2::Unit& Unit);
    void OpenSaveSlots(const FFd2IndexedCanvas& Previous,bool Save);
    void OpenConditions(const FFd2IndexedCanvas& Previous);
    void OpenConfirmation(const FFd2IndexedCanvas& Previous,int32 PromptStringId,int32 PortraitForm,
                          int32 RequestValue,int32 FollowupStringId=-1); // optional simultaneous second line, not a post-confirm message
    void OpenMessage(const FFd2IndexedCanvas& Previous,int32 MessageStringId,int32 PortraitForm,
                     double DelaySeconds=0.2,int32 RequestValue=0,int32 PreviousPromptStringId=-1);
    void Advance(double Seconds);
    void Render(FFd2IndexedCanvas& Canvas);
    bool HandleKey(const FKey& Key);
    bool HandlePointer(FIntPoint Pixel,bool Click);
    bool HandlePresentationChoice(int32 Index,bool Confirm);
    bool DrainRequest(FFd2MenuRequest& Request);
    void Close();
    bool Active() const;
    bool Faulted() const { return !ClockError.IsEmpty(); }
    const FString& Error() const { return ClockError; }
    TSharedPtr<FJsonObject> StateJson() const;
    // Read-only inventory view for the original treasure caller. It does not
    // open a second source menu, advance its clock, or issue an item command.
    TSharedPtr<FJsonObject> TreasureInventoryJson(const fd2::Unit& Owner,int32 Index) const;

private:
    friend class FFd2NativeProgressionUiTest;
    friend class FFd2OriginalMenuClockTest;
    friend class FFd2NativeEarlySaveLabelsTest;
    enum class EPage : uint8 { None,Command,Inventory,Spells,InfoItems,InfoSpells,SaveSlots,Conditions,Confirm,Message,InfoStats };
    FFd2DosAssets* Assets=nullptr;
    fd2::Game* Game=nullptr;
    FFd2MenuCallbacks Callbacks;
    TSharedPtr<FJsonObject> Ui;
    FFd2IndexedCanvas Previous;
    FFd2IndexedCanvas SourceBackground;
    bool HaveSourceBackground=false;
    fd2::Unit Unit;
    EPage Page=EPage::None,StatsReturn=EPage::InfoItems;
    EFd2CommandGroup Group=EFd2CommandGroup::Field;
    EFd2InventoryPurpose Purpose=EFd2InventoryPurpose::Use;
    FIntPoint Anchor;
    TArray<int32> Choices;
    TArray<FFd2MenuRequest> Requests;
    int32 Selected=0,OwnerSlot=-1,PromptSid=-1,PortraitForm=0,RequestValue=0,FollowupSid=-1,NumberValue=0;
    uint8 Disabled=0,ConfigValues=0;
    bool bSaving=false;
    double Time=0.;
    double MessageDelay=0.;
    int32 MessagePreviousSid=-1;
    uint32 SourcePhase=0,SourceLastTick=0;
    int32 ImagePhase=0,DisplaySelected=0;
    FString ClockError;
    bool SourceCommandActive=false;
    void CommandArguments(std::array<uint32,4>& Ids,std::array<uint32,4>& Flags) const;
    bool ObserveCommandScan(int32 Scan);
    bool ReadMenuClock();
    bool WriteMenuClock(uint32 Phase,uint32 LastTick);
    bool FinishMenuClock();
    bool RedrawSourceField(bool Command);
    void AdvanceMenuClock();
    void Begin(EPage Page);
    void Choose();
    void Cancel();
    void Queue(EFd2MenuRequest Kind,int32 Value=-1,int32 Detail=0);
    void Sound(int32 Sub);
    int32 CommandId(int32 Index) const;
    bool CanChoose(int32 Index) const;
    void MoveList(const FKey& Key);
    void DrawImage(FFd2IndexedCanvas& Canvas,const FString& Key,int32 X,int32 Y,bool Mirror=false,int32 Override=-1,bool ClipField=false);
    void DrawNumber(FFd2IndexedCanvas& Canvas,fd2::Number Value,int32 X,int32 Y,int32 Bank,int32 Digits);
    TArray<int32> Tokens(int32 StringId) const;
    void DrawString(FFd2IndexedCanvas& Canvas,int32 Sid,int32 X,int32 Y,uint8 Color=205,int32 Width=304,bool Shadow=false);
    void DrawHeader(FFd2IndexedCanvas& Canvas);
    void DrawInventory(FFd2IndexedCanvas& Canvas,bool Interactive);
    void DrawSpells(FFd2IndexedCanvas& Canvas,bool Interactive);
    void DrawSlots(FFd2IndexedCanvas& Canvas);
    void DrawConditions(FFd2IndexedCanvas& Canvas);
    void DrawBar(FFd2IndexedCanvas& Canvas,FIntPoint P,fd2::Number Value,fd2::Number Maximum,int32 Bank);
};
