#include "DragonTreasureUi.h"
#include "DragonCanvas.h"
#include "DragonSettings.h"
#include "DragonUiResources.h"
#include "StoryDirector.h"
#include "Dom/JsonValue.h"
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "Engine/Texture2D.h"
#include "Engine/World.h"
#include "UnrealClient.h"

namespace
{
int32 SafeInt(const TSharedPtr<FJsonObject>& Obj,const TCHAR* Key,int32 Default=0)
{
    int32 Out=Default;
    if(Obj.IsValid())Obj->TryGetNumberField(Key,Out);
    return Out;
}
bool SafeBool(const TSharedPtr<FJsonObject>& Obj,const TCHAR* Key,bool Default=false)
{
    bool Out=Default;
    if(Obj.IsValid())Obj->TryGetBoolField(Key,Out);
    return Out;
}
FString SafeStr(const TSharedPtr<FJsonObject>& Obj,const TCHAR* Key)
{
    FString Out;
    if(Obj.IsValid())Obj->TryGetStringField(Key,Out);
    return Out;
}
}

float FDragonTreasureUi::Ease(float X){X=FMath::Clamp(X,0.f,1.f);return X*X*(3-2*X);}
void FDragonTreasureUi::Cue(const TCHAR* Name)const
{
    if(Director&&Director->GetGameInstance())
        Director->GetGameInstance()->GetSubsystem<UDragonSettings>()->PlayCue(Name);
}
float FDragonTreasureUi::TextStart()const{return MessageAt+(Stage==0?.2f:.05f);}
int32 FDragonTreasureUi::TextLength()const{return (Stage==0?Header:Message).Replace(TEXT("\n"),TEXT("")).Len();}
bool FDragonTreasureUi::Typing()const{return Stage!=3&&!Skipped&&Typed<TextLength();}
bool FDragonTreasureUi::ChoiceButtonsReady()const
{
    if(Stage!=0&&Stage!=2)return false;
    if(Mode==EMode::StoryReward&&State.IsValid()&&State->HasField(TEXT("choice_ready")))
        return SafeBool(State,TEXT("choice_ready"),false);
    return true;
}
bool FDragonTreasureUi::Modal()const
{
    return (Stage>=0&&Stage!=5&&(ClosedAt<0||Now<ClosedAt+.16f))||InventoryVisible();
}
bool FDragonTreasureUi::InputReady()const
{
    if(!Modal()||Stage<0||Stage==5||ClosedAt>=0||InputDue>=0||Now<MessageAt||InventoryExit>=0)return false;
    if(SafeBool(State,TEXT("transition_hold"),false))return false;
    if(Mode==EMode::StoryReward&&Stage==3&&State.IsValid()&&State->HasField(TEXT("layout_ready"))&&!SafeBool(State,TEXT("layout_ready"),false))
        return false;
    return true;
}
bool FDragonTreasureUi::InventoryVisible()const
{
    return Stage==3||(InventoryExit>=0&&Now<InventoryExit+(Reorder?1.1f:.22f));
}
float FDragonTreasureUi::InventoryAlpha()const
{
    if(InventoryExit>=0)return 1-Ease((Now-InventoryExit-(Reorder?.88f:0.f))/.22f);
    return Ease((Now-InventoryAt-.14f)/.3f);
}
TSharedPtr<FJsonObject> FDragonTreasureUi::InventoryView()const
{
    if(!InventoryVisible())return nullptr;
    if(InventoryExit>=0)
    {
        if(!Reorder||Now-InventoryExit<(RemovedRow<7?.4f:.22f))return OldInventory;
        const TSharedPtr<FJsonObject>* LiveView=nullptr;
        if(State.IsValid()&&State->TryGetObjectField(TEXT("inventory_view"),LiveView)&&LiveView&&LiveView->IsValid())
            return *LiveView;
        return PostInventory.IsValid()?PostInventory:OldInventory;
    }
    const TSharedPtr<FJsonObject>* View=nullptr;
    return (State.IsValid()&&State->TryGetObjectField(TEXT("inventory_view"),View)&&View)?*View:nullptr;
}
FString FDragonTreasureUi::InventoryCaption()const
{
    if(!Director||!Director->GetGameInstance())return FString();
    auto* UI=Director->GetGameInstance()->GetSubsystem<UDragonUiResources>();
    const FString ItemStr=CachedContent>=0?UI->ItemName(CachedContent):FString();
    if(Mode==EMode::StoryReward)
        return ItemStr.IsEmpty()?FString(TEXT("丟棄")):FString(TEXT("丟棄換入："))+ItemStr;
    return ItemStr.IsEmpty()?FString(TEXT("交換")):FString(TEXT("交換："))+ItemStr;
}
FString FDragonTreasureUi::InventorySubPrompt()const
{
    if(!Director||!Director->GetGameInstance())return FString();
    auto* UI=Director->GetGameInstance()->GetSubsystem<UDragonUiResources>();
    const FString ItemStr=CachedContent>=0?UI->ItemName(CachedContent):FString();
    FString StatSuffix;
    if(!CachedItemStat.IsEmpty())
        StatSuffix=FString::Printf(TEXT("（%s %d）"),*CachedItemStat,CachedItemAmount);
    if(Mode==EMode::StoryReward)
    {
        return ItemStr.IsEmpty()
            ?FString(TEXT("道具欄已滿（8/8） · 請選擇一件舊道具丟棄（Esc / 右鍵：放棄）"))
            :FString::Printf(TEXT("道具欄已滿（8/8） · 新獲：%s%s · 選一件丟棄（Esc 放棄）"),*ItemStr,*StatSuffix);
    }
    return ItemStr.IsEmpty()
        ?FString(TEXT("道具欄已滿（8/8） · 請選擇一件舊道具放回（Esc / 右鍵：放棄）"))
        :FString::Printf(TEXT("道具欄已滿（8/8） · 寶箱：%s%s · 選一件放回（Esc 放棄）"),*ItemStr,*StatSuffix);
}
FString FDragonTreasureUi::NewItemTileKey()const
{
    return CachedItemKind.IsEmpty()?FString():(TEXT("tile_")+CachedItemKind);
}
float FDragonTreasureUi::RowAlpha(int32 Index)const
{
    if(InventoryExit<0||!Reorder||Index<RemovedRow)return 1;
    const float T=Now-InventoryExit;
    if(T<.22f)return Index==RemovedRow?1-Ease(T/.22f):1;
    if(RemovedRow<7&&T<.4f)return Index==RemovedRow?0:1-Ease((T-.22f)/.18f);
    return Ease((T-(RemovedRow<7?.4f:.22f)-.05f*(Index-RemovedRow))/.22f);
}

