#pragma once
#include "CoreMinimal.h"
#include "Dom/JsonObject.h"
#include "InputCoreTypes.h"
#include "Styling/SlateBrush.h"

class AStoryDirector;
struct FDragonCanvas;

// CC treasure_video.py / info_video.py presentation of both:
//   (1) original map chest / hidden treasure coroutine (TacticalState["treasure"])
//   (2) original 0x18165 enemy drop & event reward coroutine (TacticalState["story_reward"])
// Input is forwarded once to the authoritative runtime; this class owns no game rules.
class FDragonTreasureUi
{
public:
    void Tick(AStoryDirector* Owner);
    bool Key(FKey Key);
    bool Pointer(FVector2D ReferencePosition,bool Click,bool Cancel=false);
    bool Modal()const;
    bool InventoryVisible()const;
    bool InventoryInteractive()const{return Stage==3&&InputReady();}
    bool IsStoryReward()const{return Mode==EMode::StoryReward;}
    float InventoryAlpha()const;
    float RowAlpha(int32 Index)const;
    TSharedPtr<FJsonObject> InventoryView()const;
    FString InventoryCaption()const;
    FString InventorySubPrompt()const;
    FString NewItemTileKey()const;
    void Draw(FDragonCanvas& Canvas)const;
    TSharedRef<FJsonObject> Diagnostics()const;
private:
    enum class EMode : uint8 { None, Treasure, StoryReward };
    EMode Mode=EMode::None;
    AStoryDirector* Director=nullptr;
    TSharedPtr<FJsonObject> State,OldInventory,PostInventory;
    FString Header,Message;
    FString CachedItemKind,CachedItemStat;
    int32 CachedContent=-1,CachedMessageSid=-1,CachedItemAmount=0,CachedActor=-1;
    float Now=0,PanelAt=0,MessageAt=0,ClosedAt=-1,InventoryAt=0,InventoryExit=-1;
    float PressAt=-1,InputDue=-1,SelectionAt=0,EffectAt=-1,EffectEnd=-1,AutoHoldUntil=-1;
    FKey DeferredKey;
    int32 Stage=-1,Selection=0,Typed=0,AudioGlyphs=0,RemovedRow=-1,EffectActor=-1,EffectLane=0;
    FString EffectItemKind,EffectGold;
    bool Skipped=false,Reorder=false,bPendingConfirmChoice=false;
    mutable FSlateBrush Panel,Portrait;
    struct FHit {FSlateRect Rect;int32 Index;};
    mutable TArray<FHit> Hits;
    static float Ease(float X);
    float TextStart()const;
    int32 TextLength()const;
    bool Typing()const;
    bool ChoiceButtonsReady()const;
    bool InputReady()const;
    void Cue(const TCHAR* Name)const;
    void Select(int32 Index);
    void DrawEffects(FDragonCanvas& Canvas)const;
    FVector2D EffectHead()const;
    TSharedPtr<FJsonObject> ActiveSourceObject(EMode& OutMode,int32& OutStage)const;
    TSharedPtr<FJsonObject> BuildPostReorderInventory(const TSharedPtr<FJsonObject>& Before,int32 DiscardedRow)const;
};