TSharedPtr<FJsonObject> FDragonTreasureUi::ActiveSourceObject(EMode& OutMode,int32& OutStage)const
{
    OutMode=EMode::None;OutStage=-1;
    if(!Director||!Director->TacticalState.IsValid())return nullptr;
    const TSharedPtr<FJsonObject>* TPtr=nullptr;
    if(Director->TacticalState->TryGetObjectField(TEXT("treasure"),TPtr)&&TPtr&&TPtr->IsValid()&&SafeBool(*TPtr,TEXT("active")))
    {
        const int32 TStage=SafeInt(*TPtr,TEXT("stage"),-1);
        if(TStage!=5)
        {
            OutMode=EMode::Treasure;OutStage=TStage;return *TPtr;
        }
    }
    const TSharedPtr<FJsonObject>* RPtr=nullptr;
    if(Director->TacticalState->TryGetObjectField(TEXT("story_reward"),RPtr)&&RPtr&&RPtr->IsValid()&&SafeBool(*RPtr,TEXT("active")))
    {
        OutMode=EMode::StoryReward;OutStage=SafeInt(*RPtr,TEXT("stage"),-1);return *RPtr;
    }
    if(TPtr&&TPtr->IsValid()&&SafeBool(*TPtr,TEXT("active"))&&SafeInt(*TPtr,TEXT("stage"),-1)==5)
    {
        OutMode=EMode::Treasure;OutStage=5;return *TPtr;
    }
    return nullptr;
}

TSharedPtr<FJsonObject> FDragonTreasureUi::BuildPostReorderInventory(const TSharedPtr<FJsonObject>& Before,int32 DiscardedRow)const
{
    if(!Before.IsValid())return nullptr;
    auto Out=MakeShared<FJsonObject>();
    Out->Values=Before->Values;
    Out->SetNumberField(TEXT("selected"),-1);

    TSharedPtr<FJsonObject> LiveUnit;
    if(Director&&Director->TacticalState.IsValid()&&Director->TacticalState->HasTypedField<EJson::Array>(TEXT("units")))
    {
        for(const auto& UV:Director->TacticalState->GetArrayField(TEXT("units")))
        {
            const auto U=UV->AsObject();
            if(U.IsValid()&&SafeInt(U,TEXT("slot"),-1)==CachedActor){LiveUnit=U;break;}
        }
    }
    if(LiveUnit.IsValid())
    {
        Out->SetNumberField(TEXT("unit_attack"),LiveUnit->GetNumberField(TEXT("attack")));
        Out->SetNumberField(TEXT("unit_defense"),LiveUnit->GetNumberField(TEXT("defense")));
        Out->SetNumberField(TEXT("unit_hit"),LiveUnit->GetNumberField(TEXT("hit")));
        Out->SetNumberField(TEXT("unit_evade"),LiveUnit->GetNumberField(TEXT("evade")));
        const TSharedPtr<FJsonObject>* OldExact=nullptr;
        const TSharedPtr<FJsonObject>* UnitExact=nullptr;
        if(Before->TryGetObjectField(TEXT("exact_numbers"),OldExact)&&OldExact&&OldExact->IsValid()&&
           LiveUnit->TryGetObjectField(TEXT("exact_numbers"),UnitExact)&&UnitExact&&UnitExact->IsValid())
        {
            auto NewExact=MakeShared<FJsonObject>();
            NewExact->Values=(*OldExact)->Values;
            NewExact->SetStringField(TEXT("unit_attack"),SafeStr(*UnitExact,TEXT("attack")));
            NewExact->SetStringField(TEXT("unit_defense"),SafeStr(*UnitExact,TEXT("defense")));
            NewExact->SetStringField(TEXT("unit_hit"),FString::Printf(TEXT("%lld"),static_cast<long long>(LiveUnit->GetNumberField(TEXT("hit")))));
            NewExact->SetStringField(TEXT("unit_evade"),FString::Printf(TEXT("%lld"),static_cast<long long>(LiveUnit->GetNumberField(TEXT("evade")))));
            Out->SetObjectField(TEXT("exact_numbers"),NewExact);
        }
    }

    const TArray<TSharedPtr<FJsonValue>>* OldRows=nullptr;
    if(!Before->TryGetArrayField(TEXT("rows"),OldRows)||!OldRows)return Out;

    TArray<TSharedPtr<FJsonObject>> Compact;
    for(const auto& V:*OldRows)
    {
        const auto R=V->AsObject();
        if(!R.IsValid())continue;
        const int32 Idx=SafeInt(R,TEXT("index"),-1);
        if(Idx==DiscardedRow)continue;
        auto Copy=MakeShared<FJsonObject>();
        Copy->Values=R->Values;
        Compact.Add(Copy);
    }
    auto NewRow=MakeShared<FJsonObject>();
    NewRow->SetNumberField(TEXT("index"),7);
    NewRow->SetBoolField(TEXT("enabled"),true);
    NewRow->SetNumberField(TEXT("id"),FMath::Max(0,CachedContent));
    NewRow->SetNumberField(TEXT("flags"),0);
    NewRow->SetStringField(TEXT("kind"),CachedItemKind.IsEmpty()?TEXT("item"):CachedItemKind);
    NewRow->SetStringField(TEXT("stat"),CachedItemStat);
    NewRow->SetNumberField(TEXT("amount"),CachedItemAmount);
    Compact.Add(NewRow);

    const TArray<TSharedPtr<FJsonValue>>* LiveInv=nullptr;
    const bool bHasLiveInv=LiveUnit.IsValid()&&LiveUnit->TryGetArrayField(TEXT("inventory"),LiveInv)&&LiveInv&&LiveInv->Num()==8;

    TArray<TSharedPtr<FJsonValue>> FinalRows;
    for(int32 I=0;I<Compact.Num()&&I<8;++I)
    {
        Compact[I]->SetNumberField(TEXT("index"),I);
        if(bHasLiveInv)
        {
            const auto InvSlot=(*LiveInv)[I]->AsObject();
            if(InvSlot.IsValid()&&SafeInt(InvSlot,TEXT("id"),-1)==SafeInt(Compact[I],TEXT("id"),-2))
                Compact[I]->SetNumberField(TEXT("flags"),SafeInt(InvSlot,TEXT("flags"),0));
        }
        FinalRows.Add(MakeShared<FJsonValueObject>(Compact[I]));
    }
    Out->SetArrayField(TEXT("rows"),FinalRows);
    return Out;
}

void FDragonTreasureUi::Tick(AStoryDirector* Owner)
{
    Director=Owner;Now=Owner->GetWorld()->GetTimeSeconds();
    if(!Owner->TacticalState)return;

    EMode NextMode=EMode::None;int32 Next=-1;
    const TSharedPtr<FJsonObject> New=ActiveSourceObject(NextMode,Next);
    if(Next>=0&&New.IsValid()&&!SafeStr(New,TEXT("error")).IsEmpty())
    {Owner->TacticalError=SafeStr(New,TEXT("error"));return;}

    // Hold auto-timed SID 434 ("那麼就放棄XX吧！") briefly so it remains clearly legible at 60fps.
    if(Next<0&&Mode==EMode::StoryReward&&Stage==4&&CachedMessageSid==434&&ClosedAt<0&&AutoHoldUntil>0.f)
    {
        if(Now<AutoHoldUntil)
        {
            if(InventoryExit>=0&&Now>=MessageAt){InventoryExit=-1;OldInventory.Reset();PostInventory.Reset();Cue(TEXT("panel_open"));}
            Typed=Skipped?TextLength():FMath::Clamp(FMath::FloorToInt((Now-TextStart())*20),0,TextLength());
            if(Modal()&&Stage!=3&&Typing()&&Typed/2>AudioGlyphs/2)Cue(TEXT("text_tick"));
            AudioGlyphs=Typed;
            return;
        }
        AutoHoldUntil=-1.f;
    }

    const int32 NextContent=New.IsValid()?SafeInt(New,TEXT("content"),-1):-1;
    const int32 NextMsgSid=New.IsValid()?SafeInt(New,TEXT("message_sid"),-1):-1;
    const bool bSameStageNewReward=(Next>=0&&Next!=5&&Next==Stage&&NextMode==Mode&&
        ((Next==1&&NextContent!=CachedContent)||(Next==4&&NextMsgSid!=CachedMessageSid&&NextMsgSid>=0)));

    if((Next!=Stage||NextMode!=Mode||bSameStageNewReward)&&!((Next<0||Next==5)&&ClosedAt>=0))
    {
        const int32 Previous=Stage;
        const EMode PrevMode=Mode;
        if(Next<0||Next==5)
        {
            if(Next==5&&Previous==0)Cue(TEXT("chest_open"));
            if(Previous==3&&State.IsValid())
            {
                const TSharedPtr<FJsonObject>* PrevInv=nullptr;
                if(State->TryGetObjectField(TEXT("inventory_view"),PrevInv)&&PrevInv)OldInventory=*PrevInv;
                RemovedRow=Selection;
                Reorder=bPendingConfirmChoice;
                PostInventory=Reorder?BuildPostReorderInventory(OldInventory,RemovedRow):nullptr;
                InventoryExit=Now;
                Stage=-1;Mode=EMode::None;State.Reset();ClosedAt=-1;AutoHoldUntil=-1.f;
                bPendingConfirmChoice=false;
                Cue(TEXT("panel_close"));
            }
            else if(Modal())
            {
                ClosedAt=Now;AutoHoldUntil=-1.f;bPendingConfirmChoice=false;Cue(TEXT("panel_close"));
            }
            else
            {
                Stage=Next;Mode=NextMode;bPendingConfirmChoice=false;
            }
        }
        else
        {
            const bool Opening=Previous<0||Previous==5||ClosedAt>=0;
            if(Previous==3&&State.IsValid())
            {
                const TSharedPtr<FJsonObject>* PrevInv=nullptr;
                if(State->TryGetObjectField(TEXT("inventory_view"),PrevInv)&&PrevInv)OldInventory=*PrevInv;
                RemovedRow=Selection;InventoryExit=Now;
                Reorder=(NextMode==EMode::Treasure)
                    ?(NextMsgSid==425)
                    :(bPendingConfirmChoice&&NextMsgSid!=434);
                PostInventory=Reorder?BuildPostReorderInventory(OldInventory,RemovedRow):nullptr;
                MessageAt=Now+(Reorder?1.1f:.22f)+.18f;PanelAt=MessageAt;
                Cue(TEXT("panel_close"));
            }
            else
            {
                MessageAt=Now;InventoryExit=-1;PostInventory.Reset();
                if(Opening)PanelAt=Now;
            }
            bPendingConfirmChoice=false;
            if(Opening||Next==3)Cue(TEXT("panel_open"));
            if(Next==3){InventoryAt=Now;EffectEnd=Now;}
            if(Previous==0&&PrevMode==EMode::Treasure&&Next!=0&&NextMsgSid!=412)Cue(TEXT("chest_open"));
            const bool bGoldFx=(Next==4&&(NextMsgSid==426||NextMsgSid==430||NextMsgSid==435));
            if(Next==1||bGoldFx)
            {
                EffectAt=Now;EffectEnd=Next==1?MAX_flt:Now+1.8f;EffectActor=SafeInt(New,TEXT("actor"),-1);
                const TSharedPtr<FJsonObject>* CellPtr=nullptr;
                const FIntPoint Cell=(New->TryGetObjectField(TEXT("cell"),CellPtr)&&CellPtr&&CellPtr->IsValid())
                    ?FIntPoint(SafeInt(*CellPtr,TEXT("x"),0),SafeInt(*CellPtr,TEXT("y"),0))
                    :FIntPoint::ZeroValue;
                EffectLane=Cell.X%2;
                EffectItemKind=Next==1?SafeStr(New,TEXT("item_kind")):FString();
                EffectGold=Next==1?FString():SafeStr(New,TEXT("gold_amount"));
                Owner->TreasureFxAt=Now;
                Owner->TreasureFxCell=Cell;
                Cue(TEXT("treasure"));
            }
            Stage=Next;Mode=NextMode;State=New;ClosedAt=-1;Skipped=false;AudioGlyphs=0;SelectionAt=Now;PressAt=-1;
            Selection=SafeInt(New,TEXT("selected"),0);
            CachedActor=SafeInt(New,TEXT("actor"),-1);
            CachedContent=NextContent;
            CachedMessageSid=NextMsgSid;
            if(NextContent>=0&&!SafeStr(New,TEXT("item_kind")).IsEmpty())
            {
                CachedItemKind=SafeStr(New,TEXT("item_kind"));
                CachedItemStat=SafeStr(New,TEXT("item_stat"));
                CachedItemAmount=SafeInt(New,TEXT("item_amount"),0);
            }
            else if(NextContent<0)
            {
                CachedItemKind.Empty();CachedItemStat.Empty();CachedItemAmount=0;
            }
            auto* UI=Owner->GetGameInstance()->GetSubsystem<UDragonUiResources>();
            UI->PrepareItemKindIcons();
            Header=UI->Tokens(New->GetArrayField(TEXT("header_tokens")));
            Message=UI->Tokens(New->GetArrayField(TEXT("message_tokens")));
            const int32 PortraitForm=SafeInt(New,TEXT("form"),-1);
            if(PortraitForm>=0)
            {
                UI->WarmCachedPortraitTextures(4,false);
                UI->PrepareDialoguePortrait(PortraitForm,false);
                if(Next==2||Next==3)UI->PrepareInformationPortrait(PortraitForm);
            }
            if(Mode==EMode::StoryReward&&Stage==4&&CachedMessageSid==434)
                AutoHoldUntil=TextStart()+TextLength()/20.f+.65f;
            else
                AutoHoldUntil=-1.f;
        }
    }
    if(ClosedAt>=0)
    {
        if(EffectEnd==MAX_flt)EffectEnd=ClosedAt;
        if(Now>=ClosedAt+.16f){Stage=Next;Mode=Next<0?EMode::None:NextMode;State.Reset();ClosedAt=-1;AutoHoldUntil=-1.f;}
    }
    else if(Next>=0&&New.IsValid())
    {
        State=New;
        if(!SafeBool(New,TEXT("transition_hold"),false))
        {
            auto* UI=Owner->GetGameInstance()->GetSubsystem<UDragonUiResources>();
            const FString LatestMsg=UI->Tokens(New->GetArrayField(TEXT("message_tokens")));
            if(!LatestMsg.IsEmpty()&&LatestMsg!=Message)Message=LatestMsg;
        }
        const int32 Selected=SafeInt(New,TEXT("selected"),0);
        if(Selected!=Selection){Selection=Selected;SelectionAt=Now;Cue(TEXT("cursor"));}
    }
    if(InventoryExit>=0)
    {
        if(Stage>=0&&Now>=MessageAt)
        {
            InventoryExit=-1;OldInventory.Reset();PostInventory.Reset();Cue(TEXT("panel_open"));
        }
        else if(Stage<0&&Now>=InventoryExit+(Reorder?1.1f:.22f))
        {
            InventoryExit=-1;OldInventory.Reset();PostInventory.Reset();
        }
    }
    if(Stage>=0&&Stage!=5)
    {
        Typed=Skipped?TextLength():FMath::Clamp(FMath::FloorToInt((Now-TextStart())*20),0,TextLength());
        if(Modal()&&Stage!=3&&Typing()&&Typed/2>AudioGlyphs/2)Cue(TEXT("text_tick"));
        AudioGlyphs=Typed;
    }
    if(InputDue>=0&&Now>=InputDue)
    {
        const FKey Input=DeferredKey;InputDue=-1;
        if(ClosedAt<0&&Next==Stage&&NextMode==Mode)
        {
            Director->TacticalKey(Input,false);
            Director->RefreshTacticalState();
        }
    }
}

void FDragonTreasureUi::Select(int32 Index)
{
    if(!InputReady()||Typing()||Index==Selection)return;
    if((Stage==0||Stage==2)&&!ChoiceButtonsReady())return;
    if(Stage==0||Stage==2)Director->TacticalKey(Index==0?EKeys::Left:EKeys::Right,false);
    else if(Stage==3)
    {
        // Source selection is eight real inventory slots, not a compact display index.
        for(int32 I=Selection;I<Index;++I)Director->TacticalKey(EKeys::Down,false);
        for(int32 I=Selection;I>Index;--I)Director->TacticalKey(EKeys::Up,false);
    }
    Director->RefreshTacticalState();
    EMode LatestMode=EMode::None;int32 LatestStage=-1;
    if(const auto Latest=ActiveSourceObject(LatestMode,LatestStage))
    {
        State=Latest;
        Selection=SafeInt(Latest,TEXT("selected"),Index);
    }
    else
    {
        Selection=Index;
    }
    SelectionAt=Now;Cue(TEXT("cursor"));
}

bool FDragonTreasureUi::Key(FKey K)
{
    if(!Modal())return false;
    const bool Confirm=K==EKeys::Enter||K==EKeys::SpaceBar,Cancel=K==EKeys::Escape||K==EKeys::BackSpace;
    // Allow dismissing the held SID 434 farewell line immediately once its source coroutine has already exited.
    if(Mode==EMode::StoryReward&&Stage==4&&CachedMessageSid==434&&ClosedAt<0&&AutoHoldUntil>0.f)
    {
        EMode LiveMode=EMode::None;int32 LiveStage=-1;
        ActiveSourceObject(LiveMode,LiveStage);
        if(LiveStage<0)
        {
            if(Confirm||Cancel)
            {
                if(Typing()){Skipped=true;Typed=TextLength();AudioGlyphs=Typed;}
                else{AutoHoldUntil=-1.f;ClosedAt=Now;Cue(TEXT("panel_close"));}
            }
            return true;
        }
    }
    if(!InputReady())return true;
    if(Stage!=3&&Typing())
    {
        if(Confirm||Cancel)
        {
            Skipped=true;Typed=TextLength();AudioGlyphs=Typed;
            // For SID 433, fast-forward backend 136CC printing so 1709B opens on the next tick
            // (BeginSourceChoice clears TextSkipKeyPending, so it never auto-accepts).
            if(Mode==EMode::StoryReward&&Stage==2&&SafeBool(State,TEXT("text_printing"),false))
            {
                Director->TacticalKey(EKeys::Enter,false);
                Director->RefreshTacticalState();
            }
        }
        return true;
    }
    if((Stage==0||Stage==2)&&!ChoiceButtonsReady())return true;
    if(Confirm||Cancel)
    {
        const FKey NormalizedKey=Cancel?EKeys::Escape:EKeys::Enter;
        bPendingConfirmChoice=Confirm&&(Stage!=0&&Stage!=2?true:Selection==0);
        PressAt=Now;InputDue=Now+((Stage==0||Stage==2)?.14f:0.f);DeferredKey=NormalizedKey;
        Cue(Confirm?TEXT("confirm"):TEXT("cancel"));
    }
    else if(K==EKeys::Left||K==EKeys::Right||K==EKeys::Up||K==EKeys::Down)
    {
        if(Stage==3||((Stage==0||Stage==2)&&(K==EKeys::Left||K==EKeys::Right)))
        {
            Director->TacticalKey(K,false);
            Director->RefreshTacticalState();
            EMode LatestMode=EMode::None;int32 LatestStage=-1;
            if(const auto Latest=ActiveSourceObject(LatestMode,LatestStage))
            {
                State=Latest;
                const int32 NewSel=SafeInt(Latest,TEXT("selected"),Selection);
                if(NewSel!=Selection){Selection=NewSel;SelectionAt=Now;Cue(TEXT("cursor"));}
            }
        }
    }
    return true;
}

bool FDragonTreasureUi::Pointer(FVector2D P,bool Click,bool Cancel)
{
    if(!Modal())return false;
    if(Cancel){Key(EKeys::Escape);return true;}
    for(const auto& H:Hits)if(H.Rect.ContainsPoint(P)){Select(H.Index);if(Click)Key(EKeys::Enter);return true;}
    if(Click&&Stage>=0&&Stage!=3&&(Typing()||(Stage!=0&&Stage!=2)))Key(EKeys::Enter);
    return true; // never leak an active treasure/drop click to the map or command ring
}

void FDragonTreasureUi::Draw(FDragonCanvas& C)const
{
    Hits.Empty();DrawEffects(C);
    if(!Modal())return;
    if(InventoryVisible())
    {
        if(Stage==3&&InventoryExit<0&&InputReady())for(int32 I=0;I<8;++I)
        {const float X=664+(I/4)*600,Y=530+(I%4)*108;Hits.Add({FSlateRect(X-24,Y-6,X+546,Y+84),I});}
        return;
    }
    if(!State.IsValid()||Now<MessageAt)return;
    const float K=Ease((Now-PanelAt)/.24f)*(ClosedAt<0?1:1-Ease((Now-ClosedAt)/.16f)),DY=FMath::RoundToFloat(30*(1-K));
    if(K<=0)return;
    C.Opacity=K;C.ShadowAlpha=200.f/255;C.Rect(30,769+DY,C.W-60,300,C.RGB(0,4,16,.62),0);
    Panel.SetResourceObject(Director->UiTex(0));Panel.DrawAs=ESlateBrushDrawType::Image;
    FSlateDrawElement::MakeBox(C.Out,C.L+2,C.Geo(30-39.5f,769-39.5f+DY,C.W-60+79,379),&Panel,ESlateDrawEffect::None,FLinearColor(1,1,1,K));
    auto* UI=C.UI;
    static const float BlinkDurations[]={1.428f,.110f,.989f,.110f,2.417f,.110f,1.099f,.110f,3.515f,.110f};
    float BT=FMath::Fmod(Now+FMath::Max(0,SafeInt(State,TEXT("actor"),0))*.6f,9.998f);bool Blink=false;
    for(int32 I=0;I<10;++I){if(BT<BlinkDurations[I]){Blink=I%2!=0;break;}BT-=BlinkDurations[I];}
    const int32 Mouth[4]={0,1,2,1};const int32 Frame=Typing()?Mouth[int32(Now/.08f)%4]:(Blink?3:0);
    if(UTexture2D* PortTex=UI->DialoguePortrait(Frame))
    {
        Portrait.SetResourceObject(PortTex);Portrait.DrawAs=ESlateBrushDrawType::Image;
        FSlateDrawElement::MakeBox(C.Out,C.L+3,C.Geo(40,779+DY,280,280),&Portrait,ESlateDrawEffect::None,FLinearColor(1,1,1,K));
    }
    int32 Row=0;
    auto Line=[&](const FString& Value,int32 Limit)
    {
        float X=360;int32 Count=0;
        for(TCHAR Glyph:Value)
        {
            if(Glyph=='\n'){++Row;X=360;continue;}
            if(Count++>=Limit)break;
            const FString Letter=FString::Chr(Glyph);const float Width=C.Measure(Letter,58);
            if(X+Width>C.W-60){++Row;X=360;}
            C.Text(X,798+78*Row+DY,Letter,58,C.RGB(244,246,252));X+=Width+5;
        }
        ++Row;
    };
    if(!Header.IsEmpty())Line(Header,Stage==0?Typed:Header.Len());
    if(Stage!=0)Line(Message,Typed);
    if(!Typing()&&(Stage==0||Stage==2)&&ChoiceButtonsReady())
    {
        const float Done=Skipped?SelectionAt:TextStart()+TextLength()/20.f;
        for(int32 I=0;I<2;++I)
        {
            const float U=Now-Done-.12f-.05f*I,X=FMath::Clamp(U/.22f,0.f,1.f)-1;
            if(U<0)continue;const float Back=1+2.9f*X*X*X+1.9f*X*X;
            const bool Selected=Selection==I;const float Age=Now-FMath::Max(Done+.12f,SelectionAt);
            float Scale=1.25f*(Selected?(Age<.16f?1+.1f*FMath::Sin(PI*FMath::Clamp(Age/.16f,0.f,1.f)):1.05f):1.f);
            if(Selected&&InputDue>=0)Scale*=1-.1f*FMath::Sin(PI*FMath::Clamp((Now-PressAt)/.14f,0.f,1.f));
            const auto* B=UI->CommandBrush(16+I,true,Selected,FMath::FloorToInt(FMath::Max(0.f,Age)/(2.f*65536.f/1193182.f))%4);
            if(!B)continue;const FVector2D Size=B->ImageSize*.5f*Scale*FMath::Max(.3f,Back);
            const float CX=C.W-305+I*165,CY=977+DY;
            FSlateDrawElement::MakeBox(C.Out,C.L+7,C.Geo(CX-Size.X*.5f,CY-Size.Y*.5f,Size.X,Size.Y),B,ESlateDrawEffect::None,FLinearColor(1,1,1,K*FMath::Min(1.f,Back*1.4f)));
            Hits.Add({FSlateRect(CX-Size.X*.5f,CY-Size.Y*.5f,CX+Size.X*.5f,CY+Size.Y*.5f),I});
        }
    }
    else if(!Typing()&&Stage!=0&&Stage!=2&&!(Mode==EMode::StoryReward&&Stage==4&&CachedMessageSid==434))
    {
        const float Bob=FMath::Abs(FMath::Sin(PI*Now/.66f)),Y=1031+5*Bob+DY;
        // Filled CC downward wait triangle, with its breathing cyan glow.
        for(float Width:{13.f,7.f,3.f})
        {
            const auto Glow=C.RGB(110,175,255,(.75f+.25f*Bob)*.07f);
            C.Line(C.W*.5f-15,Y-8,C.W*.5f+15,Y-8,Width,Glow);
            C.Line(C.W*.5f+15,Y-8,C.W*.5f,Y+9,Width,Glow);
            C.Line(C.W*.5f,Y+9,C.W*.5f-15,Y-8,Width,Glow);
        }
        for(int32 I=0;I<17;++I){const float Half=15*(1-I/17.f);C.Line(C.W*.5f-Half,Y-8+I,C.W*.5f+Half,Y-8+I,1.5f,C.RGB(190,225,255,.75f+.25f*Bob));}
    }
    C.Opacity=1;C.ShadowAlpha=.67f;
}

FVector2D FDragonTreasureUi::EffectHead()const
{
    const FVector2D Viewport(GEngine->GameViewport->Viewport->GetSizeXY());
    FVector2D H=Director->TacticalUnitScreen(EffectActor,true)*(1080.f/Viewport.Y);
    // Runtime actors can stand at the very top of a map. Keep the CC floating
    // icon/number in the visible field; the ground ring and locked camera stay
    // on their real original cell. No spatial correction enters game rules.
    H.X=FMath::Clamp(H.X,80.,Viewport.X/Viewport.Y*1080.-80.);H.Y=FMath::Clamp(H.Y,140.,730.);return H;
}
void FDragonTreasureUi::DrawEffects(FDragonCanvas& C)const
{
    if(EffectAt<0||Now>EffectEnd+.3f)return;
    const float T=Now-EffectAt;
    const FVector2D Viewport(GEngine->GameViewport->Viewport->GetSizeXY());
    const FVector2D H=EffectHead();
    auto Oval=[&](FVector2D Center,float RX,float RY,FLinearColor Color,float Width)
    {for(int32 I=0;I<32;++I){const float A=I*2*PI/32,B=(I+1)*2*PI/32;C.Line(Center.X+RX*FMath::Cos(A),Center.Y+RY*FMath::Sin(A),Center.X+RX*FMath::Cos(B),Center.Y+RY*FMath::Sin(B),Width,Color);}};
    if(!EffectItemKind.IsEmpty()&&T>=.1f)
    {
        const float U=T-.1f,A=FMath::Min(1.f,U/.15f)*(1-Ease((Now-EffectEnd)/.3f));
        const float Y=H.Y-40-46*(1-FMath::Pow(1-FMath::Clamp(U/.35f,0.f,1.f),3))+8*FMath::Sin(FMath::Min(1.f,U/.5f)*PI*2)*FMath::Max(0.f,1-U/.8f);
        if(const auto* B=C.UI->TownBrush(TEXT("kind/")+EffectItemKind))
        {
            const FVector2D Size=B->ImageSize*(84.f/92.f); // one shared town_ui.kind_icon(h=92) image
            for(float Radius:{5.f,11.f,16.f})for(int32 I=0;I<8;++I)
            {
                const float Angle=PI*I/4;const auto Glow=C.RGB(255,200,90,.035f*FMath::Min(1.f,U/.2f)*A);
                FSlateDrawElement::MakeBox(C.Out,C.L+2,C.Geo(H.X-Size.X*.5f+Radius*FMath::Cos(Angle),Y-Size.Y*.5f+Radius*FMath::Sin(Angle),Size.X,Size.Y),B,ESlateDrawEffect::None,Glow);
            }
            FSlateDrawElement::MakeBox(C.Out,C.L+3,C.Geo(H.X-Size.X*.5f,Y-Size.Y*.5f,Size.X,Size.Y),B,ESlateDrawEffect::None,FLinearColor(1,1,1,A));
        }
    }
    if(!EffectGold.IsEmpty())
    {
        // Exact NumPy RandomState(5) values exported from CC treasure_video.
        static const FVector Coins[]={
            {0.055498293,66.731815112,-305.193701359},{0.229652727,-2.085986017,-256.590736452},{0.191476964,3.315237817,-294.383939811},
            {0.046930307,-75.466571622,-241.387164456},{0.110327306,-61.504223812,-224.407556256},{0.068521615,-15.437696565,-294.470408072},
            {0.157196977,14.370805834,-258.008496405},{0.066454779,-38.756541485,-299.569415307},{0.081890987,-64.050425882,-310.126456656},
            {0.240982632,82.840808751,-307.390241328},{0.006076640,-53.180001652,-246.018766305},{0.194878646,-85.872043361,-260.680457024},
            {0.000410543,2.785070143,-253.224578864},{0.246406101,-43.362432646,-233.700373768},{0.217620772,76.094930510,-329.734294496},
            {0.117372093,86.664372769,-282.126623532},{0.203433119,8.362169635,-237.497509543},{0.121232769,-84.759918539,-319.616917392}};
        const FVector2D Feet=Director->TacticalGridScreen(Director->TreasureFxCell.X,Director->TreasureFxCell.Y)/Viewport*FVector2D(C.W,1080);
        for(const auto& P:Coins)
        {
            const float U=T-P.X;if(U<0||U>=.9f)continue;
            const float A=1-U/.9f,R=7*A+2;const FVector2D Center(H.X+P.Y*U,Feet.Y-40+P.Z*U+520*U*U);
            Oval(Center,R,R*.7f,C.RGB(255,200,90,.2f*A),8);Oval(Center,R*.55f,R*.4f,C.RGB(255,226,130,A),R);
        }
        const float TN=T-.25f;
        if(TN>=0&&TN<1.45f)
        {
            const FString Value=TEXT("+")+EffectGold;float Width=0;
            for(TCHAR Ch:Value)Width+=C.Measure(FString::Chr(Ch),46,false,true)+4;
            float X=H.X-(Width-4)*.5f;const float Alpha=FMath::Min(1.f,TN/.06f)*(1-Ease((TN-1.2f)/.25f));
            for(int32 I=0;I<Value.Len();++I)
            {
                float U=TN-.04f*(Value.Len()-1-I),Hop=0;
                if(U>=0&&U<.24f)Hop=40*FMath::Sin(PI*U/.24f);
                U-=.29f;if(U>=0&&U<.18f)Hop=14*FMath::Sin(PI*U/.18f);
                const float Y=H.Y-32-30*EffectLane-Hop-23;const FString Ch=Value.Mid(I,1);
                for(int32 J=0;J<8;++J){const float A=PI*J/4;C.Text(X+4*FMath::Cos(A),Y+4*FMath::Sin(A),Ch,46,C.RGB(100,62,10,Alpha),false,true);}
                C.Text(X,Y,Ch,46,C.RGB(255,228,146,Alpha),false,true);X+=C.Measure(Ch,46,false,true)+4;
            }
        }
    }
}

TSharedRef<FJsonObject> FDragonTreasureUi::Diagnostics()const
{
    auto O=MakeShared<FJsonObject>();O->SetBoolField(TEXT("modal"),Modal());O->SetBoolField(TEXT("typing"),Typing());
    O->SetBoolField(TEXT("input_ready"),InputReady());O->SetBoolField(TEXT("inventory_visible"),InventoryVisible());
    O->SetBoolField(TEXT("pending_input"),InputDue>=0);O->SetNumberField(TEXT("stage"),Stage);
    O->SetStringField(TEXT("mode"),Mode==EMode::Treasure?TEXT("treasure"):Mode==EMode::StoryReward?TEXT("story_reward"):TEXT("none"));
    O->SetNumberField(TEXT("typed"),Typed);O->SetNumberField(TEXT("selected"),Selection);
    O->SetNumberField(TEXT("content"),CachedContent);O->SetNumberField(TEXT("message_sid"),CachedMessageSid);
    O->SetStringField(TEXT("header"),Header);O->SetStringField(TEXT("message"),Message);
    O->SetStringField(TEXT("caption"),InventoryCaption());O->SetStringField(TEXT("sub_prompt"),InventorySubPrompt());
    O->SetBoolField(TEXT("effect_active"),EffectAt>=0&&Now<=EffectEnd+.3f);
    O->SetStringField(TEXT("effect_item_kind"),EffectItemKind);O->SetStringField(TEXT("effect_gold"),EffectGold);
    O->SetNumberField(TEXT("effect_age"),EffectAt<0?-1:Now-EffectAt);
    if(EffectAt>=0&&GEngine&&GEngine->GameViewport&&GEngine->GameViewport->Viewport)
    {const auto H=EffectHead();O->SetNumberField(TEXT("effect_head_x"),H.X);O->SetNumberField(TEXT("effect_head_y"),H.Y);}
    O->SetStringField(TEXT("rules_owner"),Mode==EMode::StoryReward?TEXT("FFd2DosStory::0x18165"):TEXT("Fd2SourceRuntime::TreasureInput"));
    return O;
}
