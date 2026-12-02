#include "Fd2DosGameInstance.h"
#include "Fd2DosPoisonReceipt.h"
#include "Fd2DosCapture.h"
#include "Fd2DosGameOver.h"
#include "Fd2DosTitle.h"
#include "Fd2DosTitleCaller.h"
#include "Fd2DosAssets.h"
#include "Fd2DosDatabase.h"
#include "Fd2DosEasyItems.h"
#include "Fd2DosAudio.h"
#include "Fd2DosBattle.h"
#include "Fd2DosStory.h"
#include "Fd2DosField.h"
#include "Fd2DosFieldEffects.h"
#include "Fd2DosFieldPhysical.h"
#include "Fd2DosSpecial.h"
#include "Fd2DosTown.h"
#include "Fd2DosMenus.h"
#include "Fd2Core.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "AudioDeviceHandle.h"
#include "Engine/GameViewportClient.h"
#include "Engine/Texture2D.h"
#include "GameFramework/PlayerController.h"
#include "Kismet/KismetSystemLibrary.h"
#include "Framework/Application/SlateApplication.h"
#include "Widgets/SLeafWidget.h"
#include "Widgets/SWindow.h"
#include "Rendering/DrawElements.h"
#include "Styling/CoreStyle.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/DateTime.h"
#include "Misc/EngineVersion.h"
#include "Misc/Base64.h"
#include "Misc/SecureHash.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "HAL/FileManager.h"
#include "HAL/CriticalSection.h"
#include "HAL/PlatformApplicationMisc.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonReader.h"
#include "Policies/CondensedJsonPrintPolicy.h"
#include "UnrealClient.h"
#include "RHI.h"

namespace
{
FString JsonString(const TSharedRef<FJsonObject>& Object)
{ FString Text; Text.Reserve(49152); FJsonSerializer::Serialize(Object,TJsonWriterFactory<TCHAR,TCondensedJsonPrintPolicy<TCHAR>>::Create(&Text)); return Text; }
bool AreUnitsIdenticalForDiag(const std::vector<fd2::Unit>& A,const std::vector<fd2::Unit>& B)
{
    if(A.size()!=B.size())return false;
    for(size_t Idx=0;Idx<A.size();++Idx)
    {
        const fd2::Unit& X=A[Idx];const fd2::Unit& Y=B[Idx];
        if(X.slot.value!=Y.slot.value || X.character.value!=Y.character.value ||
           X.sourceRecord.value!=Y.sourceRecord.value || X.camp!=Y.camp ||
           X.sourceIdentityByte8!=Y.sourceIdentityByte8 || X.facing!=Y.facing ||
           X.move!=Y.move || X.form.value!=Y.form.value || X.job!=Y.job ||
           X.level!=Y.level || X.experience!=Y.experience ||
           X.cell.x!=Y.cell.x || X.cell.y!=Y.cell.y ||
           X.hp!=Y.hp || X.maxHp!=Y.maxHp || X.mp!=Y.mp || X.maxMp!=Y.maxMp ||
           X.attack!=Y.attack || X.defense!=Y.defense || X.hit!=Y.hit || X.evade!=Y.evade ||
           X.acted!=Y.acted || X.dead!=Y.dead || X.retired!=Y.retired ||
           X.spellMask!=Y.spellMask || X.name!=Y.name)return false;
        for(size_t K=0;K<X.inventory.size();++K)
            if(X.inventory[K].item.value!=Y.inventory[K].item.value || X.inventory[K].flags!=Y.inventory[K].flags)return false;
        for(size_t K=0;K<X.status.size();++K)
            if(X.status[K]!=Y.status[K])return false;
    }
    return true;
}
FString StringAt(const TSharedPtr<FJsonObject>& O,const TCHAR* Key,const FString& Default=FString())
{ FString V; return O && O->TryGetStringField(Key,V) ? V : Default; }
int32 IntAt(const TSharedPtr<FJsonObject>& O,const TCHAR* Key,int32 Default=0)
{ double V; return O && O->TryGetNumberField(Key,V) ? static_cast<int32>(V) : Default; }
TSharedPtr<FJsonObject> ObjectAt(const TSharedPtr<FJsonObject>& O,const TCHAR* Key)
{ const TSharedPtr<FJsonObject>* V=nullptr; return O && O->TryGetObjectField(Key,V) ? *V : nullptr; }
const TArray<TSharedPtr<FJsonValue>>& ArrayAt(const TSharedPtr<FJsonObject>& O,const TCHAR* Key)
{ static const TArray<TSharedPtr<FJsonValue>> Empty; const TArray<TSharedPtr<FJsonValue>>* V=nullptr; return O && O->TryGetArrayField(Key,V) ? *V : Empty; }
TSharedPtr<FJsonObject> Record(const TSharedPtr<FJsonObject>& Data,const TCHAR* Table,int32 Id)
{ for(const auto& V:ArrayAt(Data,Table)) { auto O=V->AsObject(); if(IntAt(O,TEXT("id"),-1)==Id) return O; } return nullptr; }
TSharedRef<FJsonObject> Reply(bool Ok,const FString& Message=FString())
{ auto R=MakeShared<FJsonObject>(); R->SetBoolField(TEXT("ok"),Ok); if(!Message.IsEmpty()) R->SetStringField(Ok ? TEXT("message") : TEXT("error"),Message); return R; }
TSharedRef<FJsonObject> CellJson(fd2::Cell Cell)
{ auto R=MakeShared<FJsonObject>(); R->SetNumberField(TEXT("x"),Cell.x); R->SetNumberField(TEXT("y"),Cell.y); return R; }

constexpr fd2::Difficulty DifficultyChoices[]={fd2::Difficulty::Normal,fd2::Difficulty::Beginner,fd2::Difficulty::Easy};
constexpr int32 DifficultyChoiceCount=UE_ARRAY_COUNT(DifficultyChoices);
const TCHAR* DifficultyLabel(fd2::Difficulty Mode)
{ return Mode==fd2::Difficulty::Easy?TEXT("简单"):Mode==fd2::Difficulty::Beginner?TEXT("入门"):TEXT("普通"); }
fd2::Difficulty DifficultyFromName(const FString& Name)
{ return Name==TEXT("easy")?fd2::Difficulty::Easy:Name==TEXT("beginner")?fd2::Difficulty::Beginner:fd2::Difficulty::Normal; }
enum class ESurface { Title, Field, Town, Ending, GameOver, Error };
enum class EMenu { None, Action, Field, Spells, Items, Settings, Town, Equip, Buy, Sell, ItemActions, System, Conditions };
enum class ETarget { None, Move, Attack, Spell, Item, Give, TeleportDestination };
enum class EPlayerTargetReturn { None, Action, Spells, UseInventory, ItemCommands, GiveTransfer, TeleportAction, TargetSelection };
enum class EConfirm { None, Save };
enum class ESourceWork { Cell, Gate, PendingEvent, CallerEnd, PhaseCallerEnd, TurnEvents, Poison, Countdown, MarchActorEnd };
struct FSourceWork { ESourceWork Kind; int32 Actor=0; fd2::Cell Cell; };
struct FCaptureState
{
    bool Pending=true,Failed=false,DrawAttempted=false,RequestBeforeDraw=false,RequestAfterDraw=false;
    bool HasWindow=false,HasWidget=false;
    FIntPoint ViewportSize=FIntPoint::ZeroValue,RenderTargetSize=FIntPoint::ZeroValue;
    FString Error;
    FFd2DosCaptureResult NativeCapture;
};

struct FScreenRect { FVector2D Origin,Size; };
FScreenRect ScreenRect(const FGeometry& Geometry,bool bAspect)
{
    const FVector2D Available=Geometry.GetLocalSize();
    const FVector2D Logical(320, bAspect ? 240 : 200);
    const float Scale=FMath::Min(Available.X/Logical.X,Available.Y/Logical.Y);
    const FVector2D Size=Logical*Scale;
    return {(Available-Size)*0.5,Size};
}
}

class SFd2DosViewport final : public SLeafWidget
{
public:
    SLATE_BEGIN_ARGS(SFd2DosViewport) {} SLATE_ARGUMENT(UFd2DosGameInstance*,Owner) SLATE_END_ARGS()
    void Construct(const FArguments& Args)
    { Owner=Args._Owner; Brush.DrawAs=ESlateBrushDrawType::Image; Brush.ImageSize=FVector2D(320,200); }
    virtual FVector2D ComputeDesiredSize(float) const override { return FVector2D(640,480); }
    virtual bool SupportsKeyboardFocus() const override { return true; }
    virtual int32 OnPaint(const FPaintArgs&,const FGeometry& G,const FSlateRect&,FSlateWindowElementList& Out,int32 Layer,const FWidgetStyle&,bool) const override
    {
        FSlateDrawElement::MakeBox(Out,Layer,G.ToPaintGeometry(),FCoreStyle::Get().GetBrush("WhiteBrush"),ESlateDrawEffect::None,FLinearColor::Black);
        if(auto* Game=Owner.Get()) if(auto* Tex=Game->CanvasTexture())
        {
            const auto R=ScreenRect(G,Game->PreserveAspect()); Brush.SetResourceObject(Tex);
            FSlateDrawElement::MakeBox(Out,Layer+1,G.ToPaintGeometry(R.Size,FSlateLayoutTransform(R.Origin)),&Brush,ESlateDrawEffect::NoBlending,FLinearColor::White);
            if(Game->DifficultySelectionActive())
            {
                const float Scale=R.Size.Y/200.f;
                auto Box=[&](float X,float Y,float W,float H,FLinearColor Color){
                    FSlateDrawElement::MakeBox(Out,Layer+2,G.ToPaintGeometry(FVector2D(W*R.Size.X/320.f,H*Scale),FSlateLayoutTransform(R.Origin+FVector2D(X*R.Size.X/320.f,Y*Scale))),FCoreStyle::Get().GetBrush("WhiteBrush"),ESlateDrawEffect::None,Color);};
                auto Text=[&](float X,float Y,const FString& Value,float Size,FLinearColor Color){
                    FSlateDrawElement::MakeText(Out,Layer+3,G.ToPaintGeometry(FVector2D(R.Size.X,24*Scale),FSlateLayoutTransform(R.Origin+FVector2D(X*R.Size.X/320.f,Y*Scale))),Value,FCoreStyle::GetDefaultFontStyle("Regular",FMath::Max(10,FMath::RoundToInt(Size*Scale))),ESlateDrawEffect::None,Color);};
                Box(24,18,272,172,FLinearColor(.025f,.035f,.055f,.98f));
                Text(36,27,TEXT("开始新游戏 · 选择难度"),10,FLinearColor::White);
                for(int32 I=0;I<DifficultyChoiceCount;++I)
                    Box(34,51+34*I,252,30,Game->DifficultySelection()==I?FLinearColor(.16f,.23f,.30f):FLinearColor(.06f,.07f,.10f));
                Text(41,53,TEXT("普通模式"),9,FLinearColor::White);
                Text(41,67,TEXT("原版经验、金钱、商店与等级规则"),6.5f,FLinearColor(.7f,.76f,.82f));
                Text(41,87,TEXT("入门模式 · 经验 ×3"),9,FLinearColor::White);
                Text(41,101,TEXT("仅我方经验三倍，其余全部按原版"),6.5f,FLinearColor(.7f,.76f,.82f));
                Text(41,121,TEXT("简单模式 · 方便测试"),9,FLinearColor::White);
                Text(41,135,TEXT("我方经验与奖励金钱 ×15 · 等级无上限"),6.5f,FLinearColor(.7f,.76f,.82f));
                Text(36,157,Game->DifficultySelection()==2?TEXT("简单：20万启动金，首店售最强装备、转职道具及丸药"):
                    TEXT("难度随新存档保存，现有存档保持原难度"),6.1f,FLinearColor(.86f,.77f,.48f));
                Text(36,176,TEXT("方向键选择 · 回车确认 · Esc 返回"),6.5f,FLinearColor(.7f,.76f,.82f));
            }
            const FString Modes=Game->SaveModeInformation();
            if(!Modes.IsEmpty()){
                const float Scale=R.Size.Y/200.f;const auto At=R.Origin+FVector2D(20*R.Size.X/320.f,183*Scale);
                FSlateDrawElement::MakeBox(Out,Layer+2,G.ToPaintGeometry(FVector2D(280*R.Size.X/320.f,14*Scale),FSlateLayoutTransform(At)),FCoreStyle::Get().GetBrush("WhiteBrush"),ESlateDrawEffect::None,FLinearColor(.03f,.035f,.045f));
                FSlateDrawElement::MakeText(Out,Layer+3,G.ToPaintGeometry(FVector2D(R.Size.X,14*Scale),FSlateLayoutTransform(At)),Modes,FCoreStyle::GetDefaultFontStyle("Regular",FMath::Max(10,FMath::RoundToInt(7*Scale))),ESlateDrawEffect::None,FLinearColor(.9f,.9f,.7f));
            }
            const FString Notice=Game->RewardNotice();
            if(!Notice.IsEmpty()){
                const float Scale=R.Size.Y/200.f;
                FSlateDrawElement::MakeText(Out,Layer+3,G.ToPaintGeometry(FVector2D(R.Size.X,15*Scale),FSlateLayoutTransform(R.Origin+FVector2D(8*Scale,6*Scale))),Notice,FCoreStyle::GetDefaultFontStyle("Regular",FMath::Max(10,FMath::RoundToInt(8*Scale))),ESlateDrawEffect::None,FLinearColor(1.f,.9f,.4f));
            }
            const FString Error=Game->RuntimeError();
            if(!Error.IsEmpty())
            {
                const auto Panel=G.ToPaintGeometry(FVector2D(G.GetLocalSize().X-24,56),FSlateLayoutTransform(FVector2D(12,12)));
                FSlateDrawElement::MakeBox(Out,Layer+2,Panel,FCoreStyle::Get().GetBrush("WhiteBrush"),ESlateDrawEffect::None,FLinearColor(0.12f,0.01f,0.01f,0.95f));
                FSlateDrawElement::MakeText(Out,Layer+3,G.ToPaintGeometry(FVector2D(G.GetLocalSize().X-48,40),FSlateLayoutTransform(FVector2D(24,20))),Error,FCoreStyle::GetDefaultFontStyle("Regular",14),ESlateDrawEffect::None,FLinearColor::White);
            }
        }
        return Layer+3;
    }
    virtual FReply OnKeyDown(const FGeometry&,const FKeyEvent& Event) override
    { if(auto* Game=Owner.Get()) if(Game->HandleKey(Event.GetKey(),Event.IsShiftDown(),Event.IsControlDown(),Event.IsAltDown())) return FReply::Handled(); return FReply::Unhandled(); }
    virtual FReply OnMouseMove(const FGeometry& G,const FPointerEvent& Event) override
    {
        // Slate can deliver synthetic hover after layout/capture or while its
        // app is inactive. Neither is a new player cursor movement.
        const auto& Slate=FSlateApplication::Get();
        const auto Window=Slate.FindWidgetWindow(SharedThis(this));
        if(!Slate.IsActive() || !Window.IsValid() || !Window->IsActive() || Event.GetCursorDelta().IsNearlyZero())
            return FReply::Unhandled();
        Pointer(G,Event,false,false);return FReply::Handled();
    }
    virtual FReply OnMouseButtonDown(const FGeometry& G,const FPointerEvent& Event) override
    { Pointer(G,Event,Event.GetEffectingButton()==EKeys::LeftMouseButton,Event.GetEffectingButton()==EKeys::RightMouseButton); return FReply::Handled().SetUserFocus(SharedThis(this),EFocusCause::Mouse); }
private:
    void Pointer(const FGeometry& G,const FPointerEvent& Event,bool Click,bool Cancel)
    {
        if(auto* Game=Owner.Get())
        {
            const auto R=ScreenRect(G,Game->PreserveAspect());
            const auto Local=G.AbsoluteToLocal(Event.GetScreenSpacePosition())-R.Origin;
            if(R.Size.X>0 && R.Size.Y>0 && Local.X>=0 && Local.Y>=0 && Local.X<R.Size.X && Local.Y<R.Size.Y)
                Game->HandlePointer(FVector2D(Local.X*320/R.Size.X,Local.Y*200/R.Size.Y),Click,Cancel);
        }
    }
    TWeakObjectPtr<UFd2DosGameInstance> Owner;
    mutable FSlateBrush Brush;
};

struct FFd2DosRuntime
{
    bool ExternalSaveSlots=false,ExternalPoison=false,ExternalItem=false,ExternalProgression=false;
    FFd2DosPoisonReceipt PoisonReceipt;
    TFunction<void()> PoisonReady;
    TFunction<bool()> OwnerCanPresentProgression;
    TFunction<void(FName)> PresentationCue;
    void Cue(const TCHAR* Name){if(PresentationCue)PresentationCue(FName(Name));}
    struct FFriendUnitBaseline
    {
        fd2::Number Level=1,Exp=0,BaseAp=0,BaseDp=0,BaseDx=0,MaxHp=1,MaxMp=0;
        int32 Form=0;
        uint64 SpellMask=0;
    };
    TMap<int32,FFriendUnitBaseline> ExternalFriendBaseline;
    int32 BaselineChapter=-1,BaselineMap=-1;
    uint64 ExternalItemSerial=0,ExternalProgressionSerial=0;
    TSharedPtr<FJsonObject> ExternalItemFx;
    TArray<TSharedRef<FJsonObject>> ExternalProgressionQueue;
    bool PendingSourceBattleResume=false;
    struct FMapTreasureCell { int32 X=0,Y=0,Plane=0; bool bHidden=false; };
    mutable TMap<int32,TArray<FMapTreasureCell>> CachedMapTreasures;
    struct FCachedSaveSlotMeta
    {
        bool bExists=false;
        bool bIsDirectory=false;
        int64 FileSize=-1;
        FDateTime ModificationTime=FDateTime::MinValue();
        bool Occupied=false;
        int32 Chapter=-1;
        fd2::Difficulty Mode=fd2::Difficulty::Normal;
        int32 Turn=0;
        FString Surface;
        FString Modified;
    };
    mutable TMap<FString,FCachedSaveSlotMeta> CachedSaveSlotMeta;
    mutable bool bMenuSaveSlotsPinned=false;
    mutable bool bPinnedSaveSlotsFieldPool=false;
    mutable TArray<FFd2MenuSaveSlot> PinnedMenuSaveSlots;
    mutable FString PinnedSlotModeText;
    mutable uint64 SaveInfoDiskReads=0;
    mutable uint64 SaveInfoGameCopies=0;
    mutable uint64 SaveSlotsRevision=1;
    mutable bool bCachedUnitsPartyReady=false;
    mutable size_t CachedUnresolvedCount=0;
    mutable std::vector<fd2::Unit> CachedDiagUnitsKey,CachedDiagPartyKey;
    mutable FString CachedUnitsPartyJsonFragment;
    mutable TArray<TSharedPtr<FJsonValue>> CachedDiagUnitsArray,CachedDiagPartyArray,CachedDiagUnresolvedArray;
    int32 CachedMoveHighlightActor=-1,CachedMoveHighlightMap=-1;
    uint64 CachedMoveHighlightRevision=UINT64_MAX;
    fd2::Cell CachedMoveHighlightOrigin{-1,-1};
    TSet<FIntPoint> CachedMoveHighlightCells;
    void InvalidateSaveSlotCache() const
    {
        CachedSaveSlotMeta.Reset();
        bMenuSaveSlotsPinned=false;
        PinnedMenuSaveSlots.Reset();
        PinnedSlotModeText.Empty();
        ++SaveSlotsRevision;
    }
    void UnpinMenuSaveSlots() const
    {
        bMenuSaveSlotsPinned=false;
    }
    static int32 FriendBaselineKey(const fd2::Unit& U)
    { return U.sourceIdentityByte8>=0 ? (1000+U.sourceIdentityByte8) : U.slot.value; }
    void ResetExternalReceipts()
    {
        ExternalItemFx.Reset();
        ExternalProgressionQueue.Reset();
        ExternalFriendBaseline.Reset();
        PendingSourceBattleResume=false;
        BaselineChapter=BaselineMap=-1;
    }
    void SyncExternalBaselines()
    {
        ExternalFriendBaseline.Reset();
        const auto& S=Game.State();
        if(!S.chapter.Valid()){BaselineChapter=BaselineMap=-1;return;}
        BaselineChapter=S.chapter.value;BaselineMap=S.map.value;
        for(const auto& U:S.units)
        {
            if(U.camp!=fd2::Camp::Friend || !U.Alive())continue;
            ExternalFriendBaseline.Add(FriendBaselineKey(U),{U.level,U.experience,U.baseAttack,U.baseDefense,U.baseDexterity,U.maxHp,U.maxMp,U.form.value,U.spellMask});
        }
    }
    void EnsureExternalBaselinesSeeded()
    {
        const auto& S=Game.State();
        if(!S.chapter.Valid()){ExternalFriendBaseline.Reset();BaselineChapter=BaselineMap=-1;return;}
        if(BaselineChapter!=S.chapter.value || BaselineMap!=S.map.value){SyncExternalBaselines();return;}
        for(const auto& U:S.units)
        {
            if(U.camp!=fd2::Camp::Friend || !U.Alive())continue;
            const int32 Key=FriendBaselineKey(U);
            if(!ExternalFriendBaseline.Contains(Key))
                ExternalFriendBaseline.Add(Key,{U.level,U.experience,U.baseAttack,U.baseDefense,U.baseDexterity,U.maxHp,U.maxMp,U.form.value,U.spellMask});
        }
    }
    bool ExternalItemActive() const { return ExternalItemFx.IsValid() && ExternalItemFx->GetBoolField(TEXT("active")); }
    bool ExternalProgressionActive() const { return ExternalProgressionQueue.Num()>0; }
    bool SyncOrCheckProgression(bool bCapture)
    {
        const auto& S=Game.State();
        if(!S.chapter.Valid())return false;
        if(BaselineChapter!=S.chapter.value || BaselineMap!=S.map.value)
        {
            SyncExternalBaselines();
            return false;
        }
        bool bAny=false;
        for(const auto& U:S.units)
        {
            if(U.camp!=fd2::Camp::Friend || !U.Alive())continue;
            const int32 Key=FriendBaselineKey(U);
            FFriendUnitBaseline* B=ExternalFriendBaseline.Find(Key);
            if(!B)
            {
                ExternalFriendBaseline.Add(Key,{U.level,U.experience,U.baseAttack,U.baseDefense,U.baseDexterity,U.maxHp,U.maxMp,U.form.value,U.spellMask});
                continue;
            }
            if(B->Form!=U.form.value)
            {
                *B={U.level,U.experience,U.baseAttack,U.baseDefense,U.baseDexterity,U.maxHp,U.maxMp,U.form.value,U.spellMask};
                continue;
            }
            const int64 Gain=static_cast<int64>((U.level-B->Level)*100+(U.experience-B->Exp));
            if(Gain>0 || U.level>B->Level)
            {
                bAny=true;
                if(!bCapture)return true;
                auto R=MakeShared<FJsonObject>();
                R->SetBoolField(TEXT("active"),true);
                R->SetNumberField(TEXT("serial"),static_cast<double>(++ExternalProgressionSerial));
                R->SetNumberField(TEXT("slot"),U.slot.value);
                R->SetNumberField(TEXT("form"),U.form.value);
                R->SetNumberField(TEXT("name_sid"),U.sourceIdentityByte8+1);
                R->SetObjectField(TEXT("cell"),CellJson(U.cell));
                R->SetNumberField(TEXT("exp_before"),static_cast<double>(B->Exp));
                R->SetNumberField(TEXT("exp_after"),static_cast<double>(U.experience));
                R->SetNumberField(TEXT("exp_gain"),static_cast<double>(FMath::Max<int64>(0,Gain)));
                R->SetNumberField(TEXT("level_before"),static_cast<double>(B->Level));
                R->SetNumberField(TEXT("level_after"),static_cast<double>(U.level));
                R->SetNumberField(TEXT("ap_before"),static_cast<double>(B->BaseAp));
                R->SetNumberField(TEXT("ap_after"),static_cast<double>(U.baseAttack));
                R->SetNumberField(TEXT("dp_before"),static_cast<double>(B->BaseDp));
                R->SetNumberField(TEXT("dp_after"),static_cast<double>(U.baseDefense));
                R->SetNumberField(TEXT("dx_before"),static_cast<double>(B->BaseDx));
                R->SetNumberField(TEXT("dx_after"),static_cast<double>(U.baseDexterity));
                R->SetNumberField(TEXT("mhp_before"),static_cast<double>(B->MaxHp));
                R->SetNumberField(TEXT("mhp_after"),static_cast<double>(U.maxHp));
                R->SetNumberField(TEXT("mmp_before"),static_cast<double>(B->MaxMp));
                R->SetNumberField(TEXT("mmp_after"),static_cast<double>(U.maxMp));
                TArray<TSharedPtr<FJsonValue>> Learned;
                const uint64 NewBits=U.spellMask & ~B->SpellMask;
                if(NewBits!=0)
                {
                    for(int32 Sid=0;Sid<36;++Sid)
                    {
                        if((NewBits & (1ULL<<Sid))!=0)
                        {
                            const auto* Sp=Game.FindSpell(fd2::SpellId(Sid));
                            auto SO=MakeShared<FJsonObject>();
                            SO->SetNumberField(TEXT("id"),Sid);
                            SO->SetNumberField(TEXT("mp_cost"),Sp?Sp->mpCost:0);
                            Learned.Add(MakeShared<FJsonValueObject>(SO));
                        }
                    }
                }
                R->SetArrayField(TEXT("learned_spells"),Learned);
                ExternalProgressionQueue.Add(R);
                *B={U.level,U.experience,U.baseAttack,U.baseDefense,U.baseDexterity,U.maxHp,U.maxMp,U.form.value,U.spellMask};
            }
            else
            {
                *B={U.level,U.experience,U.baseAttack,U.baseDefense,U.baseDexterity,U.maxHp,U.maxMp,U.form.value,U.spellMask};
            }
        }
        return bAny;
    }
    TSharedRef<FJsonObject> ItemReceiptDiagnostics() const
    {
        if(ExternalItemActive())return ExternalItemFx.ToSharedRef();
        auto O=MakeShared<FJsonObject>();
        O->SetBoolField(TEXT("active"),false);
        O->SetNumberField(TEXT("serial"),static_cast<double>(ExternalItemSerial));
        return O;
    }
    bool AcknowledgeItemReceipt(uint64 Serial,FString& OutError)
    {
        if(!ExternalItemActive()){OutError=TEXT("No active external item receipt");return false;}
        const uint64 Cur=static_cast<uint64>(ExternalItemFx->GetNumberField(TEXT("serial")));
        if(Cur!=Serial){OutError=FString::Printf(TEXT("Item receipt serial mismatch (%llu != %llu)"),static_cast<unsigned long long>(Serial),static_cast<unsigned long long>(Cur));return false;}
        ExternalItemFx.Reset();bDirty=true;return true;
    }
    TSharedRef<FJsonObject> ProgressionReceiptDiagnostics() const
    {
        if(ExternalProgressionQueue.Num()>0)return ExternalProgressionQueue[0];
        auto O=MakeShared<FJsonObject>();
        O->SetBoolField(TEXT("active"),false);
        O->SetNumberField(TEXT("serial"),static_cast<double>(ExternalProgressionSerial));
        O->SetNumberField(TEXT("queued"),0);
        return O;
    }
    bool AcknowledgeProgressionReceipt(uint64 Serial,FString& OutError)
    {
        if(ExternalProgressionQueue.IsEmpty()){OutError=TEXT("No active external progression receipt");return false;}
        const uint64 Cur=static_cast<uint64>(ExternalProgressionQueue[0]->GetNumberField(TEXT("serial")));
        if(Cur!=Serial){OutError=FString::Printf(TEXT("Progression receipt serial mismatch (%llu != %llu)"),static_cast<unsigned long long>(Serial),static_cast<unsigned long long>(Cur));return false;}
        ExternalProgressionQueue.RemoveAt(0);bDirty=true;return true;
    }
    FFd2DosAssets Assets;
    FFd2IndexedCanvas Canvas;
    fd2::Game Game;
    FString SlotModeText;
    FString ExperienceNotice;double ExperienceNoticeUntil=0.;
    bool DifficultyOpen=false;
    int32 DifficultyIndex=0;
    fd2::Difficulty NewGameDifficulty=fd2::Difficulty::Normal;
    FFd2DosBattle Battle;
    FFd2DosStory Story;
    TFunction<bool()> SourceAudioDeviceReady;
    TFunction<void()> PresentSourceMusic;
    TFunction<void(int32,double)> PresentSourceMusicSetting;
    TFunction<bool(int32,int32,double,FString&)> RestoreSnapshotMusic;
    void ConsumeSourceMusic(UFd2DosAudio* Audio,UObject* Owner)
    {
        const auto& Cue=Story.Presentation();
        if(!Audio || Cue.MusicRevision==StoryMusicRevision)return;
        StoryMusicRevision=Cue.MusicRevision;
        if(Cue.MusicSpan==-1)Audio->FadeMusic(Cue.MusicFadeMilliseconds,Cue.MusicSourceSeconds);
        else if(Cue.MusicSpan>=0 && !Audio->PlaySourceMusic(Owner,Cue.MusicSpan,Cue.MusicLoopCount,
            Cue.MusicTargetVolume,Cue.MusicFadeMilliseconds,Cue.MusicSourceSeconds))
            Error=Audio->Diagnostics()->GetStringField(TEXT("error"));
    }
    void ConsumeSourceSound(UFd2DosAudio* Audio,UObject* Owner)
    {
        const auto& Cue=Story.Presentation();
        if(!Audio || Cue.SoundRevision==StorySoundRevision)return;
        StorySoundRevision=Cue.SoundRevision;
        if(Cue.SoundRaw)
        {if(!Audio->PlaySourceRawPcm(Owner,Cue.SoundRawPcm,Cue.SoundLoopCount,Cue.SoundChannel))Error=Audio->Diagnostics()->GetStringField(TEXT("error"));}
        else if(Cue.SoundStop)Audio->PlaySourceEffect(Owner,0,-1,1,Cue.SoundChannel);
        else if(Cue.SoundEffect>=0)Audio->PlaySourceEffect(Owner,Cue.SoundEffect,Cue.SoundSub,Cue.SoundLoopCount);
    }
    bool RequestSourceMusic(int32 Track,int32 LoopCount,double Seconds,FString& Why)
    {
        if(!Story.RequestSourceMusic(Track,LoopCount,Why,Seconds))return false;
        if(PresentSourceMusic)PresentSourceMusic();
        if(!Error.IsEmpty()){Why=Error;return false;}return true;
    }
    void SyncSourceAudioHost()
    { Story.SetSourceAudioHost(SourceAudioDeviceReady && SourceAudioDeviceReady(),bSound); }
    bool SourceSoundAllowed()
    {
        SyncSourceAudioHost();
        bool Allowed=bSound && SourceAudioDeviceReady && SourceAudioDeviceReady();
        if(auto* Context=Story.SourceRuntime())
        { const auto Gate=Context->ReadSourceSampleGate(Allowed);if(!Gate.ok){AcceptResult(Gate);return false;} }
        return Allowed;
    }
    FFd2DosGameOver GameOver;
    FFd2DosTitle Title;
    FFd2DosTitleCaller TitleCaller;
    bool TitleCallerFrameVisible=false;
    bool TitleReturnApplied=false;
    FFd2DosField Field;
    FFd2DosFieldEffects FieldEffects;
    FFd2DosFieldPhysical FieldPhysical;
    FFd2DosSpecial Special;
    bool PhysicalFocusStarted=false;
    FFd2IndexedCanvas SourceMovementFrame;
    bool SourceMovementFrameReady=false;
    uint64 SourceMovementFrameCopies=0;
    uint64 SourceMenuFieldRedraws=0;
    fd2::RuntimeSlot PlayerMoveMenuActor,PlayerResumeSelectionActor,PlayerCancelRegisteredActor;
    EPlayerTargetReturn PlayerTargetReturn=EPlayerTargetReturn::None;
    fd2::RuntimeSlot PlayerTargetReturnActor;
    fd2::Cell PlayerTargetOrigin;
    std::optional<fd2::SourceTargetSelection> PlayerTargetSelection;
    ETarget PlayerTargetResumeKind=ETarget::None;
    int32 PlayerTargetCycleIndex=0;
    int32 PlayerTargetReturnItem=-1;
    bool PlayerTargetRestoreCursorMode=false;
    bool PlayerTargetCancelledGive=false;
    fd2::RuntimeSlot PlayerGiveRecipient;
    int32 PlayerGiveItem=-1,PlayerGiveExchange=-1;
    ETarget PlayerTeleportFrom=ETarget::None;
    fd2::RuntimeSlot PlayerTeleportTarget;
    fd2::Cell PlayerTeleportCenter,PlayerTeleportDestination;
    TArray<fd2::Cell> PlayerTeleportValidCells;
    FFd2DosTown Town;
    FFd2DosMenus Menus;
    ESurface Surface=ESurface::Title;
    EMenu Menu=EMenu::None;
    ETarget Target=ETarget::None;
    EConfirm Confirmation=EConfirm::None;
    int32 ConfirmationIndex=0,TownReturnMusic=-1;
    int32 TreasureIndex=0;
    int32 TitleCount=1,TitlePending=-1;
    double TitleAcceptedAt=0.;
    bool bUnitInfo=true,bExitRequested=false,bMarchRequested=false;
    fd2::RuntimeSlot Selected,LastEscCycleSlot;
    fd2::Cell Cursor;
    int32 CameraX=0,CameraY=0,MenuIndex=0,TitleIndex=0,ChoiceId=-1,InventoryAction=0;
    bool bReady=false,bAnimation=true,bAspect=true,bMusic=true,bSound=true,bDirty=true;
    double Time=0,ActionClock=0,AiClock=0;
    uint64 FramesUploaded=0;
    uint64 StoryMusicRevision=0,StorySoundRevision=0;
    uint64 StoryPaletteCycleRevision=0,StoryPaletteWriteRevision=0,BattlePaletteWriteRevision=0;
    bool StoryControlApplied=false;
    TArray<FSourceWork> SourceWork;
    FString Error,Notice,LastCapture,LastLoggedError,LastLoggedStepAiFailure;
    FString PendingCapture;
    TMap<FString,FCaptureState> Captures;
#if !UE_BUILD_SHIPPING
    FString SmokeOutput,SmokeMode;
    std::string SmokeShopCore,SmokeFieldCore;
    int32 SmokeActor=-1;
    int32 SmokeStage=0,SmokePanKeys=0,SmokeBattleFrames=0;
    fd2::Number SmokeActorHp=-1,SmokeTargetHp=-1;
    int32 SmokeScrollSkipRow=-1,SmokeConfirmations=0;
    bool SmokeScrollSkipSent=false,SmokeCompleteB0=false,SmokePointerNew=false;
    double SmokeStarted=0.;
    TSharedRef<FJsonObject> SmokeReport=MakeShared<FJsonObject>();
#endif
    double NoticeUntil=0;
    TArray<int32> Choices;
    TMap<TCHAR,int32> Glyphs;
    TArray<fd2::Event> RecentEvents;
    int32 CellWidth() const { return IntAt(Record(Assets.Data(),TEXT("maps"),Game.State().map.value),TEXT("cell_width"),24); }
    int32 CellHeight() const { return IntAt(Record(Assets.Data(),TEXT("maps"),Game.State().map.value),TEXT("cell_height"),24); }
    int32 MapBottomExtra() const { return FMath::Max(0,IntAt(Record(Assets.Data(),TEXT("maps"),Game.State().map.value),TEXT("tile_height"),24)-CellHeight()); }
    int32 FieldX(int32 X) const { return 4+X*CellWidth()-CameraX; }
    int32 FieldY(int32 Y) const { return 4+Y*CellHeight()-CameraY; }

    void Message(const FString& S) { Notice=S; NoticeUntil=Time+3; bDirty=true; }
    void ResetInput()
    {
        Menus.Close();UnpinMenuSaveSlots();Menu=EMenu::None;Target=ETarget::None;Selected={};MenuIndex=0;ChoiceId=-1;Choices.Empty();
        //104C3 initial/cycle focus returns to the same ECFE invocation.
        if(PlayerTargetReturn!=EPlayerTargetReturn::TargetSelection){PlayerTargetSelection.reset();PlayerTeleportValidCells.Reset();}
    }
    bool BeginSourceGameOver()
    {
        auto* Source=Story.SourceRuntime();TArray<FColor> Base;FString Why;
        FFd2GameOverHost Host;
        Host.RequestMusic=[this](int32 Track,int32 Loop,double Seconds,FString& ErrorOut)
        {return RequestSourceMusic(Track,Loop,Seconds,ErrorOut);};
        if(!Source || !Story.SourceBasePalette(Base,Why) || !GameOver.Begin(Game,*Source,Assets,Canvas,Base,Time,MoveTemp(Host),Why))
        { Error=Why.IsEmpty()?TEXT("Original2351D defeat has no source caller"):Why;return false; }
        ResetInput();SourceWork.Empty();Confirmation=EConfirm::None;Notice.Empty();NoticeUntil=0.;
        SourceMovementFrameReady=false;Surface=ESurface::GameOver;Field.ClearAppliedPaletteCycle();bDirty=true;return true;
    }
    void CenterOn(fd2::Cell C)
    {
        const auto* Map=Game.CurrentMap(); if(!Map) return;
        CameraX=FMath::Clamp((C.x-6)*CellWidth(),0,FMath::Max(0,Map->width*CellWidth()-312));
        CameraY=FMath::Clamp((C.y-4)*CellHeight(),0,FMath::Max(0,Map->height*CellHeight()-192));
    }
    void FollowCursor()
    {
        const auto* Map=Game.CurrentMap(); if(!Map) return;
        Cursor.x=FMath::Clamp(Cursor.x,0,Map->width-1); Cursor.y=FMath::Clamp(Cursor.y,0,Map->height-1);
        const int32 X=Cursor.x*CellWidth()-CameraX,Y=Cursor.y*CellHeight()-CameraY;
        if(X<CellWidth()) CameraX-=CellWidth()-X; else if(X>312-2*CellWidth()) CameraX+=X-(312-2*CellWidth());
        if(Y<CellHeight()) CameraY-=CellHeight()-Y; else if(Y>192-2*CellHeight()) CameraY+=Y-(192-2*CellHeight());
        CameraX=FMath::Clamp(CameraX,0,FMath::Max(0,Map->width*CellWidth()-312));
        CameraY=FMath::Clamp(CameraY,0,FMath::Max(0,Map->height*CellHeight()-192)); bDirty=true;
    }
    bool CycleNextUnactedFriend()
    {
        if(Game.State().phase!=fd2::Camp::Friend) return false;
        TArray<const fd2::Unit*> Available;
        for(const auto& U:Game.State().units)
            if(Game.CanAct(U.slot)) Available.Add(&U);
        if(Available.IsEmpty()) return false;
        int32 Pick=0;
        int32 CurIdx=INDEX_NONE;
        if(LastEscCycleSlot.Valid())
        {
            for(int32 N=0;N<Available.Num();++N)
                if(Available[N]->slot==LastEscCycleSlot && Available[N]->cell==Cursor) { CurIdx=N; break; }
        }
        if(CurIdx==INDEX_NONE)
        {
            for(int32 N=0;N<Available.Num();++N)
                if(Available[N]->cell==Cursor) { CurIdx=N; break; }
        }
        if(CurIdx!=INDEX_NONE)
            Pick=(CurIdx+1)%Available.Num();
        else if(LastEscCycleSlot.Valid())
        {
            bool FoundNext=false;
            for(int32 N=0;N<Available.Num();++N)
            {
                if(Available[N]->slot==LastEscCycleSlot) { Pick=(N+1)%Available.Num(); FoundNext=true; break; }
                if(Available[N]->slot.value>LastEscCycleSlot.value) { Pick=N; FoundNext=true; break; }
            }
            if(!FoundNext) Pick=0;
        }
        const fd2::Unit* TargetUnit=Available[Pick];
        LastEscCycleSlot=TargetUnit->slot;
        Cursor=TargetUnit->cell;
        CenterOn(Cursor);
        FollowCursor();
        bDirty=true;
        return true;
    }
    void GlyphOn(FFd2IndexedCanvas& Destination,int32 Id,int32 X,int32 Y,uint8 Color=255,bool Shadow=false,uint8 Background=74)
    {
        const auto* Atlas=Assets.Image(TEXT("glyphs/atlas")); if(!Atlas || Id<0) return;
        const int32 Columns=Atlas->Width/16,SX=(Id%Columns)*16,SY=(Id/Columns)*16;
        const uint16* Extension=Fd2DosEasyItems::GlyphRows(Id);
        if(!Extension && SY+16>Atlas->Height) return;
        if(Shadow&&Background!=0) Destination.Rect(X,Y,16,16,Background,true); //4C508: bg0 skips the fill, retaining the shadow.
        for(int32 Yp=0;Yp<16;++Yp) for(int32 Xp=0;Xp<16;++Xp)
        { const int32 S=(SY+Yp)*Atlas->Width+SX+Xp; if(Extension ? (Extension[Yp] & (1u<<(15-Xp)))!=0 : Atlas->Indices[S]!=0) { if(Shadow) { Destination.Pixel(X+Xp-1,Y+Yp+1,76); Destination.Pixel(X+Xp,Y+Yp+1,76); } Destination.Pixel(X+Xp,Y+Yp,Color); } }
    }
    void Glyph(int32 Id,int32 X,int32 Y,uint8 Color=255,bool Shadow=false) { GlyphOn(Canvas,Id,X,Y,Color,Shadow); }
    void Text(const FString& S,int32 X,int32 Y,uint8 Color=255)
    {
        for(TCHAR C:S)
        {
            if(C==TEXT(' ')) { X+=8; continue; }
            if(const int32* G=Glyphs.Find(C)) { Glyph(*G,X,Y,Color); X+=16; }
            else { X+=8; }
        }
    }
    void Name(const TCHAR* Table,int32 Id,int32 X,int32 Y,uint8 Color=255)
    {
        for(int32 IdGlyph:FFd2DosDatabase::NameGlyphs(Assets.Data(),Table,Id))
        { Glyph(IdGlyph,X,Y,Color); X+=16; }
    }
    void Number(fd2::Number Value,int32 X,int32 Y,uint8 Color=255)
    {
        const FString S=FString::Printf(TEXT("%lld"),static_cast<long long>(Value));
        for(TCHAR C:S)
        {
            if(C>=TEXT('0') && C<=TEXT('9'))
            {
                if(const auto* Im=Assets.Image(FString::Printf(TEXT("ui/005/%03d"),42+C-TEXT('0')))) Canvas.Blit(*Im,X,Y);
            }
            else if(C==TEXT('-')) Canvas.Line(X,Y+2,X+2,Y+2,Color);
            X+=6;
        }
    }
    void SourceNumberOn(FFd2IndexedCanvas& Dest,fd2::Number Value,int32 X,int32 Y,int32 Bank,int32 Digits)
    {
        // 15F1E uses %0.Nd, with dedicated 2/3-digit overflow images.
        if(!Game.IsEasy() && ((Digits==3 && Value>999) || (Digits==2 && Value>99)))
        {
            if(const auto* Im=Assets.Image(FString::Printf(TEXT("ui/005/%03d"),Digits==2 ? 93 : Bank+10))) Dest.Blit(*Im,X,Y);
            return;
        }
        // UE's generic wide formatter consumes '*' but omits that width
        // when forwarding an ll conversion to snprintf on this Mac build.
        // Convert the int64 directly, then apply DOS's minimum digit count.
        FString ValueText=FString::Printf(TEXT("%lld"),static_cast<long long>(Value));
        if(ValueText.Len()<Digits)ValueText=FString::ChrN(Digits-ValueText.Len(),TEXT('0'))+ValueText;
        if(Game.IsEasy())X=FMath::Max(0,FMath::Min(X+Digits*6,320)-ValueText.Len()*6);
        for(TCHAR C:ValueText)
        {
            if(C>=TEXT('0') && C<=TEXT('9'))
                if(const auto* Im=Assets.Image(FString::Printf(TEXT("ui/005/%03d"),Bank+C-TEXT('0')))) Dest.Blit(*Im,X,Y);
            X+=6;
        }
    }
    void UnitHudOn(FFd2IndexedCanvas& Dest,const fd2::Unit& Unit,FIntPoint Origin)
    {
        if(const auto* Panel=Assets.Image(TEXT("ui/005/022"))) Dest.Blit(*Panel,Origin.X,Origin.Y);
        auto Bar=[&](fd2::Number Value,fd2::Number Maximum,int32 Y,int32 Head)
        {
            if(Maximum==0) return;
            const int32 Length=Value==0 ? 0 : Value*101/Maximum+1;
            auto Strip=[&](int32 Image,int32 X)
            { if(const auto* Im=Assets.Image(FString::Printf(TEXT("ui/005/%03d"),Image))) Dest.Blit(*Im,Origin.X+21+X,Origin.Y+Y); };
            if(Length>0)
            {
                Strip(Head,0);
                for(int32 X=1;X<Length;++X) Strip(Head+1,X);
                Strip(Head+2,Length);
            }
            else
            {
                for(int32 X=1;X<102;++X) Strip(29,X);
                Strip(30,102);
            }
        };
        Bar(Unit.hp,Unit.maxHp,22,23); Bar(Unit.mp,Unit.maxMp,31,26);
        SourceNumberOn(Dest,Unit.level,Origin.X+132,Origin.Y+4,31,2);
        SourceNumberOn(Dest,Unit.hp,Origin.X+126,Origin.Y+21,Unit.hp==Unit.maxHp ? 31 : 42,3);
        SourceNumberOn(Dest,Unit.mp,Origin.X+126,Origin.Y+30,Unit.mp==Unit.maxMp ? 31 : 42,3);
        const int32 NameId=(Unit.sourceIdentityByte8>=0 ? Unit.sourceIdentityByte8 : Unit.character.value)+1;
        const auto& Strings=ArrayAt(ObjectAt(Assets.Data(),TEXT("text")),TEXT("strings"));
        TArray<int32> Values; if(Strings.IsValidIndex(NameId)) for(const auto& V:Strings[NameId]->AsArray()) Values.Add(V->AsNumber());
        TokensOn(Dest,Values,Origin.X+5,Origin.Y+4,112,205,19,true);
    }
    void SourceNumber(fd2::Number Value,int32 X,int32 Y,int32 Bank,int32 Digits)
    {SourceNumberOn(Canvas,Value,X,Y,Bank,Digits);}
    void UnitHud(const fd2::Unit& Unit,FIntPoint Origin)
    {UnitHudOn(Canvas,Unit,Origin);}
    void TokensOn(FFd2IndexedCanvas& Destination,const TArray<int32>& Values,int32 X,int32 Y,int32 Width=304,uint8 Color=255,int32 RowPitch=16,bool Shadow=false,uint8 Background=74)
    {
        const int32 Left=X;
        for(int32 G:Values)
        {
            if(G==65535) break;
            if(G==65534) { X=Left; Y+=RowPitch; continue; }
            if(G>=65530) continue;
            if(X+16>Left+Width) { X=Left; Y+=RowPitch; }
            GlyphOn(Destination,G,X,Y,Color,Shadow,Background); X+=16;
        }
    }
    void Tokens(const TArray<int32>& Values,int32 X,int32 Y,int32 Width=304,uint8 Color=255,int32 RowPitch=16,bool Shadow=false)
    { TokensOn(Canvas,Values,X,Y,Width,Color,RowPitch,Shadow); }
    bool InitializeTown()
    {
        FFd2TownCallbacks Callbacks;
        Callbacks.PresentationCue=[this](FName Name){if(PresentationCue)PresentationCue(Name);};
        Callbacks.RequestMusic=[this](int32 Track,int32 Loop,double Seconds,FString& Why)
        {return RequestSourceMusic(Track,Loop,Seconds,Why);};
        Callbacks.DrawSaveSlotTokens=[this](FFd2IndexedCanvas& Dest,const TArray<int32>& Values,int32 X,int32 Y,uint8 Color)
        { TokensOn(Dest,Values,X,Y,320,Color,0,true,0); }; //271FA: no width wrap or row advance for these source labels.
        Callbacks.DrawTokens=[this](FFd2IndexedCanvas& Dest,const TArray<int32>& Values,int32 X,int32 Y,int32 W,uint8 Color,int32 Pitch,bool Shadow)
        { TokensOn(Dest,Values,X,Y,W,Color,Pitch,Shadow); };
        Callbacks.SaveSlots=[this]()
        {
            TArray<FFd2TownSaveSlot> Slots;SlotModeText.Empty();
            const int32 SlotCount=ExternalSaveSlots?8:4;
            for(int32 I=0;I<SlotCount;++I)
            {
                FFd2TownSaveSlot Slot; fd2::Difficulty Mode=fd2::Difficulty::Normal; int32 Turn=0; FString Surf;
                if(ReadSaveInfo(SavePath(I),Slot.Chapter,Mode,Turn,Surf)) Slot.Occupied=true;
                SlotModeText+=FString::Printf(TEXT("%d %s   "),I+1,!Slot.Occupied?TEXT("空"):DifficultyLabel(Mode));
                Slots.Add(Slot);
            }
            return Slots;
        };
        Callbacks.ReadSourcePaletteBase=[this](TArray<FColor>& Out,FString& Why){return Story.SourceBasePalette(Out,Why);};
        Callbacks.ReadCurrentPalette=[this](TArray<FColor>& Out){Out=Canvas.PaletteColors();};
        Callbacks.WriteSourcePalette=[this](const TArray<FColor>& Colors){Canvas.SetPalette(Colors);Field.ClearAppliedPaletteCycle();bDirty=true;};
        Callbacks.SourceSeconds=[this](){return Time;};
        return Town.Initialize(Assets,Game,Story,MoveTemp(Callbacks),Error);
    }
    const FCachedSaveSlotMeta& GetOrReadSaveSlotMeta(const FString& Path) const
    {
        const FString FullPath=FPaths::ConvertRelativePathToFull(Path);
        const FFileStatData Stat=IFileManager::Get().GetStatData(*FullPath);
        if(const FCachedSaveSlotMeta* Existing=CachedSaveSlotMeta.Find(FullPath))
        {
            if(Existing->bExists==Stat.bIsValid && Existing->bIsDirectory==Stat.bIsDirectory &&
               Existing->FileSize==Stat.FileSize && Existing->ModificationTime==Stat.ModificationTime)
                return *Existing;
        }
        FCachedSaveSlotMeta Meta;
        Meta.bExists=Stat.bIsValid;
        Meta.bIsDirectory=Stat.bIsDirectory;
        Meta.FileSize=Stat.FileSize;
        Meta.ModificationTime=Stat.ModificationTime;
        if(Stat.bIsValid && !Stat.bIsDirectory && Stat.FileSize>0)
        {
            ++SaveInfoDiskReads;
            FString Text; TSharedPtr<FJsonObject> Document;
            if(FFileHelper::LoadFileToString(Text,*FullPath) &&
               FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text),Document) && Document &&
               StringAt(Document,TEXT("format"))==TEXT("fd2-dos-unreal-checkpoint") &&
               (IntAt(Document,TEXT("version"))>=1 && IntAt(Document,TEXT("version"))<=2))
            {
                const int32 Chapter=IntAt(Document,TEXT("chapter"),-1);
                TArray<uint8> Bytes;
                if(Chapter>=1 && Chapter<=30 && FBase64::Decode(StringAt(Document,TEXT("core")),Bytes))
                {
                    ++SaveInfoGameCopies;
                    fd2::Game Candidate=Game;
                    if(Candidate.Deserialize(std::string_view(reinterpret_cast<const char*>(Bytes.GetData()),Bytes.Num())))
                    {
                        Meta.Occupied=true;
                        Meta.Chapter=Chapter;
                        Meta.Mode=Candidate.State().difficulty;
                        Meta.Turn=Candidate.State().turn;
                        Meta.Surface=StringAt(Document,TEXT("surface"));
                        Meta.Modified=(Stat.ModificationTime+(FDateTime::Now()-FDateTime::UtcNow())).ToFormattedString(TEXT("%m/%d  %H:%M"));
                    }
                }
            }
        }
        return CachedSaveSlotMeta.Add(FullPath,MoveTemp(Meta));
    }
    bool ReadSaveInfo(const FString& Path,int32& OutChapter,fd2::Difficulty& OutMode,int32& OutTurn,FString& OutSurface) const
    {
        const FCachedSaveSlotMeta& Meta=GetOrReadSaveSlotMeta(Path);
        if(!Meta.Occupied)
        {
            OutChapter=-1;OutMode=fd2::Difficulty::Normal;OutTurn=0;OutSurface.Empty();
            return false;
        }
        OutChapter=Meta.Chapter;OutMode=Meta.Mode;OutTurn=Meta.Turn;OutSurface=Meta.Surface;
        return true;
    }
    int32 SavedChapter(int32 Slot,fd2::Difficulty* Mode=nullptr,bool bFieldPool=false) const
    {
        int32 Chapter=-1,Turn=0; fd2::Difficulty M=fd2::Difficulty::Normal; FString Surf;
        if(!ReadSaveInfo(bFieldPool?FieldSavePath(Slot):SavePath(Slot),Chapter,M,Turn,Surf)) return -1;
        if(Mode)*Mode=M;
        return Chapter;
    }
    void MigrateLegacySharedSaves()
    {
        InvalidateSaveSlotCache();
        ON_SCOPE_EXIT { InvalidateSaveSlotCache(); };
        const FString SavesDir=SavesRoot();
        auto& Files=IFileManager::Get();
        if(!Files.DirectoryExists(*SavesDir)) return;
        FSystemWideCriticalSection SaveLock(SavesMutexName(),FTimespan::FromSeconds(5));
        if(!SaveLock.IsValid()) return;
        const FString Marker=FPaths::Combine(SavesDir,TEXT("field-pool-migrated.marker"));
        FString Version;
        if(Files.FileExists(*Marker) && FFileHelper::LoadFileToString(Version,*Marker) && Version.TrimStartAndEnd()==TEXT("2")) return;

        // A unique temporary file prevents an interrupted copy from becoming a
        // visible slot. Version 1 markers are revisited to repair partial migrations.
        const auto Install=[&](const FString& Destination,const TArray<uint8>& Bytes,bool Replace)
        {
            const FString Temp=Destination+TEXT(".migration-")+FGuid::NewGuid().ToString();
            TArray<uint8> ReadBack;
            const bool Written=FFileHelper::SaveArrayToFile(Bytes,*Temp) &&
                FFileHelper::LoadFileToArray(ReadBack,*Temp) && ReadBack==Bytes;
            const bool Installed=Written && Files.Move(*Destination,*Temp,Replace,true,false,true);
            Files.Delete(*Temp,false,true);
            return Installed;
        };
        bool Complete=true;
        for(int32 I=0;I<4;++I)
        {
            const FString TavernPath=SavePath(I);
            int32 Ch=-1,Turn=0; fd2::Difficulty Mode=fd2::Difficulty::Normal; FString Surf;
            if(!ReadSaveInfo(TavernPath,Ch,Mode,Turn,Surf) || Surf!=TEXT("field")) continue;
            TArray<uint8> Legacy;
            if(!FFileHelper::LoadFileToArray(Legacy,*TavernPath)) {Complete=false;continue;}
            const FString FieldPath=FieldSavePath(I);
            if(Files.FileExists(*FieldPath))
            {
                // Preserve a slot already written by the new game, including a
                // newer campaign. Keep the legacy bytes in a recoverable archive.
                if(!ReadSaveInfo(FieldPath,Ch,Mode,Turn,Surf) || Surf!=TEXT("field"))
                {Complete=false;continue;}
            }
            else if(!Install(FieldPath,Legacy,false)) {Complete=false;continue;}

            const FString Archive=TavernPath+TEXT(".migrated_field.")+FMD5::HashBytes(Legacy.GetData(),Legacy.Num());
            TArray<uint8> Archived;
            if(Files.FileExists(*Archive))
            {
                if(!FFileHelper::LoadFileToArray(Archived,*Archive) || Archived!=Legacy)
                {Complete=false;continue;}
            }
            else if(!Install(Archive,Legacy,false)) {Complete=false;continue;}

            const FString PrevPath=TavernPath+TEXT(".previous");
            if(ReadSaveInfo(PrevPath,Ch,Mode,Turn,Surf) && Surf==TEXT("town"))
            {
                TArray<uint8> Previous;
                if(!FFileHelper::LoadFileToArray(Previous,*PrevPath) || !Install(TavernPath,Previous,true)) Complete=false;
            }
            else if(!Files.Delete(*TavernPath,true,true)) Complete=false;
        }
        if(!Files.FileExists(*FieldSavePath(0)))
        {
            int32 Ch=-1,Turn=0; fd2::Difficulty Mode=fd2::Difficulty::Normal; FString Surf;
            if(ReadSaveInfo(SavePath(-1),Ch,Mode,Turn,Surf) && Surf==TEXT("field"))
            {
                TArray<uint8> Legacy;
                if(!FFileHelper::LoadFileToArray(Legacy,*SavePath(-1)) || !Install(FieldSavePath(0),Legacy,false)) Complete=false;
            }
        }
        if(Complete)
        {
            const TArray<uint8> MarkerBytes={'2','\n'};
            Install(Marker,MarkerBytes,true);
        }
    }
    bool BeginTitle(double Seconds)
    {
        Menu=EMenu::None;TitleReturnApplied=false;Surface=ESurface::Title;DifficultyOpen=false;DifficultyIndex=0;NewGameDifficulty=fd2::Difficulty::Normal;
        FString Why;
        if(!Title.Begin(Story,Assets,Canvas,Seconds,[this](){RefreshTitleAvailability();return TitleCount;},Why))
        {Error=Why;Surface=ESurface::Error;return false;}
        bDirty=true;return true;
    }
    bool BeginTitleCaller()
    {
        FFd2TitleCallerHost Host;
        Host.RequestMusic=[this](int32 Track,int32 Loop,double Seconds,FString& Why)
        {return RequestSourceMusic(Track,Loop,Seconds,Why);};
        Host.OpenSlots=[this](double,FFd2IndexedCanvas& Frame,FString& Why)
        {
            UnpinMenuSaveSlots();
            Menu=EMenu::System;Menus.OpenSaveSlots(Frame,false);Menus.Render(Frame);
            if(Menus.Faulted()){Why=Menus.Error();return false;}return true;
        };
        Host.RedrawField=[this](int32 Argument,double Seconds,FFd2IndexedCanvas& Frame,FString& Why)
        {
            Story.SyncFieldPresentation(FIntPoint(CameraX/24,CameraY/24),FIntPoint(Cursor.x,Cursor.y));
            ConfigureFieldSource();
            //D758's firstF3F4(1) suppresses4BA64. The restored base palette
            //must not acquire a previously applied cycle from another scene.
            if(Argument==0)Field.ApplyPaletteCycle(Seconds,Frame,true);
            DrawPlayerField(Frame,Seconds,true,true);
            if(!Error.IsEmpty()){Why=Error;return false;}return true;
        };
        if(!TitleCaller.Begin(Story,Assets,Canvas,Title.Choice(),Title.SourceSeconds(),MoveTemp(Host),Error))return false;
        TitleCallerFrameVisible=true;return true;
    }
    void RefreshTitleAvailability()
    {
        if(ExternalSaveSlots)
        {
            bool AnyTavern=false; for(int32 I=0;I<8;++I) AnyTavern|=SavedChapter(I,nullptr,false)>0;
            bool AnyField=SavedChapter(-1,nullptr,false)>0; for(int32 I=0;I<4;++I) AnyField|=SavedChapter(I,nullptr,true)>0;
            TitleCount=AnyField ? 3 : AnyTavern ? 2 : 1;
            TitleIndex=FMath::Clamp(TitleIndex,0,TitleCount-1); bDirty=true;
            return;
        }
        bool Any=false; for(int32 I=0;I<4;++I) Any|=SavedChapter(I)>0;
        TitleCount=SavedChapter(-1)>0 ? 3 : Any ? 2 : 1;
        TitleIndex=FMath::Clamp(TitleIndex,0,TitleCount-1); bDirty=true;
    }
    bool InitializeMenus(TFunction<void(int32,int32)> PlaySound)
    {
        FFd2MenuCallbacks Callbacks;
        Callbacks.DrawSaveSlotTokens=[this](FFd2IndexedCanvas& Dest,const TArray<int32>& Values,int32 X,int32 Y,uint8 Color)
        { TokensOn(Dest,Values,X,Y,320,Color,0,true,0); }; //271FA: no width wrap or row advance for these source labels.
        Callbacks.DrawTokens=[this](FFd2IndexedCanvas& Dest,const TArray<int32>& Values,int32 X,int32 Y,int32 W,uint8 Color,int32 Pitch,bool Shadow)
        { TokensOn(Dest,Values,X,Y,W,Color,Pitch,Shadow); };
        Callbacks.SaveSlots=[this]()
        {
            const bool UseField=ExternalSaveSlots && !TitleCaller.SlotsActive();
            if(Menus.Active() && bMenuSaveSlotsPinned && bPinnedSaveSlotsFieldPool==UseField)
            {
                SlotModeText=PinnedSlotModeText;
                return PinnedMenuSaveSlots;
            }
            TArray<FFd2MenuSaveSlot> Slots;Slots.Reserve(4);SlotModeText.Empty();
            for(int32 I=0;I<4;++I)
            {
                FFd2MenuSaveSlot S;
                const FString Path=UseField?FieldSavePath(I):SavePath(I);
                const FCachedSaveSlotMeta& Meta=GetOrReadSaveSlotMeta(Path);
                S.Occupied=Meta.Occupied;
                if(S.Occupied)
                {
                    S.Chapter=Meta.Chapter;
                    S.Turn=Meta.Turn;
                    S.Modified=Meta.Modified;
                    S.Difficulty=UTF8_TO_TCHAR(fd2::DifficultyName(Meta.Mode));
                    S.Mode=DifficultyLabel(Meta.Mode);
                }
                Slots.Add(S);
                SlotModeText+=FString::Printf(TEXT("%d %s   "),I+1,!S.Occupied?TEXT("空"):DifficultyLabel(Meta.Mode));
            }
            if(Menus.Active())
            {
                PinnedMenuSaveSlots=Slots;
                PinnedSlotModeText=SlotModeText;
                bPinnedSaveSlotsFieldPool=UseField;
                bMenuSaveSlotsPinned=true;
            }
            return Slots;
        };
        Callbacks.PlaySourceSound=[this,PlaySound=MoveTemp(PlaySound)](int32 Bank,int32 Sub)
        {
            if(Bank==31 && Sub==5)UnpinMenuSaveSlots();
            if(PlaySound)PlaySound(Bank,Sub);
        };
        Callbacks.SourceSeconds=[this](){return Time;};
        Callbacks.ReadSourceMenuClock=[this](uint32& Phase,uint32& Last,FString& Why)
        {
            auto* Context=Story.SourceRuntime();
            if(!Context || !Context->ReadGlobal(0x3c13,4,Phase).ok || !Context->ReadGlobal(0x3c17,4,Last).ok)
            {Why=TEXT("Original menu DS3C13/3C17 are unavailable");return false;}
            return true;
        };
        Callbacks.WriteSourceMenuClock=[this](uint32 Phase,uint32 Last,FString& Why)
        {
            auto* Context=Story.SourceRuntime();
            if(!Context || Context->WriteMemory(0x3c13,4,Phase)!=fd2::VmMemoryResult::Handled ||
               Context->WriteMemory(0x3c17,4,Last)!=fd2::VmMemoryResult::Handled)
            {Why=TEXT("Original menu DS3C13/3C17 writes failed");return false;}
            return true;
        };
        Callbacks.NoKeyLoop=[this](FString& Why)
        {
            if(!Story.SourceRuntime()){Why=TEXT("Original menu palette loop has no source context");return false;}
            ConfigureFieldSource();Field.ApplyPaletteCycle(Time,Canvas,true);return true;
        };
        Callbacks.ReadSourceFieldPointer=[this](uint32& Pointer,FString& Why)
        {
            auto* Context=Story.SourceRuntime();
            if(!Context || !Context->ReadGlobal(0x3a51,4,Pointer).ok)
            {Why=TEXT("Original confirmation DS3A51 is unavailable");return false;}
            return true;
        };
        Callbacks.FieldRedraw=[this](bool MiniHud,FFd2IndexedCanvas& Dest,FString& Why)
        {
            if(!Game.CurrentMap() || !Story.SourceRuntime())
            {Why=TEXT("Original menu field redraw has no loaded source field");return false;}
            ConfigureFieldSource();Dest.SetPalette(Canvas.PaletteColors());Dest.Clear();
            DrawPlayerField(Dest,Time,false,MiniHud);++SourceMenuFieldRedraws;return true;
        };
        Callbacks.DrawCommandCenterUnit=[this](FFd2IndexedCanvas& Dest)
        {
            if(const auto* U=Game.UnitAt(Cursor))
                if(const auto* Im=Assets.Image(FString::Printf(TEXT("icons/%04d"),Field.IconFrame(*U,U->facing,U->status[4]?0:Field.IdleIconFrame()))))
                    Dest.Blit(*Im,FieldX(Cursor.x)+(U->status[4]?Field.ParalyzeOffset():0),FieldY(Cursor.y)-6,U->acted);
        };
        Callbacks.BeginSourceCommandRing=[this](const std::array<uint32,4>& Ids,const std::array<uint32,4>& Flags,int32 Index,double At,FString& Why)
        {
            Story.SyncFieldPresentation(FIntPoint(CameraX/24,CameraY/24),FIntPoint(Cursor.x,Cursor.y));
            ConfigureFieldSource();return Story.BeginSourceCommandRing(Ids,Flags,Index,At,Why);
        };
        Callbacks.ObserveSourceCommandRing=[this](double At,int32 Scan,int32& Index,int32& Result,FString& Why)
        {return Story.ObserveSourceCommandRing(At,Scan,Index,Result,Why);};
        Callbacks.ReconfigureSourceCommandRing=[this](const std::array<uint32,4>& Ids,const std::array<uint32,4>& Flags,FString& Why)
        {return Story.ReconfigureSourceCommandRing(Ids,Flags,Why);};
        Callbacks.CloseSourceCommandRing=[this](double At,FString& Why)
        {return Story.CloseSourceCommandRing(At,Why);};
        Callbacks.DrawSourceCommandRing=[this](FFd2IndexedCanvas& Dest,FString& Why)
        {return Story.DrawSourceCommandRing(Dest,Why);};
        Callbacks.CommitSourceConfigChange=[this](int32 Index,int32 RawValue,double At,FString& Why)
        {return CommitSourceConfigChange(Index,RawValue,At,Why);};
        return Menus.Initialize(Assets,Game,MoveTemp(Callbacks),Error);
    }
    void OpenSourceCommand(EFd2CommandGroup Group)
    {
        Menu=Group==EFd2CommandGroup::Field ? EMenu::Field : Group==EFd2CommandGroup::Action ? EMenu::Action :
             Group==EFd2CommandGroup::Item ? EMenu::ItemActions : Group==EFd2CommandGroup::System ? EMenu::System : EMenu::Settings;
        uint8 Disabled=0;
        if(const auto* U=Game.FindUnit(Selected); U && Group==EFd2CommandGroup::Action)
        {
            bool HasSpell=false,HasItem=false;
            for(const auto& Spell:Game.Data().spells) HasSpell|=Game.CanCast(Selected,Spell.id);
            for(const auto& Item:U->inventory) HasItem|=!Item.Empty();
            if(!HasSpell) Disabled|=2; if(!HasItem) Disabled|=4;
        }
        const uint8 Config=(bMusic?1:0)|(bSound?2:0)|(bAnimation?0:4)|(bUnitInfo?8:0);
        Menus.OpenCommand(Group,FIntPoint(FieldX(Cursor.x),FieldY(Cursor.y)),Disabled,Config,Selected.value); bDirty=true;
    }
    fd2::CommandResult BeginPlayerEndPhase(bool ThroughMenu)
    {
        Story.SyncFieldPresentation(FIntPoint(CameraX/24,CameraY/24),FIntPoint(Cursor.x,Cursor.y));
        ConfigureFieldSource();FString Why;
        const bool Began=ThroughMenu ? Story.BeginSourceEndPhaseMenu(Why,Time) :
                                      Story.BeginSourcePlayerPhase(Why,Time);
        if(!Began)return {false,TCHAR_TO_UTF8(*Why)};
        ResetInput();StoryControlApplied=false;bDirty=true;
        // Begin never spends another engine delta. The normal Story Tick
        // consumes only the time since the precise original caller entry.
        return {true,"Original player EndPhase caller started"};
    }
    bool CommitSourceConfigChange(int32 Index,int32 RawValue,double At,FString& Why)
    {
        switch(Index) { case 0:bMusic=RawValue!=0;break;case 1:bSound=RawValue!=0;break;case 2:bAnimation=RawValue==0;break;case 3:bUnitInfo=RawValue!=0;break; }
        SyncSourceAudioHost();
        if(Index==0)
        {
            if(!Story.ApplySourceMusicMenuSetting(bMusic,Why))return false;
            if(PresentSourceMusicSetting)PresentSourceMusicSetting(bMusic?127:0,At);
        }
        if(Index==2||Index==3)if(auto* Context=Story.SourceRuntime())
        {
            const auto Changed=Context->BindGlobal(Index==2?0x3af9:0x1aab,1,RawValue);
            if(!Changed.ok){Why=UTF8_TO_TCHAR(Changed.message.c_str());return false;}
        }
        GConfig->SetBool(TEXT("Fd2Display"),TEXT("Animation"),bAnimation,GGameUserSettingsIni);
        GConfig->SetBool(TEXT("Fd2Display"),TEXT("Music"),bMusic,GGameUserSettingsIni);
        GConfig->SetBool(TEXT("Fd2Display"),TEXT("Sound"),bSound,GGameUserSettingsIni);
        GConfig->SetBool(TEXT("Fd2Display"),TEXT("UnitInfo"),bUnitInfo,GGameUserSettingsIni);
        GConfig->Flush(false,GGameUserSettingsIni);bDirty=true;return true;
    }
    void ConsumeMenuRequests()
    {
        if(Menus.Faulted()){Error=Menus.Error();bDirty=true;return;}
        FFd2MenuRequest Request;
        while(Menus.DrainRequest(Request))
        {
            fd2::CommandResult Result{true,{}};
            if(Request.Kind==EFd2MenuRequest::Command)
            {
                switch(Request.Value)
                {
                case 0:Result=BeginPlayerTarget(ETarget::Attack);break;
                case 1:OpenChoices(EMenu::Spells);break;
                case 2:OpenSourceCommand(EFd2CommandGroup::Item);break;
                case 3:Result=Game.Wait(Selected);ResetInput();break;
                case 4:Result=BeginPlayerEndPhase(true);break;
                case 5:Menus.OpenConfirmation(Canvas,417,75,5);break;
                case 6:OpenSourceCommand(EFd2CommandGroup::Config);break;
                case 7:OpenSourceCommand(EFd2CommandGroup::System);break;
                case 8:case 9:case 10:case 11:
                    InventoryAction=Request.Value-8;OpenChoices(InventoryAction==2 ? EMenu::Equip : EMenu::Items);break;
                case 12:Menu=EMenu::Conditions;Menus.OpenConditions(Canvas);break;
                case 13:Menus.OpenConfirmation(Canvas,410,75,13);break;
                case 14:Menus.OpenConfirmation(Canvas,413,75,14);break;
                case 15:Menus.OpenConfirmation(Canvas,415,75,15);break;
                }
            }
            else if(Request.Kind==EFd2MenuRequest::ConfigChanged)
            {
                if(!CommitSourceConfigChange(Request.Value,Request.Detail,Time,Error))return;
                Cue(TEXT("toggle"));
            }
            else if(Request.Kind==EFd2MenuRequest::Inventory)
            {
                ChoiceId=Request.Value;
                const auto Purpose=static_cast<EFd2InventoryPurpose>(Request.Detail);
                if(Purpose==EFd2InventoryPurpose::Exchange){PlayerGiveExchange=ChoiceId;Result=CompletePlayerGive();}
                else if(Purpose==EFd2InventoryPurpose::Equip)
                {
                    const auto* Unit=Game.FindUnit(Selected);
                    const auto* Item=Unit&&ChoiceId>=0&&ChoiceId<8?Game.FindItem(Unit->inventory[ChoiceId].item):nullptr;
                    const bool Weapon=Item&&Item->type<21;
                    Result=Game.Equip(Selected,ChoiceId);if(Result)Cue(Weapon?TEXT("equip_weapon"):TEXT("equip_armor"));OpenChoices(EMenu::Equip);
                }
                else if(Purpose==EFd2InventoryPurpose::Discard) { Result=Game.DiscardItem(Selected,ChoiceId);if(Result)Cue(TEXT("discard"));OpenSourceCommand(EFd2CommandGroup::Item); }
                else Result=BeginPlayerTarget(Purpose==EFd2InventoryPurpose::Give ? ETarget::Give : ETarget::Item);
            }
            else if(Request.Kind==EFd2MenuRequest::Spell) { ChoiceId=Request.Value;Result=BeginPlayerTarget(ETarget::Spell); }
            else if(Request.Kind==EFd2MenuRequest::Save)
            {Cue(TEXT("save_write"));Result=Save(false,Request.Value,ExternalSaveSlots);if(Result){Cue(TEXT("save_done"));if(ExternalSaveSlots)Menus.OpenMessage(Canvas,411,75,0.2,0,410);}}
            else if(Request.Kind==EFd2MenuRequest::Load)
            {
                if(TitleCaller.SlotsActive())
                {
                    if(!TitleCaller.CloseSlots(Request.Value,Time,Error)){Result={false,TCHAR_TO_UTF8(*Error)};}
                    else
                    {
                        TitleCaller.Render(Canvas);TitleCallerFrameVisible=false;
                        Result=Load(Request.Value,false,false);
                        if(!Result && Surface==ESurface::Title)BeginTitle(Time);
                    }
                }
                else Result=Load(Request.Value,false,ExternalSaveSlots);
                if(Result)Cue(TEXT("load_done"));
            }
            else if(Request.Kind==EFd2MenuRequest::Confirm)
            {
                Menu=EMenu::None;
                const int32 Prompt=Request.Value==4?419:Request.Value==5?417:Request.Value==13?410:Request.Value==14?413:415;
                if(!Request.Detail) Menus.OpenMessage(Canvas,412,75,0.2,0,Prompt);
                else switch(Request.Value)
                {
                case 5:Menus.OpenMessage(Canvas,418,75,0.2,5,Prompt);break;
                case 13: { if(ExternalSaveSlots){UnpinMenuSaveSlots();Menu=EMenu::System;Menus.OpenSaveSlots(Canvas,true);}else{Result=Save();if(Result)Menus.OpenMessage(Canvas,411,75,0.2,0,Prompt);}break; }
                case 14:if(ExternalSaveSlots){UnpinMenuSaveSlots();Menu=EMenu::System;Menus.OpenSaveSlots(Canvas,false);}else Menus.OpenMessage(Canvas,414,75,0.2,14,Prompt);break;
                case 15:Menus.OpenMessage(Canvas,416,75,0.2,15,Prompt);break;
                }
            }
            else if(Request.Kind==EFd2MenuRequest::MessageComplete)
            {
                switch(Request.Value)
                {
                case 5:bMarchRequested=true;break;
                case 14:Result=Load();break;
                case 15:bExitRequested=true;break;
                }
            }
            else if(Request.Kind==EFd2MenuRequest::Cancel)
            {
                if(Surface==ESurface::Title)
                {
                    if(TitleCaller.SlotsActive())
                    {
                        if(!TitleCaller.CloseSlots(Menus.StateJson()->GetIntegerField(TEXT("selected")),Time,Error))
                        {Result={false,TCHAR_TO_UTF8(*Error)};AcceptResult(Result);continue;}
                        TitleCaller.Render(Canvas);TitleCallerFrameVisible=false;TitleCaller.Reset();
                    }
                    Menu=EMenu::None;BeginTitle(Time);
                }
                else if(Menu==EMenu::Items || Menu==EMenu::Equip) Result=CancelPlayerInventorySelection();
                else if(Menu==EMenu::Spells || Menu==EMenu::ItemActions) OpenSourceCommand(EFd2CommandGroup::Action);
                else if(Menu==EMenu::Settings || Menu==EMenu::System || Menu==EMenu::Conditions) OpenSourceCommand(EFd2CommandGroup::Field);
                else if(Menu==EMenu::Action && Game.State().movePreview.active) Result=CancelPlayerMove();
                else ResetInput();
            }
            if(!Result)Cue(TEXT("error"));AcceptResult(Result); bDirty=true;
        }
    }
    void StringId(int32 Id,int32 X,int32 Y,int32 Width=304)
    {
        const auto& Strings=ArrayAt(ObjectAt(Assets.Data(),TEXT("text")),TEXT("strings")); if(!Strings.IsValidIndex(Id)) return;
        TArray<int32> Values; for(const auto& V:Strings[Id]->AsArray()) Values.Add(static_cast<int32>(V->AsNumber())); Tokens(Values,X,Y,Width);
    }
    void DialogString(int32 Id)
    {
        if(const auto* Box=Assets.Image(TEXT("dialog/box"))) Canvas.Blit(*Box,5,112);
        if(const auto* Portrait=Assets.Image(TEXT("portraits/075/0"))) Canvas.Blit(*Portrait,8,115,false,true);
        const auto& Strings=ArrayAt(ObjectAt(Assets.Data(),TEXT("text")),TEXT("strings"));
        TArray<int32> Values; if(Strings.IsValidIndex(Id)) for(const auto& V:Strings[Id]->AsArray()) Values.Add(static_cast<int32>(V->AsNumber()));
        Tokens(Values,95,119,208,205,19,true);
    }
    void Ask(EConfirm Kind) { Confirmation=Kind; ConfirmationIndex=0; bDirty=true; }
    void DrawConfirmation()
    {
        if(Confirmation==EConfirm::None) return;
        DialogString(410);
        const auto& Options=ArrayAt(ObjectAt(ObjectAt(Assets.Data(),TEXT("ui")),TEXT("confirmation")),TEXT("options"));
        const int32 Phase=(static_cast<int64>(Time*(1193182.0/65536.0))/2)%4;
        for(const auto& V:Options)
        {
            const auto O=V->AsObject(); const auto& Pos=ArrayAt(O,TEXT("position")); if(Pos.Num()!=2) continue;
            const bool Highlighted=IntAt(O,TEXT("id"),-1)==ConfirmationIndex && Phase>=2;
            if(const auto* Im=Assets.Image(StringAt(O,Highlighted ? TEXT("selected") : TEXT("normal")))) Canvas.Blit(*Im,Pos[0]->AsNumber(),Pos[1]->AsNumber());
        }
    }
    TArray<int32> ResolveSystemTokens(int32 Id,FString& Why,int32 Depth=0) const
    {
        if(Game.IsEasy() && fd2::IsEasyPill(Id-181))return Fd2DosEasyItems::Name(Id-181);
        TArray<int32> Values;
        const auto& Strings=ArrayAt(ObjectAt(Assets.Data(),TEXT("text")),TEXT("strings"));
        if(Depth>8 || !Strings.IsValidIndex(Id)) return Values;
        for(const auto& V:Strings[Id]->AsArray())
        {
            const int32 Token=V->AsNumber(); if(Token==65535) break;
            if(Token==65532 || Token==65531 || Token==65530)
            {
                auto* Context=Story.SourceRuntime(); uint32 Value=0;
                const auto Result=Context ? Context->ReadGlobal(Token==65532 ? 0x3ad9 : Token==65531 ? 0x3add : 0x3ae1,4,Value) : fd2::CommandResult{};
                if(!Result) { Why=TEXT("Source system text substitution is unbound"); return {}; }
                if(Token==65530)
                { for(TCHAR Digit:FString::FromInt(static_cast<int32>(Value))) if(Digit>=TEXT('0') && Digit<=TEXT('9')) Values.Add(Digit-TEXT('0')); }
                else Values.Append(ResolveSystemTokens(static_cast<int32>(Value),Why,Depth+1));
            }
            else Values.Add(Token==65533 ? 65534 : Token);
        }
        return Values;
    }
    TArray<int32> SystemTokens(int32 Id)
    {
        FString Why;auto Values=ResolveSystemTokens(Id,Why);
        if(!Why.IsEmpty())Error=Why;
        return Values;
    }
    void DrawTreasure()
    {
        const auto* State=Story.SourceState(); if(!State || !State->pendingTreasure) return;
        const auto& Treasure=*State->pendingTreasure;
        if(Treasure.stage==fd2::SourceTreasureStage::Script) return;
        if(const auto* Box=Assets.Image(TEXT("dialog/box"))) Canvas.Blit(*Box,5,112);
        if(const auto* Unit=Game.FindUnit(Treasure.actor))
            if(const auto* Portrait=Assets.Image(FString::Printf(TEXT("portraits/%03d/0"),Unit->form.value))) Canvas.Blit(*Portrait,8,115,false,true);
        Tokens(SystemTokens(Treasure.hidden ? 428 : 421),99,127,208,205,19,true);
        if(Treasure.stage!=fd2::SourceTreasureStage::ConfirmOpen) Tokens(SystemTokens(Treasure.message),99,146,208,205,19,true);
        if(Treasure.stage==fd2::SourceTreasureStage::ConfirmOpen || Treasure.stage==fd2::SourceTreasureStage::ConfirmExchange)
        {
            const int32 Phase=(static_cast<int64>(Time*(1193182.0/65536.0))/2)%4;
            for(const auto& V:ArrayAt(ObjectAt(ObjectAt(Assets.Data(),TEXT("ui")),TEXT("confirmation")),TEXT("options")))
            {
                const auto Option=V->AsObject(); const auto& Position=ArrayAt(Option,TEXT("position")); if(Position.Num()!=2) continue;
                if(const auto* Im=Assets.Image(StringAt(Option,IntAt(Option,TEXT("id"),-1)==TreasureIndex && Phase>=2 ? TEXT("selected") : TEXT("normal"))))
                    Canvas.Blit(*Im,Position[0]->AsNumber(),Position[1]->AsNumber());
            }
        }
        else if(Treasure.stage==fd2::SourceTreasureStage::ChooseExchange)
        {
            const auto* Unit=Game.FindUnit(Treasure.actor); if(!Unit) return;
            Window(80,4,236,100);
            for(int32 I=0;I<8;++I) if(!Unit->inventory[I].Empty())
                Tokens(SystemTokens(181+Unit->inventory[I].item.value),90+(I/4)*112,12+(I%4)*22,112,I==TreasureIndex ? 31 : 205,19,false);
        }
    }
    bool TreasureInput(const FKey& Key)
    {
        auto* Context=Story.SourceRuntime(); if(!Context || !Context->State().pendingTreasure) return false;
        const auto Stage=Context->State().pendingTreasure->stage;
        const bool Confirm=Key==EKeys::Enter || Key==EKeys::SpaceBar,Cancel=Key==EKeys::Escape || Key==EKeys::BackSpace;
        fd2::CommandResult Result{true,{}};
        if(Stage==fd2::SourceTreasureStage::ConfirmOpen || Stage==fd2::SourceTreasureStage::ConfirmExchange)
        {
            if(Key==EKeys::Left) TreasureIndex=0; if(Key==EKeys::Right) TreasureIndex=1;
            if(Confirm || Cancel)
            {
                std::optional<fd2::SourceDispatchRequest> Dispatch;
                Result=Context->ConfirmTreasure(Confirm && TreasureIndex==0,Dispatch); TreasureIndex=0;
                if(Result && Dispatch)
                {
                    FString Why; StoryControlApplied=false;
                    if(!Story.BeginTreasureDispatch(*Dispatch,Why)) Result={false,TCHAR_TO_UTF8(*Why)};
                }
            }
        }
        else if(Stage==fd2::SourceTreasureStage::ChooseExchange)
        {
            if(Key==EKeys::Up) TreasureIndex=FMath::Max(0,TreasureIndex-1);
            if(Key==EKeys::Down) TreasureIndex=FMath::Min(7,TreasureIndex+1);
            if(Key==EKeys::Left) TreasureIndex=FMath::Max(0,TreasureIndex-4);
            if(Key==EKeys::Right) TreasureIndex=FMath::Min(7,TreasureIndex+4);
            if(Confirm || Cancel) { Result=Context->ChooseTreasureExchange(Cancel ? -1 : TreasureIndex); TreasureIndex=0; }
        }
        else if(Stage!=fd2::SourceTreasureStage::Script && (Confirm || Cancel))
        { Result=Context->AcknowledgeTreasure(); TreasureIndex=0; }
        if(!Result) Error=UTF8_TO_TCHAR(Result.message.c_str());
        bDirty=true; return true;
    }
    void ApplySourceCompletion()
    {
        const auto& S=Story.Presentation(); if(!S.Completed || StoryControlApplied) return;
        StoryControlApplied=true; CameraX=S.CameraCell.X*24; CameraY=S.CameraCell.Y*24; Cursor={S.CursorCell.X,S.CursorCell.Y}; ResetInput();
        if(PlayerMoveMenuActor.Valid())
        {
            const auto Slot=PlayerMoveMenuActor;PlayerMoveMenuActor={};
            const auto& Preview=Game.State().movePreview;
            if(!Preview.active || Preview.actor!=Slot)
            {Error=TEXT("Original player movement returned without its menu preview");return;}
            Selected=Slot;Target=ETarget::None;OpenSourceCommand(EFd2CommandGroup::Action);
        }
        else if(PlayerResumeSelectionActor.Valid())
        {
            const auto Slot=PlayerResumeSelectionActor;PlayerResumeSelectionActor={};AcceptResult(Select(Slot));
        }
        if(PlayerTargetReturn!=EPlayerTargetReturn::None)
        {
            const auto Page=PlayerTargetReturn;PlayerTargetReturn=EPlayerTargetReturn::None;
            Selected=PlayerTargetReturnActor;PlayerTargetReturnActor={};ChoiceId=PlayerTargetReturnItem;
            if(PlayerTargetCancelledGive)
            {
                PlayerTargetCancelledGive=false;
                auto* Context=Story.SourceRuntime();
                if(!Context){Error=TEXT("Original inventory return lost its source context");return;}
                const auto Result=Context->CancelPlayerInventory(Selected,fd2::SourcePlayerInventoryCommand::Give);
                if(!Result){Error=UTF8_TO_TCHAR(Result.message.c_str());return;}
            }
            if(PlayerTargetRestoreCursorMode)
            {
                PlayerTargetRestoreCursorMode=false;
                auto* Context=Story.SourceRuntime();
                if(!Context || Context->WriteMemory(0x1a83,4,1)!=fd2::VmMemoryResult::Handled)
                {Error=TEXT("Original target cancellation cannot restore cursor mode1");return;}
            }
            if(Page==EPlayerTargetReturn::TargetSelection)
            {Target=PlayerTargetResumeKind;PlayerTargetResumeKind=ETarget::None;Menu=EMenu::None;}
            else if(Page==EPlayerTargetReturn::Action)OpenSourceCommand(EFd2CommandGroup::Action);
            else if(Page==EPlayerTargetReturn::Spells)OpenChoices(EMenu::Spells);
            else if(Page==EPlayerTargetReturn::UseInventory){InventoryAction=0;OpenChoices(EMenu::Items);}
            else if(Page==EPlayerTargetReturn::GiveTransfer)AcceptResult(CompletePlayerGive());
            else if(Page==EPlayerTargetReturn::TeleportAction)AcceptResult(CompletePlayerTeleport());
            else OpenSourceCommand(EFd2CommandGroup::Item);
        }
        if(S.CampaignEnded) Surface=ESurface::Ending;
        else if(S.AwaitingInterchapterMenu)
        {
            Surface=ESurface::Town; TownReturnMusic=-1; FString Why;
            if(!Town.Begin(Canvas,Why)) Error=Why;
        }
        bDirty=true;
    }
    void QueueSourceAction(int32 Actor,fd2::Cell Cell,bool Acted,bool RegisterCell=true)
    {
        if(!Story.IsCampaignBound()) return;
        const auto* Unit=Game.FindUnit(fd2::RuntimeSlot(Actor)); if(!Unit) return;
        if(Acted && RegisterCell) SourceWork.Add({ESourceWork::Cell,Actor,Cell});
        if(Acted && Unit->camp!=fd2::Camp::Friend) SourceWork.Add({ESourceWork::PendingEvent,Actor,{}});
        SourceWork.Add({ESourceWork::Gate,Actor,{}});
        if(Acted && Unit->camp==fd2::Camp::Friend) SourceWork.Add({ESourceWork::PendingEvent,Actor,{}});
        SourceWork.Add({ESourceWork::CallerEnd,Actor,{}});
    }
    void PumpSourceWork()
    {
        if(PoisonReceipt.Active() || ExternalItemActive() || ExternalProgressionActive() || !Story.IsCampaignBound() || Story.Presentation().Active || Game.HasPendingAction() || Battle.Visible() || !Error.IsEmpty()) return;
        if(ExternalProgression && Surface==ESurface::Field && SyncOrCheckProgression(false))
        {
            if(!OwnerCanPresentProgression || OwnerCanPresentProgression())
            {
                SyncOrCheckProgression(true);
                bDirty=true;
            }
            return;
        }
        if(SourceWork.IsEmpty() && Game.State().sourcePhaseStage==fd2::SourcePhaseStage::TurnEvents)
        {
            SourceWork.Add({ESourceWork::TurnEvents,0,{}}); SourceWork.Add({ESourceWork::Poison,0,{}});
            SourceWork.Add({ESourceWork::Gate,0,{}}); SourceWork.Add({ESourceWork::Countdown,0,{}});
            SourceWork.Add({ESourceWork::PhaseCallerEnd,0,{}});
        }
        for(int32 Budget=0;Budget<16 && !SourceWork.IsEmpty() && !Story.Presentation().Active;++Budget)
        {
            const auto Work=SourceWork[0]; SourceWork.RemoveAt(0);
            Story.SyncFieldPresentation(FIntPoint(CameraX/24,CameraY/24),FIntPoint(Cursor.x,Cursor.y));
            FString Why; bool Ok=true; fd2::CommandResult Result{true,{}};
            switch(Work.Kind)
            {
            case ESourceWork::Cell:Ok=Story.RecordCellEvent(Work.Cell,1,Work.Actor,Why); break;
            case ESourceWork::Gate:StoryControlApplied=false; Ok=Story.BeginGate(Work.Actor,Why,true); break;
            case ESourceWork::PendingEvent:StoryControlApplied=false; Ok=Story.DispatchPendingEvent(Work.Actor,Why); break;
            case ESourceWork::CallerEnd:StoryControlApplied=false; Ok=Story.FinishCallerBoundary(Why); break;
            case ESourceWork::PhaseCallerEnd:StoryControlApplied=false; Ok=Story.FinishPhaseCaller(Why); break;
            case ESourceWork::TurnEvents:StoryControlApplied=false; Ok=Story.BeginPhaseEvents(Game.State().phase,Game.State().turn,Why); break;
            case ESourceWork::Poison:
                if(ExternalPoison)
                {
                    const auto Before=Game.State();Result=Game.ApplySourcePhasePoison();
                    if(Result)Ok=PoisonReceipt.Capture(Before,Game.State(),Why);
                    if(Ok&&PoisonReceipt.Active()&&PoisonReady)PoisonReady();
                }
                else Result=Game.ApplySourcePhasePoison();
                break;
            case ESourceWork::Countdown:Result=Game.CompleteSourcePhaseStatus(); break;
            case ESourceWork::MarchActorEnd:
                if(auto* Context=Story.SourceRuntime()) Result=Context->CompleteMarchActor(fd2::RuntimeSlot(Work.Actor));
                else Result={false,"March has no source caller"};
                break;
            }
            if(!Ok || !Result) { Error=Ok ? UTF8_TO_TCHAR(Result.message.c_str()) : Why; SourceWork.Empty(); bDirty=true; return; }
            if(PoisonReceipt.Active()){bDirty=true;return;}
            ApplySourceCompletion();
        }
    }
    void ContinueReturnedSourcePhase(bool AdvancePresentation=true,double* FrameBudget=nullptr)
    {
        // Includes a D script that returned inside this engine frame. Taking
        // its receipt synchronizes Story to the final source RET, not wall time.
        for(int32 Boundary=0;Boundary<16 && Surface==ESurface::Field && Error.IsEmpty();++Boundary)
        {
            double ReturnedAt=0.,Unused=0.;
            if(!Story.TakeSourcePhaseContinuation(ReturnedAt,Unused))break;
            // A confirmation can return between ticks. Include the new host
            // delta once, rather than replaying the previous frame's receipt.
            const double Available=FMath::Max(0.,Time-ReturnedAt);
            if(FrameBudget)*FrameBudget=Available;
            PumpSourceWork();
            if(!Error.IsEmpty()||PoisonReceipt.Active()||ExternalItemActive()||ExternalProgressionActive())break;
            const auto& View=Story.Presentation();
            if(AdvancePresentation && View.Active && !View.AwaitingSourceBattle && !View.AwaitingCinematicBattle)
            {
                Story.Advance(Available,Time);
                if(Story.Presentation().Faulted){Error=Story.Presentation().Error;break;}
                ApplySourceCompletion();
            }
            bDirty=true;
        }
    }
    fd2::CommandResult LeaveTown()
    {
        FString Why; if(!Story.ContinueAfterInterchapterMenu(Why)) return {false,TCHAR_TO_UTF8(*Why)};
        Town.Close(); Surface=ESurface::Field; ResetInput(); ResetExternalReceipts(); StoryControlApplied=false; bDirty=true; return {true,"Original chapter intro resumed"};
    }
    void Window(int32 X,int32 Y,int32 W,int32 H)
    { Canvas.Rect(X,Y,W,H,0,true); Canvas.Rect(X,Y,W,H,31); Canvas.Rect(X+1,Y+1,W-2,H-2,24); }
    void ConfigureFieldSource()
    {
        Field.SetSourceState(Story.SourceState());Field.SetSourceContext(Story.SourceRuntime());
        Field.SetSourceMemoryReader([this](uint32 Address,unsigned Width,uint32& Value,FString& Why)
        {return Story.ReadSourceMemory(Address,Width,Value,Why);});
        FFd2SourceBackgroundHost BackgroundHost;
        if(Story.HasSourceHeap())
        {
            BackgroundHost.ReadMasked=[this](uint32 Global,int64 Offset,int32 Length,TArray<uint8>& Bytes,TArray<uint8>& Known,FString& Why)
            {return Story.ReadSourceBackground(Global,Offset,Length,Bytes,Known,Why);};
            BackgroundHost.CopyWords=[this](uint32 SourceGlobal,int64 SourceOffset,uint32 DestinationGlobal,int64 DestinationOffset,int32 Words,FString& Why)
            {return Story.CopySourceBackgroundWords(SourceGlobal,SourceOffset,DestinationGlobal,DestinationOffset,Words,Why);};
            BackgroundHost.Rotate=[this](FString& Why){return Story.RotateSourceBackground(Why);};
        }
        Field.SetSourceBackgroundHost(MoveTemp(BackgroundHost));
        Field.SetBackgroundResource(Story.Presentation().BackgroundResourceMap,Story.Presentation().BackgroundRevision);
        Field.SetBackgroundAlgorithmMap(-1);
        Field.SetHighlightCells({},false); Field.SetHighlightPhaseOverride(-1);
        if(const auto* Context=Story.SourceRuntime())
        { uint32 Speed=0;if(Context->ReadGlobal(0x1a10,1,Speed))Field.SetBackgroundScrollSpeed(Speed);
          uint32 Algorithm=0;if(Context->ReadGlobal(0x3c03,4,Algorithm))Field.SetBackgroundAlgorithmMap(static_cast<int32>(Algorithm));
          uint32 Phase=0;if(Context->ReadGlobal(0x1a93,4,Phase))Field.SetHighlightPhaseOverride(static_cast<int32>(Phase)); }
    }
    bool SourceFieldCoordinates(FFd2SourceFieldCoordinates& Out,int32 Rows,bool Walking,int32& PixelOffset,FString& Why)
    {
        uint32 X=0,Y=0,Algorithm=0;
        if(!Story.ReadSourceMemory(0x3aa9,4,X,Why) || !Story.ReadSourceMemory(0x3aad,4,Y,Why) ||
           !Story.ReadSourceMemory(0x3c03,4,Algorithm,Why))return false;
        Out.TileCamera={static_cast<int32>(X),static_cast<int32>(Y)};
        Out.BackgroundStep=FIntPoint::ZeroValue; // unused outside the original parallax branch
        // F726..F748 reaches F796/F7AC only for source maps17/21/22/27.
        // Reading these counters for the other maps demands memory the
        // original caller never touches, including the first B0 scene.
        if(Algorithm==17 || Algorithm==21 || Algorithm==22 || Algorithm==27)
        {
            uint32 StepX=0,StepY=0;
            if(!Story.ReadSourceMemory(0x3b07,4,StepX,Why) || !Story.ReadSourceMemory(0x3b0b,4,StepY,Why))return false;
            Out.BackgroundStep={static_cast<int32>(StepX),static_cast<int32>(StepY)};
        }
        Out.TileCount={13,Rows==193?9:8}; // F41C/F41E literals;222C5 prepares13x9
        PixelOffset=0; // ordinary F3F4 copies the fixed8088 window
        if(!Walking)return true;
        const auto* Context=Story.SourceRuntime();
        if(!Context || !Context->State().pendingSourceMove)
        {Why=TEXT("Original walking F636 call has no retained route actor");return false;}
        const int32 Slot=Context->State().pendingSourceMove->actor.value;
        uint32 Units=0,Direction=0,Offset=0;
        if(!Story.ReadSourceMemory(0x3a45,4,Units,Why) ||
           !Story.ReadSourceMemory(Units+static_cast<uint32>(Slot)*80+3,1,Direction,Why) ||
           !Story.ReadSourceMemory(0x3af5,4,Offset,Why))return false;
        PixelOffset=static_cast<int32>(Offset);
        // These are the original four F636 callsites, not a generic margin.
        // Left/up prepare an extra column/row even without camera motion.
        switch(Direction)
        {
        case 0:Out.TileCount={13,PixelOffset?9:8};break;
        case 1:--Out.TileCamera.X;Out.TileCount={14,8};break;
        case 2:if(Out.TileCamera.Y>0)--Out.TileCamera.Y;Out.TileCount={13,9};break;
        case 3:Out.TileCount={PixelOffset?14:13,8};break;
        default:Why=TEXT("Original walking facing is outside0..3");return false;
        }
        return true;
    }
    bool BeginFieldSurface(FFd2IndexedCanvas& Dest,int32 Rows,bool Walking,
                           FFd2SourceFieldCoordinates& Coordinates,int32& PixelOffset,FString& Why)
    {
        ConfigureFieldSource();
        if(!SourceFieldCoordinates(Coordinates,Rows,Walking,PixelOffset,Why))return false;
        return Story.ImportSourceFieldSurface(Dest,PixelOffset,Why);
    }
    bool FinishFieldSurface(FFd2IndexedCanvas& Dest,int32 PixelOffset,int32 Rows,FString& Why)
    {
        const bool Exported=Story.ExportSourceFieldSurface(Dest,Why);
        Dest.EndSourceSurface();
        return Exported && Story.ReadSourceFieldViewport(Dest,PixelOffset,Rows,Why,true);
    }
    bool SourceSpriteVisible(int32 Slot,bool& Visible,FString& Why)
    {
        uint32 Units=0,Position=0,SourceCameraX=0,SourceCameraY=0,Cols=0,Rows=0;
        if(Slot<0 || !Story.ReadSourceMemory(0x3a45,4,Units,Why) ||
           !Story.ReadSourceMemory(Units+static_cast<uint32>(Slot)*80,2,Position,Why) ||
           !Story.ReadSourceMemory(0x3aa9,4,SourceCameraX,Why) || !Story.ReadSourceMemory(0x3aad,4,SourceCameraY,Why) ||
           !Story.ReadSourceMemory(0x1a87,4,Cols,Why) || !Story.ReadSourceMemory(0x1a8b,4,Rows,Why))return false;
        const int64 X=Position&255,Y=(Position>>8)&255,Cx=static_cast<int32>(SourceCameraX),Cy=static_cast<int32>(SourceCameraY);
        Visible=X>=Cx-1 && X<=Cx+Cols && Y>=Cy-1 && Y<=Cy+Rows+1;
        return true;
    }
    bool BeginPendingSourceMovement()
    {
        auto* Context=Story.SourceRuntime();
        if(!Context || !Context->State().pendingSourceMove || Story.Presentation().Active || !Error.IsEmpty())return false;
        Story.SyncFieldPresentation(FIntPoint(CameraX/24,CameraY/24),FIntPoint(Cursor.x,Cursor.y));
        ConfigureFieldSource();SourceMovementFrameReady=false;SourceMovementFrameCopies=0;StoryControlApplied=false;
        if(!Story.BeginSourceMovement(Error))return false;
        ApplySourceCompletion();bDirty=true;return true;
    }
    bool DrawFieldCursor(FFd2IndexedCanvas& Dest,FIntPoint CameraCell,FIntPoint CursorCell,FString& Why)
    {
        uint32 Mode=0;const auto* Context=Story.SourceRuntime();
        if(!Context || !Context->ReadGlobal(0x1a83,4,Mode).ok)
        {Why=TEXT("Original field cursor mode is unbound");return false;}
        return Field.DrawCursor(CameraCell,CursorCell,Mode,Assets,Dest,Why);
    }
    void DrawSourceMovementPart(double SourceSeconds,bool TerrainOnly,bool FullRedraw)
    {
        // These are actual F636 and FEF1/F5F8 observations from the source
        // walker, including every phase consumed in a coarse host frame.
        const auto& S=Story.Presentation();auto& Dest=SourceMovementFrame;
        bool KeepPreparedSurface=false;
        ON_SCOPE_EXIT {if(!KeepPreparedSurface)Dest.EndSourceSurface();};
        const FIntPoint Camera(S.CameraCell.X*24+FMath::RoundToInt(S.CameraPixelOffset.X),S.CameraCell.Y*24+FMath::RoundToInt(S.CameraPixelOffset.Y));
        if(!Error.IsEmpty())return;
        if(TerrainOnly)
        {
            FFd2SourceFieldCoordinates Coordinates;int32 PixelOffset=0;
            if(!BeginFieldSurface(Dest,192,!FullRedraw,Coordinates,PixelOffset,Error))return;
            if(const auto* Palette=Assets.Palette(TEXT("master")))Dest.SetPalette(*Palette);
            Field.ApplyPaletteCycle(SourceSeconds,Dest,false);
            if(!Field.DrawBase(S.CurrentMap,Camera,SourceSeconds,Assets,Dest,FIntPoint(FMath::RoundToInt(S.CameraPixelOffset.X),FMath::RoundToInt(S.CameraPixelOffset.Y)),192,&Error,&Coordinates))return;
            if(FullRedraw)
            {
                if(!DrawFieldCursor(Dest,S.CameraCell,S.CursorCell,Error))return;
            }
            KeepPreparedSurface=true;
        }
        else
        {
            if(!DrawStoryActorsOn(Dest,Camera,SourceSeconds,false,Error) ||
               !Field.DrawForeground(S.CurrentMap,Camera,SourceSeconds,Assets,Dest,192,&Error))return;
            if(FullRedraw)Field.DrawHud(S.CurrentMap,Camera,S.CursorCell,Game,Assets,Dest,bUnitInfo);
            uint32 Offset=0;if(!FullRedraw && !Story.ReadSourceMemory(0x3af5,4,Offset,Error))return;
            if(!FinishFieldSurface(Dest,static_cast<int32>(Offset),192,Error))return;
            Field.ClipViewport(Dest);SourceMovementFrameReady=true;++SourceMovementFrameCopies;bDirty=true;
        }
    }
    void UpdateFieldHighlightState()
    {
        const auto& State=Game.State(); const auto* Map=Game.CurrentMap();
        const auto* Actor=Game.FindUnit(Selected);
        TSet<FIntPoint> Highlight;
        if(Actor && Target==ETarget::Move)
        {
            const int32 CurMapId=Map?Map->id.value:-1;
            if(CachedMoveHighlightActor!=Selected.value || CachedMoveHighlightRevision!=State.revision ||
               CachedMoveHighlightMap!=CurMapId || !(CachedMoveHighlightOrigin==Actor->cell))
            {
                CachedMoveHighlightActor=Selected.value;
                CachedMoveHighlightRevision=State.revision;
                CachedMoveHighlightMap=CurMapId;
                CachedMoveHighlightOrigin=Actor->cell;
                CachedMoveHighlightCells.Reset();
                for(const auto& P:Game.Movement(Selected)) if(P.canStop)
                    CachedMoveHighlightCells.Add(FIntPoint(P.cell.x,P.cell.y));
            }
            Highlight=CachedMoveHighlightCells;
        }
        // Target selection uses original11F60's cell+3 plane, including
        // minimum range and cross paths. Only movement has a host preview.
        Field.SetHighlightCells(MoveTemp(Highlight),Target==ETarget::Move);
    }
    void SyncExternalFieldPresentation()
    {
        if(!bReady) return;
        if(TitleCallerFrameVisible || TitleCaller.Active()) return;
        if(Surface==ESurface::Ending || Surface==ESurface::GameOver) return;
        if(Story.SourceStoryDramaActive() || Story.SourceStoryWalkActive() || Story.SourceStoryWaitActive()) return;
        if(Story.SourceStoryFocusActive()) return;
        if(Story.SourcePhasePresentationActive() || Story.SourcePhaseFramePending() ||
           Story.SourceRestPresentationActive() || Story.SourceRestFramePending() ||
           Story.SourceDialogueRasterActive() || Story.SourceDialogueFramePending() ||
           Story.SourceEndPhaseMenuActive() || Story.SourceEndPhaseMenuFramePending() ||
           Story.SourceGroupEntryActive() || Story.SourceGroupEntryFramePending()) return;
        if(Special.Active() || FieldPhysical.Active() || FieldEffects.Active()) return;
        if(SourceMovementFrameReady && (Story.SourceMovementActive() || Story.SourceFocusActive())) return;
        if(SourceMovementFrameReady && !Story.Presentation().Active &&
           (Battle.NeedsFieldSnapshot() || (Game.HasPendingAction() && !Battle.Visible()))) return;
        const int32 ActiveMenuPage=Menus.Active()?Menus.StateJson()->GetIntegerField(TEXT("page")):-1;
        if(ActiveMenuPage==1 || ActiveMenuPage==8) return;
        ConfigureFieldSource();
        if(Surface!=ESurface::Field || Story.Presentation().Active || (Battle.Visible() && !Battle.NeedsFieldSnapshot())) return;
        Story.SyncFieldPresentation(FIntPoint(CameraX/24,CameraY/24),FIntPoint(Cursor.x,Cursor.y));
        UpdateFieldHighlightState();
    }
    void DrawPlayerField(FFd2IndexedCanvas& C,double SourceTime,bool DrawCursor=true,bool DrawMiniHud=true)
    {
        // Free-field keys/pointer update the host view. F636's tile range,
        // sprite clipping and foreground must consume that same view before
        // touching the retained DOS field backing.
        Story.SyncFieldPresentation(FIntPoint(CameraX/24,CameraY/24),FIntPoint(Cursor.x,Cursor.y));
        FFd2SourceFieldCoordinates Coordinates;int32 PixelOffset=0;
        if(!BeginFieldSurface(C,192,false,Coordinates,PixelOffset,Error))return;
        ON_SCOPE_EXIT {C.EndSourceSurface();};
        const auto& State=Game.State(); const auto* Map=Game.CurrentMap();
        UpdateFieldHighlightState();
        Field.AdvanceFieldAnimationClock(SourceTime);
        if(Map && !Field.DrawBase(Map->id.value,FIntPoint(CameraX,CameraY),SourceTime,Assets,C,FIntPoint::ZeroValue,192,&Error,&Coordinates))return;
        if(DrawCursor && !DrawFieldCursor(C,FIntPoint(CameraX/24,CameraY/24),FIntPoint(Cursor.x,Cursor.y),Error))return;
        TArray<const fd2::Unit*> Units; for(const auto& U:State.units) if(!U.dead) Units.Add(&U);
        Units.Sort([](const fd2::Unit& A,const fd2::Unit& B) { return A.slot.value<B.slot.value; });
        if(!Units.IsEmpty())Field.AdvanceSpriteClock(SourceTime);const int32 Phase=Field.IdleIconFrame();
        for(const auto* U:Units)
        {
            bool Visible=false;if(!SourceSpriteVisible(U->slot.value,Visible,Error))return;if(!Visible)continue;
            const int32 Index=Field.IconFrame(*U,U->facing,U->status[4]?0:Phase);
            if(const auto* Im=Assets.Image(FString::Printf(TEXT("icons/%04d"),Index)))
                C.Blit(*Im,FieldX(U->cell.x)+(U->status[4]?Field.ParalyzeOffset():0),FieldY(U->cell.y)-6,U->acted);
        }
        if(Map && !Field.DrawForeground(Map->id.value,FIntPoint(CameraX,CameraY),SourceTime,Assets,C,192,&Error))return;
        if(Map && DrawMiniHud)Field.DrawHud(Map->id.value,FIntPoint(CameraX,CameraY),FIntPoint(Cursor.x,Cursor.y),Game,Assets,C,bUnitInfo);
        if(!FinishFieldSurface(C,PixelOffset,192,Error))return;
        Field.ClipViewport(C);
    }
    bool DrawStoryActorsOn(FFd2IndexedCanvas& Dest,FIntPoint Camera,double SourceSeconds,bool AdvanceSpriteClock,FString& Why)
    {
        const auto& S=Story.Presentation();
        TArray<const FFd2DosStoryActor*> Actors;
        for(const auto& A:S.Actors) if(!A.Dead) Actors.Add(&A);
        Actors.Sort([](const FFd2DosStoryActor& A,const FFd2DosStoryActor& B) { return A.RuntimeSlot<B.RuntimeSlot; });
        if(AdvanceSpriteClock && !Actors.IsEmpty())Field.AdvanceSpriteClock(SourceSeconds);
        for(const auto* A:Actors)
        {
            bool Visible=false;if(!SourceSpriteVisible(A->RuntimeSlot,Visible,Why))return false;if(!Visible)continue;
            const int32 X=4+A->Cell.X*24+FMath::RoundToInt(A->PixelOffset.X)-Camera.X;
            const int32 Y=4+A->Cell.Y*24+FMath::RoundToInt(A->PixelOffset.Y)-Camera.Y;
            uint32 RawFlags=0,Paralyzed=0,Units=0;
            if(A->RuntimeSlot<0 || !Story.ReadSourceMemory(0x3a45,4,Units,Why))return false;
            const uint32 Base=Units+static_cast<uint32>(A->RuntimeSlot)*80;
            if(!Story.ReadSourceMemory(Base+5,1,RawFlags,Why) ||
               !Story.ReadSourceMemory(Base+0x26,1,Paralyzed,Why))return false;
            if(A->EntryEffectFrame<0 || A->EntryEffectFrame>=6)
                if(const auto* Im=Assets.Image(FString::Printf(TEXT("icons/%04d"),Story.SourceFieldIconFrame(A->RuntimeSlot,A->Facing,Paralyzed?0:A->IconFrame))))
                    Dest.Blit(*Im,X+(Paralyzed?Field.ParalyzeOffset():0),Y-6,(RawFlags&0x80)!=0);
            if(A->EntryEffectFrame>=0) if(const auto* Im=Assets.Image(FString::Printf(TEXT("ui/009/%03d"),A->EntryEffectFrame))) Dest.Blit(*Im,X+(24-Im->Width)/2,Y);
        }
        return true;
    }
    bool DrawSourceCommandCenter(FFd2IndexedCanvas& Dest,int32 RawSlot,FString& Why)
    {
        // Original10355 supplies the exact raw slot to151D5/FF28. The ring
        // already executed100C5/FEF1; this leaf advances no sprite clock.
        ConfigureFieldSource();const auto& S=Story.Presentation();
        const auto* A=S.Actors.FindByPredicate([RawSlot](const FFd2DosStoryActor& Actor){return Actor.RuntimeSlot==RawSlot;});
        if(!A){Why=TEXT("Original command center raw actor is absent");return false;}
        bool Visible=false;if(!SourceSpriteVisible(RawSlot,Visible,Why))return false;if(!Visible)return true;
        uint32 Units=0,Flags=0,Paralyzed=0;
        if(RawSlot<0 || !Story.ReadSourceMemory(0x3a45,4,Units,Why))return false;
        const uint32 Base=Units+static_cast<uint32>(RawSlot)*80;
        if(!Story.ReadSourceMemory(Base+5,1,Flags,Why)||!Story.ReadSourceMemory(Base+0x26,1,Paralyzed,Why))return false;
        const auto* Sprite=Assets.Image(FString::Printf(TEXT("icons/%04d"),Story.SourceFieldIconFrame(A->RuntimeSlot,A->Facing,Paralyzed?0:A->IconFrame)));
        if(!Sprite){Why=TEXT("Original command center icon resource is absent");return false;}
        const int32 X=4+A->Cell.X*24+FMath::RoundToInt(A->PixelOffset.X)-S.CameraCell.X*24;
        const int32 Y=4+A->Cell.Y*24+FMath::RoundToInt(A->PixelOffset.Y)-S.CameraCell.Y*24;
        Dest.Blit(*Sprite,X+(Paralyzed?Field.ParalyzeOffset():0),Y-6,(Flags&0x80)!=0);return true;
    }
    bool DrawStoryFieldSurface(FFd2IndexedCanvas& Dest,EFd2FieldEffectDrawPart Part,double Seconds,int32 Rows,bool CyclePalette,FString& Why)
    {
        ConfigureFieldSource();const auto& S=Story.Presentation();
        const FIntPoint Camera=S.CameraCell*24;
        // The raised-actor10DB2 branch calls10134 alone. It has no F636,
        // FEF1/100C5, cursor, HUD or additional coordinate-setup consumer.
        if(Part==EFd2FieldEffectDrawPart::ForegroundOnly)
            return Field.DrawForeground(S.CurrentMap,Camera,Seconds,Assets,Dest,Rows,&Why);
        FFd2SourceFieldCoordinates Coordinates;int32 PixelOffset=0;
        if(!SourceFieldCoordinates(Coordinates,Rows,false,PixelOffset,Why))return false;
        if(Part==EFd2FieldEffectDrawPart::TerrainOnly && Story.SourceStoryWalkActive())
        {
            //108CD prepares13x9 tiles, including the preceding map row when
            //cameraY>0. Its CPU owns the backing and later F5F8 offset.
            Coordinates.TileCamera=Story.SourceStoryWalkTerrainCamera();
            Coordinates.TileCount={13,9};
        }
        // Story already executed100C5 once and refreshed the actor phases.
        // OriginalF3F4(1) skips4BA64 but still redraws the whole field.
        if(Part==EFd2FieldEffectDrawPart::Full && CyclePalette)Field.ApplyPaletteCycle(Seconds,Dest,true);
        if(Part==EFd2FieldEffectDrawPart::Full || Part==EFd2FieldEffectDrawPart::TerrainOnly)
        {Field.SetHighlightCells({},false);if(!Field.DrawBase(S.CurrentMap,Camera,Seconds,Assets,Dest,FIntPoint::ZeroValue,Rows,&Why,&Coordinates))return false;}
        if(Part==EFd2FieldEffectDrawPart::Full)
        {
            if(!DrawFieldCursor(Dest,S.CameraCell,S.CursorCell,Why))return false;
        }
        if(Part!=EFd2FieldEffectDrawPart::TerrainOnly)
        {
            if(!DrawStoryActorsOn(Dest,Camera,Seconds,true,Why))return false;
            if(Part!=EFd2FieldEffectDrawPart::UnitsOnly && !Field.DrawForeground(S.CurrentMap,Camera,Seconds,Assets,Dest,Rows,&Why))return false;
        }
        if(Part==EFd2FieldEffectDrawPart::Full)Field.DrawHud(S.CurrentMap,Camera,S.CursorCell,Game,Assets,Dest,bUnitInfo);
        return true; // preserve row193 in backing; only the visible copy clips
    }
    void DrawStory()
    {
        const auto& S=Story.Presentation();
        const FIntPoint Camera(S.CameraCell.X*24+FMath::RoundToInt(S.CameraPixelOffset.X),S.CameraCell.Y*24+FMath::RoundToInt(S.CameraPixelOffset.Y));
        const int32 ViewHeight=Story.SourceFieldRasterHeight();
        if(Story.SourceFieldBackingActive())
        {
            FFd2SourceFieldCoordinates Coordinates;int32 PixelOffset=0;
            if(!BeginFieldSurface(Canvas,ViewHeight,false,Coordinates,PixelOffset,Error))return;
            ON_SCOPE_EXIT {Canvas.EndSourceSurface();};
            if(!Field.DrawBase(S.CurrentMap,Camera,Time,Assets,Canvas,FIntPoint(FMath::RoundToInt(S.CameraPixelOffset.X),FMath::RoundToInt(S.CameraPixelOffset.Y)),ViewHeight,&Error,&Coordinates))return;
            Story.DrawSourceUnderlay(Assets,Canvas);
            if(Story.Presentation().Faulted){Error=Story.Presentation().Error;return;}
            if(!DrawStoryActorsOn(Canvas,Camera,Time,true,Error) ||
               !Field.DrawForeground(S.CurrentMap,Camera,Time,Assets,Canvas,ViewHeight,&Error))return;
            Story.DrawSourceOverlay(Assets,Canvas);
            if(Story.Presentation().Faulted){Error=Story.Presentation().Error;return;}
            if(!FinishFieldSurface(Canvas,PixelOffset,ViewHeight,Error))return;
        }
        Story.DrawSourceScreenOverlay(Assets,Canvas);Field.ClipViewport(Canvas);
        Story.DrawSourceDialogue(Assets,Canvas);
        Story.DrawSourcePalette(Assets,Canvas);
    }
    void DrawFieldEffectPart(FFd2IndexedCanvas& Dest,EFd2FieldEffectDrawPart Part,double SourceSeconds)
    {
        const auto* Map=Game.CurrentMap();if(!Map)return;
        ConfigureFieldSource();FFd2SourceFieldCoordinates Coordinates;int32 PixelOffset=0;
        if(!SourceFieldCoordinates(Coordinates,192,false,PixelOffset,Error))return;
        const bool OwnSurface=Part==EFd2FieldEffectDrawPart::Full && !Dest.SourceSurfaceActive();
        if(OwnSurface && !Story.ImportSourceFieldSurface(Dest,0,Error))return;
        ON_SCOPE_EXIT {if(OwnSurface)Dest.EndSourceSurface();};
        const FIntPoint Camera(CameraX,CameraY);
        if(Part==EFd2FieldEffectDrawPart::Full)
        {Field.AdvanceFieldAnimationClock(SourceSeconds);Field.ApplyPaletteCycle(SourceSeconds,Dest,true);}
        if(Part==EFd2FieldEffectDrawPart::Full || Part==EFd2FieldEffectDrawPart::TerrainOnly)
        {
            Field.SetHighlightCells({},false);
            if(!Field.DrawBase(Map->id.value,Camera,SourceSeconds,Assets,Dest,FIntPoint::ZeroValue,192,&Error,&Coordinates))return;
        }
        if(Part==EFd2FieldEffectDrawPart::Full)
        {
            if(!DrawFieldCursor(Dest,FIntPoint(CameraX/24,CameraY/24),FIntPoint(Cursor.x,Cursor.y),Error))return;
        }
        if(Part!=EFd2FieldEffectDrawPart::TerrainOnly)
        {
            TArray<const fd2::Unit*> Units;for(const auto& U:Game.State().units)if(!U.dead)Units.Add(&U);
            Units.Sort([](const fd2::Unit& A,const fd2::Unit& B){return A.slot.value<B.slot.value;});
            if(!Units.IsEmpty())Field.AdvanceSpriteClock(SourceSeconds);
            const int32 Phase=Field.IdleIconFrame();
            for(const auto* U:Units)
            {
                bool Visible=false;if(!SourceSpriteVisible(U->slot.value,Visible,Error))return;if(!Visible)continue;
                if(const auto* Im=Assets.Image(FString::Printf(TEXT("icons/%04d"),Field.IconFrame(*U,U->facing,U->status[4]?0:Phase))))
                    Dest.Blit(*Im,FieldX(U->cell.x)+(U->status[4]?Field.ParalyzeOffset():0),FieldY(U->cell.y)-6,U->acted);
            }
            if(Part!=EFd2FieldEffectDrawPart::UnitsOnly && !Field.DrawForeground(Map->id.value,Camera,SourceSeconds,Assets,Dest,192,&Error))return;
        }
        if(Part==EFd2FieldEffectDrawPart::Full)Field.DrawHud(Map->id.value,Camera,FIntPoint(Cursor.x,Cursor.y),Game,Assets,Dest,bUnitInfo);
        if(OwnSurface && !FinishFieldSurface(Dest,0,192,Error))return;
        Field.ClipViewport(Dest);
    }
    bool BeginSourceFieldEffect(fd2::FieldEffectCaller Caller)
    {
        auto* Context=Story.SourceRuntime();if(!Context){Error=TEXT("The original field effect has no source context");return false;}
        const auto Center=Game.State().pending.center;
        const auto& Pending=Game.State().pending;
        const auto* Item=Pending.command==fd2::CommandKind::Item?Game.FindItem(fd2::ItemId(Pending.sourceId)):nullptr;
        const bool Teleport=Pending.command==fd2::CommandKind::Cast?Pending.sourceId==23:Item&&Item->effectKind==23;
        const bool CaptureItemFx=(Caller==fd2::FieldEffectCaller::Item && !Teleport && ExternalItem);
        struct FUnitSnap { fd2::Number Hp=0,MaxHp=1,Mp=0,MaxMp=0; int32 Form=0; fd2::Cell Cell; };
        TMap<int32,FUnitSnap> BeforeUnits;
        const int32 PendingActorSlot=Pending.actor.value;
        const int32 PendingItemId=Pending.sourceId;
        const int32 PendingEffectKind=Item?Item->effectKind:0;
        const int32 PendingEffectAmount=Item?Item->effectAmount:0;
        TArray<int32> PendingTargets;
        if(CaptureItemFx)
        {
            for(const auto& U:Game.State().units)
                BeforeUnits.Add(U.slot.value,{U.hp,U.maxHp,U.mp,U.maxMp,U.form.value,U.cell});
            for(const auto& Step:Pending.steps)
                if(Step.kind==fd2::StepKind::SpellTarget || Step.kind==fd2::StepKind::ItemTarget)PendingTargets.AddUnique(Step.target.value);
        }
        if(!Teleport){Cursor=Center;FollowCursor();}
        Story.SyncFieldPresentation(FIntPoint(CameraX/24,CameraY/24),FIntPoint(Cursor.x,Cursor.y));
        Field.SetSourceState(&Context->State());Field.SetSourceContext(Context);
        FFd2FieldEffectHost Host;Host.CameraPixels=FIntPoint(CameraX,CameraY);Host.CursorCell=Cursor;Host.SourceSeconds=Time;
        Host.ReadSlowPhase=[this](){return Field.RawIdlePhase();};
        Host.SetSourceView=[this](FIntPoint Camera,fd2::Cell Cell)
        {CameraX=Camera.X;CameraY=Camera.Y;Cursor=Cell;Story.SyncFieldPresentation(FIntPoint(CameraX/24,CameraY/24),FIntPoint(Cursor.x,Cursor.y));};
        Host.SourceIconResource=[this](int32 Slot){return Story.SourceFieldIconResource(Slot);};
        Host.DrawField=[this](FFd2IndexedCanvas& Dest,EFd2FieldEffectDrawPart Part,double Seconds){DrawFieldEffectPart(Dest,Part,Seconds);};
        if(!FieldEffects.Begin(Game,Assets,*Context,Caller,Canvas,MoveTemp(Host))){Error=FieldEffects.Error();return false;}
        if(CaptureItemFx)
        {
            for(int32 Guard=0;Guard<96 && FieldEffects.Active() && FieldEffects.Error().IsEmpty();++Guard)
                FieldEffects.Advance(0.5);
            if(!FieldEffects.Error().IsEmpty()){Error=FieldEffects.Error();return false;}
            FieldEffects.DrainAudio();
            Field.ClearAppliedPaletteCycle();
            const auto Diag=FieldEffects.Diagnostics();
            auto Receipt=MakeShared<FJsonObject>();
            Receipt->SetBoolField(TEXT("active"),true);
            Receipt->SetNumberField(TEXT("serial"),static_cast<double>(++ExternalItemSerial));
            Receipt->SetNumberField(TEXT("actor"),PendingActorSlot);
            Receipt->SetNumberField(TEXT("item_id"),PendingItemId);
            Receipt->SetNumberField(TEXT("effect_kind"),PendingEffectKind);
            Receipt->SetNumberField(TEXT("effect_spell"),Diag->GetIntegerField(TEXT("spell")));
            TArray<TSharedPtr<FJsonValue>> OutTargets;
            TSet<int32> SeenTargets;
            for(const auto& GV:Diag->GetArrayField(TEXT("receipt_groups")))
            {
                const auto GObj=GV->AsObject();if(!GObj)continue;
                for(const auto& RV:GObj->GetArrayField(TEXT("target_receipts")))
                {
                    const auto RObj=RV->AsObject();if(!RObj)continue;
                    const int32 TSlot=RObj->GetIntegerField(TEXT("target"));
                    if(SeenTargets.Contains(TSlot))continue;
                    SeenTargets.Add(TSlot);
                    const FUnitSnap* Snap=BeforeUnits.Find(TSlot);
                    const auto* CurU=Game.FindUnit(fd2::RuntimeSlot(TSlot));
                    auto T=MakeShared<FJsonObject>();
                    T->SetNumberField(TEXT("target"),TSlot);
                    T->SetNumberField(TEXT("form"),CurU?CurU->form.value:(Snap?Snap->Form:0));
                    T->SetObjectField(TEXT("cell"),CellJson(CurU?CurU->cell:(Snap?Snap->Cell:Center)));
                    T->SetBoolField(TEXT("miss"),RObj->GetBoolField(TEXT("miss")));
                    T->SetNumberField(TEXT("display_amount"),RObj->GetNumberField(TEXT("display_amount")));
                    T->SetNumberField(TEXT("hp_before"),RObj->GetNumberField(TEXT("hp_before")));
                    T->SetNumberField(TEXT("hp_after"),RObj->GetNumberField(TEXT("hp_after")));
                    T->SetNumberField(TEXT("max_hp_before"),static_cast<double>(Snap?Snap->MaxHp:(CurU?CurU->maxHp:1)));
                    T->SetNumberField(TEXT("max_hp_after"),static_cast<double>(CurU?CurU->maxHp:(Snap?Snap->MaxHp:1)));
                    T->SetNumberField(TEXT("mp_before"),RObj->GetNumberField(TEXT("mp_before")));
                    T->SetNumberField(TEXT("mp_after"),RObj->GetNumberField(TEXT("mp_after")));
                    T->SetNumberField(TEXT("max_mp_before"),static_cast<double>(Snap?Snap->MaxMp:(CurU?CurU->maxMp:0)));
                    T->SetNumberField(TEXT("max_mp_after"),static_cast<double>(CurU?CurU->maxMp:(Snap?Snap->MaxMp:0)));
                    OutTargets.Add(MakeShared<FJsonValueObject>(T));
                }
            }
            if(OutTargets.IsEmpty())
            {
                if(PendingTargets.IsEmpty())PendingTargets.Add(PendingActorSlot);
                for(int32 TSlot:PendingTargets)
                {
                    const FUnitSnap* Snap=BeforeUnits.Find(TSlot);
                    const auto* CurU=Game.FindUnit(fd2::RuntimeSlot(TSlot));
                    if(!Snap && !CurU)continue;
                    auto T=MakeShared<FJsonObject>();
                    T->SetNumberField(TEXT("target"),TSlot);
                    T->SetNumberField(TEXT("form"),CurU?CurU->form.value:Snap->Form);
                    T->SetObjectField(TEXT("cell"),CellJson(CurU?CurU->cell:Snap->Cell));
                    T->SetBoolField(TEXT("miss"),false);
                    T->SetNumberField(TEXT("display_amount"),static_cast<double>(PendingEffectAmount));
                    T->SetNumberField(TEXT("hp_before"),static_cast<double>(Snap?Snap->Hp:CurU->hp));
                    T->SetNumberField(TEXT("hp_after"),static_cast<double>(CurU?CurU->hp:Snap->Hp));
                    T->SetNumberField(TEXT("max_hp_before"),static_cast<double>(Snap?Snap->MaxHp:CurU->maxHp));
                    T->SetNumberField(TEXT("max_hp_after"),static_cast<double>(CurU?CurU->maxHp:Snap->MaxHp));
                    T->SetNumberField(TEXT("mp_before"),static_cast<double>(Snap?Snap->Mp:CurU->mp));
                    T->SetNumberField(TEXT("mp_after"),static_cast<double>(CurU?CurU->mp:Snap->Mp));
                    T->SetNumberField(TEXT("max_mp_before"),static_cast<double>(Snap?Snap->MaxMp:CurU->maxMp));
                    T->SetNumberField(TEXT("max_mp_after"),static_cast<double>(CurU?CurU->maxMp:Snap->MaxMp));
                    OutTargets.Add(MakeShared<FJsonValueObject>(T));
                }
            }
            Receipt->SetArrayField(TEXT("targets"),OutTargets);
            ExternalItemFx=Receipt;
            Cue(TEXT("item_use"));
        }
        return true;
    }
    bool BeginSourceFieldPhysical()
    {
        auto* Context=Story.SourceRuntime();if(!Context){Error=TEXT("Original AI physical caller has no source context");return false;}
        if(!PhysicalFocusStarted)
        {
            const auto& P=Game.State().pending;
            const int32 TargetSlot=P.steps[P.cursor].target.value;
            if(!Context->BindGlobal(0x1a83,4,1)){Error=TEXT("Original12C16 cursor flag is unbound");return false;}
            Story.SyncFieldPresentation(FIntPoint(CameraX/24,CameraY/24),FIntPoint(Cursor.x,Cursor.y));
            PhysicalFocusStarted=true;
            if(!Story.BeginSourceFocus(TargetSlot,Error))return false;
        }
        if(Story.SourceFocusActive())return false;
        const auto& Focus=Story.Presentation();CameraX=Focus.CameraCell.X*24;CameraY=Focus.CameraCell.Y*24;Cursor={Focus.CursorCell.X,Focus.CursorCell.Y};
        StoryControlApplied=true;
        Story.SyncFieldPresentation(FIntPoint(CameraX/24,CameraY/24),FIntPoint(Cursor.x,Cursor.y));
        Field.SetSourceState(&Context->State());Field.SetSourceContext(Context);
        FFd2FieldEffectHost Host;Host.CameraPixels=FIntPoint(CameraX,CameraY);Host.CursorCell=Cursor;Host.SourceSeconds=Time;
        Host.ReadSlowPhase=[this](){return Field.RawIdlePhase();};
        Host.SetSourceView=[this](FIntPoint Camera,fd2::Cell Cell)
        {CameraX=Camera.X;CameraY=Camera.Y;Cursor=Cell;Story.SyncFieldPresentation(FIntPoint(CameraX/24,CameraY/24),FIntPoint(Cursor.x,Cursor.y));};
        Host.SourceIconResource=[this](int32 Slot){return Story.SourceFieldIconResource(Slot);};
        Host.DrawField=[this](FFd2IndexedCanvas& Dest,EFd2FieldEffectDrawPart Part,double Seconds){DrawFieldEffectPart(Dest,Part,Seconds);};
        if(!FieldPhysical.Begin(Game,Assets,*Context,Canvas,MoveTemp(Host))){Error=FieldPhysical.Error();return false;}
        PhysicalFocusStarted=false;
        return true;
    }
    bool BeginSourceSpecial(bool YieldAtSpecialResults)
    {
        auto* Context=Story.SourceRuntime();if(!Context){Error=TEXT("Original special caller has no source context");return false;}
        Cursor=Game.State().pending.center;FollowCursor();
        Story.SyncFieldPresentation(FIntPoint(CameraX/24,CameraY/24),FIntPoint(Cursor.x,Cursor.y));
        Field.SetSourceState(&Context->State());Field.SetSourceContext(Context);
        FFd2SpecialHost Host;Host.Field.CameraPixels={CameraX,CameraY};Host.Field.CursorCell=Cursor;Host.Field.SourceSeconds=Time;
        Host.bYieldAtBladeResults=YieldAtSpecialResults;
        Host.bYieldAtSummonResults=YieldAtSpecialResults;
        Host.Field.ReadSlowPhase=[this](){return Field.RawIdlePhase();};
        Host.Field.SourceIconResource=[this](int32 Slot){return Story.SourceFieldIconResource(Slot);};
        Host.Field.DrawField=[this](FFd2IndexedCanvas& Dest,EFd2FieldEffectDrawPart Part,double Seconds){DrawFieldEffectPart(Dest,Part,Seconds);};
        Host.DrawHud=[this](FFd2IndexedCanvas& Dest,const fd2::Unit& Unit,FIntPoint Origin){UnitHudOn(Dest,Unit,Origin);};
        if(!Story.SourceBasePalette(Host.SourcePaletteBase,Error))return false;
        if(!Special.Begin(Game,Assets,*Context,Canvas,MoveTemp(Host))){Error=Special.Error();return false;}
        return true;
    }
    fd2::CommandResult Select(fd2::RuntimeSlot Slot)
    {
        const auto* U=Game.FindUnit(Slot);if(!U)return {false,"Unknown unit"};
        const bool CanMove=Game.CanAct(Slot);
        if(CanMove)
        {
            auto* Context=Story.SourceRuntime();if(!Context)return {false,"Original player selection has no source context"};
            const auto Result=Context->BeginPlayerSelection(Slot);if(!Result)return Result;
        }
        Selected=Slot;Cursor=U->cell;FollowCursor();
        if(CanMove){Target=ETarget::Move;Menu=EMenu::None;}
        else {Target=ETarget::None;Menu=EMenu::None;Menus.OpenUnitInfo(Canvas,*U);}
        return {true,"Selected"};
    }
    fd2::CommandResult BeginPlayerTargetFocus(fd2::RuntimeSlot Focus,ETarget Kind)
    {
        const auto* Unit=Game.FindUnit(Focus);
        if(!Unit || !PlayerTargetSelection)return {false,"Original target focus has no source list entry"};
        //ECFE's initial/cycled form121 entry deliberately skips104C3.
        if(Unit->form.value==121)return {true,{}};
        PlayerTargetReturn=EPlayerTargetReturn::TargetSelection;PlayerTargetReturnActor=Selected;
        PlayerTargetReturnItem=ChoiceId;PlayerTargetResumeKind=Kind;
        Menus.Close();Menu=EMenu::None;Target=ETarget::None;
        Story.SyncFieldPresentation(FIntPoint(CameraX/24,CameraY/24),FIntPoint(Cursor.x,Cursor.y));
        ConfigureFieldSource();SourceMovementFrameReady=false;SourceMovementFrameCopies=0;StoryControlApplied=false;
        if(!Story.BeginSourceFocus(Focus.value,Error))return {false,TCHAR_TO_UTF8(*Error)};
        ApplySourceCompletion();bDirty=true;return {true,"Original target104C3 focus"};
    }
    fd2::CommandResult BeginPlayerTarget(ETarget Kind)
    {
        auto* Context=Story.SourceRuntime();if(!Context)return {false,"Original target selection has no source context"};
        fd2::SourcePlayerTargetRequest Request;Request.actor=Selected;Request.sourceIndex=ChoiceId;Request.origin=Cursor;
        if(Kind==ETarget::Attack)Request.kind=fd2::SourcePlayerTargetKind::Attack;
        else if(Kind==ETarget::Spell)Request.kind=fd2::SourcePlayerTargetKind::Spell;
        else if(Kind==ETarget::Item)Request.kind=fd2::SourcePlayerTargetKind::Item;
        else if(Kind==ETarget::Give)Request.kind=fd2::SourcePlayerTargetKind::Give;
        else return {false,"Unsupported original target caller"};
        fd2::SourceTargetSelection Selection;
        const auto Prepared=Context->PreparePlayerTargetSelection(Request,Selection);if(!Prepared)return Prepared;
        if(Context->WriteMemory(0x1a83,4,Selection.cursorMode)!=fd2::VmMemoryResult::Handled)
            return {false,"Original target cursor mode is unbound"};
        PlayerTargetOrigin=Cursor;PlayerTargetSelection=std::move(Selection);PlayerTargetCycleIndex=0;
        Target=Kind;Menu=EMenu::None;bDirty=true;
        if(PlayerTargetSelection->initialFocus.Valid())return BeginPlayerTargetFocus(PlayerTargetSelection->initialFocus,Kind);
        return {true,"Original ECFE target selection"};
    }
    fd2::CommandResult CyclePlayerTarget()
    {
        if(!PlayerTargetSelection)return {false,"No original target selector is active"};
        const auto& Slots=PlayerTargetSelection->cycleSlots;
        if(Slots.empty())return {true,{}};
        PlayerTargetCycleIndex=(PlayerTargetCycleIndex+1)%Slots.size();
        return BeginPlayerTargetFocus(Slots[PlayerTargetCycleIndex],Target);
    }
    fd2::CommandResult PlayerTargetAccepts(fd2::Cell Cell,bool& Accepted) const
    {
        const auto* Context=Story.SourceRuntime();Accepted=false;
        if(!Context || !PlayerTargetSelection)return {false,"Original target selector is unavailable"};
        return Context->TargetSelectionAccepts(*PlayerTargetSelection,Cell,Accepted);
    }
    fd2::CommandResult ClearPlayerTargetRange()
    {
        auto* Context=Story.SourceRuntime();
        if(!Context)return {false,"Original target return lost its source context"};
        return Context->ClearSourceTargetRange();
    }
    fd2::CommandResult BeginPlayerTargetReturn(EPlayerTargetReturn Page,fd2::Cell Destination,bool Blank,bool CancelledGive=false)
    {
        auto* Context=Story.SourceRuntime();
        if(!Context || !Game.FindUnit(Selected))return {false,"Original target return has no source actor"};
        if(Blank && Context->WriteMemory(0x1a83,4,0)!=fd2::VmMemoryResult::Handled)
            return {false,"Original target cancellation cannot hide its cursor"};
        PlayerTargetReturn=Page;PlayerTargetReturnActor=Selected;PlayerTargetCancelledGive=CancelledGive;
        PlayerTargetReturnItem=ChoiceId;PlayerTargetRestoreCursorMode=Blank;
        Menus.Close();Menu=EMenu::None;Target=ETarget::None;
        Story.SyncFieldPresentation(FIntPoint(CameraX/24,CameraY/24),FIntPoint(Cursor.x,Cursor.y));
        ConfigureFieldSource();SourceMovementFrameReady=false;SourceMovementFrameCopies=0;StoryControlApplied=false;
        if(!Story.BeginSourceCursorFocus(FIntPoint(Destination.x,Destination.y),Error))
            return {false,TCHAR_TO_UTF8(*Error)};
        ApplySourceCompletion();bDirty=true;return {true,"Original target caller resumed"};
    }
    fd2::CommandResult CancelPlayerTarget()
    {
        const auto* Unit=Game.FindUnit(Selected);
        auto* Context=Story.SourceRuntime();
        if(!Unit || !Context)return {false,"Original target cancellation has no source actor"};
        EPlayerTargetReturn Return=EPlayerTargetReturn::None;
        bool Blank=false;
        fd2::Cell Destination=PlayerTargetOrigin;
        if(Target==ETarget::Attack)Return=EPlayerTargetReturn::Action;
        else if(Target==ETarget::Spell){Return=EPlayerTargetReturn::Spells;Blank=true;Destination=Unit->cell;}
        else if(Target==ETarget::Item){Return=EPlayerTargetReturn::UseInventory;Blank=true;Destination=Unit->cell;}
        else if(Target==ETarget::Give)Return=EPlayerTargetReturn::ItemCommands;
        else if(Target==ETarget::TeleportDestination)
        {Return=PlayerTeleportFrom==ETarget::Spell?EPlayerTargetReturn::Spells:EPlayerTargetReturn::UseInventory;Blank=true;Destination=Unit->cell;}
        else return {false,"No original target selector is active"};
        const auto Cleared=ClearPlayerTargetRange();if(!Cleared)return Cleared;
        return BeginPlayerTargetReturn(Return,Destination,Blank,Target==ETarget::Give);
    }
    fd2::CommandResult BeginPlayerMove(fd2::RuntimeSlot Slot,fd2::Cell Destination)
    {
        auto* Context=Story.SourceRuntime();if(!Context)return {false,"Original player movement has no source context"};
        if(Selected!=Slot || Target!=ETarget::Move)return {false,"Select the player actor before confirming its destination"};
        const auto Result=Context->BeginPlayerMove(Slot,Destination);if(!Result)return Result;
        PlayerMoveMenuActor=Slot;Menus.Close();Target=ETarget::None;Menu=EMenu::None;
        BeginPendingSourceMovement();bDirty=true;
        return Error.IsEmpty()?Result:fd2::CommandResult{false,TCHAR_TO_UTF8(*Error)};
    }
    fd2::CommandResult CancelPlayerMove()
    {
        auto* Context=Story.SourceRuntime();if(!Context)return {false,"Original player cancellation has no source context"};
        fd2::SourcePlayerMoveCancel Cancel;
        const auto Result=Context->CancelPlayerMove(Cancel);if(!Result)return Result;
        ResetInput();
        if(Cancel.actionCommitted){PlayerCancelRegisteredActor=Cancel.actor;return Result;} // original mode1 already registered
        if(!Cancel.focusRequired)return Select(Cancel.actor);
        PlayerResumeSelectionActor=Cancel.actor;
        Story.SyncFieldPresentation(FIntPoint(CameraX/24,CameraY/24),FIntPoint(Cursor.x,Cursor.y));
        ConfigureFieldSource();SourceMovementFrameReady=false;SourceMovementFrameCopies=0;StoryControlApplied=false;
        if(!Story.BeginSourceFocus(Cancel.actor.value,Error))return {false,TCHAR_TO_UTF8(*Error)};
        ApplySourceCompletion();bDirty=true;return Result;
    }
    fd2::CommandResult BeginPlayerTeleport(ETarget From,fd2::RuntimeSlot Slot,int32 Index,fd2::Cell Center)
    {
        const auto* Actor=Game.FindUnit(Slot);if(!Actor || !Game.CanAct(Slot))return {false,"Teleport actor cannot act"};
        fd2::RuntimeSlot Recipient;
        if(From==ETarget::Spell)
        {
            const auto* Spell=Game.FindSpell(fd2::SpellId(23));
            if(!Spell || !Game.CanCast(Slot,fd2::SpellId(23)))return {false,"Teleport spell is unavailable"};
            bool InRange=false;for(const auto& Cell:Game.TargetCenters(Slot,Spell->distance,Spell->line))InRange|=Cell==Center;
            if(!InRange)return {false,"Teleport target is outside source range"};
            for(const auto TargetSlot:Game.Targets(Slot,Center,Spell->area,Spell->target))
                if(TargetSlot!=Slot){if(Recipient.Valid())return {false,"Choose one teleport target"};Recipient=TargetSlot;}
            if(!Recipient.Valid())return {false,"Choose a source teleport target other than the caster"};
        }
        else
        {
            if(Index<0 || Index>=8 || Actor->inventory[Index].Empty())return {false,"Teleport item slot is empty"};
            const auto* Item=Game.FindItem(Actor->inventory[Index].item);
            if(!Item || Item->effectKind!=23)return {false,"Selected item is not source teleport"};
            bool InRange=false;for(const auto& Cell:Game.TargetCenters(Slot,Item->useDistance,Item->useLine))InRange|=Cell==Center;
            if(!InRange)return {false,"Teleport item target is outside source range"};
            bool HasTarget=false;for(const auto TargetSlot:Game.Targets(Slot,Center,Item->useArea,Item->target))HasTarget|=TargetSlot!=Slot;
            if(!HasTarget)return {false,"Choose a source teleport item target other than the user"};
            const auto Result=Game.ValidateTeleportItemTarget(Slot,Index,Center,Recipient);
            if(!Result)
            {
                //19514/19526 identity/maxMP failures share195A8's actor focus
                //and19426 inventory return; selecting an invalid center does not.
                Selected=Slot;ChoiceId=Index;Message(UTF8_TO_TCHAR(Result.message.c_str()));
                const auto Returned=BeginPlayerTargetReturn(EPlayerTargetReturn::UseInventory,Actor->cell,true);
                return Returned?Result:Returned;
            }
        }
        Selected=Slot;ChoiceId=Index;PlayerTeleportFrom=From;PlayerTeleportTarget=Recipient;
        PlayerTeleportCenter=Center;Cursor=Center;Target=ETarget::TeleportDestination;Menu=EMenu::None;
        auto* Context=Story.SourceRuntime();if(!Context)return {false,"Original teleport selector has no source context"};
        fd2::SourcePlayerTargetRequest Request;Request.kind=fd2::SourcePlayerTargetKind::TeleportDestination;
        Request.actor=Slot;Request.sourceIndex=Index;Request.origin=Center;Request.target=Recipient;
        fd2::SourceTargetSelection Selection;const auto Prepared=Context->PreparePlayerTargetSelection(Request,Selection);
        if(!Prepared)return Prepared;
        PlayerTargetSelection=std::move(Selection);PlayerTargetCycleIndex=0;
        PlayerTeleportValidCells.Reset();
        if(const auto* Map=Game.CurrentMap())
        {
            PlayerTeleportValidCells.Reserve(Map->width*Map->height);
            for(int32 TY=0;TY<Map->height;++TY)
                for(int32 TX=0;TX<Map->width;++TX)
                {
                    bool Accepts=false;
                    if(Context->TargetSelectionAccepts(*PlayerTargetSelection,fd2::Cell{TX,TY},Accepts).ok && Accepts)
                        PlayerTeleportValidCells.Add(fd2::Cell{TX,TY});
                }
        }
        bDirty=true;return {true,"Choose the original teleport destination"};
    }
    fd2::CommandResult ConfirmPlayerTeleport(fd2::Cell Destination)
    {
        const auto Result=Game.ValidateTeleportDestination(PlayerTeleportTarget,Destination);if(!Result)return Result;
        const auto* Actor=Game.FindUnit(Selected);auto* Context=Story.SourceRuntime();
        if(!Actor || !Context)return {false,"Original teleport destination has no source caller"};
        //Only this successful selector6 return writes the destination globals.
        Context->BindGlobal(0x1cf9,4,Destination.x);Context->BindGlobal(0x1cfd,4,Destination.y);
        PlayerTeleportDestination=Destination;
        return BeginPlayerTargetReturn(EPlayerTargetReturn::TeleportAction,Actor->cell,true);
    }
    fd2::CommandResult CompletePlayerTeleport()
    {
        const auto Result=PlayerTeleportFrom==ETarget::Spell?
            Game.Cast(Selected,fd2::SpellId(23),PlayerTeleportCenter,PlayerTeleportDestination):
            Game.UseItem(Selected,ChoiceId,PlayerTeleportCenter,PlayerTeleportDestination);
        PlayerTeleportFrom=ETarget::None;PlayerTeleportTarget={};
        if(Result)ResetInput();return Result;
    }
    fd2::CommandResult CastPlayerSpell(fd2::RuntimeSlot Slot,int32 Spell,fd2::Cell Center,fd2::Cell Destination={-1,-1})
    {
        if(Spell!=23)return Game.Cast(Slot,fd2::SpellId(Spell),Center,Destination);
        auto Result=BeginPlayerTeleport(ETarget::Spell,Slot,Spell,Center);
        if(Result && Target==ETarget::TeleportDestination && Destination.x>=0 && Destination.y>=0)Result=ConfirmPlayerTeleport(Destination);
        return Result;
    }
    fd2::CommandResult UsePlayerItem(fd2::RuntimeSlot Slot,int32 Index,fd2::Cell Center,fd2::Cell Destination={-1,-1})
    {
        const auto* Actor=Game.FindUnit(Slot);
        const auto* Item=Actor && Index>=0 && Index<8?Game.FindItem(Actor->inventory[Index].item):nullptr;
        if(!Item || Item->effectKind!=23)return Game.UseItem(Slot,Index,Center,Destination);
        auto Result=BeginPlayerTeleport(ETarget::Item,Slot,Index,Center);
        if(Result && Target==ETarget::TeleportDestination && Destination.x>=0 && Destination.y>=0)Result=ConfirmPlayerTeleport(Destination);
        return Result;
    }
    fd2::CommandResult CompletePlayerGive()
    {
        auto* Context=Story.SourceRuntime();const auto* Recipient=Game.FindUnit(PlayerGiveRecipient);
        if(!Context || !Recipient)return {false,"Original Give recipient continuation is unavailable"};
        bool Space=false;for(const auto& Entry:Recipient->inventory)Space|=Entry.Empty();
        if(!Space && PlayerGiveExchange<0)
        {
            InventoryAction=static_cast<int32>(EFd2InventoryPurpose::Exchange);Menu=EMenu::Items;Target=ETarget::None;
            //1907A mode0 permits every nonempty item, including equipped/key items.
            Menus.OpenInventory(Canvas,*Recipient,EFd2InventoryPurpose::Exchange);
            return {true,"Choose the original recipient exchange item"};
        }
        const auto Result=Context->GivePlayerItem(Selected,PlayerGiveItem,PlayerGiveRecipient,PlayerGiveExchange);
        if(Result)Cue(TEXT("give"));
        PlayerGiveRecipient={};PlayerGiveItem=PlayerGiveExchange=-1;
        Target=ETarget::None;OpenSourceCommand(EFd2CommandGroup::Item);return Result;
    }
    fd2::CommandResult GivePlayerItem(fd2::RuntimeSlot Slot,int32 Item,fd2::RuntimeSlot Recipient,int32 Exchange=-1)
    {
        const auto* Giver=Game.FindUnit(Slot);const auto* Receiver=Game.FindUnit(Recipient);
        if(!Story.SourceRuntime() || !Game.CanAct(Slot) || !Giver || !Receiver || Slot==Recipient ||
            Giver->camp!=fd2::Camp::Friend || Receiver->camp!=fd2::Camp::Friend || !Receiver->Alive() ||
            Item<0 || Item>=8 || Giver->inventory[Item].Empty() ||
            FMath::Abs(Giver->cell.x-Receiver->cell.x)+FMath::Abs(Giver->cell.y-Receiver->cell.y)>1)
            return {false,"Choose an adjacent living player recipient and a nonempty item"};
        const fd2::Cell ReturnCursor=Target==ETarget::Give?PlayerTargetOrigin:Giver->cell;
        Selected=Slot;ChoiceId=Item;PlayerGiveRecipient=Recipient;PlayerGiveItem=Item;PlayerGiveExchange=Exchange;
        return BeginPlayerTargetReturn(EPlayerTargetReturn::GiveTransfer,ReturnCursor,false);
    }
    fd2::CommandResult CancelPlayerInventorySelection()
    {
        auto* Context=Story.SourceRuntime();if(!Context)return {false,"Original inventory cancellation has no source context"};
        const auto Kind=InventoryAction==static_cast<int32>(EFd2InventoryPurpose::Exchange)?
            fd2::SourcePlayerInventoryCommand::Give:static_cast<fd2::SourcePlayerInventoryCommand>(InventoryAction);
        const auto Result=Context->CancelPlayerInventory(Selected,Kind);if(!Result)return Result;
        PlayerGiveRecipient={};PlayerGiveItem=PlayerGiveExchange=-1;
        Target=ETarget::None;OpenSourceCommand(EFd2CommandGroup::Item);return Result;
    }
    fd2::CommandResult Start(int32 Chapter=1,int32 Seed=0,fd2::Difficulty Difficulty=fd2::Difficulty::Normal)
    {
        if(TitleCaller.Active())return {false,"Finish the original title continuation before starting another game"};
        FString FlushError;if(!Story.FlushSourceMemory(FlushError))return {false,TCHAR_TO_UTF8(*FlushError)};
        TitleCaller.Reset();TitleCallerFrameVisible=false;
        Title.HandoffSourceAllocation();
        auto R=Game.NewGame(static_cast<uint16>(Seed),fd2::ChapterId(Chapter),Difficulty); if(!R) return R;
        Surface=ESurface::Field; ResetInput(); LastEscCycleSlot={}; Title.Reset(); GameOver.Reset(); Battle.Reset(); FieldEffects.Reset(); FieldPhysical.Reset(); Special.Reset(); PhysicalFocusStarted=false; SourceMovementFrameReady=false; SourceMovementFrameCopies=0; PlayerMoveMenuActor={}; PlayerResumeSelectionActor={}; PlayerCancelRegisteredActor={}; PlayerTargetReturn=EPlayerTargetReturn::None; PlayerTargetReturnActor={}; PlayerTargetReturnItem=-1; PlayerTargetSelection.reset(); PlayerTeleportValidCells.Reset(); PlayerTargetResumeKind=ETarget::None; PlayerTargetCycleIndex=0; PlayerTargetRestoreCursorMode=false; PlayerTargetCancelledGive=false; PlayerGiveRecipient={}; PlayerGiveItem=PlayerGiveExchange=-1; PlayerTeleportFrom=ETarget::None; PlayerTeleportTarget={}; Story.Reset(); Town.Close(); Confirmation=EConfirm::None; SourceWork.Empty();PoisonReceipt.Reset();ResetExternalReceipts();SyncExternalBaselines();
        StoryMusicRevision=StorySoundRevision=0; StoryControlApplied=false; Error.Empty();
        for(const auto& U:Game.State().units) if(U.camp==fd2::Camp::Friend && U.Alive()) { Cursor=U.cell; break; }
        CenterOn(Cursor); bDirty=true; return R;
    }
    fd2::CommandResult StartStory(int32 Seed=0,double SourceStartSeconds=-1.)
    {
        auto R=Start(1,Seed,NewGameDifficulty); if(!R) return R;
        FString Why; if(!Story.BeginIntro(1,Why,SourceStartSeconds)) return {false,TCHAR_TO_UTF8(*Why)};
        bDirty=true; return {true,"Original B0 intro started"};
    }
    TArray<FString> MenuLabels() const
    {
        return {};
    }
    TArray<int32> MenuIcons() const
    {
        switch(Menu)
        {
        case EMenu::Action:return {0,3,6,9};
        case EMenu::Field:return {12,36,18,21};
        case EMenu::ItemActions:return {24,27,30,33};
        case EMenu::System:return {36,39,42,45};
        case EMenu::Settings:return {54,60,66,72};
        default:return {};
        }
    }
    int32 MenuCount() const { const auto Icons=MenuIcons(); const auto Labels=MenuLabels(); return Icons.Num() ? Icons.Num() : Labels.Num() ? Labels.Num() : Choices.Num(); }
    FIntPoint IconMenuPosition() const { return FIntPoint(FMath::Clamp(FieldX(Cursor.x)+12,36,284),FMath::Clamp(FieldY(Cursor.y)+12,32,168)); }
    FIntPoint IconPosition(int32 Index) const
    {
        static const FIntPoint Offsets[4]={FIntPoint(0,-22),FIntPoint(-24,0),FIntPoint(24,0),FIntPoint(0,22)};
        return IconMenuPosition()+Offsets[FMath::Clamp(Index,0,3)]-FIntPoint(12,10);
    }
    void OpenChoices(EMenu Kind)
    {
        const auto* U=Game.FindUnit(Selected); if(!U) return;
        Menu=Kind; Choices.Empty(); MenuIndex=0;
        if(Kind==EMenu::Spells) Menus.OpenSpells(Canvas,*U);
        else Menus.OpenInventory(Canvas,*U,static_cast<EFd2InventoryPurpose>(InventoryAction));
        bDirty=true;
    }
    void AcceptResult(const fd2::CommandResult& R)
    { if(!R) Message(UTF8_TO_TCHAR(R.message.c_str())); else bDirty=true; }
    FString SavesDirOverride;
    FString SavesRoot() const { return SavesDirOverride.IsEmpty() ? FPaths::Combine(FPaths::ProjectSavedDir(),TEXT("Saves")) : SavesDirOverride; }
    FString SavesMutexName() const { return TEXT("FD2Saves-")+FMD5::HashAnsiString(*FPaths::ConvertRelativePathToFull(SavesRoot())); }
    FString SavePath(int32 Slot=-1) const { return FPaths::Combine(SavesRoot(),Slot<0 ? TEXT("checkpoint.fd2") : FString::Printf(TEXT("checkpoint-%d.fd2"),Slot+1)); }
    FString FieldSavePath(int32 Slot) const { return FPaths::Combine(SavesRoot(),FString::Printf(TEXT("field-checkpoint-%d.fd2"),Slot+1)); }
    fd2::CommandResult Save(bool InternalSnapshot=false,int32 Slot=-1,bool bFieldPool=false)
    {
        FSystemWideCriticalSection SaveLock(SavesMutexName(),FTimespan::FromSeconds(5));
        if(!SaveLock.IsValid()) return {false,"Save files are busy; retry after the current write finishes"};
        if(TitleCaller.Active())return {false,"Finish the original title continuation before saving"};
        const int32 MaxTavernSlots=ExternalSaveSlots?8:4;
        if(bFieldPool ? (Slot<0 || Slot>=4) : (Slot< -1 || Slot>=MaxTavernSlots)) return {false,"Invalid source save slot"};
        if(!Game.State().chapter.Valid()) return {false,"No active campaign"};
        if(Story.SourcePlayerPhaseCallerActive())return {false,"Finish the complete original player EndPhase caller before saving"};
        if(Story.Presentation().Active) return {false,"Saving is unavailable during the original story sequence"};
        if(!SourceWork.IsEmpty() || Game.State().sourcePhaseStage!=fd2::SourcePhaseStage::None) return {false,"Finish the original caller boundary before saving"};
        if(!InternalSnapshot && (Game.HasPendingAction() || Game.State().movePreview.active)) return {false,"Finish or cancel the current action before saving"};
        Story.SyncFieldPresentation(FIntPoint(CameraX/24,CameraY/24),FIntPoint(Cursor.x,Cursor.y));
        FString SourceState,VmState,Why;
        if(!Story.SaveRuntimeState(SourceState,VmState,Why)) return {false,TCHAR_TO_UTF8(*Why)};
        const FString Path=bFieldPool?FieldSavePath(Slot):SavePath(Slot),Temp=Path+TEXT(".tmp"),Backup=Path+TEXT(".previous");
        IFileManager::Get().MakeDirectory(*FPaths::GetPath(Path),true);
        const std::string Bytes=Game.Serialize();
        auto Document=MakeShared<FJsonObject>(); Document->SetStringField(TEXT("format"),TEXT("fd2-dos-unreal-checkpoint"));
        Document->SetNumberField(TEXT("version"),2); Document->SetStringField(TEXT("difficulty"),UTF8_TO_TCHAR(fd2::DifficultyName(Game.State().difficulty))); Document->SetStringField(TEXT("core"),FBase64::Encode(reinterpret_cast<const uint8*>(Bytes.data()),Bytes.size()));
        int32 LabelChapter=Game.State().chapter.value;
        if(Surface==ESurface::Town) if(const auto* Context=Story.SourceRuntime())
        { uint32 NextChapter=0;if(Context->ReadGlobal(0x3c03,4,NextChapter))LabelChapter=static_cast<int32>(NextChapter)+1; }
        Document->SetNumberField(TEXT("chapter"),LabelChapter);
        Document->SetNumberField(TEXT("turn"),Game.State().turn);
        Document->SetBoolField(TEXT("campaign_bound"),Story.IsCampaignBound());
        Document->SetStringField(TEXT("source_context"),SourceState); Document->SetStringField(TEXT("source_vm"),VmState);
        Document->SetNumberField(TEXT("camera_x"),CameraX); Document->SetNumberField(TEXT("camera_y"),CameraY);
        Document->SetNumberField(TEXT("cursor_x"),Cursor.x); Document->SetNumberField(TEXT("cursor_y"),Cursor.y);
        Document->SetStringField(TEXT("surface"),Surface==ESurface::Town ? TEXT("town") : TEXT("field"));
        if(!FFileHelper::SaveStringToFile(JsonString(Document),*Temp,FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM)) return {false,"Cannot write checkpoint"};
        if(IFileManager::Get().FileExists(*Path) && IFileManager::Get().Copy(*Backup,*Path,true,true)!=COPY_OK) return {false,"Cannot preserve previous checkpoint"};
        if(!IFileManager::Get().Move(*Path,*Temp,true,true,false,true)) return {false,"Cannot commit checkpoint"};
        InvalidateSaveSlotCache();
        RefreshTitleAvailability(); return {true,"Checkpoint saved"};
    }
    fd2::CommandResult Load(int32 Slot=-1,bool ContinueTitleCaller=false,bool bFieldPool=false)
    {
        UnpinMenuSaveSlots();
        if(TitleCaller.Active() && !(ContinueTitleCaller && TitleCaller.WaitingForLoad()))
            return {false,"Finish the original title continuation before another load"};
        const bool RestoreFromTitle=Surface==ESurface::Title;
        if(!ContinueTitleCaller){TitleCaller.Reset();TitleCallerFrameVisible=false;}
        const int32 MaxTavernSlots=ExternalSaveSlots?8:4;
        if(bFieldPool ? (Slot<0 || Slot>=4) : (Slot< -1 || Slot>=MaxTavernSlots)) return {false,"Invalid source save slot"};
        const FString Path=bFieldPool?FieldSavePath(Slot):SavePath(Slot);
        FString Saved; TSharedPtr<FJsonObject> Document;
        if(!FFileHelper::LoadFileToString(Saved,*Path)) return {false,"No readable checkpoint"};
        if(!FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Saved),Document) || !Document ||
           StringAt(Document,TEXT("format"))!=TEXT("fd2-dos-unreal-checkpoint") || (IntAt(Document,TEXT("version"))<1 || IntAt(Document,TEXT("version"))>2))
            return {false,"Unsupported or damaged checkpoint"};
        TArray<uint8> Bytes; if(!FBase64::Decode(StringAt(Document,TEXT("core")),Bytes)) return {false,"Invalid checkpoint payload"};
        fd2::Game Candidate=Game;
        auto R=Candidate.Deserialize(std::string_view(reinterpret_cast<const char*>(Bytes.GetData()),Bytes.Num()));
        if(R)
        {
            bool Campaign=false; FString SourceState,VmState,Why;
            if(!Document->TryGetBoolField(TEXT("campaign_bound"),Campaign) || !Document->TryGetStringField(TEXT("source_context"),SourceState) ||
               !Document->TryGetStringField(TEXT("source_vm"),VmState) || Campaign!=( !SourceState.IsEmpty() && !VmState.IsEmpty()))
                return {false,"Checkpoint source context is incomplete"};
            if(!Story.ValidateRuntimeState(Candidate,SourceState,VmState,Why)) return {false,TCHAR_TO_UTF8(*Why)};
            const auto* Map=Candidate.CurrentMap(); const fd2::Cell SavedCursor{IntAt(Document,TEXT("cursor_x"),-1),IntAt(Document,TEXT("cursor_y"),-1)};
            const int32 SavedX=IntAt(Document,TEXT("camera_x"),-1),SavedY=IntAt(Document,TEXT("camera_y"),-1);
            const FString SavedSurface=StringAt(Document,TEXT("surface"));
            if(!Map || !Map->Contains(SavedCursor) || SavedX<0 || SavedY<0 || SavedX>FMath::Max(0,Map->width*24-312) || SavedY>FMath::Max(0,Map->height*24-192) ||
               (SavedSurface!=TEXT("field") && SavedSurface!=TEXT("town"))) return {false,"Invalid saved scene coordinates"};
            Game=std::move(Candidate);
            ExperienceNotice.Empty();ExperienceNoticeUntil=0.; // transient rewards belong to the abandoned timeline
            ResetInput(); LastEscCycleSlot={}; Title.Reset(); GameOver.Reset(); Battle.Reset(); FieldEffects.Reset(); FieldPhysical.Reset(); Special.Reset(); PhysicalFocusStarted=false; SourceMovementFrameReady=false; SourceMovementFrameCopies=0; PlayerMoveMenuActor={}; PlayerResumeSelectionActor={}; PlayerCancelRegisteredActor={}; PlayerTargetReturn=EPlayerTargetReturn::None; PlayerTargetReturnActor={}; PlayerTargetReturnItem=-1; PlayerTargetSelection.reset(); PlayerTeleportValidCells.Reset(); PlayerTargetResumeKind=ETarget::None; PlayerTargetCycleIndex=0; PlayerTargetRestoreCursorMode=false; PlayerTargetCancelledGive=false; PlayerGiveRecipient={}; PlayerGiveItem=PlayerGiveExchange=-1; PlayerTeleportFrom=ETarget::None; PlayerTeleportTarget={};
            if(!Story.RestoreRuntimeState(SourceState,VmState,Why)) { Error=Why; Surface=ESurface::Error; return {false,TCHAR_TO_UTF8(*Why)}; }
            // Restore resets Story's presentation revisions. A fresh Town cue1
            // must not collide with the previously consumed title cue1.
            StoryMusicRevision=StorySoundRevision=0;
            bSound=Story.SourceEffectsEnabled();SyncSourceAudioHost();
            int32 SnapshotTrack=-1;
            if(auto* Context=Story.SourceRuntime())
            {
                uint32 Enabled=0;if(Context->ReadGlobal(0x1e61,1,Enabled).ok)bMusic=Enabled!=0;
                uint32 Track=255,Driver=1;
                // Native snapshots include1A11; original230BF must still
                // early-return for that same track after a Title Continue.
                // Recreate only the host voice, never E902 or source globals.
                if(Context->ReadGlobal(0x1a11,1,Track).ok && Track<255)
                {
                    const auto Gate=Context->ReadGlobal(0x3ef0,1,Driver);
                    if(!Gate.ok)
                    {
                        if(Story.HasSourceHeap())
                        {Error=TEXT("Shared snapshot music driver gate is unbound");Surface=ESurface::Error;return {false,TCHAR_TO_UTF8(*Error)};}
                        Driver=1; // same explicit legacy presentation domain as Story music
                    }
                    if(Driver)SnapshotTrack=static_cast<int32>(Track);
                }
            }
            if(RestoreSnapshotMusic && !RestoreSnapshotMusic(SnapshotTrack,bMusic?127:0,Time,Why))
            {Error=Why;Surface=ESurface::Error;return {false,TCHAR_TO_UTF8(*Why)};}
            Surface=SavedSurface==TEXT("town") ? ESurface::Town : ESurface::Field;
            if(Surface==ESurface::Field)if(auto* Context=Story.SourceRuntime())
            {Context->BindGlobal(0x1aac,1,1);uint32 Simplified=0,Info=0;
                if(Context->ReadGlobal(0x3af9,1,Simplified))bAnimation=Simplified==0;
                if(Context->ReadGlobal(0x1aab,1,Info))bUnitInfo=Info!=0;else Context->BindGlobal(0x1aab,1,bUnitInfo?1:0);}
            Confirmation=EConfirm::None; TownReturnMusic=-1; SourceWork.Empty();PoisonReceipt.Reset();ResetExternalReceipts();SyncExternalBaselines();
            Cursor=SavedCursor; CameraX=SavedX; CameraY=SavedY; StoryControlApplied=true; Error.Empty(); bDirty=true;
            Town.Close();
            if(Surface==ESurface::Town)
            {
                //Town.Begin owns the source DAC restoration for both loading
                //and natural A-to-Town arrival, including a black incoming frame.
                // Original SelectSave236D5 clears all64000 source pixels.
                // Ordinary2389A preserves the incoming4096-pixel border.
                if(RestoreFromTitle)Canvas.Clear(0);
                if(!Town.Begin(Canvas,Why)) { Error=Why; return {false,TCHAR_TO_UTF8(*Why)}; }
            }
        }
        return R;
    }
};

UFd2DosGameInstance::UFd2DosGameInstance() {}
UFd2DosGameInstance::~UFd2DosGameInstance() = default;
void UFd2DosGameInstance::SetSavesDirectoryOverride(const FString& InSavesDir)
{
#if !UE_BUILD_SHIPPING
    if(Runtime){Runtime->SavesDirOverride=InSavesDir;Runtime->InvalidateSaveSlotCache();}
#else
    (void)InSavesDir;
#endif
}
void UFd2DosGameInstance::Init()
{
    Super::Init(); Runtime=MakePimpl<FFd2DosRuntime>();Runtime->ExternalSaveSlots=bExternalPresentation; auto& R=*Runtime;
    if(bExternalPresentation){R.PresentationCue=[this](FName Cue){OnExternalPresentationCue(Cue);};R.PoisonReady=[this](){OnExternalPoisonReady();};R.OwnerCanPresentProgression=[this](){return CanPresentExternalProgression();};}
#if !UE_BUILD_SHIPPING
    FParse::Value(FCommandLine::Get(),TEXT("Fd2SavesDir="),R.SavesDirOverride);
    FParse::Value(FCommandLine::Get(),TEXT("Fd2SmokeOutput="),R.SmokeOutput);
    if(!R.SmokeOutput.IsEmpty() && (FPaths::IsRelative(R.SmokeOutput) ||
       IFileManager::Get().DirectoryExists(*R.SmokeOutput)))
    { R.SmokeOutput.Empty();R.Error=TEXT("Smoke output requires a new absolute directory");R.Surface=ESurface::Error;return; }
    if(!R.SmokeOutput.IsEmpty() && !IFileManager::Get().MakeDirectory(*R.SmokeOutput,true))
    { R.SmokeOutput.Empty();R.Error=TEXT("Cannot create smoke output directory");R.Surface=ESurface::Error;return; }
    FParse::Value(FCommandLine::Get(),TEXT("Fd2SmokeMode="),R.SmokeMode);
    FParse::Value(FCommandLine::Get(),TEXT("Fd2SmokeActor="),R.SmokeActor);
    FParse::Value(FCommandLine::Get(),TEXT("Fd2SmokeScrollSkip="),R.SmokeScrollSkipRow);
    R.SmokeCompleteB0=FParse::Param(FCommandLine::Get(),TEXT("Fd2SmokeCompleteB0"));
    R.SmokePointerNew=FParse::Param(FCommandLine::Get(),TEXT("Fd2SmokePointerNew"));
    if(!R.SmokeMode.IsEmpty())
    {
        if(R.SmokeOutput.IsEmpty() || (R.SmokeMode!=TEXT("new") && R.SmokeMode!=TEXT("checkpoint-act-save") && R.SmokeMode!=TEXT("checkpoint-restore") && R.SmokeMode!=TEXT("checkpoint-visual") && R.SmokeMode!=TEXT("checkpoint-repair") && R.SmokeMode!=TEXT("checkpoint-menu") && R.SmokeMode!=TEXT("checkpoint-town") && R.SmokeMode!=TEXT("checkpoint-chapter") && R.SmokeMode!=TEXT("checkpoint-ui") && R.SmokeMode!=TEXT("checkpoint-pill") && R.SmokeMode!=TEXT("checkpoint-running")))
        {R.Error=TEXT("Unknown packaged smoke mode or missing output directory");R.Surface=ESurface::Error;return;}
        auto Started=MakeShared<FJsonObject>();
        Started->SetNumberField(TEXT("pid"),FPlatformProcess::GetCurrentProcessId());
        Started->SetStringField(TEXT("executable"),FPlatformProcess::ExecutablePath());
        Started->SetStringField(TEXT("content_directory"),FPaths::ConvertRelativePathToFull(FPaths::ProjectContentDir()));
        Started->SetStringField(TEXT("saved_directory"),FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir()));
        // UE5.8 known ini globals are cache keys; the bound branch owns the actual destination.
        const auto* SettingsBranch=GConfig?GConfig->FindBranchWithNoReload(FName(*GGameUserSettingsIni),FString()):nullptr;
        Started->SetStringField(TEXT("settings_config_key"),GGameUserSettingsIni);
        Started->SetStringField(TEXT("settings_file"),SettingsBranch&&!SettingsBranch->IniPath.IsEmpty()?FPaths::ConvertRelativePathToFull(SettingsBranch->IniPath):FString());
        Started->SetStringField(TEXT("smoke_mode"),R.SmokeMode);
        FFileHelper::SaveStringToFile(JsonString(Started),*(R.SmokeOutput/TEXT("started.json")));
    }
#endif
    GConfig->GetBool(TEXT("Fd2Display"),TEXT("Animation"),R.bAnimation,GGameUserSettingsIni);
    GConfig->GetBool(TEXT("Fd2Display"),TEXT("PreserveAspect"),R.bAspect,GGameUserSettingsIni);
    GConfig->GetBool(TEXT("Fd2Display"),TEXT("Music"),R.bMusic,GGameUserSettingsIni);
    GConfig->GetBool(TEXT("Fd2Display"),TEXT("Sound"),R.bSound,GGameUserSettingsIni);
    GConfig->GetBool(TEXT("Fd2Display"),TEXT("UnitInfo"),R.bUnitInfo,GGameUserSettingsIni);
    if(!R.Assets.Load(FPaths::Combine(FPaths::ProjectContentDir(),TEXT("Dos")),R.Error)) { R.Surface=ESurface::Error; return; }
    fd2::Database Data;
    if(!FFd2DosDatabase::Build(R.Assets.Data(),Data,R.Error)) { R.Surface=ESurface::Error; return; }
    auto Result=R.Game.LoadDatabase(std::move(Data));
    if(!Result) { R.Error=UTF8_TO_TCHAR(Result.message.c_str()); R.Surface=ESurface::Error; return; }
    const auto Text=ObjectAt(R.Assets.Data(),TEXT("text"));
    const auto Mapping=ObjectAt(Text,TEXT("unicode_to_glyph"));
    if(Mapping) for(const auto& Pair:Mapping->Values) if(Pair.Key.Len()==1) R.Glyphs.Add((*Pair.Key)[0],static_cast<int32>(Pair.Value->AsNumber()));
    R.Battle.Initialize(R.Assets.Data());
    R.Field.Initialize(R.Assets.Data());
    R.Field.SetIconResourceResolver([&R](int32 Slot){return R.Story.SourceFieldIconResource(Slot);});
    R.Field.SetIconFrameResolver([&R](int32 Slot,int32 Facing,int32 Frame){return R.Story.SourceFieldIconFrame(Slot,Facing,Frame);});
    if(!R.FieldEffects.Initialize(R.Assets.Data(),R.Error)) { R.Surface=ESurface::Error; return; }
    if(!R.FieldPhysical.Initialize(R.Assets.Data(),R.Error)) { R.Surface=ESurface::Error; return; }
    if(!R.Special.Initialize(R.Assets.Data(),R.Error)) { R.Surface=ESurface::Error; return; }
    if(!R.Story.Initialize(R.Assets.Data(),R.Game,R.Error)) { R.Surface=ESurface::Error; return; }
    R.SourceAudioDeviceReady=[this]()
    { const UWorld* World=GetWorld();return World && World->AllowAudioPlayback() && GEngine && GEngine->UseSound() && World->GetAudioDevice().IsValid(); };
    R.SyncSourceAudioHost();
    R.PresentSourceMusic=[this,&R](){R.ConsumeSourceMusic(Audio,this);};
    R.PresentSourceMusicSetting=[this](int32 Volume,double Seconds)
    {if(Audio)Audio->SetSourceMusicVolume(Volume,1000,Seconds);}; //14ACE; no230BF/heap change
    R.RestoreSnapshotMusic=[this](int32 Track,int32 Volume,double Seconds,FString& Why)
    {
        if(!Audio)return true;
        Audio->Stop(); // discard voices belonging to the replaced native world
        // Version1 checkpoints never stored PCM position or fade progress.
        // Known idle music resumes from its start; FF/unknown is not a track.
        if(Track<0 || Audio->PlaySourceMusic(this,Track,0,Volume,0,Seconds))return true;
        Why=Audio->Diagnostics()->GetStringField(TEXT("error"));return false;
    };
    //The source context exists before CampaignBound exposes SourceRuntime.
    if(!R.Story.SetSourceMusicEnabled(R.bMusic,R.Error)){R.Surface=ESurface::Error;return;}
    //234FD precedes the first1CFDC title call; OnStart only creates its voice.
    if(!R.RequestSourceMusic(18,0,R.Time,R.Error)){R.Surface=ESurface::Error;return;}
    R.Story.SetSourcePaletteWriteObserver([&R](const TArray<FColor>& Colors)
    {
        R.Canvas.SetPalette(Colors);R.Field.ClearAppliedPaletteCycle();
        R.StoryPaletteWriteRevision=R.Story.Presentation().PaletteWriteRevision;
        R.bDirty=true;
    });
    R.Story.SetExternalTextPaletteObserver([&R](double Seconds,TArray<FColor>& Colors)
    {
        // Original1439F no-key4BA64 changes DAC, not cached glyph pixels.
        R.Canvas.SetPalette(Colors);R.ConfigureFieldSource();
        R.Field.ApplyPaletteCycle(Seconds,R.Canvas,true);Colors=R.Canvas.PaletteColors();
    });
    R.Story.SetSourceFieldSurface(R.Assets,
        [&R](FFd2IndexedCanvas& Frame){Frame=R.Canvas;},
        [&R](FFd2IndexedCanvas& Frame,EFd2FieldEffectDrawPart Part,double Seconds,int32 Rows,bool CyclePalette,FString& Why)
        {return R.DrawStoryFieldSurface(Frame,Part,Seconds,Rows,CyclePalette,Why);},
        [this,&R](const FFd2IndexedCanvas& Frame,int32)
        {
            R.Canvas=Frame;
            // Original2F978 precedes drama and108CD field copies. Consume each
            // source cue here even when one engine tick spans several steps;
            // the shared revision also suppresses the later Tick fallback.
            if(R.Story.SourceStoryDramaActive() || R.Story.SourceStoryWalkActive())R.ConsumeSourceSound(Audio,this);
            // These original callers write the complete VGA, including
            // dialogue pixels outside the312x192 field viewport.
            if(R.Story.SourcePhasePresentationActive() || R.Story.SourcePhaseFramePending() ||
               R.Story.SourceRestPresentationActive() || R.Story.SourceRestFramePending() ||
               R.Story.SourceDialogueRasterActive() || R.Story.SourceDialogueFramePending() ||
               R.Story.SourceEndPhaseMenuActive() || R.Story.SourceEndPhaseMenuFramePending() || R.Story.SourceCommandRingActive() ||
               R.Story.SourceGroupEntryActive() || R.Story.SourceGroupEntryFramePending() ||
               R.Story.SourceStoryDramaActive() || R.Story.SourceStoryWalkActive())
            {
                const auto& Palette=R.Story.Presentation();
                if(Palette.PaletteWriteRevision<R.StoryPaletteWriteRevision)R.StoryPaletteWriteRevision=0;
                if(Palette.PaletteWriteRevision>R.StoryPaletteWriteRevision)
                {
                    R.Field.ClearAppliedPaletteCycle();
                    R.StoryPaletteWriteRevision=Palette.PaletteWriteRevision;
                }
            }
            else R.Field.ClipViewport(R.Canvas);
            R.bDirty=true;
        });
    R.Story.SetSourceCommandDrawHosts(
        [&R](FFd2IndexedCanvas& Frame,double,FString& Why)
        {
            R.ConfigureFieldSource();const auto& S=R.Story.Presentation();
            if(!R.Game.CurrentMap()||!Frame.SourceSurfaceActive())
            {Why=TEXT("Original command1843B requires its active source field surface");return false;}
            R.Field.DrawHud(S.CurrentMap,S.CameraCell*24,S.CursorCell,R.Game,R.Assets,Frame,R.bUnitInfo);return true;
        },
        [&R](FFd2IndexedCanvas& Frame,int32 RawSlot,double Seconds,FString& Why)
        {
            // OriginalFF39..FF58 polls3A08/3A04 before its visibility test.
            // The ring already has its enclosing FEF1 clock; drama's raised
            // actors call FF28 directly and need that poll for each actor.
            if(R.Story.SourceStoryDramaActive())
            {R.ConfigureFieldSource();R.Field.AdvanceSpriteClock(Seconds);}
            return R.DrawSourceCommandCenter(Frame,RawSlot,Why);
        });
    R.Story.SetSourceMovementObservers(
        [&R](double Seconds){R.Field.AdvanceSpriteClock(Seconds);},
        [&R](double Seconds){R.Field.ApplyPaletteCycle(Seconds,R.Canvas,true);},
        [this,&R](double Seconds,bool TerrainOnly,bool FullRedraw)
        {
            R.DrawSourceMovementPart(Seconds,TerrainOnly,FullRedraw);
            const auto& Story=R.Story.Presentation();
            if(!TerrainOnly && Audio && Story.SoundRevision!=R.StorySoundRevision)
            {
                R.StorySoundRevision=Story.SoundRevision;
                if(Story.SoundRaw)
                {if(!Audio->PlaySourceRawPcm(this,Story.SoundRawPcm,Story.SoundLoopCount,Story.SoundChannel))R.Error=Audio->Diagnostics()->GetStringField(TEXT("error"));}
                else if(Story.SoundStop)Audio->PlaySourceEffect(this,0,-1,1,Story.SoundChannel);
                else if(Story.SoundEffect>=0)Audio->PlaySourceEffect(this,Story.SoundEffect,Story.SoundSub,Story.SoundLoopCount);
            }
        });
#if !UE_BUILD_SHIPPING
    const bool bAllowSaveMigration=bExternalPresentation && R.SmokeMode.IsEmpty() && !FParse::Param(FCommandLine::Get(),TEXT("DragonSmoke"));
#else
    const bool bAllowSaveMigration=bExternalPresentation;
#endif
    if(bAllowSaveMigration)
    {
        R.MigrateLegacySharedSaves();
    }
    if(!R.InitializeTown()) { R.Surface=ESurface::Error; return; }
    if(!R.InitializeMenus([this,&R](int32 Bank,int32 Sub)
    {
        if(R.SourceSoundAllowed() && Audio){Audio->SetEffectsEnabled(R.bSound);Audio->PlaySourceEffect(this,Bank,Sub);}
    })) { R.Surface=ESurface::Error; return; }
    R.RefreshTitleAvailability();
    if(!R.BeginTitle(R.Time))return;
    R.bReady=true;
}
void UFd2DosGameInstance::OnStart()
{
    Super::OnStart();
    if(Runtime)Runtime->SyncSourceAudioHost();
    if(!bExternalPresentation && Runtime && Runtime->Assets.Manifest())
    {
        Audio=NewObject<UFd2DosAudio>(this); Audio->Initialize(Runtime->Assets.Root(),Runtime->Assets.Manifest());
        Audio->SetEffectsEnabled(Runtime->bSound);
        Runtime->ConsumeSourceMusic(Audio,this);
    }
    Texture=UTexture2D::CreateTransient(320,200,PF_B8G8R8A8,TEXT("Fd2DosCanvas"));
    Texture->SRGB=true; Texture->Filter=TF_Nearest; Texture->NeverStream=true; Texture->LODGroup=TEXTUREGROUP_UI;
    Texture->UpdateResource();
    if(auto* Viewport=bExternalPresentation?nullptr:GetGameViewportClient())
    {
        SAssignNew(View,SFd2DosViewport).Owner(this); Viewport->AddViewportWidgetContent(View.ToSharedRef(),10);
        if(auto* PC=GetFirstLocalPlayerController()) { PC->bShowMouseCursor=true; PC->SetPause(false); }
        if(FSlateApplication::IsInitialized()) FSlateApplication::Get().SetUserFocus(0,View,EFocusCause::SetDirectly);
    }
    Render(); Upload();
    TickHandle=FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateUObject(this,&UFd2DosGameInstance::Tick));
}
void UFd2DosGameInstance::Shutdown()
{
    FTSTicker::GetCoreTicker().RemoveTicker(TickHandle);
    if(Audio) Audio->Stop();
    if(View.IsValid()) { if(auto* Viewport=GetGameViewportClient()) Viewport->RemoveViewportWidgetContent(View.ToSharedRef()); View.Reset(); }
    Runtime=nullptr; Super::Shutdown();
}
bool UFd2DosGameInstance::PreserveAspect() const { return !Runtime || Runtime->bAspect; }
FString UFd2DosGameInstance::RuntimeError() const
{
    if(!Runtime) return FString();
    if(!Runtime->Error.IsEmpty()) return Runtime->Error;
    if(!Runtime->Battle.Error().IsEmpty()) return Runtime->Battle.Error();
    if(!Runtime->FieldEffects.Error().IsEmpty()) return Runtime->FieldEffects.Error();
    if(!Runtime->FieldPhysical.Error().IsEmpty()) return Runtime->FieldPhysical.Error();
    if(!Runtime->Special.Error().IsEmpty()) return Runtime->Special.Error();
    if(Runtime->Menus.Faulted()) return Runtime->Menus.Error();
    if(!Runtime->Town.LastError().IsEmpty())return Runtime->Town.LastError();
    return Runtime->Story.Presentation().Error;
}


FString UFd2DosGameInstance::SaveModeInformation() const
{
    if(!Runtime || (!Runtime->Menus.Active() && !Runtime->Town.Active()))return {};
    const bool Slots=(Runtime->Menus.Active() && Runtime->Menus.StateJson()->GetIntegerField(TEXT("page"))==6) ||
        (Runtime->Town.Active() && Runtime->Town.StateJson()->GetIntegerField(TEXT("page"))==9);
    return Slots?Runtime->SlotModeText:FString();
}
FString UFd2DosGameInstance::RewardNotice() const{return Runtime && Runtime->Time<Runtime->ExperienceNoticeUntil?Runtime->ExperienceNotice:FString();}

bool UFd2DosGameInstance::DifficultySelectionActive() const{return Runtime && Runtime->DifficultyOpen;}
int32 UFd2DosGameInstance::DifficultySelection() const{return Runtime?Runtime->DifficultyIndex:0;}

bool UFd2DosGameInstance::ReturnToTitle()
{
    if(!Runtime || !Runtime->bReady) return false;
    auto& R=*Runtime;
    bRulesPaused=false;
    R.Error.Empty();
    R.ResetInput();
    R.SourceWork.Empty();
    R.ResetExternalReceipts();
    R.Confirmation=EConfirm::None;
    R.Notice.Empty();
    R.NoticeUntil=0.;
    R.SourceMovementFrameReady=false;
    R.Town.Close();
    R.TitleCaller.Reset();
    R.TitleCallerFrameVisible=false;
    if(!R.Story.Initialize(R.Assets.Data(),R.Game,R.Error)) { R.Surface=ESurface::Error; return false; }
    R.SyncSourceAudioHost();
    if(!R.Story.SetSourceMusicEnabled(R.bMusic,R.Error)) { R.Surface=ESurface::Error; return false; }
    if(!R.RequestSourceMusic(18,0,R.Time,R.Error)) { R.Surface=ESurface::Error; return false; }
    R.RefreshTitleAvailability();
    return R.BeginTitle(R.Time);
}

FString UFd2DosGameInstance::StartCampaign(const FString& Mode)
{
    if(!Runtime || !Runtime->bReady) return TEXT("规则运行时未就绪");
    if(Mode!=TEXT("normal") && Mode!=TEXT("beginner") && Mode!=TEXT("easy")) return TEXT("未知难度");
    auto& R=*Runtime;
    // The remake owns the title presentation. Preserve the original B0 program and its state writes.
    R.TitleCaller.Reset();
    R.NewGameDifficulty=DifficultyFromName(Mode);
    auto Result=R.StartStory(0);
    R.AcceptResult(Result);
    bRulesPaused=false;
    return Result.ok?FString():FString(UTF8_TO_TCHAR(Result.message.c_str()));
}
bool UFd2DosGameInstance::CampaignReady() const
{
    return Runtime && Runtime->Surface==ESurface::Field && Runtime->StoryControlApplied &&
        !Runtime->Story.Presentation().Active && RuntimeError().IsEmpty();
}
void UFd2DosGameInstance::ConfirmCampaignDialogue()
{
    if(Runtime && Runtime->Story.Presentation().Active) HandleKey(EKeys::Enter);
}
bool UFd2DosGameInstance::HandleGridCell(int32 X,int32 Y,bool Confirm)
{
    if(!Runtime || Runtime->Surface!=ESurface::Field || Runtime->Menus.Active() || Runtime->Story.SourceEndPhaseMenuActive() ||
       Runtime->ExternalItemActive() || Runtime->ExternalProgressionActive() ||
       Runtime->Story.Presentation().Active || Runtime->Game.HasPendingAction())return false;
    auto& R=*Runtime;
    const auto* Map=R.Game.CurrentMap();
    if(!Map || !Map->Contains({X,Y}))return false;
    R.Cursor={X,Y};R.FollowCursor();R.bDirty=true;
    if(Confirm)HandleKey(EKeys::Enter);
    return true;
}

bool UFd2DosGameInstance::HandlePresentationChoice(int32 Index,bool Confirm)
{
    if(!Runtime)return false;
    if(Runtime->Story.SourceEndPhaseMenuActive())
    {
        if(Index!=0 && Index!=1)return false;
        Runtime->Story.HandleSourceEndPhasePointer(FIntPoint(Index==0?240:272,176),Confirm,false,Runtime->Time);
        Runtime->bDirty=true;
        return true;
    }
    const bool bOk=Runtime->Menus.HandlePresentationChoice(Index,Confirm);
    if(!Runtime->Menus.Active())Runtime->UnpinMenuSaveSlots();
    return bOk;
}

bool UFd2DosGameInstance::OriginalBattleVisible() const
{return Runtime && (Runtime->Battle.Visible()||(bExternalPresentation&&(Runtime->Special.BladeVisible()||Runtime->Special.SummonVisible())));}
int32 UFd2DosGameInstance::OriginalFieldCastSpell() const
{
    return Runtime&&Runtime->FieldEffects.Active()&&Runtime->Game.State().pending.command==fd2::CommandKind::Cast?
        Runtime->Game.State().pending.sourceId:-1;
}

bool UFd2DosGameInstance::OriginalTeleportActive()const
{return Runtime&&Runtime->FieldEffects.TeleportActive();}
TSharedRef<FJsonObject> UFd2DosGameInstance::OriginalTeleportState()const
{return Runtime?Runtime->FieldEffects.Diagnostics():MakeShared<FJsonObject>();}
bool UFd2DosGameInstance::EnableTeleportPresentation()
{return Runtime&&Runtime->FieldEffects.EnableExternalTeleport();}
bool UFd2DosGameInstance::ReleaseTeleportPresentation(bool Departure,bool Arrival,bool Complete)
{return Runtime&&Runtime->FieldEffects.ReleaseExternalTeleport(Departure,Arrival,Complete);}

bool UFd2DosGameInstance::OriginalTownVisible() const
{return Runtime && Runtime->Surface==ESurface::Town && Runtime->Town.Active();}
TSharedPtr<FJsonObject> UFd2DosGameInstance::OriginalTownState() const
{return Runtime?Runtime->Town.StateJson():nullptr;}
bool UFd2DosGameInstance::OriginalStoryBackgroundScrollWait(int32& OutMapId, int32& OutScrollSpeed, float& OutFadeToBlack) const
{
    if(!Runtime || !Runtime->bReady || Runtime->Surface!=ESurface::Field) return false;
    const auto& Story = Runtime->Story;
    const auto& V = Story.Presentation();
    if(!V.Active || V.Faulted || V.DialogVisible || V.TextPrinting || V.AwaitingConfirmation || V.AwaitingSourceChoice)
        return false;
    if(!Story.SourceStoryWaitActive() || V.BackgroundScrollSpeed < 2)
        return false;
    OutMapId = V.CurrentMap;
    OutScrollSpeed = V.BackgroundScrollSpeed;
    OutFadeToBlack = V.FadeToBlack;
    return true;
}

TSharedRef<FJsonObject> UFd2DosGameInstance::OriginalPoisonReceipt()const
{return Runtime?Runtime->PoisonReceipt.Diagnostics():MakeShared<FJsonObject>();}
bool UFd2DosGameInstance::AcknowledgePoisonPresentation(uint64 Serial,FString& Error)
{return Runtime&&Runtime->PoisonReceipt.Acknowledge(Serial,Error);}
TSharedRef<FJsonObject> UFd2DosGameInstance::OriginalItemReceipt()const
{return Runtime?Runtime->ItemReceiptDiagnostics():MakeShared<FJsonObject>();}
bool UFd2DosGameInstance::AcknowledgeItemPresentation(uint64 Serial,FString& Error)
{return Runtime&&Runtime->AcknowledgeItemReceipt(Serial,Error);}
TSharedRef<FJsonObject> UFd2DosGameInstance::OriginalProgressionReceipt()const
{return Runtime?Runtime->ProgressionReceiptDiagnostics():MakeShared<FJsonObject>();}
bool UFd2DosGameInstance::AcknowledgeProgressionPresentation(uint64 Serial,FString& Error)
{return Runtime&&Runtime->AcknowledgeProgressionReceipt(Serial,Error);}

bool UFd2DosGameInstance::Tick(float DeltaSeconds)
{
    if(!Runtime) return false; auto& R=*Runtime;
    R.ExternalPoison=bExternalPresentation&&WantsExternalPoisonPresentation();
    R.ExternalItem=bExternalPresentation&&WantsExternalItemPresentation();
    R.ExternalProgression=bExternalPresentation&&WantsExternalProgressionPresentation();
    if(bRulesPaused||R.PoisonReceipt.Active()||R.ExternalItemActive()||R.ExternalProgressionActive()) return true;
    if(!R.Game.HasPendingAction() && !R.Battle.Visible() && (!R.ExternalProgression || !R.SyncOrCheckProgression(false)))
        R.EnsureExternalBaselinesSeeded();
    if(bExternalPresentation && !FilterExternalRuleDelta(DeltaSeconds))return true;
    if(R.DifficultyOpen){Render();Upload();R.bDirty=false;CompleteCapture();TickSmokeProbe();return true;}
    const double Old=R.Time; R.Time+=DeltaSeconds;
    R.TitleCallerFrameVisible=false;
    R.SyncSourceAudioHost();
    double StoryFrameBudget=DeltaSeconds;
    // Confirm may finish D between ticks. Consume its source RET before the
    // idle clock sync or ordinary Pump can erase the caller's return time.
    if(R.bReady && R.Surface==ESurface::Field && R.Story.SourcePhaseContinuationReady())
        R.ContinueReturnedSourcePhase(false,&StoryFrameBudget);
    if(R.PoisonReceipt.Active()||R.ExternalItemActive()||R.ExternalProgressionActive())return true;
    if(!R.Story.Presentation().Active || R.Story.Presentation().AwaitingCinematicBattle) R.Story.Advance(0.,R.Time);
    if(Audio) Audio->Tick(R.Time);
    if(R.Menus.Active()) { R.Menus.Advance(DeltaSeconds);R.bDirty=true; }
    R.ConsumeMenuRequests();
    if(!R.Menus.Active() && R.bMenuSaveSlotsPinned) R.UnpinMenuSaveSlots();
    if(R.bMarchRequested)
    {
        R.bMarchRequested=false;
        const auto Result=R.Story.SourceRuntime() ? R.Story.SourceRuntime()->BeginMarch(R.Cursor) : fd2::CommandResult{false,"March requires the source campaign"};
        R.AcceptResult(Result);R.ResetInput();
    }
    if(Audio)Audio->SetEffectsEnabled(R.bSound);
    auto ConsumeStoryMusic=[&](){R.ConsumeSourceMusic(Audio,this);};
    ConsumeStoryMusic();
    auto ConsumeStorySound=[&](){R.ConsumeSourceSound(Audio,this);};
    ConsumeStorySound();
    if(R.Surface==ESurface::GameOver)
    {
        FString Why;if(!R.GameOver.Advance(DeltaSeconds,Why))R.Error=Why;
        ConsumeStoryMusic();R.bDirty=true;
        if(R.GameOver.Finished())
        {
            R.GameOver.Render(R.Canvas);
            // The original1CFDC begins at205A4's exact return time, including
            // any remaining portion of the current engine frame.
            R.BeginTitle(R.GameOver.SourceSeconds());
        }
    }
    if(R.bExitRequested) { UKismetSystemLibrary::QuitGame(this,GetFirstLocalPlayerController(),EQuitPreference::Quit,true);R.bExitRequested=false; }
    if(R.Surface==ESurface::Title && R.Title.Active())
    {
        FString Why;
        if(!R.Title.Advance(FMath::Max(0.,R.Time-R.Title.SourceSeconds()),Why))
        {R.Error=Why;R.Surface=ESurface::Error;}
        for(const auto& Cue:R.Title.DrainSounds())if(Audio && R.SourceSoundAllowed())
            Audio->PlaySourceEffect(this,Cue.Bank,Cue.Sub,Cue.Loops,Cue.Channel);
        R.TitleIndex=R.Title.Choice();R.TitleCount=R.Title.Available();R.bDirty=true;
    }
    if(R.Surface==ESurface::Title && R.Title.Finished() && !R.TitleReturnApplied)
    {
        R.TitleReturnApplied=true;R.Title.Render(R.Canvas);
        if(!R.BeginTitleCaller())R.Surface=ESurface::Error;
    }
    if(R.TitleCaller.Active())
    {
        auto Music=[&](){ConsumeStoryMusic();};
        Music();R.TitleCallerFrameVisible=true;
        //Each host transaction consumes zero emulated time. Its continuation
        //can use only the remaining portion of this engine frame.
        for(int32 Boundary=0;Boundary<4 && R.TitleCaller.Active() && R.Error.IsEmpty();++Boundary)
        {
            if(R.TitleCaller.SlotsActive())break;
            if(!R.TitleCaller.Advance(FMath::Max(0.,R.Time-R.TitleCaller.SourceSeconds()),R.Error))break;
            Music();
            if(R.TitleCaller.WaitingForNewGame())
            {
                const double ReturnedAt=R.TitleCaller.SourceSeconds();
                R.TitleCaller.CompleteNewGame();R.TitleCaller.Render(R.Canvas);
                const auto Started=R.StartStory(0,ReturnedAt);
                if(!Started){R.Error=UTF8_TO_TCHAR(Started.message.c_str());break;}
                R.Story.Advance(FMath::Max(0.,R.Time-ReturnedAt),R.Time);
                const auto& Story=R.Story.Presentation();
                ConsumeStoryMusic();
                ConsumeStorySound();
                if(Story.Faulted)R.Error=Story.Error;
                R.ApplySourceCompletion();R.TitleCallerFrameVisible=false;break;
            }
            if(R.TitleCaller.WaitingForLoad())
            {
                const auto Loaded=R.Load(-1,true);
                if(!Loaded){R.Error=UTF8_TO_TCHAR(Loaded.message.c_str());break;}
                R.Field.ClearAppliedPaletteCycle();
                if(!R.TitleCaller.ResumeLoadedField(R.Surface==ESurface::Field,R.Error))break;
                Music();
                if(R.Surface==ESurface::Town){R.TitleCallerFrameVisible=false;break;}
                continue;
            }
            break;
        }
        Music();
        if(!R.Error.IsEmpty()){R.TitleCaller.Reset();R.TitleCallerFrameVisible=false;R.Surface=ESurface::Error;}
        //Draw the last original frame once. RegularField must not insert an
        //extraF636/F3F4 or reuse the fullDelta at this same caller boundary.
        Render();Upload();R.bDirty=false;CompleteCapture();TickSmokeProbe();return true;
    }
    R.ApplySourceCompletion();
    if(R.bReady && R.Surface==ESurface::Field)R.BeginPendingSourceMovement();
    if(R.bReady && R.Surface==ESurface::Field && R.Story.Presentation().Active &&
       !R.Story.Presentation().AwaitingSourceBattle && !R.Story.Presentation().AwaitingCinematicBattle)
    {
        R.Story.Advance(StoryFrameBudget,R.Time); const auto& Story=R.Story.Presentation();
        ConsumeStoryMusic();
        ConsumeStorySound();
        if(Story.Faulted) R.Error=Story.Error;
        R.ApplySourceCompletion();
        R.bDirty=true;
    }
    else if(R.bReady && R.Surface==ESurface::Field)
    {
        if(R.PendingSourceBattleResume)
        {
            if(R.ExternalProgressionActive())return true;
            if(R.ExternalProgression && R.SyncOrCheckProgression(false))
            {
                if(!R.OwnerCanPresentProgression || R.OwnerCanPresentProgression())
                {
                    R.SyncOrCheckProgression(true);
                    R.bDirty=true;
                }
                return true;
            }
            R.PendingSourceBattleResume=false;
            if(R.Story.Presentation().AwaitingSourceBattle)
            {
                FString Error;if(!R.Story.ResumeSourceBattle(Error))R.Error=Error;
                R.bDirty=true;
            }
            return true;
        }
        R.PumpSourceWork();
        if(R.PoisonReceipt.Active()||R.ExternalItemActive()||R.ExternalProgressionActive())return true;
        const bool bHoldProgression=R.ExternalProgression && R.SyncOrCheckProgression(false);
        if(!bHoldProgression && !R.Story.Presentation().Active && R.SourceWork.IsEmpty() && !R.Game.HasPendingAction() && !R.Battle.Visible() && R.Game.State().phase==fd2::Camp::Friend)
            if(auto* Context=R.Story.SourceRuntime(); Context && Context->State().march)
            { const auto Result=Context->StepMarch();if(!Result)R.Error=UTF8_TO_TCHAR(Result.message.c_str()); }
        R.BeginPendingSourceMovement();
        const bool HasCinematic=R.Story.SourceRuntime() && R.Story.SourceRuntime()->State().cinematicBattle.has_value();
        bool SourceBattleFinished=false;
        auto DrainCoreEvents=[&](bool& bOutSilentOnly,bool& bOutPhaseOrOutcome)
        {
            bOutSilentOnly=true;
            bOutPhaseOrOutcome=false;
            bool bAnyEvent=false;
            for(const auto& Event:R.Game.DrainEvents())
            {
                bAnyEvent=true;
                if(Event.kind==fd2::EventKind::ExperienceReceived){
                    R.ExperienceNotice=Event.detail==fd2::EasyExperiencePillId?
                        FString::Printf(TEXT("经验丸：经验 +%lld"),static_cast<long long>(Event.value)):
                        FString::Printf(TEXT("经验 +%lld  （%s模式 ×%d）"),static_cast<long long>(Event.value),DifficultyLabel(R.Game.State().difficulty),R.Game.IsEasy()?fd2::EasyMultiplier:fd2::BeginnerExperienceMultiplier);R.ExperienceNoticeUntil=R.Time+3.5;
                }
                R.RecentEvents.Add(Event); if(R.RecentEvents.Num()>64) R.RecentEvents.RemoveAt(0);
                if(Event.kind==fd2::EventKind::SourceBattleComplete) SourceBattleFinished=true;
                if(Event.kind==fd2::EventKind::SpellCleanupRequested)
                {
                    R.Story.SyncFieldPresentation(FIntPoint(R.CameraX/24,R.CameraY/24),FIntPoint(R.Cursor.x,R.Cursor.y));
                    FString Why;if(!R.Story.BeginSpellCleanup(Why))R.Error=Why;
                    R.StoryControlApplied=false;
                }
                if(Event.kind==fd2::EventKind::ItemCleanupRequested)
                {
                    R.Story.SyncFieldPresentation(FIntPoint(R.CameraX/24,R.CameraY/24),FIntPoint(R.Cursor.x,R.Cursor.y));
                    FString Why;if(!R.Story.BeginItemCleanup(Why))R.Error=Why;
                    R.StoryControlApplied=false;
                }
                if(Event.kind==fd2::EventKind::PhysicalCleanupRequested)
                {
                    R.Story.SyncFieldPresentation(FIntPoint(R.CameraX/24,R.CameraY/24),FIntPoint(R.Cursor.x,R.Cursor.y));
                    FString Why;if(!R.Story.BeginPhysicalCleanup(Why))R.Error=Why;
                    R.StoryControlApplied=false;
                }
                if(Event.kind==fd2::EventKind::AiSubactionComplete)
                {
                    if(auto* Context=R.Story.SourceRuntime())
                    { const auto Result=Context->ContinueAiActor(Event.actor);if(!Result)R.Error=UTF8_TO_TCHAR(Result.message.c_str()); }
                    else R.Error=TEXT("Original AI continuation has no source context");
                }
                if(Event.kind==fd2::EventKind::ActionComplete)
                {
                    if(auto* Context=R.Story.SourceRuntime())
                    { const auto Result=Context->CompleteAiAction(Event.actor);if(!Result)R.Error=UTF8_TO_TCHAR(Result.message.c_str()); }
                    const bool RegisterCell=R.PlayerCancelRegisteredActor!=Event.actor;
                    if(!RegisterCell)R.PlayerCancelRegisteredActor={};
                    R.QueueSourceAction(Event.actor.value,Event.cell,true,RegisterCell);
                }
                if(Event.kind==fd2::EventKind::MarchArrived)
                {
                    R.SourceWork.Add({ESourceWork::PendingEvent,Event.actor.value,{}});
                    R.SourceWork.Add({ESourceWork::MarchActorEnd,Event.actor.value,{}});
                }
                if(Event.kind==fd2::EventKind::AiBoundary) R.QueueSourceAction(Event.actor.value,Event.cell,false);
                if(Event.kind==fd2::EventKind::TreasureCheck)
                {
                    if(auto* Context=R.Story.SourceRuntime())
                    { const auto Result=Context->BeginTreasure(Event.actor); R.TreasureIndex=0; if(!Result) R.Error=UTF8_TO_TCHAR(Result.message.c_str()); }
                    else R.Error=TEXT("Source treasure caller has no campaign context");
                }
                if(Event.kind==fd2::EventKind::ChapterComplete && !R.Story.IsCampaignBound()) R.Message(TEXT("劇情尚未接通"));
                if(Event.kind==fd2::EventKind::BattleDefeat)
                {R.BeginSourceGameOver();ConsumeStoryMusic();}

                if(Event.kind==fd2::EventKind::PhaseChanged ||
                   Event.kind==fd2::EventKind::ChapterComplete ||
                   Event.kind==fd2::EventKind::BattleDefeat ||
                   Event.kind==fd2::EventKind::StoryTrigger ||
                   Event.kind==fd2::EventKind::Spawned ||
                   Event.kind==fd2::EventKind::Teleported ||
                   Event.kind==fd2::EventKind::TreasureCheck)
                {
                    bOutPhaseOrOutcome=true;
                    bOutSilentOnly=false;
                }
                else if(Event.kind!=fd2::EventKind::AiBoundary &&
                        Event.kind!=fd2::EventKind::ActionBegan &&
                        Event.kind!=fd2::EventKind::Rested &&
                        Event.kind!=fd2::EventKind::ActionComplete)
                {
                    bOutSilentOnly=false;
                }
                R.bDirty=true;
            }
            if(!bAnyEvent)bOutSilentOnly=false;
        };
        if(R.Game.HasPendingAction() || R.Battle.Visible() || HasCinematic)
        {
            bool FieldRoute=R.FieldEffects.Active(),PhysicalRoute=R.FieldPhysical.Active(),SpecialRoute=R.Special.Active(),BeganField=false,BeganPhysical=false,BeganSpecial=false;
            if(!FieldRoute && !PhysicalRoute && !SpecialRoute && !R.Battle.Visible() && !HasCinematic && R.Game.HasPendingAction() && R.Story.SourceRuntime())
            {
                const auto& Pending=R.Game.State().pending;
                const bool Begin=Pending.steps[Pending.cursor].kind==fd2::StepKind::Begin;
                if(Begin && Pending.command==fd2::CommandKind::Item)FieldRoute=true;
                else if(Begin && Pending.command==fd2::CommandKind::Cast)
                {
                    fd2::SourceSpellRoute Route;const auto Result=R.Story.SourceRuntime()->PendingSpellRoute(Route);
                    if(!Result)R.Error=UTF8_TO_TCHAR(Result.message.c_str());else {FieldRoute=Route==fd2::SourceSpellRoute::Field;SpecialRoute=!FieldRoute&&FFd2DosSpecial::Accepts(Pending);}
                }
                else if(Begin && Pending.command==fd2::CommandKind::Attack)
                {
                    fd2::SourcePhysicalRoute Route;const auto Result=R.Story.SourceRuntime()->PendingPhysicalRoute(Route);
                    if(!Result)R.Error=UTF8_TO_TCHAR(Result.message.c_str());else PhysicalRoute=Route==fd2::SourcePhysicalRoute::Field;
                }
                if(FieldRoute && R.Error.IsEmpty())
                {
                    const auto* Actor=R.Game.FindUnit(Pending.actor);
                    BeganField=R.BeginSourceFieldEffect(Pending.command==fd2::CommandKind::Item?fd2::FieldEffectCaller::Item:
                        Actor && Actor->camp==fd2::Camp::Friend?fd2::FieldEffectCaller::PlayerSpell:fd2::FieldEffectCaller::AiSpell);
                    R.bDirty=true;
                }
                if(PhysicalRoute && R.Error.IsEmpty()){BeganPhysical=R.BeginSourceFieldPhysical();R.bDirty=true;}
                if(SpecialRoute && R.Error.IsEmpty()){BeganSpecial=R.BeginSourceSpecial(bExternalPresentation);R.bDirty=true;}
            }
            if(SpecialRoute)
            {
                if(!BeganSpecial && R.Error.IsEmpty() && R.Special.Active())R.Special.Advance(DeltaSeconds);
                if(!R.Special.Error().IsEmpty())R.Error=R.Special.Error();
                for(const auto& Cue:R.Special.DrainAudio())if(Audio)Audio->PlaySourceEffect(this,Cue.Chunk,Cue.Stop?-1:Cue.Sub,Cue.LoopCount,Cue.Channel);
                if(!R.Special.Active())R.Field.ClearAppliedPaletteCycle();
                R.bDirty=true;
            }
            else if(PhysicalRoute)
            {
                if(!BeganPhysical && R.Error.IsEmpty() && R.FieldPhysical.Active())R.FieldPhysical.Advance(DeltaSeconds);
                if(!R.FieldPhysical.Error().IsEmpty())R.Error=R.FieldPhysical.Error();
                for(const auto& Cue:R.FieldPhysical.DrainAudio())if(Audio)Audio->PlaySourceEffect(this,Cue.Chunk,Cue.Stop?-1:Cue.Sub,Cue.LoopCount,Cue.Channel);
                if(!R.FieldPhysical.Active())R.Field.ClearAppliedPaletteCycle();
                R.bDirty=true;
            }
            else if(FieldRoute)
            {
                if(!BeganField && R.Error.IsEmpty() && R.FieldEffects.Active())R.FieldEffects.Advance(DeltaSeconds);
                if(!R.FieldEffects.Error().IsEmpty())R.Error=R.FieldEffects.Error();
                for(const auto& Cue:R.FieldEffects.DrainAudio())if(Audio)Audio->PlaySourceEffect(this,Cue.Chunk,Cue.Stop?-1:Cue.Sub,Cue.LoopCount,Cue.Channel);
                R.bDirty=true;
            }
            else if(R.Error.IsEmpty())
            {
                R.Battle.SetSourceState(R.Story.SourceState());
                if(R.Battle.Advance(R.Game,R.Assets,R.Story.SourceRuntime(),DeltaSeconds,R.bAnimation))R.bDirty=true;
            }
            if(R.Battle.PaletteWriteRevision()!=R.BattlePaletteWriteRevision)
            {R.BattlePaletteWriteRevision=R.Battle.PaletteWriteRevision();R.Field.ClearAppliedPaletteCycle();}
            for(const auto& Cue:R.Battle.DrainAudio()) if(Audio) Audio->PlaySourceEffectKey(this,Cue);
            for(const auto& Cue:R.Battle.DrainSourceAudio()) if(Audio)
                Audio->PlaySourceEffect(this,Cue.Chunk,Cue.Stop?-1:Cue.Sub,Cue.LoopCount,Cue.Channel);
            if(!R.Battle.Error().IsEmpty()) R.Message(R.Battle.Error());
            if(R.Battle.CinematicFinished())
            {
                // 2F23E must continue from the exact indexed last battle frame.
                R.Battle.Render(R.Game,R.Assets,R.Canvas,[&R](const fd2::Unit& Unit,FIntPoint Origin){R.UnitHud(Unit,Origin);});
                FString Why;if(!R.Story.ResumeCinematicBattle(R.Canvas,Why))R.Error=Why;
                R.Battle.Reset();R.bDirty=true;
            }
        }
        else if(!(R.ExternalProgression && R.SyncOrCheckProgression(false)) && !R.Story.Presentation().Active && R.SourceWork.IsEmpty() && R.Error.IsEmpty() &&
                R.Game.State().phase!=fd2::Camp::Friend && R.Game.State().outcome==fd2::BattleOutcome::Ongoing)
        {
            R.AiClock+=DeltaSeconds;
            if(R.AiClock>=0.25)
            {
                // Original DOS 1AF53/1B002 scans non-acting slots (wrong camp, dead,
                // already acted, pass-0 non-casters) and stationary no-move Wait units
                // at native CPU speed rather than sleeping 0.25s per skipped slot.
                // Preserve the exact StepAi -> DrainEvents -> QueueSourceAction ->
                // PumpSourceWork -> BeginPendingSourceMovement sequence while draining
                // silent slots inside a bounded per-tick budget.
                constexpr int32 MaxSilentAiSlotsPerTick=128;
                bool bActiveUnitStarted=false;
                for(int32 AiStep=0;AiStep<MaxSilentAiSlotsPerTick;++AiStep)
                {
                    if((R.ExternalProgression && R.SyncOrCheckProgression(false)) ||
                       R.Story.Presentation().Active || !R.SourceWork.IsEmpty() || !R.Error.IsEmpty() ||
                       R.Game.HasPendingAction() || R.Battle.Visible() ||
                       R.PoisonReceipt.Active() || R.ExternalItemActive() || R.ExternalProgressionActive() ||
                       R.Game.State().phase==fd2::Camp::Friend ||
                       R.Game.State().sourcePhaseStage!=fd2::SourcePhaseStage::None ||
                       R.Game.State().outcome!=fd2::BattleOutcome::Ongoing)
                    {
                        break;
                    }

                    const auto Result=R.Story.SourceRuntime() ? R.Story.SourceRuntime()->StepAi() : R.Game.StepAi();
                    if(!Result)
                    {
                        const FString FailureMsg=UTF8_TO_TCHAR(Result.message.c_str());
                        const FString FailureKey=FString::Printf(TEXT("T%dP%dC%zu:%s"),R.Game.State().turn,int32(R.Game.State().phase),R.Game.State().sourceAiSlotCursor,*FailureMsg);
                        if(FailureKey!=R.LastLoggedStepAiFailure)
                        {
                            R.LastLoggedStepAiFailure=FailureKey;
                            UE_LOG(LogTemp,Error,TEXT("Fd2StepAiFailed: %s"),*FailureKey);
                        }
                        R.Message(FailureMsg);
                        R.bDirty=true;
                        bActiveUnitStarted=true;
                        break;
                    }
                    R.LastLoggedStepAiFailure.Empty();
                    R.bDirty=true;

                    bool bSawSilentOnly=false,bSawPhaseOrOutcome=false;
                    DrainCoreEvents(bSawSilentOnly,bSawPhaseOrOutcome);

                    R.BeginPendingSourceMovement();
                    if(R.Story.Presentation().Active || !R.Error.IsEmpty())
                    {
                        bActiveUnitStarted=true;
                        break;
                    }

                    bool bStationaryWait=false;
                    if(!bSawPhaseOrOutcome && R.Game.HasPendingAction() &&
                       R.Game.State().pending.command==fd2::CommandKind::Wait &&
                       R.Game.State().pending.center==R.Game.State().pending.destination &&
                       !R.Battle.Visible())
                    {
                        bStationaryWait=true;
                        for(int32 WGuard=0;WGuard<4 && R.Game.HasPendingAction() && R.Error.IsEmpty();++WGuard)
                        {
                            R.Battle.SetSourceState(R.Story.SourceState());
                            R.Battle.Advance(R.Game,R.Assets,R.Story.SourceRuntime(),0.0,R.bAnimation);
                            if(!R.Battle.Error().IsEmpty()){R.Message(R.Battle.Error());bStationaryWait=false;break;}
                            bool bStepSilent=false,bStepPhase=false;
                            DrainCoreEvents(bStepSilent,bStepPhase);
                            if(bStepPhase){bSawPhaseOrOutcome=true;bStationaryWait=false;break;}
                            if(!bStepSilent){bStationaryWait=false;break;}
                            if(R.Story.Presentation().Active || R.Battle.Visible() ||
                               (R.Game.HasPendingAction() && R.Game.State().pending.command!=fd2::CommandKind::Wait))
                            {
                                bStationaryWait=false;
                                break;
                            }
                        }
                    }

                    if(!R.SourceWork.IsEmpty() && !R.Story.Presentation().Active && R.Error.IsEmpty() &&
                       !bSawPhaseOrOutcome && R.Game.State().sourcePhaseStage==fd2::SourcePhaseStage::None)
                    {
                        R.PumpSourceWork();
                    }

                    if(bSawPhaseOrOutcome ||
                       R.Story.Presentation().Active || !R.SourceWork.IsEmpty() || !R.Error.IsEmpty() ||
                       R.Game.HasPendingAction() || R.Battle.Visible() ||
                       R.PoisonReceipt.Active() || R.ExternalItemActive() || R.ExternalProgressionActive() ||
                       R.Game.State().phase==fd2::Camp::Friend ||
                       R.Game.State().sourcePhaseStage!=fd2::SourcePhaseStage::None ||
                       R.Game.State().outcome!=fd2::BattleOutcome::Ongoing)
                    {
                        bActiveUnitStarted=true;
                        break;
                    }

                    if(!bSawSilentOnly && !bStationaryWait)
                    {
                        bActiveUnitStarted=true;
                        break;
                    }
                }
                R.AiClock=bActiveUnitStarted ? 0.0 : 0.25;
            }
        }
        {
            bool bTailSilent=false,bTailPhase=false;
            DrainCoreEvents(bTailSilent,bTailPhase);
        }
        R.BeginPendingSourceMovement();
        if(SourceBattleFinished && !R.Game.HasPendingAction() && !R.Battle.Visible() && R.Story.Presentation().AwaitingSourceBattle)
        {
            if(R.ExternalProgression && R.SyncOrCheckProgression(false))
            {
                R.PendingSourceBattleResume=true;
                R.bDirty=true;
            }
            else
            {
                FString Error;if(!R.Story.ResumeSourceBattle(Error))R.Error=Error;
                R.bDirty=true;
            }
        }
        //17A53 phase music is emitted by the source caller at its own boundaries.
        if(static_cast<int64>(Old*(1193182.0/65536.0))!=static_cast<int64>(R.Time*(1193182.0/65536.0))) R.bDirty=true;
    }
    else if(R.bReady && R.Surface==ESurface::Town)
    {
        const auto TownRevision=R.Town.PresentationRevision();R.Town.Advance(DeltaSeconds);
        if(!R.Town.LastError().IsEmpty())R.Error=R.Town.LastError();
        if(R.Town.PresentationRevision()!=TownRevision)R.bDirty=true;
        FFd2TownRequest Request;
        while(R.Town.DrainRequest(Request))
        {
            fd2::CommandResult Result{true,{}};
            switch(Request.Kind)
            {
            case EFd2TownRequest::Save:
                R.Cue(TEXT("save_write"));Result=R.Save(false,Request.Value);if(Result)R.Cue(TEXT("save_done"));else R.Cue(TEXT("error")); R.Town.CompleteExternalRequest(Result.ok,UTF8_TO_TCHAR(Result.message.c_str())); break;
            case EFd2TownRequest::Load:
                Result=R.Load(Request.Value);R.Cue(Result?TEXT("load_done"):TEXT("error")); R.Town.CompleteExternalRequest(Result.ok,UTF8_TO_TCHAR(Result.message.c_str())); break;
            case EFd2TownRequest::ContinueIntro:Result=R.LeaveTown(); break;
            case EFd2TownRequest::ExitGame:
                UKismetSystemLibrary::QuitGame(this,GetFirstLocalPlayerController(),EQuitPreference::Quit,true); break;
            default:break;
            }
            if(!Result && Request.Kind!=EFd2TownRequest::Save && Request.Kind!=EFd2TownRequest::Load)
                R.Error=UTF8_TO_TCHAR(Result.message.c_str());
        }
    }
    // Complete17A53's D/poison/C/countdown/music continuation in the
    // same source frame; do not insert a host-frame wait after the phase card.
    if(R.bReady && R.Surface==ESurface::Field)R.ContinueReturnedSourcePhase();
    //A source host can publish its stop before faulting while PumpSourceWork
    //or a battle continuation runs. Deliver that revision in this same tick.
    ConsumeStorySound();ConsumeStoryMusic();
    if((R.Surface==ESurface::Town || R.Confirmation!=EConfirm::None) && static_cast<int64>(Old*18.2065)!=static_cast<int64>(R.Time*18.2065)) R.bDirty=true;
    if(Old<R.NoticeUntil && R.Time>=R.NoticeUntil) R.bDirty=true;
    if(!R.Error.IsEmpty() && R.Error!=R.LastLoggedError)
    {
        R.LastLoggedError=R.Error;
        UE_LOG(LogTemp,Error,TEXT("Fd2RuntimeError: %s"),*R.Error);
    }
    if(R.bDirty) { Render(); Upload(); R.bDirty=false; }
    CompleteCapture();
    TickSmokeProbe();
    return true;
}

void UFd2DosGameInstance::TickSmokeProbe()
{
#if !UE_BUILD_SHIPPING
    if(!Runtime || Runtime->SmokeOutput.IsEmpty())return;auto& R=*Runtime;
    auto Parse=[](const FString& Text)
    {TSharedPtr<FJsonObject> O;FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text),O);return O;};
    auto Finish=[&](bool Ok,const FString& Error)
    {
        R.SmokeReport->SetBoolField(TEXT("ok"),Ok);R.SmokeReport->SetStringField(TEXT("error"),Error);
        R.SmokeReport->SetNumberField(TEXT("pid"),FPlatformProcess::GetCurrentProcessId());
        R.SmokeReport->SetStringField(TEXT("executable"),FPlatformProcess::ExecutablePath());
        R.SmokeReport->SetStringField(TEXT("content_directory"),FPaths::ConvertRelativePathToFull(FPaths::ProjectContentDir()));
        R.SmokeReport->SetObjectField(TEXT("final_state"),Parse(GetDiagnosticsJson()));
        R.SmokeReport->SetStringField(TEXT("smoke_mode"),R.SmokeMode);
        R.SmokeReport->SetNumberField(TEXT("actor"),R.SmokeActor);
        R.SmokeReport->SetStringField(TEXT("saved_directory"),FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir()));
        R.SmokeReport->SetStringField(TEXT("checkpoint_path"),FPaths::ConvertRelativePathToFull(R.SavePath()));
        FFileHelper::SaveStringToFile(JsonString(R.SmokeReport),*(R.SmokeOutput/TEXT("report.json")));
        R.SmokeOutput.Empty();FPlatformMisc::RequestExit(false);
    };
    if(!R.SmokeMode.IsEmpty())
    {
        // Development packaged QA uses the ordinary game input/command owner.
        // It never advances source clocks, manufactures a campaign, or edits a unit.
        if(GIsEditor){Finish(false,TEXT("Packaged smoke modes are unavailable in the Editor"));return;}
        if(!RuntimeError().IsEmpty()){Finish(false,RuntimeError());return;}
        if(R.Time>300. || IFileManager::Get().FileExists(*(R.SmokeOutput/TEXT("abort"))))
        {Finish(false,TEXT("Packaged smoke timed out or received its local abort request"));return;}
        const bool NewGame=R.SmokeMode==TEXT("new");
        const bool ActSave=R.SmokeMode==TEXT("checkpoint-act-save");
        const bool Visual=R.SmokeMode==TEXT("checkpoint-visual");
        const bool Repair=R.SmokeMode==TEXT("checkpoint-repair");
        const bool MenuRepair=R.SmokeMode==TEXT("checkpoint-menu");
        const bool TownRepair=R.SmokeMode==TEXT("checkpoint-town");
        const bool UiRepair=R.SmokeMode==TEXT("checkpoint-ui");
        const bool RunningCheck=R.SmokeMode==TEXT("checkpoint-running");
        const bool PillCheck=R.SmokeMode==TEXT("checkpoint-pill") || RunningCheck;
        const bool ChapterRepair=R.SmokeMode==TEXT("checkpoint-chapter");
        auto Stage=[&](int32 Next)
        {
            R.SmokeStage=Next;R.SmokeReport->SetNumberField(TEXT("stage"),Next);
            R.SmokeReport->SetNumberField(TEXT("source_host_seconds"),R.Time);
            FFileHelper::SaveStringToFile(JsonString(R.SmokeReport),*(R.SmokeOutput/TEXT("progress.json")));
        };
        auto Command=[&](const FString& Json,const TCHAR* Name)
        {
            const auto Result=Parse(SubmitCommandJson(Json));
            if(Result)R.SmokeReport->SetObjectField(Name,Result);
            if(!Result || !Result->GetBoolField(TEXT("ok")))
            {Finish(false,FString(TEXT("Packaged source command rejected: "))+Name);return false;}
            return true;
        };
        auto Capture=[&](const TCHAR* Name,int32 Next)
        {
            const auto Result=Parse(RequestCapture(R.SmokeOutput/(FString(Name)+TEXT(".png"))));
            if(!Result || !Result->GetBoolField(TEXT("ok")))
            {Finish(false,FString(TEXT("Packaged capture could not start: "))+Name);return;}
            Stage(Next);
        };
        auto CaptureReady=[&](const TCHAR* Name)
        {
            const FString Path=R.SmokeOutput/(FString(Name)+TEXT(".png"));
            const auto* State=R.Captures.Find(Path);
            if(!State || State->Pending)return false;
            R.SmokeReport->SetObjectField(FString(Name)+TEXT("_capture"),Parse(GetCaptureStateJson(Path)));
            if(State->Failed){Finish(false,State->Error);return false;}
            return true;
        };
        auto IdleField=[&]()
        {
            return R.Surface==ESurface::Field && !R.TitleCaller.Active() && !R.Story.Presentation().Active &&
                R.StoryControlApplied && !R.Game.HasPendingAction() && !R.Game.State().movePreview.active &&
                R.SourceWork.IsEmpty() && R.Game.State().sourcePhaseStage==fd2::SourcePhaseStage::None &&
                R.Menu==EMenu::None && R.Target==ETarget::None;
        };
        // Slots 3/4 contain disposable checkpoints staged by the external
        // runner. Slot 1 is the player's original chapter-six town save.
        // All transitions below use the same input/load owners as normal play.
        if(Repair && R.SmokeStage>=200)
        {
            auto Key=[&](const TCHAR* Name){return Command(FString::Printf(TEXT("{\"action\":\"key\",\"key\":\"%s\"}"),Name),TEXT("last_key"));};
            if(R.SmokeStage==200 || R.SmokeStage==216)
            {
                if(R.Surface!=ESurface::Town)return;
                const auto Town=R.Town.StateJson();
                if(Town->GetIntegerField(TEXT("source_chapter_index"))!=5 || !R.Game.IsEasy())
                {Finish(false,TEXT("Player slot 1 did not restore the original chapter-six Easy town"));return;}
                const bool Final=R.SmokeStage==216;
                R.SmokeReport->SetObjectField(Final?TEXT("restored_player_state"):TEXT("loaded_state"),Parse(GetDiagnosticsJson()));
                Capture(Final?TEXT("restored_player"):TEXT("loaded"),Final?217:201);return;
            }
            if(R.SmokeStage==201)
            {
                if(!CaptureReady(TEXT("loaded")))return;
                if(!Command(TEXT("{\"action\":\"load\",\"slot\":3}"),TEXT("shop_fixture_load")))return;
                Stage(202);return;
            }
            if(R.SmokeStage==202)
            {
                if(R.Surface!=ESurface::Town)return;
                if(R.Game.State().gold!=31214){Finish(false,TEXT("Wrong legal-purchase checkpoint"));return;}
                R.SmokeShopCore=R.Game.Serialize();
                R.SmokeReport->SetObjectField(TEXT("before_shop_state"),Parse(GetDiagnosticsJson()));
                if(!Command(TEXT("{\"action\":\"pointer\",\"x\":24,\"y\":158,\"click\":true}"),TEXT("equipment_shop_input")))return;
                Stage(203);return;
            }
            if(R.SmokeStage==203){if(!Key(TEXT("Enter")))return;R.SmokePanKeys=0;Stage(204);return;}
            if(R.SmokeStage==204)
            {
                if(R.SmokePanKeys++<19){Key(TEXT("Right"));return;}
                if(!Key(TEXT("Enter")))return;Stage(205);return;
            }
            if(R.SmokeStage==205){if(!Key(TEXT("Enter")))return;Stage(206);return;}
            if(R.SmokeStage==206){if(!Key(TEXT("Right")))return;Stage(207);return;}
            if(R.SmokeStage==207){if(!Key(TEXT("Enter")))return;Stage(208);return;}
            if(R.SmokeStage==208)
            {
                if(R.Town.StateJson()->GetIntegerField(TEXT("page"))!=12 || R.Game.Serialize()!=R.SmokeShopCore)
                {Finish(false,TEXT("Unaffordable purchase failed to preserve rules state and show its ordinary message"));return;}
                R.SmokeReport->SetBoolField(TEXT("refused_purchase_core_unchanged"),true);
                R.SmokeReport->SetObjectField(TEXT("insufficient_state"),Parse(GetDiagnosticsJson()));
                Capture(TEXT("insufficient"),209);return;
            }
            if(R.SmokeStage==209)
            {
                if(!CaptureReady(TEXT("insufficient")))return;
                for(int32 I=0;I<4;++I)if(!Key(TEXT("Escape")))return;
                Stage(210);return;
            }
            if(R.SmokeStage==210)
            {
                if(R.Town.StateJson()->GetIntegerField(TEXT("page"))!=0 || R.Game.Serialize()!=R.SmokeShopCore)
                {Finish(false,TEXT("Escape did not return to town with unchanged rules state"));return;}
                R.SmokeReport->SetObjectField(TEXT("shop_exit_state"),Parse(GetDiagnosticsJson()));
                Capture(TEXT("shop_exit"),211);return;
            }
            if(R.SmokeStage==211)
            {
                if(!CaptureReady(TEXT("shop_exit")))return;
                if(!Command(TEXT("{\"action\":\"load\",\"slot\":2}"),TEXT("chapter6_fixture_load")))return;
                Stage(212);return;
            }
            if(R.SmokeStage==212)
            {
                if(!IdleField())return;
                if(R.Game.State().chapter.value!=6 || R.Game.State().turn!=1)
                {Finish(false,TEXT("Wrong chapter-six first-turn checkpoint"));return;}
                R.SmokeReport->SetObjectField(TEXT("before_enemy_state"),Parse(GetDiagnosticsJson()));
                Capture(TEXT("before_enemy"),213);return;
            }
            if(R.SmokeStage==213)
            {
                if(!CaptureReady(TEXT("before_enemy")))return;
                if(!Command(TEXT("{\"action\":\"end_phase\"}"),TEXT("first_end_phase_input")))return;
                Stage(214);return;
            }
            if(R.SmokeStage==214)
            {
                const auto& Story=R.Story.Presentation();
                if(Story.Active && Story.AwaitingConfirmation && !Story.TextPrinting){Key(TEXT("Enter"));return;}
                if(!IdleField() || R.Game.State().turn!=2 || R.Game.State().phase!=fd2::Camp::Friend)return;
                R.SmokeReport->SetObjectField(TEXT("after_enemy_state"),Parse(GetDiagnosticsJson()));
                Capture(TEXT("after_enemy"),215);return;
            }
            if(R.SmokeStage==215)
            {
                if(!CaptureReady(TEXT("after_enemy")))return;
                if(!Command(TEXT("{\"action\":\"load\",\"slot\":0}"),TEXT("restore_user_slot1")))return;
                Stage(216);return;
            }
            if(R.SmokeStage==217){if(CaptureReady(TEXT("restored_player")))Finish(true,FString());return;}
        }
        if(MenuRepair && R.SmokeStage>=300)
        {
            auto Key=[&](const TCHAR* Name){return Command(FString::Printf(TEXT("{\"action\":\"key\",\"key\":\"%s\"}"),Name),TEXT("last_key"));};
            auto OpenEndPhase=[&]()
            {
                for(int32 Y=12;Y<184;Y+=24)for(int32 X=12;X<304;X+=24){
                    const fd2::Cell Cell{(X-4+R.CameraX)/24,(Y-4+R.CameraY)/24};
                    if(std::any_of(R.Game.State().units.begin(),R.Game.State().units.end(),[&](const fd2::Unit& U){return !U.dead&&U.cell==Cell;}))continue;
                    return Command(FString::Printf(TEXT("{\"action\":\"pointer\",\"x\":%d,\"y\":%d,\"click\":true}"),X,Y),TEXT("field_menu_input")) && Key(TEXT("Down")) && Key(TEXT("Enter"));
                }
                Finish(false,TEXT("No visible empty field cell for the ordinary command menu"));return false;
            };
            if(R.SmokeStage==300 || R.SmokeStage==313)
            {
                if(R.Surface!=ESurface::Town)return;
                if(R.Town.StateJson()->GetIntegerField(TEXT("source_chapter_index"))!=7 || !R.Game.IsEasy())
                {Finish(false,TEXT("Player slot 1 did not restore chapter-eight Easy town"));return;}
                const bool Final=R.SmokeStage==313;
                R.SmokeReport->SetObjectField(Final?TEXT("restored_player_state"):TEXT("loaded_state"),Parse(GetDiagnosticsJson()));
                Capture(Final?TEXT("restored_player"):TEXT("loaded"),Final?314:301);return;
            }
            if(R.SmokeStage==301)
            {
                if(!CaptureReady(TEXT("loaded")))return;
                if(Command(TEXT("{\"action\":\"load\",\"slot\":3}"),TEXT("chapter8_fixture_load")))Stage(302);return;
            }
            if(R.SmokeStage==302)
            {
                if(!IdleField())return;
                if(R.Game.State().chapter.value!=8 || R.Game.State().turn!=1 || R.Game.State().phase!=fd2::Camp::Friend)
                {Finish(false,TEXT("Wrong chapter-eight first-turn checkpoint"));return;}
                R.SmokeReport->SetObjectField(TEXT("before_menu_state"),Parse(GetDiagnosticsJson()));
                Capture(TEXT("before_menu"),303);return;
            }
            if(R.SmokeStage==303 || R.SmokeStage==307)
            {
                if(!CaptureReady(R.SmokeStage==303?TEXT("before_menu"):TEXT("cancelled")))return;
                const int32 Next=R.SmokeStage==303?304:308;if(OpenEndPhase())Stage(Next);return;
            }
            if(R.SmokeStage==304 || R.SmokeStage==308)
            {
                if(!R.Story.SourceEndPhaseMenuActive() || R.Story.Presentation().Primitive!=0x1709b)return;
                const bool Again=R.SmokeStage==308;
                R.SmokeReport->SetObjectField(Again?TEXT("confirmation_again_state"):TEXT("confirmation_state"),Parse(GetDiagnosticsJson()));
                Capture(Again?TEXT("confirmation_again"):TEXT("confirmation"),Again?309:305);return;
            }
            if(R.SmokeStage==305)
            {if(CaptureReady(TEXT("confirmation"))&&Key(TEXT("Escape")))Stage(306);return;}
            if(R.SmokeStage==306)
            {
                if(!IdleField())return;
                if(R.Game.State().turn!=1 || R.Game.State().phase!=fd2::Camp::Friend)
                {Finish(false,TEXT("Cancelled confirmation unexpectedly advanced the turn"));return;}
                R.SmokeReport->SetObjectField(TEXT("cancelled_state"),Parse(GetDiagnosticsJson()));Capture(TEXT("cancelled"),307);return;
            }
            if(R.SmokeStage==309)
            {if(CaptureReady(TEXT("confirmation_again"))&&Key(TEXT("Enter")))Stage(310);return;}
            if(R.SmokeStage==310)
            {
                const auto& Story=R.Story.Presentation();
                if(Story.Active&&Story.AwaitingConfirmation&&!Story.TextPrinting){Key(TEXT("Enter"));return;}
                if(!IdleField() || R.Game.State().turn!=2 || R.Game.State().phase!=fd2::Camp::Friend)return;
                R.SmokeReport->SetObjectField(TEXT("after_enemy_state"),Parse(GetDiagnosticsJson()));Capture(TEXT("after_enemy"),311);return;
            }
            if(R.SmokeStage==311)
            {
                if(!CaptureReady(TEXT("after_enemy")))return;
                if(Command(TEXT("{\"action\":\"save\",\"slot\":3}"),TEXT("grown_heap_save")) &&
                   Command(TEXT("{\"action\":\"load\",\"slot\":3}"),TEXT("grown_heap_reload"))){Stage(312);}
                return;
            }
            if(R.SmokeStage==312)
            {
                if(!IdleField())return;
                if(R.Game.State().chapter.value!=8 || R.Game.State().turn!=2)
                {Finish(false,TEXT("New arena checkpoint did not restore chapter-eight turn two"));return;}
                R.SmokeReport->SetObjectField(TEXT("roundtrip_state"),Parse(GetDiagnosticsJson()));
                if(Command(TEXT("{\"action\":\"load\",\"slot\":0}"),TEXT("restore_user_slot1")))Stage(313);return;
            }
            if(R.SmokeStage==314){if(CaptureReady(TEXT("restored_player")))Finish(true,FString());return;}
        }
        if(TownRepair && R.SmokeStage>=400)
        {
            auto Key=[&](const TCHAR* Name){return Command(FString::Printf(TEXT("{\"action\":\"key\",\"key\":\"%s\"}"),Name),TEXT("last_key"));};
            auto Record=[&](const TCHAR* Name){R.SmokeReport->SetObjectField(Name,Parse(GetDiagnosticsJson()));};
            auto TownReady=[&]()
            {
                return R.Surface==ESurface::Town && R.Town.StateJson()->GetIntegerField(TEXT("source_chapter_index"))==8 &&
                    R.Town.StateJson()->GetIntegerField(TEXT("page"))==0 && !R.Town.PresentationActive();
            };
            if(R.SmokeStage==400)
            {
                if(!TownReady())return;
                R.SmokeShopCore=R.Game.Serialize();Record(TEXT("loaded_state"));Capture(TEXT("loaded"),401);return;
            }
            if(R.SmokeStage==401)
            {
                if(!CaptureReady(TEXT("loaded"))||!Key(TEXT("Enter")))return;
                if(R.Town.StateJson()->GetIntegerField(TEXT("page"))!=1){Finish(false,TEXT("Hotel did not open"));return;}
                Record(TEXT("hotel_state"));Capture(TEXT("hotel"),402);return;
            }
            if(R.SmokeStage==402)
            {
                if(!CaptureReady(TEXT("hotel"))||!Key(TEXT("Escape")))return;
                if(!TownReady()){Finish(false,TEXT("Hotel exit did not restore town"));return;}
                Record(TEXT("returned_town_state"));Capture(TEXT("returned_town"),403);return;
            }
            if(R.SmokeStage==403)
            {
                if(!CaptureReady(TEXT("returned_town"))||!Key(TEXT("Left"))||!Key(TEXT("Enter")))return;
                if(R.Town.StateJson()->GetIntegerField(TEXT("page"))!=1 || R.Town.StateJson()->GetIntegerField(TEXT("town_option"))!=1)
                {Finish(false,TEXT("Equipment shop did not open"));return;}
                Record(TEXT("shop_state"));Capture(TEXT("shop"),404);return;
            }
            if(R.SmokeStage==404)
            {
                if(!CaptureReady(TEXT("shop"))||!Key(TEXT("Escape")))return;
                //Town option1 -> option3 -> Buy. Chapter9 source stock has
                //two items followed by the seven promotion items and feather96.
                if(!Key(TEXT("Left"))||!Key(TEXT("Left"))||!Key(TEXT("Enter"))||!Key(TEXT("Enter")))return;
                for(int32 I=0;I<4;++I)if(!Key(TEXT("Down")))return;
                if(!Key(TEXT("Right")))return;
                Record(TEXT("feather_stock_state"));Capture(TEXT("feather_stock"),420);return;
            }
            if(R.SmokeStage==420)
            {
                if(!CaptureReady(TEXT("feather_stock"))||!Key(TEXT("Enter")))return;
                if(R.Town.StateJson()->GetIntegerField(TEXT("item_id"))!=96)
                {Finish(false,TEXT("Selected stock is not Wind Feather96"));return;}
                if(!Key(TEXT("Enter")))return;
                int32 Recipient=0;
                for(const auto& Unit:R.Game.State().party)
                {if(std::any_of(Unit.inventory.begin(),Unit.inventory.end(),[](const fd2::InventorySlot& Item){return Item.Empty();}))break;++Recipient;}
                if(Recipient>=static_cast<int32>(R.Game.State().party.size())){Finish(false,TEXT("No free inventory slot for test purchase"));return;}
                for(int32 I=0;I<Recipient;++I)if(!Key(TEXT("Right")))return;
                Record(TEXT("before_feather_purchase_state"));
                const int32 Gold=R.Game.State().gold;
                if(!Key(TEXT("Enter")))return;
                if(R.Game.State().gold!=Gold-20000 || R.Town.StateJson()->GetIntegerField(TEXT("page"))!=2)
                {Finish(false,TEXT("Wind Feather purchase did not charge the original price"));return;}
                Record(TEXT("feather_bought_state"));Capture(TEXT("feather_bought"),421);return;
            }
            if(R.SmokeStage==421)
            {
                if(!CaptureReady(TEXT("feather_bought")))return;
                if(Command(TEXT("{\"action\":\"save\",\"slot\":3}"),TEXT("feather_save")) &&
                   Command(TEXT("{\"action\":\"load\",\"slot\":3}"),TEXT("feather_reload")))Stage(422);
                return;
            }
            if(R.SmokeStage==422)
            {
                if(!TownReady())return;
                Record(TEXT("feather_roundtrip_state"));
                if(Command(TEXT("{\"action\":\"load\",\"slot\":0}"),TEXT("restore_after_purchase")))Stage(423);return;
            }
            if(R.SmokeStage==423)
            {
                if(!TownReady())return;
                if(Command(TEXT("{\"action\":\"save\",\"slot\":3}"),TEXT("town_save")) &&
                   Command(TEXT("{\"action\":\"load\",\"slot\":3}"),TEXT("town_reload")))Stage(405);
                return;
            }
            if(R.SmokeStage==405)
            {
                if(!TownReady())return;
                if(R.Game.Serialize()!=R.SmokeShopCore){Finish(false,TEXT("Town visit/save changed player progress"));return;}
                Record(TEXT("roundtrip_state"));Capture(TEXT("roundtrip"),406);return;
            }
            if(R.SmokeStage==406)
            {
                if(!CaptureReady(TEXT("roundtrip")))return;
                if(Command(TEXT("{\"action\":\"pointer\",\"x\":73,\"y\":177,\"click\":true}"),TEXT("town_exit_input")) && Key(TEXT("Enter")))Stage(407);
                return;
            }
            if(R.SmokeStage==407)
            {
                const auto& Story=R.Story.Presentation();
                if(Story.Active&&Story.AwaitingConfirmation&&!Story.TextPrinting){Key(TEXT("Enter"));return;}
                if(!IdleField())return;
                if(R.Game.State().chapter.value!=9 || R.Game.State().map.value!=8 || R.Game.State().turn!=1)
                {Finish(false,TEXT("Town did not continue to chapter nine"));return;}
                Record(TEXT("chapter9_state"));Capture(TEXT("chapter9"),408);return;
            }
            if(R.SmokeStage==408)
            {
                if(!CaptureReady(TEXT("chapter9")))return;
                if(Command(TEXT("{\"action\":\"load\",\"slot\":0}"),TEXT("restore_player_slot1")))Stage(409);return;
            }
            if(R.SmokeStage==409)
            {
                if(!TownReady())return;
                if(R.Game.Serialize()!=R.SmokeShopCore){Finish(false,TEXT("Original slot1 progress differs after restoration"));return;}
                Record(TEXT("restored_player_state"));Capture(TEXT("restored_player"),410);return;
            }
            if(R.SmokeStage==410){if(CaptureReady(TEXT("restored_player")))Finish(true,FString());return;}
        }
        if(ChapterRepair)
        {
            auto Key=[&](const TCHAR* Name){return Command(FString::Printf(TEXT("{\"action\":\"key\",\"key\":\"%s\"}"),Name),TEXT("last_key"));};
            auto TownReady=[&](){return R.Surface==ESurface::Town && R.Town.StateJson()->GetIntegerField(TEXT("source_chapter_index"))==9 && R.Town.StateJson()->GetIntegerField(TEXT("page"))==0;};
            auto Record=[&](const TCHAR* Name){R.SmokeReport->SetObjectField(Name,Parse(GetDiagnosticsJson()));};
            if(R.SmokeStage==500)
            {
                if(!TownReady())return;
                R.SmokeShopCore=R.Game.Serialize();Record(TEXT("loaded_state"));Capture(TEXT("town10"),501);return;
            }
            if(R.SmokeStage==501)
            {
                if(!CaptureReady(TEXT("town10")))return;
                if(Command(TEXT("{\"action\":\"pointer\",\"x\":73,\"y\":177,\"click\":true}"),TEXT("town_exit")) && Key(TEXT("Enter")))Stage(502);return;
            }
            if(R.SmokeStage==502)
            {
                const auto& Story=R.Story.Presentation();
                if(Story.Active && Story.AwaitingConfirmation && !Story.TextPrinting){Key(TEXT("Enter"));return;}
                if(!IdleField())return;
                if(R.Game.State().chapter.value!=10 || R.Game.State().map.value!=9 || R.Game.State().turn!=1)
                {Finish(false,TEXT("Original B9 did not reach chapter ten"));return;}
                Record(TEXT("chapter10_state"));Capture(TEXT("chapter10"),503);return;
            }
            if(R.SmokeStage==503){if(CaptureReady(TEXT("chapter10"))){R.SmokePanKeys=0;Stage(504);}return;}
            if(R.SmokeStage==504)
            {
                const TCHAR* Keys[]={TEXT("Right"),TEXT("Down"),TEXT("Left"),TEXT("Up")};
                if(R.SmokePanKeys<24){if(Key(Keys[R.SmokePanKeys/6]))++R.SmokePanKeys;return;}
                Record(TEXT("panned_state"));Capture(TEXT("panned"),505);return;
            }
            if(R.SmokeStage==505)
            {
                if(!CaptureReady(TEXT("panned")))return;
                R.SmokeFieldCore=R.Game.Serialize();Record(TEXT("before_reload_state"));
                if(Command(TEXT("{\"action\":\"save\",\"slot\":3}"),TEXT("field_save")) && Command(TEXT("{\"action\":\"load\",\"slot\":3}"),TEXT("field_load")))Stage(506);return;
            }
            if(R.SmokeStage==506)
            {
                if(!IdleField())return;
                if(R.Game.Serialize()!=R.SmokeFieldCore){Finish(false,TEXT("Chapter ten save/reload changed Core"));return;}
                Record(TEXT("reloaded_field_state"));Capture(TEXT("reloaded_field"),507);return;
            }
            if(R.SmokeStage==507)
            {
                if(!CaptureReady(TEXT("reloaded_field")))return;
                if(Command(TEXT("{\"action\":\"end_phase\"}"),TEXT("first_enemy_input")))Stage(508);return;
            }
            if(R.SmokeStage==508)
            {
                const auto& Story=R.Story.Presentation();
                if(Story.Active && Story.AwaitingConfirmation && !Story.TextPrinting){Key(TEXT("Enter"));return;}
                if(!IdleField() || R.Game.State().phase!=fd2::Camp::Friend || R.Game.State().turn!=2)return;
                Record(TEXT("first_enemy_completed_state"));Capture(TEXT("first_enemy_completed"),509);return;
            }
            if(R.SmokeStage==509)
            {
                if(!CaptureReady(TEXT("first_enemy_completed")))return;
                if(Command(TEXT("{\"action\":\"load\",\"slot\":0}"),TEXT("restore_player")))Stage(510);return;
            }
            if(R.SmokeStage==510)
            {
                if(!TownReady())return;
                if(R.Game.Serialize()!=R.SmokeShopCore){Finish(false,TEXT("Original chapter ten player progress changed"));return;}
                Record(TEXT("restored_player_state"));Capture(TEXT("restored_player"),511);return;
            }
            if(R.SmokeStage==511){if(CaptureReady(TEXT("restored_player")))Finish(true,FString());return;}
        }

        // Explicit Development-only acceptance through the player's real shop,
        // deployment, item selector, presentation and save/load commands.
        if(PillCheck && R.SmokeStage>=700)
        {
            auto Key=[&](const TCHAR* K){return Command(FString::Printf(TEXT("{\"action\":\"key\",\"key\":\"%s\"}"),K),TEXT("pill_key"));};
            auto Record=[&](const TCHAR* Name){R.SmokeReport->SetObjectField(Name,Parse(GetDiagnosticsJson()));};
            const int PillId=RunningCheck?fd2::EasyRunningPillId:fd2::EasyExperiencePillId;
            auto CountPills=[&](const fd2::Unit& U){int32 N=0;for(const auto& I:U.inventory)N+=!I.Empty()&&I.item.value==PillId;return N;};
            if(R.SmokeStage==700){
                if(R.Surface!=ESurface::Town)return;
                if(!R.Game.IsEasy() || R.Game.State().party.empty() || R.Town.StateJson()->GetIntegerField(TEXT("page"))!=0){Finish(false,TEXT("Pill check requires an Easy Town slot1"));return;}
                R.SmokeShopCore=R.Game.Serialize();Record(TEXT("loaded_state"));Capture(TEXT("loaded"),701);return;
            }
            if(R.SmokeStage==701){
                if(!CaptureReady(TEXT("loaded")))return;
                if(!Key(TEXT("Right"))||!Key(TEXT("Right"))||!Key(TEXT("Enter"))||!Key(TEXT("Enter")))return;
                TArray<int32> Stock;
                for(const auto& V:ArrayAt(R.Assets.Data(),TEXT("shops"))){auto Shop=V->AsObject();if(IntAt(Shop,TEXT("chapter"))==R.Town.StateJson()->GetIntegerField(TEXT("source_chapter_index"))+1)for(const auto& I:ArrayAt(Shop,TEXT("item_shop")))Stock.AddUnique(I->AsNumber());}
                for(int32 I:fd2::EasyPromotionItems)Stock.AddUnique(I);Stock.AddUnique(96);Stock.AddUnique(fd2::EasyExperiencePillId);Stock.AddUnique(fd2::EasyRunningPillId);
                for(int32 I=0;I<Stock.IndexOfByKey(PillId);++I)if(!Key(TEXT("Right")))return;
                Record(TEXT("shop_state"));Capture(TEXT("pill_shop"),702);return;
            }
            if(R.SmokeStage==702){
                if(!CaptureReady(TEXT("pill_shop"))||!Key(TEXT("Enter")))return;
                if(R.Town.StateJson()->GetIntegerField(TEXT("item_id"))!=PillId){Finish(false,TEXT("Shop input did not select experience pill"));return;}
                Capture(TEXT("pill_confirmation"),703);return;
            }
            if(R.SmokeStage==703){
                if(!CaptureReady(TEXT("pill_confirmation"))||!Key(TEXT("Enter"))||!Key(TEXT("Enter")))return;
                const auto Loaded=R.SmokeReport->GetObjectField(TEXT("loaded_state"));
                if(R.Game.State().gold!=Loaded->GetIntegerField(TEXT("gold"))-10 || CountPills(R.Game.State().party.front())!=1){Finish(false,TEXT("Pill purchase must cost10 and add one"));return;}
                Record(TEXT("purchased_state"));if(!Key(TEXT("Escape"))||!Key(TEXT("Escape")))return;
                R.SmokeFieldCore=R.Game.Serialize();
                if(!Command(TEXT("{\"action\":\"save\",\"slot\":3}"),TEXT("save_owned_pill"))||!Command(TEXT("{\"action\":\"load\",\"slot\":3}"),TEXT("reload_owned_pill")))return;Stage(704);return;
            }
            if(R.SmokeStage==704){
                if(R.Surface!=ESurface::Town)return;
                if(R.Game.Serialize()!=R.SmokeFieldCore){Finish(false,TEXT("Owned pill save roundtrip changed state"));return;}
                Record(TEXT("owned_reload_state"));if(!Key(TEXT("Enter"))||!Key(TEXT("Enter"))||!Key(TEXT("Enter")))return;
                Capture(TEXT("pill_inventory"),705);return;
            }
            if(R.SmokeStage==705){if(!CaptureReady(TEXT("pill_inventory")))return;if(Command(TEXT("{\"action\":\"load\",\"slot\":3}"),TEXT("reset_town_menu")))Stage(706);return;}
            if(R.SmokeStage==706){
                if(R.Surface!=ESurface::Town)return;
                if(!Key(TEXT("Left"))||!Key(TEXT("Left"))||!Key(TEXT("Enter"))||!Key(TEXT("Enter")))return;
                if(R.Town.StateJson()->GetIntegerField(TEXT("page"))==10){
                    const int32 Goal=R.Town.StateJson()->GetIntegerField(TEXT("deployment_goal"));
                    TSet<int32> Wanted;const int32 Chapter=R.Town.StateJson()->GetIntegerField(TEXT("source_chapter_index"));
                    for(const auto& V:ArrayAt(ObjectAt(ObjectAt(R.Assets.Data(),TEXT("ui")),TEXT("deployment")),TEXT("required_member_checks"))){
                        const auto Rule=V->AsObject();bool Applies=IntAt(Rule,TEXT("chapter_index"),-1)==Chapter;
                        for(const auto& C:ArrayAt(Rule,TEXT("chapter_index")))Applies|=C->AsNumber()==Chapter;
                        if(Rule->HasField(TEXT("chapter_index_min")))Applies|=Chapter>=IntAt(Rule,TEXT("chapter_index_min"));
                        if(!Applies)continue;TArray<int32> Required;
                        if(Rule->HasTypedField<EJson::Number>(TEXT("source_identity")))Required.Add(IntAt(Rule,TEXT("source_identity")));
                        for(const auto& Id:ArrayAt(Rule,TEXT("source_identity")))Required.Add(Id->AsNumber());
                        for(int32 Id:Required)for(int32 I=1;I<static_cast<int32>(R.Game.State().party.size());++I)
                            if(R.Game.State().party[I].sourceIdentityByte8==Id)Wanted.Add(I-1);
                    }
                    for(int32 I=0;Wanted.Num()<Goal && I<static_cast<int32>(R.Game.State().party.size())-1;++I)Wanted.Add(I);
                    TArray<int32> Order=Wanted.Array();Order.Sort();
                    for(int32 I:Order){
                        for(int32 Attempt=0;R.Town.StateJson()->GetIntegerField(TEXT("selection"))!=I && Attempt<static_cast<int32>(R.Game.State().party.size());++Attempt)if(!Key(TEXT("Right")))return;
                        if(!Key(TEXT("Enter")))return;
                    }
                    if(R.Town.StateJson()->GetIntegerField(TEXT("page"))!=11){Finish(false,TEXT("Pill review deployment does not satisfy required companions"));return;}
                    if(!Key(TEXT("Enter")))return;
                }
                Stage(707);return;
            }
            if(R.SmokeStage==707){
                if(R.Story.Presentation().AwaitingConfirmation){Key(TEXT("Enter"));++R.SmokeConfirmations;return;}
                if(!IdleField())return;Record(TEXT("before_use_state"));
                const auto* U=R.Game.FindUnit(fd2::RuntimeSlot(0));if(!U||U->character.value!=0||CountPills(*U)!=1){Finish(false,TEXT("Deployment lost pill holder"));return;}
                if(!Command(TEXT("{\"action\":\"select\",\"actor\":0}"),TEXT("pill_select_actor")))return;
                Stage(718);return;
            }
            if(R.SmokeStage==718){
                if(R.Story.Presentation().Active||R.Target!=ETarget::Move)return;
                const auto* U=R.Game.FindUnit(fd2::RuntimeSlot(0));
                if(Command(FString::Printf(TEXT("{\"action\":\"move\",\"actor\":0,\"x\":%d,\"y\":%d}"),U->cell.x,U->cell.y),TEXT("pill_stay_here")))Stage(708);return;
            }
            // Each field command enters an asynchronous original caller. Wait
            // for the specific next menu, then send one input per rendered tick.
            if(R.SmokeStage==708){
                const auto M=R.Menus.StateJson();
                if(!R.Menus.Active()||M->GetStringField(TEXT("command_group"))!=TEXT("action"))return;
                if(Key(TEXT("Right")))Stage(720);return;
            }
            if(R.SmokeStage==720){if(Key(TEXT("Enter")))Stage(721);return;}
            if(R.SmokeStage==721){
                const auto M=R.Menus.StateJson();if(!R.Menus.Active()||M->GetStringField(TEXT("command_group"))!=TEXT("item"))return;
                if(Key(TEXT("Up")))Stage(722);return;
            }
            if(R.SmokeStage==722){if(Key(TEXT("Enter")))Stage(723);return;}
            if(R.SmokeStage==723){
                const auto M=R.Menus.StateJson();if(!R.Menus.Active()||M->GetIntegerField(TEXT("page"))!=2)return;
                int32 Choice=0;for(const auto& I:R.Game.FindUnit(fd2::RuntimeSlot(0))->inventory)if(!I.Empty()){if(I.item.value==PillId)break;++Choice;}
                if(M->GetIntegerField(TEXT("selected"))!=Choice){Key(TEXT("Down"));return;}
                Record(TEXT("use_menu_state"));Capture(TEXT("pill_use"),709);return;
            }
            if(R.SmokeStage==709){if(!CaptureReady(TEXT("pill_use"))||!Key(TEXT("Enter")))return;Stage(724);return;}
            if(R.SmokeStage==724){
                if(R.Target!=ETarget::Item||!R.PlayerTargetSelection||R.Story.Presentation().Active)return;
                Record(TEXT("target_state"));Capture(TEXT("pill_target"),710);return;
            }
            if(R.SmokeStage==710){if(!CaptureReady(TEXT("pill_target"))||!Key(TEXT("Enter")))return;Stage(711);return;}
            if(R.SmokeStage==711){
                const auto Before=R.SmokeReport->GetObjectField(TEXT("before_use_state"))->GetArrayField(TEXT("units"))[0]->AsObject();
                const auto* U=R.Game.FindUnit(fd2::RuntimeSlot(0));if(!U||(RunningCheck?U->move==Before->GetIntegerField(TEXT("move")):U->level==Before->GetIntegerField(TEXT("level"))))return;
                Record(TEXT("effect_state"));Capture(TEXT("pill_effect"),712);return;
            }
            if(R.SmokeStage==712){
                if(!CaptureReady(TEXT("pill_effect"))||!IdleField())return;
                const auto Before=R.SmokeReport->GetObjectField(TEXT("before_use_state"))->GetArrayField(TEXT("units"))[0]->AsObject();const auto* U=R.Game.FindUnit(fd2::RuntimeSlot(0));
                if(!U||(RunningCheck?(U->move!=Before->GetIntegerField(TEXT("move"))+10 || U->level!=Before->GetIntegerField(TEXT("level"))):U->level!=Before->GetIntegerField(TEXT("level"))+200) || U->experience!=Before->GetIntegerField(TEXT("experience"))||CountPills(*U)!=0||!U->acted||U->hp!=Before->GetIntegerField(TEXT("hp"))||U->mp!=Before->GetIntegerField(TEXT("mp")))
                {Finish(false,TEXT("Pill must apply exactly once and consume one action, retaining unrelated stats"));return;}
                Record(TEXT("after_use_state"));R.SmokeFieldCore=R.Game.Serialize();
                if(!Command(TEXT("{\"action\":\"select\",\"actor\":0}"),TEXT("show_grown_actor")))return;
                Capture(TEXT("pill_growth"),713);return;
            }
            if(R.SmokeStage==713){if(!CaptureReady(TEXT("pill_growth"))||!Key(TEXT("Tab")))return;Capture(TEXT("pill_exact"),714);return;}
            if(R.SmokeStage==714){
                if(!CaptureReady(TEXT("pill_exact")))return;
                if(R.Menus.Active()){Key(TEXT("Escape"));return;}
                if(!Command(TEXT("{\"action\":\"save\",\"slot\":3}"),TEXT("save_grown_actor"))||!Command(TEXT("{\"action\":\"load\",\"slot\":3}"),TEXT("reload_grown_actor")))return;Stage(715);return;
            }
            if(R.SmokeStage==715){
                if(!IdleField())return;
                if(R.Game.Serialize()!=R.SmokeFieldCore){Finish(false,TEXT("Grown actor save roundtrip changed state"));return;}
                if(!RewardNotice().IsEmpty()){Finish(false,TEXT("Reward notice survived checkpoint load"));return;}
                R.SmokeReport->SetBoolField(TEXT("reward_notice_cleared_on_load"),true);
                Record(TEXT("grown_reload_state"));if(Command(TEXT("{\"action\":\"load\",\"slot\":0}"),TEXT("restore_original_player")))Stage(716);return;
            }
            if(R.SmokeStage==716){
                if(R.Surface!=ESurface::Town)return;
                if(R.Game.Serialize()!=R.SmokeShopCore){Finish(false,TEXT("Original player state changed"));return;}
                if(!RewardNotice().IsEmpty()){Finish(false,TEXT("Old progress displays a newer reward"));return;}
                Record(TEXT("restored_player_state"));Capture(TEXT("restored_player"),717);return;
            }
            if(R.SmokeStage==717){if(CaptureReady(TEXT("restored_player")))Finish(true,FString());return;}
        }
        if(UiRepair && R.SmokeStage>=600)
        {
            auto Key=[&](const TCHAR* K){return Command(FString::Printf(TEXT("{\"action\":\"key\",\"key\":\"%s\"}"),K),TEXT("ui_key"));};
            auto Record=[&](const TCHAR* Name){R.SmokeReport->SetObjectField(Name,Parse(GetDiagnosticsJson()));};
            if(R.SmokeStage==600){
                if(R.Surface!=ESurface::Town)return;
                if(!R.Game.IsEasy()||R.Town.StateJson()->GetIntegerField(TEXT("page"))!=0){Finish(false,TEXT("UI test requires Easy Town slot1"));return;}
                R.SmokeShopCore=R.Game.Serialize();Record(TEXT("loaded_state"));Capture(TEXT("loaded"),601);return;
            }
            if(R.SmokeStage==601){if(!CaptureReady(TEXT("loaded")))return;if(Key(TEXT("Enter"))&&Key(TEXT("Enter"))&&Key(TEXT("Enter"))){Record(TEXT("town_info_state"));Capture(TEXT("town_info"),602);}return;}
            if(R.SmokeStage==602){if(!CaptureReady(TEXT("town_info")))return;if(Key(TEXT("Tab"))){Record(TEXT("town_exact_state"));Capture(TEXT("town_exact"),603);}return;}
            if(R.SmokeStage==603){if(!CaptureReady(TEXT("town_exact")))return;if(Command(TEXT("{\"action\":\"load\",\"slot\":0}"),TEXT("town_reset")))Stage(604);return;}
            if(R.SmokeStage==604){
                if(R.Surface!=ESurface::Town)return;
                if(!Key(TEXT("Left"))||!Key(TEXT("Enter"))||!Key(TEXT("Right"))||!Key(TEXT("Right"))||!Key(TEXT("Enter"))||!Key(TEXT("Enter")))return;
                int32 Choice=0;bool Found=false;const auto& U=R.Game.State().party.front();
                for(const auto& I:U.inventory)if(!I.Empty()){if(!R.Game.CanEquip(U,I.item)){Found=true;break;}++Choice;}
                if(!Found){Finish(false,TEXT("UI fixture lacks an incompatible item"));return;}
                for(int32 I=0;I<Choice;++I)if(!Key(TEXT("Right")))return;
                Record(TEXT("before_denial_state"));Capture(TEXT("before_denial"),605);return;
            }
            if(R.SmokeStage==605){
                if(!CaptureReady(TEXT("before_denial")))return;
                for(int32 I=0;I<3;++I)if(!Key(TEXT("Enter")))return;
                if(!RuntimeError().IsEmpty()||R.Game.Serialize()!=R.SmokeShopCore||R.Town.StateJson()->GetIntegerField(TEXT("page"))!=4)
                {Finish(false,TEXT("Equipment denial changed progress or locked menu"));return;}
                Record(TEXT("denied_state"));Capture(TEXT("denied"),606);return;
            }
            if(R.SmokeStage==606){
                if(!CaptureReady(TEXT("denied"))||!Key(TEXT("Right"))||!Key(TEXT("Left"))||!Key(TEXT("Escape")))return;
                if(R.Town.StateJson()->GetIntegerField(TEXT("page"))!=3){Finish(false,TEXT("Cannot leave denied equipment list"));return;}
                Record(TEXT("escaped_state"));Capture(TEXT("escaped"),607);return;
            }
            if(R.SmokeStage==607){if(!CaptureReady(TEXT("escaped")))return;if(Command(TEXT("{\"action\":\"load\"}"),TEXT("load_field")))Stage(608);return;}
            if(R.SmokeStage==608){if(!IdleField())return;Record(TEXT("field_loaded_state"));if(Command(TEXT("{\"action\":\"wait\",\"actor\":0}"),TEXT("field_wait")))Stage(609);return;}
            if(R.SmokeStage==609){if(!IdleField())return;if(Command(TEXT("{\"action\":\"select\",\"actor\":0}"),TEXT("field_info_input")))Stage(610);return;}
            if(R.SmokeStage==610){if(!R.Menus.InformationUnit())return;Record(TEXT("field_info_state"));Capture(TEXT("field_info"),611);return;}
            if(R.SmokeStage==611){if(!CaptureReady(TEXT("field_info")))return;if(Key(TEXT("Tab"))){Record(TEXT("field_exact_state"));Capture(TEXT("field_exact"),612);}return;}
            if(R.SmokeStage==612){if(!CaptureReady(TEXT("field_exact"))||!Key(TEXT("Tab")))return;Stage(613);return;}
            if(R.SmokeStage==613){if(R.Menus.Active()){Key(TEXT("Escape"));return;}if(!IdleField())return;Record(TEXT("field_hp_state"));Capture(TEXT("field_hp"),614);return;}
            if(R.SmokeStage==614){if(!CaptureReady(TEXT("field_hp")))return;if(Command(TEXT("{\"action\":\"load\",\"slot\":0}"),TEXT("restore_player")))Stage(615);return;}
            if(R.SmokeStage==615){if(R.Surface!=ESurface::Town)return;if(R.Game.Serialize()!=R.SmokeShopCore){Finish(false,TEXT("Restored player state differs"));return;}Record(TEXT("restored_player_state"));Capture(TEXT("restored_player"),616);return;}
            if(R.SmokeStage==616){if(CaptureReady(TEXT("restored_player")))Finish(true,FString());return;}
        }
        if(R.SmokeStage==0)
        {
            if(NewGame && R.Surface==ESurface::Title && !R.SmokeScrollSkipSent &&
               R.SmokeScrollSkipRow>=0 && R.Title.ScrollRow()>=0 &&
               R.Title.ScrollRow()<=R.SmokeScrollSkipRow && !R.Title.AwaitingKey())
            {
                R.SmokeReport->SetObjectField(TEXT("scroll_skip_state"),Parse(GetDiagnosticsJson()));
                if(!Command(TEXT("{\"action\":\"key\",\"key\":\"Enter\"}"),TEXT("scroll_skip_input")))return;
                R.SmokeScrollSkipSent=true;return;
            }
            if(R.Surface!=ESurface::Title || !R.Title.AwaitingKey())return;
            if(R.Title.Choice()!=0 || (!NewGame && R.Title.Available()!=3))
            {Finish(false,TEXT("Original title has no expected default-checkpoint Continue choice"));return;}
            R.SmokeReport->SetObjectField(TEXT("title_state"),Parse(GetDiagnosticsJson()));
            Capture(TEXT("title"),1);return;
        }
        if(R.SmokeStage==1)
        {
            if(!CaptureReady(TEXT("title")))return;
            if(Repair || MenuRepair || TownRepair || ChapterRepair || UiRepair || PillCheck)
            {
                if(!Command(TEXT("{\"action\":\"load\",\"slot\":0}"),TEXT("user_slot1_load")))return;
                Stage(PillCheck?700:UiRepair?600:ChapterRepair?500:TownRepair?400:MenuRepair?300:200);return;
            }
            if(!NewGame)
            {
                if(!Command(TEXT("{\"action\":\"key\",\"key\":\"Up\"}"),TEXT("continue_selection_input")))return;
                Stage(2);return;
            }
            if(!Command(R.SmokePointerNew?TEXT("{\"action\":\"pointer\",\"x\":150,\"y\":169,\"click\":true}"):
                TEXT("{\"action\":\"key\",\"key\":\"Enter\"}"),TEXT("start_input")))return;
            R.SmokeStarted=R.Time;Stage(3);return;
        }
        if(R.SmokeStage==2)
        {
            if(!R.Title.AwaitingKey())return;
            if(R.Title.Choice()!=2){Finish(false,TEXT("Original Up did not select Continue"));return;}
            if(!Command(TEXT("{\"action\":\"key\",\"key\":\"Enter\"}"),TEXT("continue_input")))return;
            R.SmokeStarted=R.Time;Stage(3);return;
        }
        if(R.SmokeStage==3)
        {
            if(NewGame)
            {
                if(R.DifficultyOpen){
                    FString Mode;FParse::Value(FCommandLine::Get(),TEXT("Fd2SmokeDifficulty="),Mode);
                    if(R.SmokePointerNew)
                    {
                        const int32 Y=Mode==TEXT("easy")?132:Mode==TEXT("beginner")?98:64;
                        if(!Command(FString::Printf(TEXT("{\"action\":\"pointer\",\"x\":150,\"y\":%d,\"click\":true}"),Y),TEXT("difficulty_input")))return;
                    }
                    else
                    {
                        if(Mode==TEXT("easy") || Mode==TEXT("beginner"))HandleKey(EKeys::Down);
                        if(Mode==TEXT("easy"))HandleKey(EKeys::Down);
                        if(!Command(TEXT("{\"action\":\"key\",\"key\":\"Enter\"}"),TEXT("difficulty_input")))return;
                    }
                    return;
                }
                const auto& Story=R.Story.Presentation();
                if(R.SmokeCompleteB0)
                {
                    if(Story.Active && Story.AwaitingConfirmation)
                    {
                        if(!Command(TEXT("{\"action\":\"key\",\"key\":\"Enter\"}"),TEXT("last_confirmation_input")))return;
                        R.SmokeReport->SetNumberField(TEXT("b0_confirmations"),++R.SmokeConfirmations);
                        return;
                    }
                    if(!IdleField())return;
                    if(R.Game.State().chapter.value!=1 || R.Game.State().map.value!=0 || R.Game.State().turn!=1)
                    {Finish(false,TEXT("New did not finish B0 at first chapter player control"));return;}
                    if(!Command(TEXT("{\"action\":\"save\",\"slot\":-1}"),TEXT("save_input")))return;
                    if(IFileManager::Get().Copy(*(R.SmokeOutput/TEXT("new-checkpoint.fd2")),*R.SavePath(),false,true)!=COPY_OK)
                    {Finish(false,TEXT("Cannot preserve the new B0 checkpoint"));return;}
                    R.SmokeReport->SetBoolField(TEXT("complete_b0"),true);
                    R.SmokeReport->SetObjectField(TEXT("intro_state"),Parse(GetDiagnosticsJson()));
                    Capture(TEXT("intro"),4);return;
                }
                if(R.Surface!=ESurface::Field || !Story.Active || Story.CurrentMap!=32 || R.Time-R.SmokeStarted<2.)return;
                R.SmokeReport->SetObjectField(TEXT("intro_state"),Parse(GetDiagnosticsJson()));
                Capture(TEXT("intro"),4);return;
            }
            if(!IdleField())return;
            if(static_cast<int32>(R.Game.State().phase)!=0 || R.Game.State().outcome!=fd2::BattleOutcome::Ongoing)
            {Finish(false,TEXT("Natural checkpoint must restore an ongoing Friend field"));return;}
            R.SmokeReport->SetObjectField(TEXT("loaded_state"),Parse(GetDiagnosticsJson()));
            Capture(TEXT("loaded"),4);return;
        }
        if(R.SmokeStage==4)
        {
            if(!CaptureReady(NewGame?TEXT("intro"):TEXT("loaded")))return;
            if(Visual){Stage(100);return;}
            if(!ActSave){Finish(true,FString());return;}
            const auto* Unit=R.Game.FindUnit(fd2::RuntimeSlot(R.SmokeActor));
            int32 ReadyFriends=0;
            for(const auto& Candidate:R.Game.State().units)
                if(Candidate.camp==fd2::Camp::Friend && Candidate.Alive() && !Candidate.acted)++ReadyFriends;
            if(!Unit || Unit->camp!=fd2::Camp::Friend || !Unit->Alive() || Unit->acted || ReadyFriends<2)
            {Finish(false,TEXT("Choose an unacted live Friend with another unacted Friend for this bounded Wait"));return;}
            if(!Command(FString::Printf(TEXT("{\"action\":\"wait\",\"actor\":%d}"),R.SmokeActor),TEXT("wait_input")))return;
            Stage(5);return;
        }
        if(R.SmokeStage==5)
        {
            if(!IdleField())return;
            const auto* Unit=R.Game.FindUnit(fd2::RuntimeSlot(R.SmokeActor));
            const auto Loaded=R.SmokeReport->GetObjectField(TEXT("loaded_state"));
            if(!Unit || !Unit->acted || R.Game.State().turn!=Loaded->GetIntegerField(TEXT("turn")) ||
               static_cast<int32>(R.Game.State().phase)!=0 || R.Game.State().outcome!=fd2::BattleOutcome::Ongoing)
            {Finish(false,TEXT("Wait did not complete at the selected same-turn source boundary"));return;}
            R.SmokeReport->SetObjectField(TEXT("after_action_state"),Parse(GetDiagnosticsJson()));
            if(!Command(TEXT("{\"action\":\"save\",\"slot\":-1}"),TEXT("save_input")))return;
            if(IFileManager::Get().Copy(*(R.SmokeOutput/TEXT("saved-checkpoint.fd2")),*R.SavePath(),false,true)!=COPY_OK)
            {Finish(false,TEXT("Cannot preserve the actual newly saved checkpoint"));return;}
            R.SmokeReport->SetObjectField(TEXT("saved_state"),Parse(GetDiagnosticsJson()));
            Capture(TEXT("saved"),6);return;
        }
        if(R.SmokeStage==6)
        {
            if(!CaptureReady(TEXT("saved")))return;
            Finish(true,FString());return;
        }

        if(Visual && R.SmokeStage==100)
        {
            const auto& SourceView=R.Story.Presentation();
            if(R.CameraX!=SourceView.CameraCell.X*24 || R.CameraY!=SourceView.CameraCell.Y*24)
            {Finish(false,TEXT("Directional input left host/source cameras divergent"));return;}
            if(R.SmokePanKeys==144)
            {
                R.SmokeReport->SetObjectField(TEXT("panned_state"),Parse(GetDiagnosticsJson()));
                if(!Command(TEXT("{\"action\":\"load\"}"),TEXT("reload_input")))return;
                Stage(110);return;
            }
            if(R.Time-R.SmokeStarted<0.07)return;
            static const TCHAR* Keys[]={TEXT("Right"),TEXT("Down"),TEXT("Left"),TEXT("Up"),TEXT("Right"),TEXT("Left")};
            if(!Command(FString::Printf(TEXT("{\"action\":\"key\",\"key\":\"%s\"}"),Keys[R.SmokePanKeys/24]),TEXT("last_pan_input")))return;
            ++R.SmokePanKeys;R.SmokeStarted=R.Time;
            R.SmokeReport->SetNumberField(TEXT("pan_keys"),R.SmokePanKeys);
            if(R.SmokePanKeys%24==0)Stage(101);
            return;
        }
        if(Visual && R.SmokeStage==101)
        {
            const FString Name=FString::Printf(TEXT("pan-%d"),R.SmokePanKeys);
            R.SmokeReport->SetObjectField(Name+TEXT("_state"),Parse(GetDiagnosticsJson()));
            Capture(*Name,102);return;
        }
        if(Visual && R.SmokeStage==102)
        {
            if(!CaptureReady(*FString::Printf(TEXT("pan-%d"),R.SmokePanKeys)))return;
            Stage(100);return;
        }
        if(Visual && R.SmokeStage==110)
        {
            if(!IdleField())return;
            if(R.Game.State().chapter.value!=1 || R.Game.State().turn!=1)
            {Finish(false,TEXT("Visual smoke requires the natural first-control chapter1 save"));return;}
            // The same legal Ryan move/attack used in the live MCP run.
            if(!Command(TEXT("{\"action\":\"select\",\"actor\":2}"),TEXT("select_input")) ||
               !Command(TEXT("{\"action\":\"move\",\"actor\":2,\"x\":3,\"y\":17}"),TEXT("move_input")))return;
            Stage(111);return;
        }
        if(Visual && R.SmokeStage==111)
        {
            if(R.Story.Presentation().Active || R.Story.SourceMovementActive() || !R.SourceWork.IsEmpty())return;
            if(!Command(TEXT("{\"action\":\"attack\",\"actor\":2,\"target\":8}"),TEXT("attack_input")))return;
            Stage(112);return;
        }
        if(Visual && R.SmokeStage==112)
        {
            const auto* Actor=R.Game.FindUnit(fd2::RuntimeSlot(2));const auto* Target=R.Game.FindUnit(fd2::RuntimeSlot(8));
            if(R.Battle.Visible() && R.Battle.Diagnostics()->GetIntegerField(TEXT("transition_stage"))==2 && Actor && Target &&
               (Actor->hp!=R.SmokeActorHp || Target->hp!=R.SmokeTargetHp))
            {
                R.SmokeActorHp=Actor->hp;R.SmokeTargetHp=Target->hp;
                const FString Name=FString::Printf(TEXT("battle-%d"),R.SmokeBattleFrames);
                R.SmokeReport->SetObjectField(Name+TEXT("_requested_state"),Parse(GetDiagnosticsJson()));
                Capture(*Name,113);return;
            }
            if(!IdleField())return;
            if(R.SmokeBattleFrames<2){Finish(false,TEXT("Battle must capture HP before and after damage"));return;}
            R.SmokeReport->SetNumberField(TEXT("battle_frames"),R.SmokeBattleFrames);
            R.SmokeReport->SetObjectField(TEXT("after_battle_state"),Parse(GetDiagnosticsJson()));
            if(!Command(TEXT("{\"action\":\"save\"}"),TEXT("save_input")))return;
            if(IFileManager::Get().Copy(*(R.SmokeOutput/TEXT("saved-checkpoint.fd2")),*R.SavePath(),false,true)!=COPY_OK)
            {Finish(false,TEXT("Cannot preserve visual smoke's ordinary save"));return;}
            Capture(TEXT("after-battle"),114);return;
        }
        if(Visual && R.SmokeStage==113)
        {
            const FString Name=FString::Printf(TEXT("battle-%d"),R.SmokeBattleFrames);
            if(!CaptureReady(*Name))return;
            R.SmokeReport->SetObjectField(Name+TEXT("_completed_state"),Parse(GetDiagnosticsJson()));
            ++R.SmokeBattleFrames;Stage(112);return;
        }
        if(Visual && R.SmokeStage==114)
        {
            if(!CaptureReady(TEXT("after-battle")))return;
            Finish(true,FString());return;
        }
        Finish(false,TEXT("Unknown packaged smoke stage"));return;
    }
    if(!RuntimeError().IsEmpty()){Finish(false,RuntimeError());return;}
    if(R.Time>60.){Finish(false,TEXT("Title-to-intro smoke exceeded60 seconds"));return;}
    const FString Path=R.SmokeOutput/(R.SmokeStage<2?TEXT("title.png"):TEXT("intro.png"));
    if(R.SmokeStage==0)
    {
        if(R.Time<1. || !View.IsValid() || View->GetCachedGeometry().GetLocalSize().X<1)return;
        R.SmokeReport->SetObjectField(TEXT("title_state"),Parse(GetDiagnosticsJson()));
        const auto ReplyObject=Parse(RequestCapture(Path));
        if(!ReplyObject || !ReplyObject->GetBoolField(TEXT("ok"))){Finish(false,TEXT("Title capture could not start"));return;}
        R.SmokeStage=1;return;
    }
    if(R.SmokeStage==1 || R.SmokeStage==3)
    {
        const auto* Capture=R.Captures.Find(Path);if(!Capture || Capture->Pending)return;
        R.SmokeReport->SetObjectField(R.SmokeStage==1?TEXT("title_capture"):TEXT("intro_capture"),Parse(GetCaptureStateJson(Path)));
        if(Capture->Failed){Finish(false,Capture->Error);return;}
        if(R.SmokeStage==3){Finish(true,FString());return;}
        // Deliver the same local game input as the user-facing title. No OS
        // key event, debug chapter entry, or save mutation is involved.
        const auto Input=Parse(SubmitCommandJson(TEXT("{\"action\":\"key\",\"key\":\"Enter\"}")));
        R.SmokeReport->SetObjectField(TEXT("start_input"),Input);
        if(!Input || !Input->GetBoolField(TEXT("ok"))){Finish(false,TEXT("Title did not accept Enter"));return;}
        R.SmokeStarted=R.Time;R.SmokeStage=2;return;
    }
    if(R.Surface==ESurface::Field && R.Story.Presentation().Active && R.Time-R.SmokeStarted>=2.)
    {
        R.SmokeReport->SetObjectField(TEXT("intro_state"),Parse(GetDiagnosticsJson()));
        const auto ReplyObject=Parse(RequestCapture(Path));
        if(!ReplyObject || !ReplyObject->GetBoolField(TEXT("ok"))){Finish(false,TEXT("Intro capture could not start"));return;}
        R.SmokeStage=3;
    }
#endif
}

void UFd2DosGameInstance::Render()
{
    if(!Runtime) return; auto& R=*Runtime; auto& C=R.Canvas;
    const bool bSkipExternal2DRaster=bExternalPresentation && !View.IsValid() && R.PendingCapture.IsEmpty();
    if(R.TitleCallerFrameVisible || R.TitleCaller.Active())
    {R.TitleCaller.Render(C);if(R.TitleCaller.SlotsActive())R.Menus.Render(C);return;}
    //22BAA/230BD self-loop after2F309 and1CC6D. Preserve the last
    //source VGA/DAC; a normal field redraw would replace the final59 image.
    if(R.Surface==ESurface::Ending)
    {R.Story.DrawSourceDialogue(R.Assets,C);R.Story.DrawSourcePalette(R.Assets,C);return;}
    if(R.Surface==ESurface::GameOver){R.GameOver.Render(C);return;}
    //10DB2/108CD own their field copies;151F1 owns only its BIOS wait.
    //Deliver the retained pixels and DAC without another field/clock call.
    if(R.Story.SourceStoryDramaActive() || R.Story.SourceStoryWalkActive() || R.Story.SourceStoryWaitActive())
    {R.Story.DrawSourcePalette(R.Assets,C);return;}
    if(R.Story.SourceStoryFocusActive())return;
    if(R.Story.SourcePhasePresentationActive() || R.Story.SourcePhaseFramePending() ||
       R.Story.SourceRestPresentationActive() || R.Story.SourceRestFramePending() ||
       R.Story.SourceDialogueRasterActive() || R.Story.SourceDialogueFramePending() ||
       R.Story.SourceEndPhaseMenuActive() || R.Story.SourceEndPhaseMenuFramePending() ||
       R.Story.SourceGroupEntryActive() || R.Story.SourceGroupEntryFramePending())
    {
        // GPU delivery only: each source caller already owns its VGA/DAC
        // writes and clocks. A completed frame is displayed once.
        if(R.Story.SourceEndPhaseMenuActive() || R.Story.SourceEndPhaseMenuFramePending())
            R.Story.DrawSourceEndPhaseMenu(C);
        else if(R.Story.SourceDialogueRasterActive() || R.Story.SourceDialogueFramePending())
            R.Story.DrawSourceDialogue(R.Assets,C);
        else if(R.Story.SourceGroupEntryActive() || R.Story.SourceGroupEntryFramePending())
            R.Story.DrawSourceGroupEntry(C);
        else R.Story.DrawSourceScreenOverlay(R.Assets,C);
        if(!R.Story.SourcePhasePresentationActive())R.Story.ReleaseSourcePhaseFrame();
        if(!R.Story.SourceRestPresentationActive())R.Story.ReleaseSourceRestFrame();
        if(!R.Story.SourceDialogueRasterActive())R.Story.ReleaseSourceDialogueFrame();
        if(!R.Story.SourceEndPhaseMenuActive())R.Story.ReleaseSourceEndPhaseMenuFrame();
        if(!R.Story.SourceGroupEntryActive())R.Story.ReleaseSourceGroupEntryFrame();
        return;
    }
    if(R.Special.Active()){R.Special.Render(C);return;}
    if(R.FieldPhysical.Active()){R.FieldPhysical.Render(C);return;}
    if(R.FieldEffects.Active()){R.FieldEffects.Render(C);return;} // stored source VGA frame; no hidden redraw/clock update
    if(R.SourceMovementFrameReady && (R.Story.SourceMovementActive() || R.Story.SourceFocusActive()))
    {C=R.SourceMovementFrame;return;}
    if(R.SourceMovementFrameReady && !R.Story.Presentation().Active)
    {
        if(R.Battle.NeedsFieldSnapshot())
        {
            C=R.SourceMovementFrame;
            R.Battle.Render(R.Game,R.Assets,C,[&R](const fd2::Unit& Unit,FIntPoint Origin){R.UnitHud(Unit,Origin);});
            R.SourceMovementFrameReady=false;return;
        }
        if(R.Game.HasPendingAction() && !R.Battle.Visible())
        {C=R.SourceMovementFrame;return;}
        R.SourceMovementFrameReady=false;
    }
    if(!R.Menus.Active() && R.bMenuSaveSlotsPinned)R.UnpinMenuSaveSlots();
    const int32 ActiveMenuPage=R.Menus.Active()?R.Menus.StateJson()->GetIntegerField(TEXT("page")):-1;
    if(ActiveMenuPage==1 || ActiveMenuPage==8){R.Menus.Render(C);return;}
    // Batch 211: In external 3D presentation, bypass ONLY pure free-field 320x200 software rasterization
    // (the hot tactical idle/hover/selection loop) while preserving 100% of story/dialogue/choice
    // (e.g. 0x18165 full-inventory discard ChoiceMenuReady), menu, battle-snapshot, and treasure state machines!
    if(bSkipExternal2DRaster && R.Surface==ESurface::Field && !R.Story.Presentation().Active && !R.Battle.Visible() && !R.Menus.Active())
    {
        R.ConfigureFieldSource();
        R.Story.SyncFieldPresentation(FIntPoint(R.CameraX/24,R.CameraY/24),FIntPoint(R.Cursor.x,R.Cursor.y));
        R.UpdateFieldHighlightState();
        return;
    }
    C.Clear();
    R.ConfigureFieldSource();
    if(R.Surface==ESurface::Title)
    {R.Title.Render(C);}
    else
    {
        if(const auto* Palette=R.Assets.Palette(TEXT("master"))) C.SetPalette(*Palette);
        bool Cycle=R.Surface==ESurface::Field && !R.Story.Presentation().Active && !R.Battle.Visible();
        if(R.Story.Presentation().Active)
        {
            const auto& StoryView=R.Story.Presentation();Cycle=StoryView.AwaitingConfirmation || StoryView.Primitive==0x104c3 || StoryView.Primitive==0x108cd;
            if(StoryView.Primitive==0x10db2) if(const auto* Context=R.Story.SourceRuntime())
            { uint32 Drama=0;if(Context->ReadGlobal(0x3afb,4,Drama))Cycle=Drama==0||Drama==64; }
        }
        if(R.Surface==ESurface::Town)
        { const int32 Page=R.Town.StateJson()->GetIntegerField(TEXT("page"));Cycle=Page==11||Page==12||Page==14||Page==15; }
        if(ActiveMenuPage>=0)
        { Cycle=ActiveMenuPage==1||ActiveMenuPage==4||ActiveMenuPage==5||ActiveMenuPage==7||ActiveMenuPage==8||ActiveMenuPage==9; }
        const auto& PaletteView=R.Story.Presentation();
        if(PaletteView.PaletteCycleRevision<R.StoryPaletteCycleRevision) R.StoryPaletteCycleRevision=0;
        if(PaletteView.PaletteWriteRevision<R.StoryPaletteWriteRevision) R.StoryPaletteWriteRevision=0;
        const uint64 NewCalls=PaletteView.PaletteCycleRevision-R.StoryPaletteCycleRevision;
        if(NewCalls) R.Field.ApplyPaletteCycleCalls(PaletteView.PaletteCycleLastCallSeconds,NewCalls,PaletteView.PaletteCycleInterval,C);
        if(PaletteView.PaletteWriteRevision>R.StoryPaletteWriteRevision &&
           PaletteView.PaletteWriteLastSeconds>=PaletteView.PaletteCycleLastCallSeconds)
        {
            R.Field.ClearAppliedPaletteCycle();
            R.Story.DrawSourcePalette(R.Assets,C);
        }
        R.StoryPaletteCycleRevision=PaletteView.PaletteCycleRevision;
        R.StoryPaletteWriteRevision=PaletteView.PaletteWriteRevision;
        R.Field.ApplyPaletteCycle(R.Time,C,Cycle && !PaletteView.MoviePaletteActive);
        if(R.Battle.Visible() && !R.Battle.NeedsFieldSnapshot())
        { /* The source restores its saved field buffer. Hidden redraws must not advance field animation clocks. */ }
        else if(R.Surface==ESurface::Error) { C.Rect(10,10,300,180,4); R.Text(TEXT("資料錯誤"),24,24); }
        else if(R.Story.Presentation().Active) R.DrawStory();
        else if(R.Surface==ESurface::Town) R.Town.Render(C);
        else
        {
            R.DrawPlayerField(C,R.Time);

        }
    }
    if(R.Battle.Visible()) R.Battle.Render(R.Game,R.Assets,R.Canvas,[&R](const fd2::Unit& Unit,FIntPoint Origin) { R.UnitHud(Unit,Origin); });
    R.Menus.Render(C);
    R.DrawConfirmation();
    R.DrawTreasure();
    if(R.Time<R.NoticeUntil) { R.Window(2,178,316,21); R.Text(R.Notice,6,180); }
}

void UFd2DosGameInstance::Upload()
{
    if(bExternalPresentation && !View.IsValid() && (!Runtime || Runtime->PendingCapture.IsEmpty())) return;
    if(!Runtime || !Texture || !Texture->GetResource()) return;
    TArray<FColor> Colors; Runtime->Canvas.ToColors(Colors);
    const int32 Bytes=Colors.Num()*sizeof(FColor); auto* Buffer=static_cast<uint8*>(FMemory::Malloc(Bytes)); FMemory::Memcpy(Buffer,Colors.GetData(),Bytes);
    auto* Region=new FUpdateTextureRegion2D(0,0,0,0,320,200);
    Texture->UpdateTextureRegions(0,1,Region,320*sizeof(FColor),sizeof(FColor),Buffer,
        [](uint8* Data,const FUpdateTextureRegion2D* Regions) { FMemory::Free(Data); delete Regions; });
    ++Runtime->FramesUploaded;
}

bool UFd2DosGameInstance::HandleKey(const FKey& Key,bool Shift,bool Ctrl,bool Alt)
{
    if(!Runtime || !Runtime->bReady) return false; auto& R=*Runtime;
    if(R.TitleCaller.BlocksInput() || R.ExternalItemActive() || R.ExternalProgressionActive())return true;
    if(R.Surface==ESurface::GameOver || R.Surface==ESurface::Ending)return true; //205A4 and22BAA/230BD do not poll input
    const bool Confirm=Key==EKeys::Enter || Key==EKeys::SpaceBar || Key==EKeys::Insert;
    const bool Cancel=Key==EKeys::Escape || Key==EKeys::BackSpace;
    const int32 DY=(Key==EKeys::Down ? 1 : Key==EKeys::Up ? -1 : 0);
    const int32 DX=(Key==EKeys::Right ? 1 : Key==EKeys::Left ? -1 : 0);
    if(R.DifficultyOpen){
        if(Cancel)R.DifficultyOpen=false;
        else if(DY||DX)R.DifficultyIndex=(R.DifficultyIndex+(DY?DY:DX)+DifficultyChoiceCount)%DifficultyChoiceCount;
        else if(Confirm){R.NewGameDifficulty=DifficultyChoices[R.DifficultyIndex];R.DifficultyOpen=false;
            FString Why;if(!R.Title.HandleKey(EKeys::Enter,R.Time,Why)){R.Error=Why;R.Surface=ESurface::Error;}}
        R.bDirty=true;return true;
    }
    if(R.Story.SourceEndPhaseMenuActive())
    {R.Story.HandleSourceEndPhaseKey(Key,R.Time);R.bDirty=true;return true;}
    if(R.Menus.Active()) { R.Menus.HandleKey(Key);if(!R.Menus.Active())R.UnpinMenuSaveSlots();R.bDirty=true;return true; }
    if(R.Surface==ESurface::Title)
    {
        if(Confirm && R.Title.AwaitingKey() && R.Title.Choice()==0){R.DifficultyOpen=true;R.DifficultyIndex=0;R.bDirty=true;return true;}
        FString Why;if(!R.Title.HandleKey(Key,R.Time,Why)){R.Error=Why;R.Surface=ESurface::Error;}
        R.TitleIndex=R.Title.Choice();R.bDirty=true;return true;
    }
    if(R.Story.Presentation().Active)
    { R.Story.HandleKey(Key); R.bDirty=true; return true; }
    if(R.TreasureInput(Key)) return true;
    if(R.Story.SourcePlayerPhaseCallerActive() || !R.SourceWork.IsEmpty() ||
       R.Game.State().sourcePhaseStage!=fd2::SourcePhaseStage::None || !R.Error.IsEmpty()) return true;
    if(R.Confirmation!=EConfirm::None)
    {
        if(DX) { R.ConfirmationIndex=DX>0 ? 1 : 0; R.bDirty=true; }
        if(Confirm || Cancel)
        {
            const EConfirm Kind=R.Confirmation; const bool Yes=Confirm && R.ConfirmationIndex==0;
            R.Confirmation=EConfirm::None;
            if(Kind==EConfirm::Save && Yes) R.AcceptResult(R.Save());
            R.bDirty=true;
        }
        return true;
    }
    if(R.Surface==ESurface::Town)
    { R.bDirty=true; return R.Town.HandleKey(Key,Shift,Ctrl,Alt); }
    if(Key==EKeys::F5 && !Shift && !Ctrl && !Alt) { R.Ask(EConfirm::Save); return true; }
    if(Key==EKeys::F9 && !Shift && !Ctrl && !Alt) { R.AcceptResult(R.Load()); return true; }
    if(R.Game.HasPendingAction() || (R.Story.SourceState() && R.Story.SourceState()->march)) return Confirm || Cancel || DY || DX;
    if(Cancel || Key==EKeys::Delete)
    {
        if(R.Target==ETarget::Attack || R.Target==ETarget::Spell || R.Target==ETarget::Item || R.Target==ETarget::Give || R.Target==ETarget::TeleportDestination)
            R.AcceptResult(R.CancelPlayerTarget());
        else if(R.Menu==EMenu::Items || R.Menu==EMenu::Equip) R.AcceptResult(R.CancelPlayerInventorySelection());
        else if(R.Menu==EMenu::Spells || R.Menu==EMenu::ItemActions) { R.Menu=EMenu::Action; R.MenuIndex=0; }
        else if(R.Menu==EMenu::Settings) { R.Menu=EMenu::Field; R.MenuIndex=0; }
        else if(R.Game.State().movePreview.active) R.AcceptResult(R.CancelPlayerMove());
        else if(R.Menu!=EMenu::None || R.Target!=ETarget::None) { R.ResetInput(); }
        else
        {
            R.ResetInput();
            if(Key==EKeys::Escape || Key==EKeys::Delete) R.CycleNextUnactedFriend();
        }
        R.bDirty=true; return true;
    }
    if(R.Game.State().phase!=fd2::Camp::Friend) return true;
    if(R.PlayerTargetSelection && R.Target!=ETarget::None && R.Target!=ETarget::Move)
    {
        if(Key==EKeys::Z || Key==EKeys::NumPadFive){R.AcceptResult(R.CyclePlayerTarget());return true;}
        //Tab's optional free-field unit cycling cannot replace an ECFE actor.
        if(Key==EKeys::Tab)return true;
    }
    if(DY || DX) { R.Cursor.x+=DX; R.Cursor.y+=DY; R.FollowCursor(); return true; }
    if(Key==EKeys::NumPadFive && R.Menu==EMenu::None && R.Target==ETarget::None && !R.Game.State().movePreview.active)
    {
        R.CycleNextUnactedFriend();
        return true;
    }
    if(Key==EKeys::Tab)
    {
        TArray<const fd2::Unit*> Available; for(const auto& U:R.Game.State().units) if(R.Game.CanAct(U.slot)) Available.Add(&U);
        int32 I=0; for(int32 N=0;N<Available.Num();++N) if(Available[N]->slot==R.Selected) I=(N+1)%Available.Num();
        if(Available.Num()) R.AcceptResult(R.Select(Available[I]->slot)); return true;
    }
    if(Confirm)
    {
        fd2::CommandResult Result;
        fd2::Cell EffectCenter=R.Cursor;
        if(R.PlayerTargetSelection && R.Target!=ETarget::None && R.Target!=ETarget::Move)
        {
            bool Accepted=false;Result=R.PlayerTargetAccepts(R.Cursor,Accepted);
            if(!Result){R.AcceptResult(Result);return true;}
            if(!Accepted)return true; //ECFE stays live on an invalid center.
            if(R.PlayerTargetSelection->fixedAffectedTargets)EffectCenter=R.PlayerTargetSelection->request.origin;
            Result=R.ClearPlayerTargetRange();if(!Result){R.AcceptResult(Result);return true;}
            if(R.Target==ETarget::Item)
            {
                auto* Context=R.Story.SourceRuntime();
                if(!Context || Context->WriteMemory(0x1a83,4,1)!=fd2::VmMemoryResult::Handled)
                {R.Error=TEXT("Original item194B4 cursor return is unbound");return true;}
            }
        }
        if(R.Target==ETarget::Move)
        { Result=R.BeginPlayerMove(R.Selected,R.Cursor);R.AcceptResult(Result); }
        else if(R.Target==ETarget::Attack)
        { if(const auto* U=R.Game.UnitAt(R.Cursor)) { Result=R.Game.Attack(R.Selected,U->slot); R.AcceptResult(Result); if(Result) R.ResetInput(); } }
        else if(R.Target==ETarget::Spell)
        { Result=R.CastPlayerSpell(R.Selected,R.ChoiceId,EffectCenter); R.AcceptResult(Result); if(Result && R.Game.HasPendingAction())R.ResetInput(); }
        else if(R.Target==ETarget::Item)
        { Result=R.UsePlayerItem(R.Selected,R.ChoiceId,R.Cursor); R.AcceptResult(Result); if(Result && R.Game.HasPendingAction())R.ResetInput(); }
        else if(R.Target==ETarget::TeleportDestination)
        {Result=R.ConfirmPlayerTeleport(R.Cursor);R.AcceptResult(Result);}
        else if(R.Target==ETarget::Give)
        { if(const auto* U=R.Game.UnitAt(R.Cursor)){Result=R.GivePlayerItem(R.Selected,R.ChoiceId,U->slot);R.AcceptResult(Result);} }
        else if(const auto* U=R.Game.UnitAt(R.Cursor)) R.AcceptResult(R.Select(U->slot));
        else R.OpenSourceCommand(EFd2CommandGroup::Field);
        R.bDirty=true; return true;
    }
    return false;
}

void UFd2DosGameInstance::HandlePointer(FVector2D P,bool Click,bool Cancel)
{
    if(!Runtime) return; auto& R=*Runtime;
    if(R.TitleCaller.BlocksInput() || R.ExternalItemActive() || R.ExternalProgressionActive())return;
    if(R.Surface==ESurface::GameOver || R.Surface==ESurface::Ending)return;
    if(R.DifficultyOpen){
        if(Cancel){HandleKey(EKeys::Escape);return;}
        if(P.X>=34&&P.X<=286&&P.Y>=51&&P.Y<149){
            const int32 Row=static_cast<int32>((P.Y-51)/34);
            if(Row<DifficultyChoiceCount && P.Y<51+34*Row+30){R.DifficultyIndex=Row;if(Click)HandleKey(EKeys::Enter);}
        }
        R.bDirty=true;return;
    }
    if(R.Story.SourceEndPhaseMenuActive())
    {R.Story.HandleSourceEndPhasePointer(FIntPoint(P.X,P.Y),Click,Cancel,R.Time);R.bDirty=true;return;}
    if(Cancel)
    {
        const bool UseEscape = R.Menus.Active() || R.Surface!=ESurface::Field || R.Story.Presentation().Active ||
            R.Confirmation!=EConfirm::None || (R.Story.SourceState() && R.Story.SourceState()->pendingTreasure);
        HandleKey(UseEscape ? EKeys::Escape : EKeys::BackSpace);
        return;
    }
    if(R.Menus.Active()) { R.Menus.HandlePointer(FIntPoint(P.X,P.Y),Click);if(!R.Menus.Active())R.UnpinMenuSaveSlots();R.bDirty=true;return; }
    if(R.Surface==ESurface::Title)
    {
        FString Why;
        if(R.Title.AwaitingKey() && P.X>=129 && P.X<191 && P.Y>=164 && P.Y<164+R.Title.Available()*9)
        {
            const int32 Index=(static_cast<int32>(P.Y)-164)/9;
            if(Click && Index==0){R.Title.Select(0,false,R.Time,Why);R.DifficultyOpen=true;R.DifficultyIndex=0;}
            else if(!R.Title.Select(Index,Click,R.Time,Why)){R.Error=Why;R.Surface=ESurface::Error;}
        }
        else if(Click && !R.Title.AwaitingKey())HandleKey(EKeys::Enter);
        R.TitleIndex=R.Title.Choice();R.bDirty=true;return;
    }
    if(R.Story.Presentation().Active) { if(Click) HandleKey(EKeys::Enter); return; }
    if(const auto* State=R.Story.SourceState(); State && State->pendingTreasure)
    {
        if(State->pendingTreasure->stage==fd2::SourceTreasureStage::ChooseExchange)
        {
            if(P.X>=80 && P.X<316 && P.Y>=4 && P.Y<104)
            { R.TreasureIndex=FMath::Clamp((static_cast<int32>(P.X)-80)/118,0,1)*4+FMath::Clamp((static_cast<int32>(P.Y)-4)/25,0,3); if(Click) HandleKey(EKeys::Enter); }
        }
        else if(P.Y>=168 && P.Y<184 && P.X>=232 && P.X<288)
        { R.TreasureIndex=P.X<256 ? 0 : 1; if(Click) HandleKey(EKeys::Enter); }
        else if(Click) HandleKey(EKeys::Enter);
        R.bDirty=true; return;
    }
    if(R.Confirmation!=EConfirm::None)
    {
        if(P.Y>=168 && P.Y<184 && P.X>=232 && P.X<288)
        { R.ConfirmationIndex=P.X<256 ? 0 : 1; R.bDirty=true; if(Click) HandleKey(EKeys::Enter); }
        return;
    }
    if(R.Surface==ESurface::Town)
    { R.Town.HandlePointer(FIntPoint(P.X,P.Y),Click); R.bDirty=true; return; }
    if(R.Story.SourcePlayerPhaseCallerActive())return;
    if(P.X<4 || P.X>=316 || P.Y<4 || P.Y>=196) return;
    R.Cursor={static_cast<int32>(P.X-4+R.CameraX)/R.CellWidth(),static_cast<int32>(P.Y-4+R.CameraY)/R.CellHeight()}; R.bDirty=true;
    if(Click) HandleKey(EKeys::Enter);
}

namespace
{
TSharedRef<FJsonObject> BuildDiagnosticsJsonObjectInternal(
    const FFd2DosRuntime* Runtime,
    bool bExternalPresentation,
    const TSharedPtr<SFd2DosViewport>& View,
    const UTexture2D* Texture,
    const UFd2DosAudio* Audio,
    bool bAttachUnitsPartyArrays)
{
    static const FString CachedProjectPath=FPaths::ConvertRelativePathToFull(FPaths::GetProjectFilePath());
    static const FString CachedEngineVersion=FEngineVersion::Current().ToString();
    auto O=Reply(Runtime && Runtime->bReady);
    O->SetStringField(TEXT("project"),CachedProjectPath);
    O->SetStringField(TEXT("engine"),CachedEngineVersion);
    if(!Runtime) { O->SetStringField(TEXT("error"),TEXT("Game instance not initialized")); return O; }
    const auto& R=*Runtime; const auto& S=R.Game.State();
    const TCHAR* Surface=R.Surface==ESurface::Title ? TEXT("title") : R.Surface==ESurface::Field ? TEXT("field") : R.Surface==ESurface::Town ? TEXT("town") : R.Surface==ESurface::Ending ? TEXT("ending") : R.Surface==ESurface::GameOver ? TEXT("gameover") : TEXT("error");
    O->SetStringField(TEXT("difficulty"),UTF8_TO_TCHAR(fd2::DifficultyName(R.Game.State().difficulty)));
    O->SetBoolField(TEXT("difficulty_selection_open"),R.DifficultyOpen);O->SetNumberField(TEXT("difficulty_selection"),R.DifficultyIndex);
    O->SetNumberField(TEXT("difficulty_rules_version"),S.difficultyRulesVersion);O->SetBoolField(TEXT("easy_starting_gold_granted"),S.easyStartingGoldGranted);
    O->SetStringField(TEXT("surface"),Surface); O->SetStringField(TEXT("error"),R.Error);
    O->SetStringField(TEXT("source_variant"),UTF8_TO_TCHAR(R.Game.Data().sourceVariant.c_str()));
    O->SetNumberField(TEXT("chapter"),S.chapter.value); O->SetNumberField(TEXT("map"),S.map.value);
    if(const auto* Map=R.Game.CurrentMap())
    {O->SetNumberField(TEXT("map_width"),Map->width);O->SetNumberField(TEXT("map_height"),Map->height);O->SetNumberField(TEXT("cell_width"),R.CellWidth());O->SetNumberField(TEXT("cell_height"),R.CellHeight());}
    O->SetNumberField(TEXT("turn"),S.turn); O->SetNumberField(TEXT("phase"),static_cast<int32>(S.phase));
    O->SetNumberField(TEXT("outcome"),static_cast<int32>(S.outcome)); O->SetNumberField(TEXT("rng"),S.rng);
    O->SetNumberField(TEXT("gold"),S.gold); O->SetStringField(TEXT("gold_exact"),LexToString(static_cast<int64>(S.gold))); O->SetNumberField(TEXT("revision"),S.revision);
    O->SetNumberField(TEXT("images"),R.Assets.ImageCount()); O->SetNumberField(TEXT("images_loaded"),R.Assets.LoadedImageCount());
    O->SetNumberField(TEXT("frames_uploaded"),R.FramesUploaded); O->SetBoolField(TEXT("texture_resource"),Texture && Texture->GetResource());
    O->SetBoolField(TEXT("null_rhi"),GUsingNullRHI); O->SetBoolField(TEXT("animation"),R.bAnimation);
    auto Config=MakeShared<FJsonObject>();
    Config->SetBoolField(TEXT("music"),R.bMusic);Config->SetBoolField(TEXT("sound"),R.bSound);
    Config->SetBoolField(TEXT("animation"),R.bAnimation);Config->SetBoolField(TEXT("unit_info"),R.bUnitInfo);
    if(const auto* Context=R.Story.SourceRuntime())
    {
        for(const auto& Pair:std::array<std::pair<uint32,const TCHAR*>,4>{{{0x1e61,TEXT("source_music")},{0x1e62,TEXT("source_sound")},{0x3af9,TEXT("source_simplified")},{0x1aab,TEXT("source_unit_info")}}})
        {uint32 Value=0;if(Context->ReadGlobal(Pair.first,1,Value).ok)Config->SetNumberField(Pair.second,Value);}
    }
    O->SetObjectField(TEXT("configuration"),Config); // desired DOS flags are distinct from audio mixer master gates
    O->SetObjectField(TEXT("source_menu"),R.Menus.StateJson());
    auto Treasure=MakeShared<FJsonObject>();Treasure->SetBoolField(TEXT("active"),false);
    if(const auto* Context=R.Story.SourceRuntime();Context && Context->State().pendingTreasure)
    {
        const auto& T=*Context->State().pendingTreasure;
        Treasure->SetBoolField(TEXT("active"),true);
        Treasure->SetNumberField(TEXT("stage"),static_cast<int32>(T.stage));
        Treasure->SetNumberField(TEXT("actor"),T.actor.value);Treasure->SetObjectField(TEXT("cell"),CellJson(T.cell));
        Treasure->SetNumberField(TEXT("selected"),R.TreasureIndex);Treasure->SetNumberField(TEXT("plane"),T.plane);
        Treasure->SetBoolField(TEXT("hidden"),T.hidden);Treasure->SetNumberField(TEXT("kind"),T.kind);
        Treasure->SetNumberField(TEXT("content"),T.content);Treasure->SetNumberField(TEXT("message_sid"),T.message);
        Treasure->SetNumberField(TEXT("exchanged_item"),T.exchangedItem.value);
        Treasure->SetBoolField(TEXT("consumed"),T.plane>=0 && T.plane<16 && Context->State().flags[T.plane]!=0);
        FString Why;
        auto Tokens=[&](int32 Id){TArray<TSharedPtr<FJsonValue>> Out;
            if(Id>=0)for(int32 V:R.ResolveSystemTokens(Id,Why))Out.Add(MakeShared<FJsonValueNumber>(V));return Out;};
        Treasure->SetArrayField(TEXT("header_tokens"),Tokens(T.hidden?428:421));
        Treasure->SetArrayField(TEXT("message_tokens"),Tokens(T.stage==fd2::SourceTreasureStage::ConfirmOpen?-1:T.message));
        Treasure->SetStringField(TEXT("error"),Why);
        uint32 Amount=0;Context->ReadGlobal(0x3ae1,4,Amount);
        Treasure->SetStringField(TEXT("gold_amount"),FString::Printf(TEXT("%u"),Amount));
        if(const auto* Unit=R.Game.FindUnit(T.actor))
        {
            Treasure->SetNumberField(TEXT("form"),Unit->form.value);
            Treasure->SetObjectField(TEXT("inventory_view"),R.Menus.TreasureInventoryJson(*Unit,R.TreasureIndex));
        }
        if(const auto* Item=R.Game.FindItem(fd2::ItemId(T.content));T.kind==0 && Item)
        {
            Treasure->SetStringField(TEXT("item_kind"),Item->type<21?TEXT("weapon"):Item->type<32?TEXT("armor"):TEXT("item"));
            FString Stat;int32 StatAmt=0;
            if(Item->type<21){Stat=TEXT("+AP");StatAmt=Item->attack;}
            else if(Item->type<32){Stat=TEXT("+DP");StatAmt=Item->defense;}
            else if(Item->type==32&&Item->effectKind==5){Stat=TEXT("+HP");StatAmt=Item->effectAmount;}
            else if(Item->type==32&&Item->effectKind==11){Stat=TEXT("+MP");StatAmt=Item->effectAmount;}
            Treasure->SetStringField(TEXT("item_stat"),Stat);
            Treasure->SetNumberField(TEXT("item_amount"),StatAmt);
        }
    }
    O->SetObjectField(TEXT("treasure"),Treasure);
    {
        auto GiveInfo=MakeShared<FJsonObject>();
        GiveInfo->SetBoolField(TEXT("active"),false);
        if(R.PlayerGiveRecipient.Valid() && R.PlayerGiveItem>=0 && R.PlayerGiveItem<8)
        {
            if(const auto* Giver=R.Game.FindUnit(R.Selected);Giver && !Giver->inventory[R.PlayerGiveItem].Empty())
            {
                const int32 GiveId=Giver->inventory[R.PlayerGiveItem].item.value;
                GiveInfo->SetBoolField(TEXT("active"),true);
                GiveInfo->SetNumberField(TEXT("giver"),R.Selected.value);
                GiveInfo->SetNumberField(TEXT("recipient"),R.PlayerGiveRecipient.value);
                GiveInfo->SetNumberField(TEXT("slot"),R.PlayerGiveItem);
                GiveInfo->SetNumberField(TEXT("item_id"),GiveId);
                if(const auto* Item=R.Game.FindItem(fd2::ItemId(GiveId)))
                {
                    GiveInfo->SetStringField(TEXT("item_kind"),Item->type<21?TEXT("weapon"):Item->type<32?TEXT("armor"):TEXT("item"));
                    FString Stat;int32 StatAmt=0;
                    if(Item->type<21){Stat=TEXT("+AP");StatAmt=Item->attack;}
                    else if(Item->type<32){Stat=TEXT("+DP");StatAmt=Item->defense;}
                    else if(Item->type==32&&Item->effectKind==5){Stat=TEXT("+HP");StatAmt=Item->effectAmount;}
                    else if(Item->type==32&&Item->effectKind==11){Stat=TEXT("+MP");StatAmt=Item->effectAmount;}
                    GiveInfo->SetStringField(TEXT("item_stat"),Stat);
                    GiveInfo->SetNumberField(TEXT("item_amount"),StatAmt);
                }
            }
        }
        O->SetObjectField(TEXT("player_give_info"),GiveInfo);
    }
    {
        TArray<TSharedPtr<FJsonValue>> MapTreasures;
        if(const auto* CurMap=R.Game.CurrentMap())
        {
            const int32 MapIdVal=CurMap->id.value;
            if(!R.CachedMapTreasures.Contains(MapIdVal))
            {
                TArray<FFd2DosRuntime::FMapTreasureCell> Parsed;
                if(const auto MapRow=Record(R.Assets.Data(),TEXT("maps"),MapIdVal))
                {
                    const auto& Tiles=ArrayAt(MapRow,TEXT("tiles"));
                    const auto& CellIds=ArrayAt(MapRow,TEXT("cell_ids"));
                    const auto& Controls=ArrayAt(MapRow,TEXT("shape_controls"));
                    for(int32 Y=0;Y<Tiles.Num()&&Y<CellIds.Num();++Y)
                    {
                        if(Tiles[Y]->Type!=EJson::Array||CellIds[Y]->Type!=EJson::Array)continue;
                        const auto& TRow=Tiles[Y]->AsArray();const auto& PRow=CellIds[Y]->AsArray();
                        for(int32 X=0;X<TRow.Num()&&X<PRow.Num();++X)
                        {
                            const int32 Tile=static_cast<int32>(TRow[X]->AsNumber())&0x3ff;
                            const int32 Plane=static_cast<int32>(PRow[X]->AsNumber())&31;
                            if(!Controls.IsValidIndex(Tile))continue;
                            const int32 Flags=IntAt(Controls[Tile]->AsObject(),TEXT("flags"),0);
                            if((Flags&0x60)!=0)
                                Parsed.Add({X,Y,Plane,(Flags&0x20)==0});
                        }
                    }
                }
                R.CachedMapTreasures.Add(MapIdVal,MoveTemp(Parsed));
            }
            const auto* Context=R.Story.SourceRuntime();
            const auto* PendingT=Context&&Context->State().pendingTreasure?&(*Context->State().pendingTreasure):nullptr;
            for(const auto& Entry:R.CachedMapTreasures.FindChecked(MapIdVal))
            {
                const bool bConsumed=Context && Entry.Plane>=0 && Entry.Plane<32 && Context->State().flags[Entry.Plane]!=0;
                const bool bOpeningNow=PendingT && PendingT->cell.x==Entry.X && PendingT->cell.y==Entry.Y &&
                    PendingT->stage!=fd2::SourceTreasureStage::ConfirmOpen && PendingT->message!=412 && PendingT->message!=424;
                auto TO=MakeShared<FJsonObject>();
                TO->SetNumberField(TEXT("x"),Entry.X);
                TO->SetNumberField(TEXT("y"),Entry.Y);
                TO->SetNumberField(TEXT("plane"),Entry.Plane);
                TO->SetBoolField(TEXT("hidden"),Entry.bHidden);
                TO->SetBoolField(TEXT("consumed"),bConsumed);
                TO->SetBoolField(TEXT("opened"),!Entry.bHidden && (bConsumed || bOpeningNow));
                MapTreasures.Add(MakeShared<FJsonValueObject>(TO));
            }
        }
        O->SetArrayField(TEXT("map_treasures"),MapTreasures);
    }
    O->SetNumberField(TEXT("source_menu_field_redraws"),R.SourceMenuFieldRedraws);
    O->SetNumberField(TEXT("player_move_menu_actor"),R.PlayerMoveMenuActor.value);
    O->SetNumberField(TEXT("player_resume_selection_actor"),R.PlayerResumeSelectionActor.value);
    O->SetNumberField(TEXT("player_target_return"),static_cast<int32>(R.PlayerTargetReturn));
    O->SetNumberField(TEXT("player_target_return_actor"),R.PlayerTargetReturnActor.value);
    O->SetNumberField(TEXT("player_give_recipient"),R.PlayerGiveRecipient.value);
    O->SetNumberField(TEXT("player_give_item"),R.PlayerGiveItem);
    O->SetNumberField(TEXT("player_teleport_from"),static_cast<int32>(R.PlayerTeleportFrom));
    O->SetNumberField(TEXT("player_teleport_target"),R.PlayerTeleportTarget.value);
    auto TargetSelection=MakeShared<FJsonObject>();
    TargetSelection->SetBoolField(TEXT("active"),R.PlayerTargetSelection.has_value());
    uint32 SourceCursorMode=0;
    if(const auto* Context=R.Story.SourceRuntime();Context && Context->ReadGlobal(0x1a83,4,SourceCursorMode).ok)
        TargetSelection->SetNumberField(TEXT("source_cursor_mode"),SourceCursorMode);
    if(R.PlayerTargetSelection)
    {
        const auto& Selection=*R.PlayerTargetSelection;
        TargetSelection->SetNumberField(TEXT("selector_mode"),Selection.selectorMode);
        TargetSelection->SetNumberField(TEXT("cursor_mode"),Selection.cursorMode);
        TargetSelection->SetNumberField(TEXT("actor"),Selection.request.actor.value);
        TargetSelection->SetNumberField(TEXT("range"),Selection.range);
        TargetSelection->SetNumberField(TEXT("minimum"),Selection.minimum);
        TargetSelection->SetNumberField(TEXT("camp_selector"),Selection.campSelector);
        TargetSelection->SetNumberField(TEXT("cycle_index"),R.PlayerTargetCycleIndex);
        TargetSelection->SetBoolField(TEXT("fixed_affected_targets"),Selection.fixedAffectedTargets);
        TargetSelection->SetObjectField(TEXT("origin"),CellJson(Selection.request.origin));
        TArray<TSharedPtr<FJsonValue>> Slots,Affected;
        for(const auto Slot:Selection.cycleSlots)Slots.Add(MakeShared<FJsonValueNumber>(Slot.value));
        for(const auto Slot:Selection.affectedTargets)Affected.Add(MakeShared<FJsonValueNumber>(Slot.value));
        TargetSelection->SetArrayField(TEXT("cycle_slots"),Slots);
        TargetSelection->SetArrayField(TEXT("affected_targets"),Affected);
        bool bCursorAccepted=false;
        R.PlayerTargetAccepts(R.Cursor,bCursorAccepted);
        TargetSelection->SetBoolField(TEXT("cursor_accepted"),bCursorAccepted);
        if(Selection.selectorMode==6)
        {
            TArray<TSharedPtr<FJsonValue>> ValidCells;
            ValidCells.Reserve(R.PlayerTeleportValidCells.Num());
            for(const auto& Cell:R.PlayerTeleportValidCells)
                ValidCells.Add(MakeShared<FJsonValueObject>(CellJson(Cell)));
            TargetSelection->SetArrayField(TEXT("valid_cells"),ValidCells);
        }
    }
    O->SetObjectField(TEXT("player_target_selection"),TargetSelection);
    O->SetNumberField(TEXT("title_available"),R.TitleCount);O->SetNumberField(TEXT("title_selected"),R.TitleIndex);
    if(R.Surface==ESurface::Title || R.Title.Active())
    {
        TSharedPtr<FJsonObject> State;FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(R.Title.StateJson()),State);
        if(State)O->SetObjectField(TEXT("title_presentation"),State);
    }
    else
    {
        static const TSharedRef<FJsonObject> OfflineTitle=[]()
        {
            auto T=MakeShared<FJsonObject>();
            T->SetBoolField(TEXT("active"),false);T->SetBoolField(TEXT("awaiting_key"),false);
            T->SetBoolField(TEXT("finished"),true);T->SetNumberField(TEXT("source_pc"),0);
            T->SetNumberField(TEXT("source_seconds"),0);T->SetNumberField(TEXT("scroll_row"),-1);
            T->SetNumberField(TEXT("ani"),0);T->SetNumberField(TEXT("ani_frame"),0);
            T->SetNumberField(TEXT("palette_chunk"),-1);T->SetNumberField(TEXT("available"),1);
            T->SetNumberField(TEXT("selected"),0);T->SetNumberField(TEXT("unit_allocation"),0);
            T->SetNumberField(TEXT("operation"),0);
            return T;
        }();
        O->SetObjectField(TEXT("title_presentation"),OfflineTitle);
    }
    if(R.Surface==ESurface::Title || R.TitleCaller.Active())
    {
        TSharedPtr<FJsonObject> State;FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(R.TitleCaller.StateJson()),State);
        if(State)O->SetObjectField(TEXT("title_caller"),State);
    }
    else
    {
        static const TSharedRef<FJsonObject> OfflineTitleCaller=[]()
        {
            auto C=MakeShared<FJsonObject>();
            C->SetBoolField(TEXT("active"),false);C->SetBoolField(TEXT("slots"),false);
            C->SetNumberField(TEXT("stage"),0);C->SetNumberField(TEXT("source_pc"),0);
            C->SetNumberField(TEXT("source_seconds"),0);C->SetNumberField(TEXT("choice"),0);
            return C;
        }();
        O->SetObjectField(TEXT("title_caller"),OfflineTitleCaller);
    }
    O->SetBoolField(TEXT("field_unit_info"),R.bUnitInfo);
    O->SetBoolField(TEXT("preserve_aspect"),R.bAspect); O->SetBoolField(TEXT("pending_action"),R.Game.HasPendingAction());
    O->SetNumberField(TEXT("menu"),static_cast<int32>(R.Menu)); O->SetNumberField(TEXT("menu_index"),R.MenuIndex);
    O->SetNumberField(TEXT("target_mode"),static_cast<int32>(R.Target)); O->SetNumberField(TEXT("selected"),R.Selected.value);
    O->SetBoolField(TEXT("move_preview_active"),S.movePreview.active);
    O->SetObjectField(TEXT("cursor"),CellJson(R.Cursor)); O->SetStringField(TEXT("notice"),R.Notice);
    auto Camera=MakeShared<FJsonObject>(); Camera->SetNumberField(TEXT("x_pixels"),R.CameraX); Camera->SetNumberField(TEXT("y_pixels"),R.CameraY);
    O->SetObjectField(TEXT("camera"),Camera); O->SetBoolField(TEXT("story_control_applied"),R.StoryControlApplied);
    if(R.Surface==ESurface::Town || R.Town.Active())
    {
        O->SetObjectField(TEXT("town"),R.Town.StateJson());
    }
    else
    {
        static const TSharedRef<FJsonObject> OfflineTown=[]()
        {
            auto T=MakeShared<FJsonObject>();
            T->SetBoolField(TEXT("active"),false);T->SetNumberField(TEXT("page"),-1);
            T->SetBoolField(TEXT("presentation_active"),false);T->SetBoolField(TEXT("promotion_text_active"),false);
            T->SetBoolField(TEXT("saving"),false);T->SetBoolField(TEXT("selling"),false);
            T->SetNumberField(TEXT("selection"),0);T->SetNumberField(TEXT("first_visible"),0);
            T->SetNumberField(TEXT("town_option"),0);T->SetNumberField(TEXT("menu_index"),0);
            T->SetArrayField(TEXT("rows"),{});T->SetArrayField(TEXT("party"),{});
            return T;
        }();
        O->SetObjectField(TEXT("town"),OfflineTown);
    }
    // Emit save-info counters after Menus.StateJson() and Town.StateJson() so any initial lazy pin read is reflected in this snapshot.
    O->SetNumberField(TEXT("save_info_disk_reads"),static_cast<double>(R.SaveInfoDiskReads));
    O->SetNumberField(TEXT("save_info_game_copies"),static_cast<double>(R.SaveInfoGameCopies));
    O->SetNumberField(TEXT("confirmation"),static_cast<int32>(R.Confirmation));
    O->SetNumberField(TEXT("confirmation_selection"),R.ConfirmationIndex);
    O->SetNumberField(TEXT("source_boundary_work"),R.SourceWork.Num()); O->SetNumberField(TEXT("source_phase_stage"),static_cast<int32>(S.sourcePhaseStage));
    const auto& Physical=S.pending.physical; auto Hit=MakeShared<FJsonObject>();
    Hit->SetBoolField(TEXT("active"),Physical.active); Hit->SetNumberField(TEXT("actor"),Physical.actor.value);
    Hit->SetNumberField(TEXT("target"),Physical.target.value); Hit->SetNumberField(TEXT("markers_total"),Physical.hitCount);
    Hit->SetNumberField(TEXT("markers_applied"),Physical.hitsApplied); Hit->SetNumberField(TEXT("total_damage"),Physical.result.damage);
    Hit->SetBoolField(TEXT("hit"),Physical.result.hit); Hit->SetBoolField(TEXT("critical"),Physical.result.critical);
    Hit->SetNumberField(TEXT("poison_rounds"),Physical.result.poisonRounds);O->SetObjectField(TEXT("physical_step"),Hit);
    // Presentation receives the already-selected rule targets in original order.
    // Selecting a closeup target must not reorder these steps or cast again.
    auto Action=MakeShared<FJsonObject>();const auto& Pending=S.pending;
    Action->SetBoolField(TEXT("active"),Pending.Active());Action->SetBoolField(TEXT("is_cast"),Pending.command==fd2::CommandKind::Cast);
    Action->SetNumberField(TEXT("actor"),Pending.actor.value);Action->SetNumberField(TEXT("spell"),Pending.sourceId);
    Action->SetNumberField(TEXT("step_cursor"),double(Pending.cursor));
    // Read-only rule metadata: never infer area from recipient count.
    const auto* ActionSpell=Pending.command==fd2::CommandKind::Cast?R.Game.FindSpell(fd2::SpellId(Pending.sourceId)):nullptr;
    Action->SetNumberField(TEXT("spell_area"),ActionSpell?ActionSpell->area:0);
    Action->SetBoolField(TEXT("spell_line"),ActionSpell&&ActionSpell->line);
    Action->SetObjectField(TEXT("center"),CellJson(Pending.center));
    TArray<TSharedPtr<FJsonValue>> TargetList;TSet<int32> TargetSlots;
    for(const auto& Step:Pending.steps)if(Step.kind==fd2::StepKind::SpellTarget&&!TargetSlots.Contains(Step.target.value))
    {TargetSlots.Add(Step.target.value);TargetList.Add(MakeShared<FJsonValueNumber>(Step.target.value));}
    Action->SetArrayField(TEXT("targets"),TargetList);O->SetObjectField(TEXT("source_action"),Action);
    static const TArray<TSharedPtr<FJsonValue>>& SmallUnitNums=[]()->const TArray<TSharedPtr<FJsonValue>>&
    {
        static TArray<TSharedPtr<FJsonValue>> Pool;
        Pool.Reserve(256);
        for(int32 V=0;V<256;++V)Pool.Add(MakeShared<FJsonValueNumber>(V));
        return Pool;
    }();
    const auto UnitJson=[&](const fd2::Unit& U)
    {
        auto V=MakeShared<FJsonObject>(); V->SetNumberField(TEXT("slot"),U.slot.value); V->SetNumberField(TEXT("character_id"),U.character.value);
        V->SetNumberField(TEXT("roster_record"),U.sourceRecord.value); V->SetNumberField(TEXT("camp"),static_cast<int32>(U.camp));
        V->SetNumberField(TEXT("name_sid"),U.sourceIdentityByte8+1);V->SetStringField(TEXT("name"),UTF8_TO_TCHAR(U.name.c_str()));V->SetNumberField(TEXT("facing"),U.facing);
        V->SetNumberField(TEXT("move"),U.move); V->SetNumberField(TEXT("form"),U.form.value); V->SetNumberField(TEXT("job"),U.job); V->SetNumberField(TEXT("level"),U.level);V->SetNumberField(TEXT("experience"),U.experience);
        auto Exact=MakeShared<FJsonObject>();
        for(const auto& Pair:std::initializer_list<std::pair<const TCHAR*,fd2::Number>>{{TEXT("level"),U.level},{TEXT("experience"),U.experience},{TEXT("hp"),U.hp},{TEXT("max_hp"),U.maxHp},{TEXT("mp"),U.mp},{TEXT("max_mp"),U.maxMp},{TEXT("attack"),U.attack},{TEXT("defense"),U.defense}})
            Exact->SetStringField(Pair.first,LexToString(static_cast<int64>(Pair.second)));
        V->SetObjectField(TEXT("exact_numbers"),Exact);
        V->SetObjectField(TEXT("cell"),CellJson(U.cell)); V->SetNumberField(TEXT("hp"),U.hp); V->SetNumberField(TEXT("max_hp"),U.maxHp);
        V->SetNumberField(TEXT("mp"),U.mp); V->SetNumberField(TEXT("max_mp"),U.maxMp); V->SetNumberField(TEXT("attack"),U.attack);
        V->SetNumberField(TEXT("defense"),U.defense); V->SetNumberField(TEXT("hit"),U.hit); V->SetNumberField(TEXT("evade"),U.evade); V->SetBoolField(TEXT("acted"),U.acted); V->SetBoolField(TEXT("alive"),U.Alive()); V->SetBoolField(TEXT("dead"),U.dead);
        V->SetNumberField(TEXT("spell_mask"),static_cast<double>(U.spellMask));
        TArray<TSharedPtr<FJsonValue>> Items; Items.Reserve(8);
        for(const auto& I:U.inventory) { auto Item=MakeShared<FJsonObject>(); Item->SetNumberField(TEXT("id"),I.item.value); Item->SetNumberField(TEXT("flags"),I.flags); Items.Add(MakeShared<FJsonValueObject>(Item)); }
        V->SetArrayField(TEXT("inventory"),Items);
        TArray<TSharedPtr<FJsonValue>> Status; Status.Reserve(6);
        for(auto N:U.status) Status.Add((N>=0 && N<SmallUnitNums.Num())?SmallUnitNums[N]:MakeShared<FJsonValueNumber>(N));
        V->SetArrayField(TEXT("status"),Status);
        return V;
    };
    if(!R.bCachedUnitsPartyReady ||
       R.CachedUnresolvedCount!=R.Game.Data().unresolvedRules.size() ||
       !AreUnitsIdenticalForDiag(S.units,R.CachedDiagUnitsKey) ||
       !AreUnitsIdenticalForDiag(S.party,R.CachedDiagPartyKey))
    {
        auto FragObj=MakeShared<FJsonObject>();
        TArray<TSharedPtr<FJsonValue>> Units,Party;
        Units.Reserve(static_cast<int32>(S.units.size()));
        Party.Reserve(static_cast<int32>(S.party.size()));
        for(const auto& U:S.units) Units.Add(MakeShared<FJsonValueObject>(UnitJson(U)));
        for(int32 I=0;I<static_cast<int32>(S.party.size());++I)
        { auto V=UnitJson(S.party[I]);V->SetNumberField(TEXT("party_index"),I);Party.Add(MakeShared<FJsonValueObject>(V)); }
        FragObj->SetArrayField(TEXT("units"),Units);
        FragObj->SetArrayField(TEXT("party"),Party);
        TArray<TSharedPtr<FJsonValue>> Unresolved;
        for(const auto& Gap:R.Game.Data().unresolvedRules) Unresolved.Add(MakeShared<FJsonValueString>(UTF8_TO_TCHAR(Gap.c_str())));
        FragObj->SetArrayField(TEXT("unresolved_rules"),Unresolved);
        const FString FullFrag=JsonString(FragObj);
        R.CachedUnitsPartyJsonFragment=FullFrag.Len()>=2?FullFrag.Mid(1,FullFrag.Len()-2):FString();
        R.CachedDiagUnitsArray=MoveTemp(Units);
        R.CachedDiagPartyArray=MoveTemp(Party);
        R.CachedDiagUnresolvedArray=MoveTemp(Unresolved);
        R.CachedDiagUnitsKey=S.units;
        R.CachedDiagPartyKey=S.party;
        R.CachedUnresolvedCount=R.Game.Data().unresolvedRules.size();
        R.bCachedUnitsPartyReady=true;
    }
    if(bAttachUnitsPartyArrays)
    {
        O->SetArrayField(TEXT("units"),R.CachedDiagUnitsArray);
        O->SetArrayField(TEXT("party"),R.CachedDiagPartyArray);
        O->SetArrayField(TEXT("unresolved_rules"),R.CachedDiagUnresolvedArray);
    }
    if(bExternalPresentation && !View.IsValid() && R.PendingCapture.IsEmpty() && R.bReady && R.bDirty)
        const_cast<FFd2DosRuntime&>(R).SyncExternalFieldPresentation();
    O->SetNumberField(TEXT("field_highlight_lut"),R.Field.HighlightLookupId());
    O->SetObjectField(TEXT("field_presentation"),R.Field.PresentationState(S.map.value,FIntPoint(R.Cursor.x,R.Cursor.y)));
    O->SetNumberField(TEXT("field_palette_phase"),R.Field.PaletteCyclePhase());
    TArray<TSharedPtr<FJsonValue>> Events; for(const auto& E:R.RecentEvents)
    { auto V=MakeShared<FJsonObject>(); V->SetNumberField(TEXT("kind"),static_cast<int32>(E.kind)); V->SetNumberField(TEXT("actor"),E.actor.value); V->SetNumberField(TEXT("target"),E.target.value); V->SetNumberField(TEXT("value"),E.value); V->SetNumberField(TEXT("detail"),E.detail); Events.Add(MakeShared<FJsonValueObject>(V)); }
    O->SetArrayField(TEXT("recent_events"),Events);
    if(Audio) O->SetObjectField(TEXT("audio"),Audio->Diagnostics());
    O->SetObjectField(TEXT("battle_presentation"),bExternalPresentation&&(R.Special.BladeVisible()||R.Special.SummonVisible())?R.Special.BattlePresentation():R.Battle.Diagnostics());
    O->SetObjectField(TEXT("field_effect_presentation"),R.FieldEffects.Diagnostics());
    O->SetObjectField(TEXT("field_physical_presentation"),R.FieldPhysical.Diagnostics());
    O->SetObjectField(TEXT("special_presentation"),R.Special.Diagnostics());
    auto StoryState=R.Story.StateJson();
    StoryState->SetBoolField(TEXT("source_story_drama_active"),R.Story.SourceStoryDramaActive());
    StoryState->SetNumberField(TEXT("source_drama_pc"),R.Story.SourceDramaPc());
    StoryState->SetNumberField(TEXT("source_drama_record"),R.Story.SourceDramaRecord());
    StoryState->SetBoolField(TEXT("source_story_walk_active"),R.Story.SourceStoryWalkActive());
    StoryState->SetNumberField(TEXT("source_story_walk_pc"),R.Story.SourceStoryWalkPc());
    StoryState->SetNumberField(TEXT("source_story_walk_slot"),R.Story.SourceStoryWalkSlot());
    StoryState->SetBoolField(TEXT("source_story_wait_active"),R.Story.SourceStoryWaitActive());
    StoryState->SetBoolField(TEXT("awaiting_source_battle"),R.Story.Presentation().AwaitingSourceBattle);
    O->SetObjectField(TEXT("story"),StoryState);
    {
        auto StoryReward=MakeShared<FJsonObject>();
        StoryReward->SetBoolField(TEXT("active"),false);
        if(R.Story.IsSourceRewardActive())
        {
            const auto& Pres=R.Story.Presentation();
            const int32 ChoiceKind=StoryState->GetIntegerField(TEXT("source_choice_kind"));
            const int32 ChoiceSel=StoryState->GetIntegerField(TEXT("source_choice_selected"));
            const bool bLayoutReady=StoryState->GetBoolField(TEXT("source_choice_layout_ready"));
            const bool bSkipPending=StoryState->GetBoolField(TEXT("text_skip_key_pending"));
            const int32 ActorSlot=R.Story.SourceRewardActorSlot();
            const auto* Unit=ActorSlot>=0?R.Game.FindUnit(fd2::RuntimeSlot(ActorSlot)):nullptr;
            int32 Stage=-1,MessageSid=-1,Selected=0;
            bool bTransitionHold=false,bChoiceReady=false;
            if(Pres.AwaitingSourceChoice && ChoiceKind==2)
            {
                Stage=3;MessageSid=433;Selected=ChoiceSel;bChoiceReady=bLayoutReady;
            }
            else if(Pres.AwaitingSourceChoice && ChoiceKind==1)
            {
                Stage=2;MessageSid=Pres.TextEntry>=0?Pres.TextEntry:433;Selected=ChoiceSel;bChoiceReady=true;
            }
            else if(Pres.DialogVisible && Pres.TextChunk==0)
            {
                if(Pres.TextEntry==432 || Pres.TextEntry==422)
                {
                    Stage=1;MessageSid=Pres.TextEntry;bTransitionHold=bSkipPending;
                }
                else if(Pres.TextEntry==433)
                {
                    Stage=2;MessageSid=433;bTransitionHold=false;bChoiceReady=false;
                }
                else if(Pres.TextEntry==434 || Pres.TextEntry==435 || Pres.TextEntry==480)
                {
                    Stage=4;MessageSid=Pres.TextEntry;bTransitionHold=bSkipPending;
                }
            }
            else if(!Pres.DialogVisible && !Pres.AwaitingSourceChoice)
            {
                if(Pres.SourcePc>=0x181b2u && Pres.SourcePc<0x18202u)
                {
                    Stage=1;MessageSid=432;bTransitionHold=true;
                }
                else if(Pres.SourcePc>=0x18267u && Pres.SourcePc<=0x182dfu)
                {
                    Stage=4;MessageSid=434;bTransitionHold=true;
                }
            }
            if(Stage>=1)
            {
                const auto* Context=R.Story.SourceRuntime();
                uint32 RawItemSid=0,GoldAmt=0;
                int32 ContentItemId=-1;
                if(Context && Context->ReadGlobal(0x3ad9,4,RawItemSid).ok && RawItemSid>=181u && RawItemSid<181u+256u)
                    ContentItemId=static_cast<int32>(RawItemSid)-181;
                if(Context)Context->ReadGlobal(0x3ae1,4,GoldAmt);
                FString Why;
                TArray<TSharedPtr<FJsonValue>> EmptyHeader,MsgTokens;
                if(MessageSid>=0)
                {
                    for(int32 V:R.ResolveSystemTokens(MessageSid,Why))MsgTokens.Add(MakeShared<FJsonValueNumber>(V));
                }
                StoryReward->SetBoolField(TEXT("active"),true);
                StoryReward->SetNumberField(TEXT("stage"),Stage);
                StoryReward->SetBoolField(TEXT("transition_hold"),bTransitionHold);
                StoryReward->SetBoolField(TEXT("choice_ready"),bChoiceReady);
                StoryReward->SetBoolField(TEXT("layout_ready"),bLayoutReady);
                StoryReward->SetBoolField(TEXT("text_printing"),Pres.TextPrinting);
                StoryReward->SetBoolField(TEXT("awaiting_confirmation"),Pres.AwaitingConfirmation);
                StoryReward->SetNumberField(TEXT("actor"),ActorSlot);
                StoryReward->SetObjectField(TEXT("cell"),CellJson(Unit?Unit->cell:fd2::Cell{Pres.CursorCell.X,Pres.CursorCell.Y}));
                StoryReward->SetNumberField(TEXT("selected"),Selected);
                StoryReward->SetNumberField(TEXT("kind"),MessageSid==435?1:0);
                StoryReward->SetNumberField(TEXT("content"),ContentItemId);
                StoryReward->SetNumberField(TEXT("message_sid"),MessageSid);
                StoryReward->SetNumberField(TEXT("form"),Unit?Unit->form.value:Pres.SpeakerPortrait);
                StoryReward->SetStringField(TEXT("gold_amount"),FString::Printf(TEXT("%u"),GoldAmt));
                StoryReward->SetArrayField(TEXT("header_tokens"),EmptyHeader);
                StoryReward->SetArrayField(TEXT("message_tokens"),MsgTokens);
                StoryReward->SetStringField(TEXT("error"),Why);
                if(Unit)
                {
                    StoryReward->SetObjectField(TEXT("inventory_view"),R.Menus.TreasureInventoryJson(*Unit,Stage==3?Selected:0));
                }
                if(ContentItemId>=0 && MessageSid!=435)
                {
                    if(const auto* Item=R.Game.FindItem(fd2::ItemId(ContentItemId)))
                    {
                        StoryReward->SetStringField(TEXT("item_kind"),Item->type<21?TEXT("weapon"):Item->type<32?TEXT("armor"):TEXT("item"));
                        FString Stat;int32 StatAmt=0;
                        if(Item->type<21){Stat=TEXT("+AP");StatAmt=Item->attack;}
                        else if(Item->type<32){Stat=TEXT("+DP");StatAmt=Item->defense;}
                        else if(Item->type==32&&Item->effectKind==5){Stat=TEXT("+HP");StatAmt=Item->effectAmount;}
                        else if(Item->type==32&&Item->effectKind==11){Stat=TEXT("+MP");StatAmt=Item->effectAmount;}
                        StoryReward->SetStringField(TEXT("item_stat"),Stat);
                        StoryReward->SetNumberField(TEXT("item_amount"),StatAmt);
                    }
                }
            }
        }
        O->SetObjectField(TEXT("story_reward"),StoryReward);
    }
    if(R.Surface==ESurface::GameOver || R.GameOver.Active())
    {
        TSharedPtr<FJsonObject> GameOverState;FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(R.GameOver.StateJson()),GameOverState);
        if(GameOverState)O->SetObjectField(TEXT("gameover"),GameOverState);
    }
    else
    {
        static const TSharedRef<FJsonObject> OfflineGameOver=[]()
        {
            auto G=MakeShared<FJsonObject>();
            G->SetBoolField(TEXT("active"),false);G->SetBoolField(TEXT("finished"),false);
            G->SetNumberField(TEXT("source_pc"),0);G->SetNumberField(TEXT("source_seconds"),0);
            G->SetNumberField(TEXT("palette_level"),0);G->SetBoolField(TEXT("archive79_alive"),false);
            G->SetNumberField(TEXT("archive_loaded_at"),0);G->SetNumberField(TEXT("archive_freed_at"),0);
            G->SetBoolField(TEXT("awaiting_key"),false);G->SetNumberField(TEXT("title_entry_pc"),0x1cfdc);
            return G;
        }();
        O->SetObjectField(TEXT("gameover"),OfflineGameOver);
    }
    O->SetNumberField(TEXT("source_movement_frame_copies"),R.SourceMovementFrameCopies);
    O->SetBoolField(TEXT("source_movement_frame_ready"),R.SourceMovementFrameReady);
    return O;
}
} // namespace

TSharedPtr<FJsonObject> UFd2DosGameInstance::GetDiagnosticsJsonObject() const
{
    return BuildDiagnosticsJsonObjectInternal(Runtime.Get(), bExternalPresentation, View, Texture, Audio, /*bAttachUnitsPartyArrays=*/true);
}

FString UFd2DosGameInstance::GetDiagnosticsJson() const
{
    auto O=BuildDiagnosticsJsonObjectInternal(Runtime.Get(), bExternalPresentation, View, Texture, Audio, /*bAttachUnitsPartyArrays=*/false);
    if(!Runtime) return JsonString(O);
    const auto& R=*Runtime;
    FString Out=JsonString(O);
    if(Out.Len()>=2 && Out[Out.Len()-1]==TEXT('}') && !R.CachedUnitsPartyJsonFragment.IsEmpty())
    {
        Out.RemoveAt(Out.Len()-1,1,EAllowShrinking::No);
        Out.AppendChar(TEXT(','));
        Out.Append(R.CachedUnitsPartyJsonFragment);
        Out.AppendChar(TEXT('}'));
    }
    return Out;
}

FString UFd2DosGameInstance::SubmitCommandJson(const FString& Request)
{
    if(!Runtime || !Runtime->bReady) return JsonString(Reply(false,Runtime ? Runtime->Error : TEXT("No runtime")));
    TSharedPtr<FJsonObject> O; if(!FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Request),O) || !O) return JsonString(Reply(false,TEXT("Invalid JSON object")));
    auto& R=*Runtime; const FString Action=StringAt(O,TEXT("action")); fd2::CommandResult Result{false,"Unknown command"};
    const fd2::RuntimeSlot Actor(IntAt(O,TEXT("actor"),R.Selected.value)); const fd2::Cell Cell{IntAt(O,TEXT("x"),R.Cursor.x),IntAt(O,TEXT("y"),R.Cursor.y)};
    if(Action==TEXT("key"))
    {
        bool Shift=false,Ctrl=false,Alt=false; O->TryGetBoolField(TEXT("shift"),Shift); O->TryGetBoolField(TEXT("ctrl"),Ctrl); O->TryGetBoolField(TEXT("alt"),Alt);
        const bool Handled=HandleKey(FKey(*StringAt(O,TEXT("key"))),Shift,Ctrl,Alt);
        return JsonString(Reply(Handled,Handled ? TEXT("Input delivered") : TEXT("Unhandled key")));
    }
    if(Action==TEXT("pointer")) { HandlePointer(FVector2D(IntAt(O,TEXT("x")),IntAt(O,TEXT("y"))),O->HasField(TEXT("click")) && O->GetBoolField(TEXT("click")),O->HasField(TEXT("cancel")) && O->GetBoolField(TEXT("cancel"))); return JsonString(Reply(true)); }
    if(R.Surface==ESurface::GameOver && Action!=TEXT("movement"))
        return JsonString(Reply(false,TEXT("Original205A4 owns input until the automatic title return")));
    if(R.Surface==ESurface::Title && Action!=TEXT("new_game") && Action!=TEXT("start_game") &&
       Action!=TEXT("load") && Action!=TEXT("settings") && Action!=TEXT("movement"))
        return JsonString(Reply(false,TEXT("Original1CFDC owns input; deliver keys to its original poll boundaries")));
    if(Action==TEXT("new_game")) {
        const FString Mode=StringAt(O,TEXT("difficulty"),TEXT("normal"));
        if(Mode!=TEXT("normal") && Mode!=TEXT("easy") && Mode!=TEXT("beginner"))return JsonString(Reply(false,TEXT("Unknown difficulty")));
        Result=R.Start(IntAt(O,TEXT("chapter"),1),IntAt(O,TEXT("seed"),0),DifficultyFromName(Mode));
    }
    else if(Action==TEXT("start_game")) Result=R.StartStory(IntAt(O,TEXT("seed"),0));
#if WITH_DEV_AUTOMATION_TESTS
    else if(Action==TEXT("audit_event") && GIsEditor)
    {
        // Explicit D-table component input for isolated chapter checks.
        // The caller supplies the event/actor; this does not certify that
        // a turn, cell or combat condition naturally triggered the event.
        const int32 Event=IntAt(O,TEXT("event"),-1);FString Why;
        if(R.Surface!=ESurface::Field || !R.Error.IsEmpty() || !R.SourceWork.IsEmpty() ||
           R.Game.HasPendingAction() || R.Game.State().sourcePhaseStage!=fd2::SourcePhaseStage::None ||
           R.Story.SourcePlayerPhaseCallerActive() || !R.Story.RequireIdleCampaign(Why) ||
           Event<0 || Event>=90 || !R.Game.FindUnit(Actor))
            Result={false,"Event audit requires an idle isolated field and a valid D event/actor"};
        else
        {
            const bool Began=R.Story.BeginEvent(Event,Actor.value,Why);
            Result={Began,Began?"Original D event component started":TCHAR_TO_UTF8(*Why)};
            if(Began){R.ResetInput();R.StoryControlApplied=false;R.bDirty=true;}
        }
    }
    else if(Action==TEXT("audit_outro") && GIsEditor)
    {
        // Declared post-victory component input. Combat is not performed or
        // certified by this command; A/Town/B still run their original code.
        FString Why;
        if(R.Surface!=ESurface::Field || !R.Error.IsEmpty() || !R.SourceWork.IsEmpty() ||
           R.Game.HasPendingAction() || R.Game.State().sourcePhaseStage!=fd2::SourcePhaseStage::None ||
           R.Story.SourcePlayerPhaseCallerActive() || !R.Story.RequireIdleCampaign(Why))
            Result={false,"Transition audit requires an idle isolated campaign field"};
        else
        {
            Result=R.Game.ResolveStoryOutcome(fd2::BattleOutcome::Victory);
            if(Result)
            {
                const bool Began=R.Story.StartDispatch({fd2::SourceDispatchKind::Outro,R.Game.State().chapter},Why);
                if(Began)R.Story.Pump();
                if(R.Story.Presentation().Faulted)Why=R.Story.Presentation().Error;
                Result={Began && Why.IsEmpty(),Why.IsEmpty()?"Original post-victory component started":TCHAR_TO_UTF8(*Why)};
                R.ResetInput();R.StoryControlApplied=false;R.bDirty=true;
            }
        }
    }
    else if((Action==TEXT("audit_swordsaint")||Action==TEXT("audit_hero")||Action==TEXT("audit_hawat_form")||Action==TEXT("audit_tieno_form")||Action==TEXT("audit_silia_form")) && bExternalPresentation && FParse::Param(FCommandLine::Get(),TEXT("DragonComponentAudit")))
    {
        // Isolated form-consumer prerequisite. Optional durable/miss cases
        // supply declared target HP/evasion, never a hit result or RNG seed.
        // Original battle commands remain authoritative; no promotion claim.
        FString Why;auto* Context=R.Story.SourceRuntime();const auto* Saul=R.Game.FindUnit(fd2::RuntimeSlot(0));
        if(R.Surface!=ESurface::Field||R.Game.State().chapter.value!=2||!Context||!Saul||Saul->form.value!=0||
           !R.Error.IsEmpty()||!R.SourceWork.IsEmpty()||R.Game.HasPendingAction()||!R.Story.RequireIdleCampaign(Why))
            Result={false,"Form fixture requires the isolated idle chapter-two Saul record"};
        else
        {
            // These form consumers share the declared Saul fixture; this
            // does not claim their campaign join, identity or statistics.
            const uint32 Form=Action==TEXT("audit_hero")?50:Action==TEXT("audit_hawat_form")?3:Action==TEXT("audit_tieno_form")?2:Action==TEXT("audit_silia_form")?8:32;
            bool Ok=Context->WriteMemory(fd2::SourceRuntimeContext::UnitBuffer+7,1,Form)==fd2::VmMemoryResult::Handled;
            const FString Probe=StringAt(O,TEXT("probe"));
            if(Probe==TEXT("durable")||Probe==TEXT("miss")||Probe==TEXT("evade")||(Action==TEXT("audit_silia_form")&&Probe==TEXT("defeat")))
            {
                const auto* Target=R.Game.FindUnit(fd2::RuntimeSlot(16));Ok&=Target&&Target->form.value==96;
                const uint32 Base=fd2::SourceRuntimeContext::UnitBuffer+16*80;
                if(Ok)Ok=Context->WriteMemory(Base+0x40,2,200)==fd2::VmMemoryResult::Handled&&
                    Context->WriteMemory(Base+0x42,2,200)==fd2::VmMemoryResult::Handled;
                if(Ok&&Probe==TEXT("miss"))Ok=Context->WriteMemory(Base+0x4e,2,2000)==fd2::VmMemoryResult::Handled;
                if(Ok&&Probe==TEXT("evade"))Ok=Context->WriteMemory(fd2::SourceRuntimeContext::UnitBuffer+0x4e,2,2000)==fd2::VmMemoryResult::Handled;
                // Explicit isolated casualty prerequisite. Original enemy-right
                // counter, hit roll, damage and game-over boundary remain intact.
                if(Ok&&Action==TEXT("audit_silia_form")&&Probe==TEXT("defeat"))Ok=Context->WriteMemory(fd2::SourceRuntimeContext::UnitBuffer+0x40,2,1)==fd2::VmMemoryResult::Handled;
            }
            Result={Ok,Ok?"Explicit form prerequisites supplied; hit result and RNG untouched":"Original form fixture write failed"};R.bDirty=true;
        }
    }
    else if(Action==TEXT("audit_battle_form") && bExternalPresentation && FParse::Param(FCommandLine::Get(),TEXT("DragonComponentAudit")))
    {
        // Parameterized isolated battle-form prerequisite for slot 0 vs slot 16
        // on the idle chapter-two fixture (including special18-review-*.fd2).
        // Supplies only declared form/HP/evasion; Fd2Core rules & RNG untouched.
        const int32 Form=IntAt(O,TEXT("form"),-1),EnemyForm=IntAt(O,TEXT("enemy_form"),-1);
        const FString Probe=StringAt(O,TEXT("probe"),TEXT("durable"));
        FString Why;auto* Context=R.Story.SourceRuntime();
        const auto* Caster=R.Game.FindUnit(fd2::RuntimeSlot(0));
        const auto* Enemy=R.Game.FindUnit(fd2::RuntimeSlot(16));
        if(R.Surface!=ESurface::Field||R.Game.State().chapter.value!=2||!Context||
           !Caster||Caster->camp!=fd2::Camp::Friend||Caster->cell.x!=16||Caster->cell.y!=14||
           !Enemy||Enemy->camp!=fd2::Camp::Enemy||Enemy->cell.x!=15||Enemy->cell.y!=14||
           Form<0||Form>140||(Caster->form.value!=0&&Caster->form.value!=Form)||
           (Probe!=TEXT("durable")&&Probe!=TEXT("defeat")&&Probe!=TEXT("player_defeat")&&Probe!=TEXT("miss")&&Probe!=TEXT("evade"))||
           !R.Error.IsEmpty()||!R.SourceWork.IsEmpty()||R.Game.HasPendingAction()||!R.Story.RequireIdleCampaign(Why))
            Result={false,"audit_battle_form requires idle chapter-two slot0(16,14) vs slot16(15,14)"};
        else
        {
            const uint32 Base0=fd2::SourceRuntimeContext::UnitBuffer,Base16=Base0+16*80;
            bool Ok=Context->WriteMemory(Base0+7,1,Form)==fd2::VmMemoryResult::Handled;
            if(Ok&&EnemyForm>=0)Ok=Context->WriteMemory(Base16+7,1,EnemyForm)==fd2::VmMemoryResult::Handled;
            if(Ok&&EnemyForm==135)for(uint32 K=0;K<8;++K)Ok&=Context->WriteMemory(Base16+0x0a+K*2,1,0x80)==fd2::VmMemoryResult::Handled;
            if(Ok&&Probe==TEXT("defeat"))
                Ok=Context->WriteMemory(Base16+0x40,2,10)==fd2::VmMemoryResult::Handled&&Context->WriteMemory(Base16+0x42,2,28)==fd2::VmMemoryResult::Handled;
            else if(Ok&&Probe==TEXT("player_defeat"))
                Ok=Context->WriteMemory(Base0+0x40,2,1)==fd2::VmMemoryResult::Handled&&Context->WriteMemory(Base0+0x42,2,250)==fd2::VmMemoryResult::Handled&&
                   Context->WriteMemory(Base16+0x40,2,250)==fd2::VmMemoryResult::Handled&&Context->WriteMemory(Base16+0x42,2,250)==fd2::VmMemoryResult::Handled;
            else if(Ok)
                for(uint32 U:{Base0,Base16})Ok&=Context->WriteMemory(U+0x40,2,250)==fd2::VmMemoryResult::Handled&&Context->WriteMemory(U+0x42,2,250)==fd2::VmMemoryResult::Handled;
            if(Ok&&Probe==TEXT("miss"))Ok=Context->WriteMemory(Base16+0x4e,2,2000)==fd2::VmMemoryResult::Handled;
            if(Ok&&Probe==TEXT("evade"))Ok=Context->WriteMemory(Base0+0x4e,2,2000)==fd2::VmMemoryResult::Handled;
            Result={Ok,Ok?"Parameterized battle-form prerequisites supplied; original action and RNG untouched":"audit_battle_form write failed"};
            R.bDirty=true;
        }
    }
    else if(Action==TEXT("audit_blaze") && bExternalPresentation && FParse::Param(FCommandLine::Get(),TEXT("DragonComponentAudit")))
    {
        const int32 Count=IntAt(O,TEXT("count"),4);const FString Probe=StringAt(O,TEXT("probe"),TEXT("lethal"));
        FString Why;auto* Context=R.Story.SourceRuntime();const auto* Caster=R.Game.FindUnit(fd2::RuntimeSlot(0));
        bool Valid=Caster&&(Caster->form.value==0||Caster->form.value==34)&&Caster->camp==fd2::Camp::Friend&&Caster->cell.x==16&&Caster->cell.y==14&&
            Count>=1&&Count<=12&&(Probe==TEXT("lethal")||Probe==TEXT("durable")||Probe==TEXT("mixed"));
        const int32 EnemySlots[]={11,12,15,16,17,18,19,20,21,22,23,24};
        for(int32 Slot:EnemySlots){const auto* U=R.Game.FindUnit(fd2::RuntimeSlot(Slot));Valid&=U&&U->Alive()&&U->camp==fd2::Camp::Enemy;}
        if(!Valid||R.Surface!=ESurface::Field||R.Game.State().chapter.value!=2||R.Game.State().phase!=fd2::Camp::Friend||!Context||
           !R.Error.IsEmpty()||!R.SourceWork.IsEmpty()||R.Game.HasPendingAction()||!R.Story.RequireIdleCampaign(Why))
            Result={false,"Blaze audit requires isolated idle chapter-two original enemy records"};
        else
        {
            Result={true,"Explicit Skill 29 area positions/form/MP/HP prerequisites only; original special handler owns targets, damage and RNG"};
            const auto Write=[&](uint32 Slot,uint32 Offset,uint32 Width,uint32 Value)
            {if(Result&&Context->WriteMemory(fd2::SourceRuntimeContext::UnitBuffer+Slot*80+Offset,Width,Value)!=fd2::VmMemoryResult::Handled)Result={false,"Blaze prerequisite write failed"};};
            const FIntPoint Offset[]={{1,1},{-2,0},{2,0},{-1,1},{1,0},{-1,0},{0,1},{0,-1},{0,2},{0,-2},{1,-1},{-1,-1}};
            const FIntPoint Center(20,15);
            for(int32 Slot=1;Slot<5;++Slot){Write(Slot,0,1,14);Write(Slot,1,1,12+Slot);}
            Write(0,7,1,34);Write(0,0,1,Center.X);Write(0,1,1,Center.Y);Write(0,0x3c,1,0);
            Write(0,0x40,2,250);Write(0,0x42,2,250);Write(0,0x44,2,500);Write(0,0x46,2,500);Write(0,0x48,2,55);
            for(uint32 Byte=0;Byte<5;++Byte)Write(0,0x1a+Byte,1,((std::uint64_t{1}<<29)>>(Byte*8))&255);
            for(int32 I=0;I<12;++I)
            {
                const int32 Slot=EnemySlots[I];const bool Inside=I<Count;
                Write(Slot,0,1,Inside?Center.X+Offset[I].X:5+I);Write(Slot,1,1,Inside?Center.Y+Offset[I].Y:5);
                const bool Lethal=Probe==TEXT("lethal")||(Probe==TEXT("mixed")&&(I%2==0));
                Write(Slot,0x40,2,Lethal?28:400);Write(Slot,0x42,2,Lethal?28:400);
                Write(Slot,0x21,1,I==0?12:2);
            }
            R.bDirty=true;
        }
    }
    else if(Action==TEXT("audit_sonic") && bExternalPresentation && FParse::Param(FCommandLine::Get(),TEXT("DragonComponentAudit")))
    {
        const int32 Count=IntAt(O,TEXT("count"),3);
        const int32 StartDist=IntAt(O,TEXT("start_dist"),Count<=3?2:1);
        const FString Dir=StringAt(O,TEXT("dir"),TEXT("west"));
        const FString Probe=StringAt(O,TEXT("probe"),TEXT("lethal"));
        FIntPoint Step(-1,0);
        bool DirValid=true;
        if(Dir==TEXT("west"))Step=FIntPoint(-1,0);
        else if(Dir==TEXT("east"))Step=FIntPoint(1,0);
        else if(Dir==TEXT("south"))Step=FIntPoint(0,1);
        else if(Dir==TEXT("north"))Step=FIntPoint(0,-1);
        else DirValid=false;
        FString Why;auto* Context=R.Story.SourceRuntime();const auto* Caster=R.Game.FindUnit(fd2::RuntimeSlot(0));
        bool Valid=DirValid&&Caster&&(Caster->form.value==0||Caster->form.value==18||Caster->form.value==34)&&
            Caster->camp==fd2::Camp::Friend&&Caster->cell.x==16&&Caster->cell.y==14&&
            Count>=1&&Count<=4&&StartDist>=1&&StartDist<=4&&(StartDist+Count-1)<=4&&
            (Probe==TEXT("lethal")||Probe==TEXT("durable")||Probe==TEXT("mixed"));
        const int32 EnemySlots[]={11,12,15,16,17,18,19,20,21,22,23,24};
        for(int32 Slot:EnemySlots){const auto* U=R.Game.FindUnit(fd2::RuntimeSlot(Slot));Valid&=U&&U->Alive()&&U->camp==fd2::Camp::Enemy;}
        if(!Valid||R.Surface!=ESurface::Field||R.Game.State().chapter.value!=2||R.Game.State().phase!=fd2::Camp::Friend||!Context||
           !R.Error.IsEmpty()||!R.SourceWork.IsEmpty()||R.Game.HasPendingAction()||!R.Story.RequireIdleCampaign(Why))
            Result={false,"Sonic audit requires isolated idle chapter-two original enemy records"};
        else
        {
            Result={true,"Explicit Skill 30 line-ray positions/form/MP/HP prerequisites only; original special handler owns targets, damage and RNG"};
            const auto Write=[&](uint32 Slot,uint32 Offset,uint32 Width,uint32 Value)
            {if(Result&&Context->WriteMemory(fd2::SourceRuntimeContext::UnitBuffer+Slot*80+Offset,Width,Value)!=fd2::VmMemoryResult::Handled)Result={false,"Sonic prerequisite write failed"};};
            const FIntPoint CasterOrigin(20,15);
            for(int32 Slot=1;Slot<5;++Slot){Write(Slot,0,1,14);Write(Slot,1,1,12+Slot);}
            Write(0,7,1,18);Write(0,0,1,CasterOrigin.X);Write(0,1,1,CasterOrigin.Y);Write(0,0x3c,1,0);
            Write(0,0x40,2,250);Write(0,0x42,2,250);Write(0,0x44,2,500);Write(0,0x46,2,500);Write(0,0x48,2,55);
            for(uint32 Byte=0;Byte<5;++Byte)Write(0,0x1a+Byte,1,((std::uint64_t{1}<<30)>>(Byte*8))&255);
            for(int32 I=0;I<12;++I)
            {
                const int32 Slot=EnemySlots[I];const bool Inside=I<Count;
                const FIntPoint TargetCell=CasterOrigin+Step*(StartDist+I);
                Write(Slot,0,1,Inside?TargetCell.X:5+I);Write(Slot,1,1,Inside?TargetCell.Y:5);
                const bool Lethal=Probe==TEXT("lethal")||(Probe==TEXT("mixed")&&(I%2==0));
                Write(Slot,0x40,2,Lethal?28:400);Write(Slot,0x42,2,Lethal?28:400);
                Write(Slot,0x21,1,I==0?12:2);
            }
            R.bDirty=true;
        }
    }
    else if(Action==TEXT("audit_summon") && bExternalPresentation && FParse::Param(FCommandLine::Get(),TEXT("DragonComponentAudit")))
    {
        const int32 Spell=IntAt(O,TEXT("spell"),32);
        const bool Friendly=(Spell==33||Spell==34);
        const int32 MaxCount=Friendly?5:12;
        const int32 Count=IntAt(O,TEXT("count"),Friendly?4:4);
        const FString Probe=StringAt(O,TEXT("probe"),Friendly?(Spell==33?TEXT("heal"):TEXT("buff")):TEXT("lethal"));
        FString Why;auto* Context=R.Story.SourceRuntime();const auto* Caster=R.Game.FindUnit(fd2::RuntimeSlot(0));
        bool Valid=(Spell>=32&&Spell<=35)&&Caster&&(Caster->form.value==0||Caster->form.value==52)&&
            Caster->camp==fd2::Camp::Friend&&Caster->cell.x==16&&Caster->cell.y==14&&
            Count>=1&&Count<=MaxCount&&
            (Probe==TEXT("lethal")||Probe==TEXT("durable")||Probe==TEXT("mixed")||Probe==TEXT("heal")||Probe==TEXT("status")||Probe==TEXT("buff"));
        const int32 EnemySlots[]={11,12,15,16,17,18,19,20,21,22,23,24};
        for(int32 Slot:EnemySlots){const auto* U=R.Game.FindUnit(fd2::RuntimeSlot(Slot));Valid&=U&&U->Alive()&&U->camp==fd2::Camp::Enemy;}
        for(int32 Slot=1;Slot<5;++Slot){const auto* U=R.Game.FindUnit(fd2::RuntimeSlot(Slot));Valid&=U&&U->Alive()&&U->camp==fd2::Camp::Friend;}
        if(!Valid||R.Surface!=ESurface::Field||R.Game.State().chapter.value!=2||R.Game.State().phase!=fd2::Camp::Friend||!Context||
           !R.Error.IsEmpty()||!R.SourceWork.IsEmpty()||R.Game.HasPendingAction()||!R.Story.RequireIdleCampaign(Why))
            Result={false,"Summon audit requires isolated idle chapter-two original friend/enemy records"};
        else
        {
            Result={true,"Explicit summon positions/form/MP/HP/status prerequisites only; original special+field handlers own targets, rolls and RNG"};
            const auto Write=[&](uint32 Slot,uint32 Offset,uint32 Width,uint32 Value)
            {if(Result&&Context->WriteMemory(fd2::SourceRuntimeContext::UnitBuffer+Slot*80+Offset,Width,Value)!=fd2::VmMemoryResult::Handled)Result={false,"Summon prerequisite write failed"};};
            const FIntPoint Center(20,15);
            const FIntPoint CasterCell(20,18); // distance 3 south of Center (within range 4 for 35 and range 5 for 32..34)
            Write(0,7,1,52);Write(0,0,1,CasterCell.X);Write(0,1,1,CasterCell.Y);Write(0,0x3c,1,0);
            Write(0,0x40,2,250);Write(0,0x42,2,250);Write(0,0x44,2,500);Write(0,0x46,2,500);Write(0,0x48,2,55);
            for(uint32 Byte=0;Byte<5;++Byte)Write(0,0x1a+Byte,1,((std::uint64_t{1}<<Spell)>>(Byte*8))&255);
            if(Friendly)
            {
                // Move enemies out of area so friendly area around (20,15) is clean.
                for(int32 I=0;I<12;++I){Write(EnemySlots[I],0,1,5+I);Write(EnemySlots[I],1,1,5);}
                const FIntPoint FriendOffsets[]={{0,0},{-1,0},{1,0},{0,-1},{0,3}};
                const int32 FriendSlots[]={1,2,3,4,0};
                for(int32 I=0;I<5;++I)
                {
                    const int32 Slot=FriendSlots[I];const bool Inside=I<Count;
                    if(Slot!=0)
                    {
                        Write(Slot,0,1,Inside?Center.X+FriendOffsets[I].X:6+I);
                        Write(Slot,1,1,Inside?Center.Y+FriendOffsets[I].Y:18);
                    }
                    else if(!Inside)
                    {
                        // Caster at (20,19) is distance 4 from Center (outside area 3 of 33/34, still inside cast range 5).
                        Write(0,0,1,20);Write(0,1,1,19);
                    }
                    if(Spell==33)
                    {
                        Write(Slot,0x40,2,120);Write(Slot,0x42,2,950);
                        if(Probe==TEXT("status")&&Inside)
                        {
                            Write(Slot,0x25,1,(I%3==0)?3:0);
                            Write(Slot,0x26,1,(I%3==1)?3:0);
                            Write(Slot,0x27,1,(I%3==2)?3:0);
                        }
                    }
                    else
                    {
                        Write(Slot,0x40,2,250);Write(Slot,0x42,2,250);
                        if(Probe==TEXT("mixed")&&Inside&&I==1)Write(Slot,0x23,1,3); // pre-existing Def-Up triggers genuine MISS on pass 18
                    }
                }
            }
            else
            {
                for(int32 Slot=1;Slot<5;++Slot){Write(Slot,0,1,14);Write(Slot,1,1,12+Slot);}
                // First 12 offsets all satisfy |dx|+|dy| <= 2 so they work for both area=3 (Spell 32) and area=2 (Spell 35).
                const FIntPoint Offset[]={{0,0},{-1,0},{1,0},{0,-1},{0,1},{-1,-1},{1,-1},{-1,1},{1,1},{-2,0},{2,0},{0,-2}};
                for(int32 I=0;I<12;++I)
                {
                    const int32 Slot=EnemySlots[I];const bool Inside=I<Count;
                    Write(Slot,0,1,Inside?Center.X+Offset[I].X:5+I);Write(Slot,1,1,Inside?Center.Y+Offset[I].Y:5);
                    const bool Lethal=Probe==TEXT("lethal")||(Probe==TEXT("mixed")&&(I%2==0));
                    const uint32 Hp=Spell==35?(Lethal?8:250):(Lethal?28:1200);
                    Write(Slot,0x40,2,Hp);Write(Slot,0x42,2,Hp);
                    Write(Slot,0x21,1,I==0?12:2);
                }
            }
            R.bDirty=true;
        }
    }
    else if(Action==TEXT("audit_sage_form") && bExternalPresentation && FParse::Param(FCommandLine::Get(),TEXT("DragonComponentAudit")))
    {
        const int32 Form=IntAt(O,TEXT("form"),60),Spell=IntAt(O,TEXT("spell"),-1);
        const FString Probe=StringAt(O,TEXT("probe"));FString Why;auto* Context=R.Story.SourceRuntime();
        const auto* Caster=R.Game.FindUnit(fd2::RuntimeSlot(0));const auto* Enemy=R.Game.FindUnit(fd2::RuntimeSlot(16));
        const auto* Recipient=R.Game.FindUnit(fd2::RuntimeSlot(1));
        if((Form!=42&&Form!=43&&Form!=60&&Form!=61)||(Spell!=-1&&(Spell<13||Spell>16))||
           (Probe!=TEXT("durable")&&Probe!=TEXT("miss")&&Probe!=TEXT("evade")&&Probe!=TEXT("defeat")&&Probe!=TEXT("heal"))||
           (Probe==TEXT("heal"))!=(Spell>=13)||R.Surface!=ESurface::Field||R.Game.State().chapter.value!=2||!Context||
           !Caster||Caster->form.value!=0||Caster->camp!=fd2::Camp::Friend||Caster->cell.x!=16||Caster->cell.y!=14||
           !Enemy||Enemy->form.value!=96||Enemy->camp!=fd2::Camp::Enemy||Enemy->cell.x!=15||Enemy->cell.y!=14||
           !Recipient||Recipient->form.value!=9||Recipient->camp!=fd2::Camp::Friend||
           !R.Error.IsEmpty()||!R.SourceWork.IsEmpty()||R.Game.HasPendingAction()||!R.Story.RequireIdleCampaign(Why))
            Result={false,"Sage consumer requires unchanged isolated chapter-two friends and enemy-right fixture"};
        else
        {
            Result={true,"Explicit friendly sage form/HP/MP/spell prerequisites; campaign identity, original rules and RNG untouched"};
            const auto Write=[&](uint32 Slot,uint32 Offset,uint32 Width,uint32 Value)
            {if(Result&&Context->WriteMemory(fd2::SourceRuntimeContext::UnitBuffer+Slot*80+Offset,Width,Value)!=fd2::VmMemoryResult::Handled)
                Result={false,"Sage prerequisite write failed"};};
            Write(0,7,1,Form);
            for(int32 Slot:{0,16}){Write(Slot,0x40,2,200);Write(Slot,0x42,2,200);}
            if(Probe==TEXT("miss"))Write(16,0x4e,2,2000);
            if(Probe==TEXT("evade"))Write(0,0x4e,2,2000);
            if(Probe==TEXT("defeat"))Write(0,0x40,2,1);
            if(Spell>=13)
            {
                const uint32 Byte=Spell/8,Mask=(Caster->spellMask>>(Byte*8))&255;
                Write(0,0x1a+Byte,1,Mask|(1u<<(Spell%8)));Write(0,0x44,2,100);Write(0,0x46,2,100);
                Write(0,0x40,2,50);Write(1,0x40,2,50);Write(1,0x42,2,200);
            }
            R.bDirty=true;
        }
    }
    else if(Action==TEXT("audit_buff") && bExternalPresentation && FParse::Param(FCommandLine::Get(),TEXT("DragonComponentAudit")))
    {
        const int32 Form=IntAt(O,TEXT("form"),60),Spell=IntAt(O,TEXT("spell"),17);const FString Probe=StringAt(O,TEXT("probe"));
        FString Why;auto* Context=R.Story.SourceRuntime();const auto* Caster=R.Game.FindUnit(fd2::RuntimeSlot(0));
        bool Valid=(Form==42||Form==60)&&Spell>=17&&Spell<=19&&(Probe==TEXT("mixed")||Probe==TEXT("allmiss")||Probe==TEXT("single")||Probe==TEXT("full")||Probe==TEXT("powerup"));
        for(int32 Slot=0;Slot<13;++Slot)Valid=Valid&&R.Game.FindUnit(fd2::RuntimeSlot(Slot));
        if(!Valid||R.Surface!=ESurface::Field||R.Game.State().chapter.value!=2||!Context||!Caster||Caster->form.value!=0||Caster->cell.x!=16||Caster->cell.y!=14||
           !R.Error.IsEmpty()||!R.SourceWork.IsEmpty()||R.Game.HasPendingAction()||!R.Story.RequireIdleCampaign(Why))
            Result={false,"Buff audit requires unchanged isolated chapter-two records"};
        else
        {
            Result={true,"Explicit isolated buff form/MP/positions/prior statuses; full probe supplies thirteen friendly-form proxies, not campaign characters; original rules compute every outcome"};
            const auto Write=[&](uint32 Slot,uint32 Offset,uint32 Width,uint32 Value)
            {if(Result&&Context->WriteMemory(fd2::SourceRuntimeContext::UnitBuffer+Slot*80+Offset,Width,Value)!=fd2::VmMemoryResult::Handled)Result={false,"Buff fixture prerequisite write failed"};};
            TArray<fd2::Unit> Originals;for(int32 Slot=0;Slot<5;++Slot)Originals.Add(*R.Game.FindUnit(fd2::RuntimeSlot(Slot)));
            const int32 Count=Probe==TEXT("full")?13:5;
            TArray<FIntPoint> Cells;
            if(Probe==TEXT("full"))
            {for(int32 X=-2;X<=2;++X)for(int32 Y=-2;Y<=2;++Y)if(FMath::Abs(X)+FMath::Abs(Y)<=2)Cells.Add(FIntPoint(18+X,14+Y));}
            else Cells={{16,14},{18,14},{18,13},{17,15},{19,14}};
            if(Probe==TEXT("single"))Cells={{16,14},{19,14},{15,13},{14,12},{14,15}};
            for(int32 Slot=0;Slot<Count;++Slot)
            {
                if(Slot>=5)
                {
                    const auto& U=Originals[Slot%5];Write(Slot,5,1,0);Write(Slot,6,1,2);Write(Slot,7,1,U.form.value);Write(Slot,8,1,U.sourceIdentityByte8);
                    Write(Slot,0x1f,1,U.race);Write(Slot,0x20,1,U.job);Write(Slot,0x21,1,U.level);Write(Slot,0x3c,1,0);
                    for(const auto& Pair:std::initializer_list<std::pair<uint32,fd2::Number>>{{0x40,U.hp},{0x42,U.maxHp},{0x44,U.mp},{0x46,U.maxMp},{0x48,U.attack},{0x4a,U.defense},{0x4c,U.hit},{0x4e,U.evade}})Write(Slot,Pair.first,2,Pair.second);
                }
                Write(Slot,0,1,Cells[Slot].X);Write(Slot,1,1,Cells[Slot].Y);
                for(int32 K=0;K<6;++K)Write(Slot,0x22+K,1,K==Spell-17&&(Probe==TEXT("allmiss")||(Probe==TEXT("mixed")&&Slot==4))?3:0);
            }
            Write(0,7,1,Form);Write(0,0x44,2,100);Write(0,0x46,2,100);
            Write(0,0x1a+Spell/8,1,((Originals[0].spellMask>>(8*(Spell/8)))&255)|(1ull<<(Spell%8)));
            if(Probe==TEXT("powerup"))Write(2,7,1,50);
            R.bDirty=true;
        }
    }
    else if(Action==TEXT("audit_teleport") && bExternalPresentation && FParse::Param(FCommandLine::Get(),TEXT("DragonComponentAudit")))
    {
        const int32 Form=IntAt(O,TEXT("form"),60),TargetForm=IntAt(O,TEXT("target_form"),9);
        bool Item=false,LowMp=false;O->TryGetBoolField(TEXT("item"),Item);O->TryGetBoolField(TEXT("low_mp"),LowMp);
        FString Why;auto* Context=R.Story.SourceRuntime();const auto* Caster=R.Game.FindUnit(fd2::RuntimeSlot(0));
        if((Form!=42&&Form!=60&&Form!=43&&Form!=61)||(TargetForm!=9&&TargetForm!=30&&TargetForm!=50)||
           R.Surface!=ESurface::Field||R.Game.State().chapter.value!=2||!Context||!Caster||Caster->form.value!=0||
           Caster->cell.x!=16||Caster->cell.y!=14||!R.Game.FindUnit(fd2::RuntimeSlot(1))||!R.Error.IsEmpty()||
           !R.SourceWork.IsEmpty()||R.Game.HasPendingAction()||!R.Story.RequireIdleCampaign(Why))
            Result={false,"Teleport audit requires the isolated original chapter-two checkpoint"};
        else
        {
            Result={true,"Explicit teleport prerequisites only: form, available spell/MP, adjacent actual ally; original selection/cost/XP/coordinates still execute"};
            const auto Write=[&](uint32 Slot,uint32 Offset,uint32 Width,uint32 Value)
            {if(Result&&Context->WriteMemory(fd2::SourceRuntimeContext::UnitBuffer+Slot*80+Offset,Width,Value)!=fd2::VmMemoryResult::Handled)Result={false,"Teleport prerequisite write failed"};};
            const uint32 Mask=Caster->spellMask;
            Write(0,7,1,Form);Write(0,0x3c,1,0);Write(0,0x44,2,LowMp?5:100);Write(0,0x46,2,100);
            Write(0,0x1c,1,((Mask>>16)&255)|(1u<<7));
            Write(1,0,1,17);Write(1,1,1,14);Write(1,7,1,TargetForm);
            for(int32 I=2;I<5;++I){Write(I,0,1,14);Write(I,1,1,12+I);}
            // Original item19514 requires identity byte24 and maxMP>=20.
            // Source101 is the real teleport sword; it is retained on use.
            if(Item){Write(0,8,1,24);Write(0,0x0a,1,0);Write(0,0x0b,1,101);}
            R.bDirty=true;
        }
    }
    else if(Action==TEXT("audit_poison_turn") && bExternalPresentation && FParse::Param(FCommandLine::Get(),TEXT("DragonComponentAudit")))
    {
        const FString Probe=StringAt(O,TEXT("probe"));const bool Friendly=Probe==TEXT("friend"),Full=Probe==TEXT("full"),Spread=Probe==TEXT("spread");
        FString Why;auto* Context=R.Story.SourceRuntime();const auto* Caster=R.Game.FindUnit(fd2::RuntimeSlot(0));
        if((Probe!=TEXT("enemy")&&!Friendly&&!Full&&!Spread)||R.Surface!=ESurface::Field||R.Game.State().chapter.value!=2||
           R.Game.State().phase!=fd2::Camp::Friend||!Context||!Caster||Caster->form.value!=0||Caster->cell.x!=16||Caster->cell.y!=14||
           R.PoisonReceipt.Active()||!R.Error.IsEmpty()||!R.SourceWork.IsEmpty()||R.Game.HasPendingAction()||!R.Story.RequireIdleCampaign(Why))
            Result={false,"Turn-poison audit requires isolated original idle chapter-two checkpoint"};
        else
        {
            Result={true,"Explicit poison/HP/position prerequisites only; original EndPhase, poison events, countdown and deaths own all results"};
            const auto Write=[&](uint32 Slot,uint32 Offset,uint32 Width,uint32 Value)
            {if(Result&&Context->WriteMemory(fd2::SourceRuntimeContext::UnitBuffer+Slot*80+Offset,Width,Value)!=fd2::VmMemoryResult::Handled)Result={false,"Turn-poison prerequisite write failed"};};
            // Keep unrelated friendly pieces outside the injected poison cells.
            if(!Friendly)for(int32 I=1;I<5;++I){Write(I,0,1,14);Write(I,1,1,12+I);}
            // Existing enemy identities stay enemies. The declared paralysis
            // prevents incidental AI combat from obscuring the phase consumer.
            for(int32 Slot=11;Slot<24;++Slot){Write(Slot,0x26,1,3);Write(Slot,0x25,1,0);}
            TArray<FIntPoint> Cells;
            if(Full){for(int32 X=-2;X<=2;++X)for(int32 Y=-2;Y<=2;++Y)if(FMath::Abs(X)+FMath::Abs(Y)<=2)Cells.Add({19+X,14+Y});}
            else if(Spread)Cells={{19,14},{8,9},{12,3},{20,14}};
            else Cells={{19,14},{18,14},{19,13},{20,14}};
            for(int32 I=0;I<Cells.Num();++I)
            {
                const int32 Slot=Friendly?I:11+I;Write(Slot,5,1,Friendly?0:2);Write(Slot,0,1,Cells[I].X);Write(Slot,1,1,Cells[I].Y);
                Write(Slot,0x40,2,I==1?1:I==2?7:28);Write(Slot,0x42,2,I==2?7:28);
                Write(Slot,0x25,1,I==3?0:I==2?1:2);Write(Slot,0x3c,1,0);
            }
            R.bDirty=true;
        }
    }
    else if((Action==TEXT("audit_paralysis")||Action==TEXT("audit_poison")) && bExternalPresentation && FParse::Param(FCommandLine::Get(),TEXT("DragonComponentAudit")))
    {
        const bool Poison=Action==TEXT("audit_poison");
        const int32 Form=IntAt(O,TEXT("form"),60);const FString Probe=StringAt(O,TEXT("probe"));
        FString Why;auto* Context=R.Story.SourceRuntime();const auto* Caster=R.Game.FindUnit(fd2::RuntimeSlot(0));
        bool Valid=(Form==42||Form==60||Form==43||Form==61)&&
            (Probe==TEXT("mixed")||Probe==TEXT("allmiss")||Probe==TEXT("single")||Probe==TEXT("full")||Probe==TEXT("lethal")||Probe==TEXT("immune")||Probe==TEXT("large"));
        for(int32 Slot=11;Slot<24;++Slot)Valid=Valid&&R.Game.FindUnit(fd2::RuntimeSlot(Slot));
        if(!Valid||R.Surface!=ESurface::Field||R.Game.State().chapter.value!=2||!Context||!Caster||Caster->form.value!=0||Caster->cell.x!=16||Caster->cell.y!=14||
           !R.Error.IsEmpty()||!R.SourceWork.IsEmpty()||R.Game.HasPendingAction()||!R.Story.RequireIdleCampaign(Why))
            Result={false,"Paralysis audit requires isolated original chapter-two checkpoint"};
        else
        {
            Result={true,"Explicit hostile status fixture: original enemy records, positions/HP/status prerequisites only; original RNG and state attack compute outcomes"};
            const auto Write=[&](uint32 Slot,uint32 Offset,uint32 Width,uint32 Value)
            {if(Result&&Context->WriteMemory(fd2::SourceRuntimeContext::UnitBuffer+Slot*80+Offset,Width,Value)!=fd2::VmMemoryResult::Handled)Result={false,"Paralysis prerequisite write failed"};};
            TArray<FIntPoint> Cells;
            if(Probe==TEXT("full"))
            {for(int32 X=-2;X<=2;++X)for(int32 Y=-2;Y<=2;++Y)if(FMath::Abs(X)+FMath::Abs(Y)<=2)Cells.Add(FIntPoint(19+X,14+Y));}
            else if(Probe==TEXT("single"))Cells={{19,14}};
            else Cells={{19,14},{18,14},{19,13},{20,14}};
            for(int32 I=0;I<Cells.Num();++I)
            {
                const int32 Slot=11+I;Write(Slot,5,1,2);Write(Slot,0,1,Cells[I].X);Write(Slot,1,1,Cells[I].Y);
                Write(Slot,0x40,2,Probe==TEXT("lethal")?5:200);Write(Slot,0x42,2,200);Write(Slot,0x21,1,I==0?4:2);
                for(int32 K=0;K<6;++K)Write(Slot,0x22+K,1,K==(Poison?3:4)&&(Probe==TEXT("allmiss")||(Probe==TEXT("immune")&&I==1))?3:0);
                if(Probe==TEXT("immune")&&I==0)Write(Slot,0x20,1,25);
            }
            for(int32 I=1;I<5;++I){Write(I,0,1,14);Write(I,1,1,12+I);}
            Write(0,7,1,Form);Write(0,0x3c,1,0);Write(0,0x44,2,100);Write(0,0x46,2,100);
            Write(0,0x1d,1,((Caster->spellMask>>24)&255)|(1ull<<(Poison?2:3)));
            if(Probe==TEXT("large")){Write(11,7,1,102);Write(11,0x20,1,7);}
            R.bDirty=true;
        }
    }
    else if(Action==TEXT("audit_rock") && bExternalPresentation && FParse::Param(FCommandLine::Get(),TEXT("DragonComponentAudit")))
    {
        const int32 Form=IntAt(O,TEXT("form"),60),Count=IntAt(O,TEXT("count"),3),Spell=IntAt(O,TEXT("spell"),10);const FString Probe=StringAt(O,TEXT("probe"));
        const int32 CasterSlot=Form==9?1:0;FString Why;auto* Context=R.Story.SourceRuntime();
        const auto* Caster=R.Game.FindUnit(fd2::RuntimeSlot(CasterSlot));
        bool Valid=(Spell==10||Spell==11||Spell==12)&&Caster&&Caster->form.value==(CasterSlot?9:0)&&(Form==9||Form==42||Form==60||Form==43||Form==61)&&Count>=1&&Count<=13&&
            (Probe==TEXT("durable")||Probe==TEXT("lethal")||Probe==TEXT("mixed")||Probe==TEXT("flying")||Probe==TEXT("large"));
        const int32 EnemySlots[]={11,12,15,16,17,18,19,20,21,22,23,24,25};
        for(int32 Slot:EnemySlots){const auto* U=R.Game.FindUnit(fd2::RuntimeSlot(Slot));Valid&=U&&U->Alive()&&U->camp==fd2::Camp::Enemy;}
        if(!Valid||R.Surface!=ESurface::Field||R.Game.State().chapter.value!=2||R.Game.State().phase!=fd2::Camp::Friend||!Context||
           !R.Error.IsEmpty()||!R.SourceWork.IsEmpty()||R.Game.HasPendingAction()||!R.Story.RequireIdleCampaign(Why))
            Result={false,"Rock audit requires isolated idle chapter-two original enemy records"};
        else
        {
            Result={true,"Explicit earth spell positions/form/MP/HP/job prerequisites only; original field handler selects targets, flying MISS and RNG"};
            const auto Write=[&](uint32 Slot,uint32 Offset,uint32 Width,uint32 Value)
            {if(Result&&Context->WriteMemory(fd2::SourceRuntimeContext::UnitBuffer+Slot*80+Offset,Width,Value)!=fd2::VmMemoryResult::Handled)Result={false,"Rock prerequisite write failed"};};
            const FIntPoint Offset[]={{1,0},{1,1},{0,2},{-1,-1},{2,0},{-2,0},{0,-2},{1,-1},{-1,1},{2,-3},{-3,0},{0,3},{-1,-2}};
            for(int32 Slot=0;Slot<5;++Slot)if(Slot!=CasterSlot){Write(Slot,0,1,14);Write(Slot,1,1,12+Slot);}
            const bool Wide=StringAt(O,TEXT("layout"))==TEXT("wide");
            const FIntPoint WideOffset[]={{0,-5},{0,5},{-5,0},{5,0},{-1,-4},{1,4},{-4,-1},{4,1},{-2,-3},{2,3},{-3,-2},{3,2},{-1,0}};
            const FIntPoint QuakeWideOffset[]={{0,-7},{0,7},{-7,0},{7,0},{-1,-6},{1,6},{-6,-1},{6,1},{-3,-4},{3,4},{-4,-3},{4,3},{-1,0}};
            // The Ch02 field is 27x21. Keep the entire radius-seven audit
            // inside its allocation, without overlapping the untouched party/NPCs.
            const FIntPoint FissureWideOffset[]={{0,-9},{0,9},{-9,0},{9,0},{-1,-8},{1,8},{-8,-1},{8,1},{-4,-5},{4,5},{-5,-4},{5,4},{-1,0}};
            const FIntPoint Center=Wide&&Spell==12?FIntPoint(17,10):Wide&&Spell==11?FIntPoint(18,12):FIntPoint(20,15);
            Write(CasterSlot,7,1,Form);Write(CasterSlot,0,1,Center.X);Write(CasterSlot,1,1,Center.Y);Write(CasterSlot,0x3c,1,0);
            Write(CasterSlot,0x44,2,100);Write(CasterSlot,0x46,2,100);
            for(uint32 Byte=0;Byte<5;++Byte)Write(CasterSlot,0x1a+Byte,1,Byte==1?(1u<<(Spell%8)):0);
            for(int32 I=0;I<13;++I)
            {
                const int32 Slot=EnemySlots[I];const bool Inside=I<Count;const FIntPoint TileOffset=Wide?(Spell==12?FissureWideOffset[I]:Spell==11?QuakeWideOffset[I]:WideOffset[I]):Offset[I];
                Write(Slot,0,1,Inside?Center.X-TileOffset.X:5+I);Write(Slot,1,1,Inside?Center.Y-TileOffset.Y:5);
                Write(Slot,0x40,2,Probe==TEXT("lethal")?5:1400);Write(Slot,0x42,2,1400);
                Write(Slot,0x21,1,I==Count-1?12:2);
                if(Probe==TEXT("flying")||(Probe==TEXT("mixed")&&I==0))Write(Slot,0x20,1,19);
                if(Probe==TEXT("large")&&I==Count-1)Write(Slot,7,1,122);
            }
            R.bDirty=true;
        }
    }
    else if(Action==TEXT("audit_forbid") && bExternalPresentation && FParse::Param(FCommandLine::Get(),TEXT("DragonComponentAudit")))
    {
        const int32 Form=IntAt(O,TEXT("form"),60);const FString Probe=StringAt(O,TEXT("probe"));
        FString Why;auto* Context=R.Story.SourceRuntime();const auto* Caster=R.Game.FindUnit(fd2::RuntimeSlot(0));
        bool Valid=(Form==42||Form==60||Form==43||Form==61)&&
            (Probe==TEXT("mixed")||Probe==TEXT("allmiss")||Probe==TEXT("single")||Probe==TEXT("full")||Probe==TEXT("lethal")||Probe==TEXT("immune")||Probe==TEXT("large"));
        for(int32 Slot=11;Slot<24;++Slot)Valid=Valid&&R.Game.FindUnit(fd2::RuntimeSlot(Slot));
        if(!Valid||R.Surface!=ESurface::Field||R.Game.State().chapter.value!=2||!Context||!Caster||Caster->form.value!=0||Caster->cell.x!=16||Caster->cell.y!=14||
           !R.Error.IsEmpty()||!R.SourceWork.IsEmpty()||R.Game.HasPendingAction()||!R.Story.RequireIdleCampaign(Why))
            Result={false,"Forbid audit requires isolated original chapter-two checkpoint"};
        else
        {
            Result={true,"Explicit hostile status fixture: original enemy records, positions/HP/status prerequisites only; original RNG and state attack compute outcomes"};
            const auto Write=[&](uint32 Slot,uint32 Offset,uint32 Width,uint32 Value)
            {if(Result&&Context->WriteMemory(fd2::SourceRuntimeContext::UnitBuffer+Slot*80+Offset,Width,Value)!=fd2::VmMemoryResult::Handled)Result={false,"Forbid prerequisite write failed"};};
            TArray<FIntPoint> Cells;
            if(Probe==TEXT("full"))
            {for(int32 X=-2;X<=2;++X)for(int32 Y=-2;Y<=2;++Y)if(FMath::Abs(X)+FMath::Abs(Y)<=2)Cells.Add(FIntPoint(19+X,14+Y));}
            else if(Probe==TEXT("single"))Cells={{19,14}};
            else Cells={{19,14},{18,14},{19,13},{20,14}};
            for(int32 I=0;I<Cells.Num();++I)
            {
                const int32 Slot=11+I;Write(Slot,5,1,2);Write(Slot,0,1,Cells[I].X);Write(Slot,1,1,Cells[I].Y);
                Write(Slot,0x40,2,Probe==TEXT("lethal")?5:200);Write(Slot,0x42,2,200);Write(Slot,0x21,1,I==0?4:2);
                for(int32 K=0;K<6;++K)Write(Slot,0x22+K,1,K==5&&(Probe==TEXT("allmiss")||(Probe==TEXT("immune")&&I==1))?3:0);
                if(Probe==TEXT("immune")&&I==0)Write(Slot,0x20,1,25);
            }
            for(int32 I=1;I<5;++I){Write(I,0,1,14);Write(I,1,1,12+I);}
            Write(0,7,1,Form);Write(0,0x3c,1,0);Write(0,0x44,2,100);Write(0,0x46,2,100);
            Write(0,0x1c,1,((Caster->spellMask>>16)&255)|(1u<<6));
            if(Probe==TEXT("large")){Write(11,7,1,102);Write(11,0x20,1,7);}
            R.bDirty=true;
        }
    }
    else if(Action==TEXT("audit_cure") && bExternalPresentation && FParse::Param(FCommandLine::Get(),TEXT("DragonComponentAudit")))
    {
        const int32 Form=IntAt(O,TEXT("form"),60),Spell=IntAt(O,TEXT("spell"),20);const FString Probe=StringAt(O,TEXT("probe"));
        FString Why;auto* Context=R.Story.SourceRuntime();const auto* Caster=R.Game.FindUnit(fd2::RuntimeSlot(0));
        bool Valid=(Form==42||Form==60||Form==43||Form==61)&&(Spell==20||Spell==21)&&(Probe==TEXT("mixed")||Probe==TEXT("allmiss")||Probe==TEXT("single")||Probe==TEXT("full")||Probe==TEXT("powerup"));
        for(int32 Slot=0;Slot<13;++Slot)Valid=Valid&&R.Game.FindUnit(fd2::RuntimeSlot(Slot));
        if(!Valid||R.Surface!=ESurface::Field||R.Game.State().chapter.value!=2||!Context||!Caster||Caster->form.value!=0||Caster->cell.x!=16||Caster->cell.y!=14||
           !R.Error.IsEmpty()||!R.SourceWork.IsEmpty()||R.Game.HasPendingAction()||!R.Story.RequireIdleCampaign(Why))
            Result={false,"Cure audit requires unchanged isolated chapter-two records"};
        else
        {
            Result={true,"Explicit isolated cure form/MP/positions/prior statuses; full probe supplies thirteen friendly-form proxies, not campaign characters; original rules compute every outcome"};
            const auto Write=[&](uint32 Slot,uint32 Offset,uint32 Width,uint32 Value)
            {if(Result&&Context->WriteMemory(fd2::SourceRuntimeContext::UnitBuffer+Slot*80+Offset,Width,Value)!=fd2::VmMemoryResult::Handled)Result={false,"Cure fixture prerequisite write failed"};};
            TArray<fd2::Unit> Originals;for(int32 Slot=0;Slot<5;++Slot)Originals.Add(*R.Game.FindUnit(fd2::RuntimeSlot(Slot)));
            const int32 Count=Probe==TEXT("full")?13:5;
            TArray<FIntPoint> Cells;
            if(Probe==TEXT("full"))
            {for(int32 X=-2;X<=2;++X)for(int32 Y=-2;Y<=2;++Y)if(FMath::Abs(X)+FMath::Abs(Y)<=2)Cells.Add(FIntPoint(18+X,14+Y));}
            else Cells={{16,14},{18,14},{18,13},{17,15},{19,14}};
            if(Probe==TEXT("single"))Cells={{16,14},{19,14},{15,13},{14,12},{14,15}};
            for(int32 Slot=0;Slot<Count;++Slot)
            {
                if(Slot>=5)
                {
                    const auto& U=Originals[Slot%5];Write(Slot,5,1,0);Write(Slot,6,1,2);Write(Slot,7,1,U.form.value);Write(Slot,8,1,U.sourceIdentityByte8);
                    Write(Slot,0x1f,1,U.race);Write(Slot,0x20,1,U.job);Write(Slot,0x21,1,U.level);Write(Slot,0x3c,1,0);
                    for(const auto& Pair:std::initializer_list<std::pair<uint32,fd2::Number>>{{0x40,U.hp},{0x42,U.maxHp},{0x44,U.mp},{0x46,U.maxMp},{0x48,U.attack},{0x4a,U.defense},{0x4c,U.hit},{0x4e,U.evade}})Write(Slot,Pair.first,2,Pair.second);
                }
                Write(Slot,0,1,Cells[Slot].X);Write(Slot,1,1,Cells[Slot].Y);
                for(int32 K=0;K<6;++K)Write(Slot,0x22+K,1,K==Spell-17&&Probe!=TEXT("allmiss")&&!(Probe==TEXT("mixed")&&Slot==4)?3:0);
            }
            for(int32 Slot=0;Slot<Count;++Slot){Write(Slot,0x40,2,41);Write(Slot,0x42,2,200);}
            Write(0,0x3c,1,0); // Isolated fixture starts before any level-up boundary.
            if(Spell==21)Write(0,0x26,1,0); // A paralyzed caster cannot act in original rules.
            Write(0,7,1,Form);Write(0,0x44,2,100);Write(0,0x46,2,100);
            Write(0,0x1a+Spell/8,1,((Originals[0].spellMask>>(8*(Spell/8)))&255)|(1ull<<(Spell%8)));
            if(Probe==TEXT("powerup"))Write(2,7,1,50);
            R.bDirty=true;
        }
    }
    else if(Action==TEXT("audit_rewind") && bExternalPresentation && FParse::Param(FCommandLine::Get(),TEXT("DragonComponentAudit")))
    {
        const int32 Form=IntAt(O,TEXT("form"),61);const FString Probe=StringAt(O,TEXT("probe"));
        FString Why;auto* Context=R.Story.SourceRuntime();const auto* Caster=R.Game.FindUnit(fd2::RuntimeSlot(0));
        bool Valid=(Form==11||Form==43||Form==61)&&(Probe==TEXT("mixed")||Probe==TEXT("allmiss")||Probe==TEXT("single")||Probe==TEXT("emptycenter"));
        for(int32 Slot=0;Slot<5;++Slot)
        {const auto* U=R.Game.FindUnit(fd2::RuntimeSlot(Slot));Valid=Valid&&U&&U->Alive()&&U->camp==fd2::Camp::Friend;}
        if(!Valid||R.Surface!=ESurface::Field||R.Game.State().chapter.value!=2||!Context||!Caster||Caster->form.value!=0||Caster->cell.x!=16||Caster->cell.y!=14||
           !R.Error.IsEmpty()||!R.SourceWork.IsEmpty()||R.Game.HasPendingAction()||!R.Story.RequireIdleCampaign(Why))
            Result={false,"Action reset audit requires unchanged isolated chapter-two friendly fixture"};
        else
        {
            Result={true,"Explicit isolated action-reset form, MP, cells and prior acted flags; original spell computes every outcome"};
            const auto Write=[&](uint32 Slot,uint32 Offset,uint32 Width,uint32 Value)
            {if(Result&&Context->WriteMemory(fd2::SourceRuntimeContext::UnitBuffer+Slot*80+Offset,Width,Value)!=fd2::VmMemoryResult::Handled)
                Result={false,"Action reset fixture write failed"};};
            Write(0,7,1,Form);Write(0,0x44,2,100);Write(0,0x46,2,100);
            Write(0,0x1d,1,((Caster->spellMask>>24)&255)|(1u<<1));
            const FIntPoint Cells[]={{16,14},{17,14},{18,14},{17,13},{17,15}};
            for(int32 Slot=0;Slot<5;++Slot)
            {
                FIntPoint AuditCell=Cells[Slot];
                if(Probe==TEXT("single"))AuditCell=Slot==1?FIntPoint(18,14):Slot==2?FIntPoint(15,13):Slot==3?FIntPoint(20,14):Slot==4?FIntPoint(21,15):AuditCell;
                if(Probe==TEXT("emptycenter")&&Slot==1)AuditCell=FIntPoint(17,12);
                Write(Slot,0,1,AuditCell.X);Write(Slot,1,1,AuditCell.Y);
                uint32 Flags=0;const uint32 Address=fd2::SourceRuntimeContext::UnitBuffer+Slot*80+5;
                if(Context->ReadMemory(Address,1,Flags)!=fd2::VmMemoryResult::Handled){Result={false,"Action reset fixture flags unavailable"};break;}
                const bool Acted=Slot!=0&&Probe!=TEXT("allmiss")&&(Probe!=TEXT("mixed")||Slot!=4);
                Write(Slot,5,1,(Flags&0x7f)|(Acted?0x80:0));
            }
            R.bDirty=true;
        }
    }
    else if(Action==TEXT("audit_enemy_melee_form") && bExternalPresentation && FParse::Param(FCommandLine::Get(),TEXT("DragonComponentAudit")))
    {
        // Explicit right-side component input, never a campaign encounter.
        // Only the enemy form, declared HP and optional evasion may change;
        // original attacks/counters own hit rolls, damage and rule RNG.
        const int32 Form=IntAt(O,TEXT("form"),-1),Slot=IntAt(O,TEXT("slot"),16);
        const FString Probe=StringAt(O,TEXT("probe"));
        FString Why;auto* Context=R.Story.SourceRuntime();
        const auto* Saul=R.Game.FindUnit(fd2::RuntimeSlot(0));
        const auto* Enemy=R.Game.FindUnit(fd2::RuntimeSlot(16));
        if((Form!=76&&Form!=77&&Form!=90&&Form!=102)||Slot!=16||
           (Probe!=TEXT("durable")&&Probe!=TEXT("miss")&&Probe!=TEXT("evade")&&Probe!=TEXT("defeat"))||
           R.Surface!=ESurface::Field||R.Game.State().chapter.value!=2||!Context||
           !Saul||Saul->form.value!=0||Saul->camp!=fd2::Camp::Friend||
           !Enemy||Enemy->form.value!=96||Enemy->camp!=fd2::Camp::Enemy||
           Saul->cell.x!=16||Saul->cell.y!=14||Enemy->cell.x!=15||Enemy->cell.y!=14||
           !R.Error.IsEmpty()||!R.SourceWork.IsEmpty()||R.Game.HasPendingAction()||!R.Story.RequireIdleCampaign(Why))
            Result={false,"Melee component requires the unchanged idle chapter-two fixture and enemy slot 16 (screen right)"};
        else
        {
            const uint32 Base=fd2::SourceRuntimeContext::UnitBuffer,Target=Base+16*80;
            bool Ok=Context->WriteMemory(Target+7,1,Form)==fd2::VmMemoryResult::Handled;
            for(uint32 Unit:{Base,Target})Ok&=Context->WriteMemory(Unit+0x40,2,200)==fd2::VmMemoryResult::Handled&&
                Context->WriteMemory(Unit+0x42,2,200)==fd2::VmMemoryResult::Handled;
            if(Ok&&Probe==TEXT("miss"))Ok=Context->WriteMemory(Base+0x4e,2,2000)==fd2::VmMemoryResult::Handled;
            if(Ok&&Probe==TEXT("evade"))Ok=Context->WriteMemory(Target+0x4e,2,2000)==fd2::VmMemoryResult::Handled;
            if(Ok&&Probe==TEXT("defeat"))Ok=Context->WriteMemory(Target+0x40,2,1)==fd2::VmMemoryResult::Handled;
            Result={Ok,Ok?"Explicit enemy-right form/HP/evasion supplied; original action and RNG untouched":"Enemy melee prerequisite write failed"};
            R.bDirty=true;
        }
    }
    else if(Action==TEXT("audit_dragon_form") && bExternalPresentation && FParse::Param(FCommandLine::Get(),TEXT("DragonComponentAudit")))
    {
        // Enemy dragons are audited only in slot 16, on screen right.
        // Declared component fixture only. Never selects A/B, a hit result,
        // a source RNG seed, campaign identity, or a spell damage consumer.
        const int32 Form=IntAt(O,TEXT("form"),-1),Slot=IntAt(O,TEXT("slot"),16);
        FString Why;auto* Context=R.Story.SourceRuntime();const auto* Saul=R.Game.FindUnit(fd2::RuntimeSlot(0));
        const auto* Enemy=R.Game.FindUnit(fd2::RuntimeSlot(16));
        if((Form!=104&&Form!=105&&Form!=127)||Slot!=16||R.Surface!=ESurface::Field||R.Game.State().chapter.value!=2||!Context||
           !Saul||Saul->form.value!=0||!Enemy||Enemy->form.value!=96||Saul->cell.x!=16||Saul->cell.y!=14||Enemy->cell.x!=15||Enemy->cell.y!=14||
           !R.Error.IsEmpty()||!R.SourceWork.IsEmpty()||R.Game.HasPendingAction()||!R.Story.RequireIdleCampaign(Why))
            Result={false,"Dragon form audit requires the unchanged idle chapter-two fixture and enemy slot 16 (screen right)"};
        else
        {
            const uint32 Base=fd2::SourceRuntimeContext::UnitBuffer;
            bool Ok=Context->WriteMemory(Base+Slot*80+7,1,Form)==fd2::VmMemoryResult::Handled;
            for(int32 S:{0,16})Ok&=Context->WriteMemory(Base+S*80+0x40,2,200)==fd2::VmMemoryResult::Handled&&
                Context->WriteMemory(Base+S*80+0x42,2,200)==fd2::VmMemoryResult::Handled;
            const FString Probe=StringAt(O,TEXT("probe"));
            const int32 Evasive=Probe==TEXT("miss")?16-Slot:Slot;
            if(Ok&&(Probe==TEXT("miss")||Probe==TEXT("evade")))Ok=Context->WriteMemory(Base+Evasive*80+0x4e,2,2000)==fd2::VmMemoryResult::Handled;
            Result={Ok,Ok?"Explicit dragon form/HP/evasion supplied; original action and RNG untouched":"Dragon form prerequisite write failed"};R.bDirty=true;
        }
    }
    else if((Action==TEXT("audit_katena_form")||Action==TEXT("audit_saka_form")||Action==TEXT("audit_mar_form")||Action==TEXT("audit_earth_form")||Action==TEXT("audit_water_form")||Action==TEXT("audit_wind_form")||Action==TEXT("audit_fire_form")||Action==TEXT("audit_skydemon_form")) && bExternalPresentation && FParse::Param(FCommandLine::Get(),TEXT("DragonComponentAudit")))
    {
        // Declared enemy-form consumer on the isolated chapter-two fixture.
        // Enemy consumers remain in slot 16 (screen right), including counters.
        // This is not natural boss identity/stats/AI acceptance. Supply
        // only form, HP and optional evasion; ordinary attacks/counters still
        // own the rule RNG and all original damage markers.
        const bool bSaka=Action==TEXT("audit_saka_form");
        const bool bMar=Action==TEXT("audit_mar_form");
        const bool bEarth=Action==TEXT("audit_earth_form");
        const bool bWater=Action==TEXT("audit_water_form");
        const bool bWind=Action==TEXT("audit_wind_form");
        const bool bFire=Action==TEXT("audit_fire_form");
        const bool bSky=Action==TEXT("audit_skydemon_form");
        const int32 Form=bSky?126:bFire?125:bWind?124:bWater?123:bEarth?122:bMar?120:bSaka?119:117;
        const int32 Slot=IntAt(O,TEXT("slot"),16);
        FString Why;auto* Context=R.Story.SourceRuntime();
        const auto* Saul=R.Game.FindUnit(fd2::RuntimeSlot(0));
        const auto* Enemy=R.Game.FindUnit(fd2::RuntimeSlot(16));
        if(Slot!=16||R.Surface!=ESurface::Field||R.Game.State().chapter.value!=2||!Context||!Saul||Saul->form.value!=0||
           !Enemy||Enemy->form.value!=96||Saul->cell.x!=16||Saul->cell.y!=14||Enemy->cell.x!=15||Enemy->cell.y!=14||
           !R.Error.IsEmpty()||!R.SourceWork.IsEmpty()||R.Game.HasPendingAction()||!R.Story.RequireIdleCampaign(Why))
            Result={false,"Dual attack form audit requires the unchanged idle chapter-two fixture and enemy slot 16 (screen right)"};
        else
        {
            const uint32 Base=fd2::SourceRuntimeContext::UnitBuffer,Target=Base+16*80;
            bool Ok=Context->WriteMemory(Base+Slot*80+7,1,Form)==fd2::VmMemoryResult::Handled;
            for(uint32 Unit:{Base,Target})
                Ok&=Context->WriteMemory(Unit+0x40,2,200)==fd2::VmMemoryResult::Handled&&
                    Context->WriteMemory(Unit+0x42,2,200)==fd2::VmMemoryResult::Handled;
            const FString Probe=StringAt(O,TEXT("probe"));
            if(Ok&&Probe==TEXT("miss"))Ok=Context->WriteMemory(Base+(16-Slot)*80+0x4e,2,2000)==fd2::VmMemoryResult::Handled;
            if(Ok&&Probe==TEXT("evade"))Ok=Context->WriteMemory(Base+Slot*80+0x4e,2,2000)==fd2::VmMemoryResult::Handled;
            Result={Ok,Ok?"Explicit form/HP/evasion supplied; original hit result and RNG untouched":"Dual attack form prerequisite write failed"};
            R.bDirty=true;
        }
    }
    else if(Action==TEXT("audit_flame") && bExternalPresentation && FParse::Param(FCommandLine::Get(),TEXT("DragonComponentAudit")))
    {
        const int32 Form=IntAt(O,TEXT("form"),60),Slot=Form==9?1:0;
        const FString Probe=StringAt(O,TEXT("probe"));bool Repeat=false;O->TryGetBoolField(TEXT("repeat"),Repeat);
        FString Why;auto* Context=R.Story.SourceRuntime();const auto* Caster=R.Game.FindUnit(fd2::RuntimeSlot(Slot));
        const auto* Saul=R.Game.FindUnit(fd2::RuntimeSlot(0));const auto* Target=R.Game.FindUnit(fd2::RuntimeSlot(16));
        const bool ValidCaster=Caster&&(Repeat?(Caster->form.value==Form&&Caster->acted):(Caster->form.value==(Slot==1?9:0)&&Saul&&Saul->cell.x==16&&Saul->cell.y==14));
        if((Form!=9&&Form!=42&&Form!=60&&Form!=43&&Form!=61)||(Probe!=TEXT("durable")&&Probe!=TEXT("lethal")&&Probe!=TEXT("large"))||
           (Repeat&&Probe==TEXT("lethal"))||!ValidCaster||!Target||!Target->Alive()||Target->camp!=fd2::Camp::Enemy||
           R.Surface!=ESurface::Field||R.Game.State().chapter.value!=2||R.Game.State().phase!=fd2::Camp::Friend||!Context||
           !R.Error.IsEmpty()||!R.SourceWork.IsEmpty()||R.Game.HasPendingAction()||!R.Story.RequireIdleCampaign(Why))
            Result={false,"Flame audit requires the isolated idle chapter-two checkpoint or its completed surviving repeated cast"};
        else
        {
            Result={true,"Explicit form/MP/HP/spell prerequisites; repeated casts retain source RNG and execute the original selection and caller"};
            const auto Write=[&](uint32 Id,uint32 Offset,uint32 Width,uint32 Value)
            {if(Result&&Context->WriteMemory(fd2::SourceRuntimeContext::UnitBuffer+Id*80+Offset,Width,Value)!=fd2::VmMemoryResult::Handled)Result={false,"Flame prerequisite write failed"};};
            if(Slot==1&&!Repeat){Write(0,0,1,Caster->cell.x);Write(0,1,1,Caster->cell.y);}
            Write(Slot,0,1,16);Write(Slot,1,1,14);Write(Slot,7,1,Form);
            if(!Repeat)Write(Slot,0x3c,1,0); // Declared initial experience prerequisite only.
            uint32 Flags=0;
            if(Context->ReadMemory(fd2::SourceRuntimeContext::UnitBuffer+Slot*80+5,1,Flags)!=fd2::VmMemoryResult::Handled)
                Result={false,"Flame prerequisite flags unavailable"};
            else Write(Slot,5,1,Flags&0x7f); // Original acted bit; preserve camp/death bits.
            Write(Slot,0x44,2,100);Write(Slot,0x46,2,100);
            for(uint32 Byte=0;Byte<5;++Byte)Write(Slot,0x1a+Byte,1,Byte==0?2:0);
            Write(16,0,1,15);Write(16,1,1,14);Write(16,7,1,Probe==TEXT("large")?122:96);
            Write(16,0x40,2,Probe==TEXT("lethal")?5:1200);Write(16,0x42,2,1200);
            R.bDirty=true;
        }
    }
    else if(Action==TEXT("audit_enemy_spell") && bExternalPresentation && FParse::Param(FCommandLine::Get(),TEXT("DragonComponentAudit")))
    {
        // Explicit spell prerequisites for the existing enemy on the right.
        // EndPhase and the original AI choose/execute the cast afterwards;
        // this fixture does not call Cast, set a hit, or consume rule RNG.
        const int32 Slot=IntAt(O,TEXT("slot"),16),Form=IntAt(O,TEXT("form"),96),Spell=IntAt(O,TEXT("spell"),0);
        const FString HealProbe=StringAt(O,TEXT("heal_probe"));
        const FString CurseProbe=StringAt(O,TEXT("curse_probe"));
        const int32 HealRecipientForm=IntAt(O,TEXT("recipient_form"),96);
        FString Why;auto* Context=R.Story.SourceRuntime();
        const auto* Saul=R.Game.FindUnit(fd2::RuntimeSlot(0));
        const auto* Mage=R.Game.FindUnit(fd2::RuntimeSlot(1));
        const auto* Enemy=R.Game.FindUnit(fd2::RuntimeSlot(16));
        const auto* Ally=R.Game.FindUnit(fd2::RuntimeSlot(11));
        const bool AreaHeal=Spell==14&&(HealProbe==TEXT("area")||HealProbe==TEXT("area-self")||HealProbe==TEXT("area-sole"));
        const bool FamilyHeal=(Spell==15||Spell==16)&&(HealProbe==TEXT("family-many")||HealProbe==TEXT("family-sole"));
        bool AreaActorsValid=true;
        if(AreaHeal)for(int32 Id:{12,15})
        {const auto* U=R.Game.FindUnit(fd2::RuntimeSlot(Id));AreaActorsValid&=U&&U->Alive()&&U->camp==fd2::Camp::Enemy&&U->form.value==96;}
        if(FamilyHeal)for(int32 Id:{12,15,17,18,19})
        {const auto* U=R.Game.FindUnit(fd2::RuntimeSlot(Id));AreaActorsValid&=U&&U->Alive()&&U->camp==fd2::Camp::Enemy&&U->form.value==96;}
        const bool ValidHeal=Form==90&&AreaActorsValid&&((Spell==13&&(HealProbe==TEXT("ally")||HealProbe==TEXT("self")))||AreaHeal||FamilyHeal)&&
            Ally&&Ally->Alive()&&Ally->camp==fd2::Camp::Enemy&&Ally->form.value==96&&Ally->cell.x==11&&Ally->cell.y==9;
        const bool ValidRecipientForm=HealRecipientForm==96||(HealRecipientForm==122&&ValidHeal&&HealProbe!=TEXT("self"));
        const bool ValidCurseProbe=CurseProbe.IsEmpty()||(Spell==9&&CurseProbe==TEXT("durable"));
        if(Slot!=16||(Spell!=0&&Spell!=1&&Spell!=2&&Spell!=4&&Spell!=5&&Spell!=6&&Spell!=7&&Spell!=8&&Spell!=9&&Spell!=10&&Spell!=11&&Spell!=12&&!ValidHeal)||!ValidCurseProbe||!ValidRecipientForm||(Form!=90&&Form!=96&&(Form<122||Form>126))||R.Surface!=ESurface::Field||R.Game.State().chapter.value!=2||
           R.Game.State().phase!=fd2::Camp::Friend||!Context||!Saul||Saul->form.value!=0||Saul->cell.x!=16||Saul->cell.y!=14||
           !Mage||Mage->form.value!=9||!Enemy||Enemy->camp!=fd2::Camp::Enemy||Enemy->form.value!=96||Enemy->cell.x!=15||Enemy->cell.y!=14||
           !R.Error.IsEmpty()||!R.SourceWork.IsEmpty()||R.Game.HasPendingAction()||!R.Story.RequireIdleCampaign(Why))
            Result={false,"Enemy spell audit requires the unchanged idle chapter-two checkpoint and enemy slot 16"};
        else
        {
            const uint32 Base=fd2::SourceRuntimeContext::UnitBuffer+16*80;
            bool Ok=Context->WriteMemory(Base+7,1,Form)==fd2::VmMemoryResult::Handled;
            for(uint32 Byte=0;Byte<5;++Byte)Ok&=Context->WriteMemory(Base+0x1a+Byte,1,Byte==uint32(Spell/8)?1u<<(Spell%8):0)==fd2::VmMemoryResult::Handled;
            for(uint32 Offset:{0x44u,0x46u})Ok&=Context->WriteMemory(Base+Offset,2,FamilyHeal?60:Spell==12?100:Spell==11?100:Spell==10?100:Spell==9?100:Spell==8?100:Spell==2?100:Spell==7?100:Spell==6?60:Spell==5?30:14)==fd2::VmMemoryResult::Handled;
            if(CurseProbe==TEXT("durable"))
            {
                // An explicit high-HP edge case must keep the original999
                // damage result. No hit, death flag, source RNG or AI choice
                // is supplied by this isolated presentation prerequisite.
                for(const auto& Unit:R.Game.State().units)if(Unit.Alive()&&Unit.camp==fd2::Camp::Friend)
                    for(uint32 Offset:{0x40u,0x42u})
                        Ok&=Context->WriteMemory(fd2::SourceRuntimeContext::UnitBuffer+Unit.slot.value*80+Offset,2,2000)==fd2::VmMemoryResult::Handled;
            }
            if(Spell==13)
            {
                const bool Self=HealProbe==TEXT("self");
                const uint32 Recipient=fd2::SourceRuntimeContext::UnitBuffer+(Self?16:11)*80;
                Ok&=Context->WriteMemory(Base+0x40,2,28)==fd2::VmMemoryResult::Handled;
                if(!Self)
                {
                    Ok&=Context->WriteMemory(Recipient,1,15)==fd2::VmMemoryResult::Handled;
                    Ok&=Context->WriteMemory(Recipient+1,1,12)==fd2::VmMemoryResult::Handled;
                }
                bool Clamp=false;O->TryGetBoolField(TEXT("clamp"),Clamp);
                Ok&=Context->WriteMemory(Recipient+0x40,2,Clamp?1:50)==fd2::VmMemoryResult::Handled;
                Ok&=Context->WriteMemory(Recipient+0x42,2,Clamp?28:200)==fd2::VmMemoryResult::Handled;
            }
            else if(AreaHeal)
            {
                const auto Write=[&](uint32 Id,uint32 Offset,uint32 Width,uint32 Value)
                {Ok&=Context->WriteMemory(fd2::SourceRuntimeContext::UnitBuffer+Id*80+Offset,Width,Value)==fd2::VmMemoryResult::Handled;};
                const bool Self=HealProbe==TEXT("area-self"),Sole=HealProbe==TEXT("area-sole");
                // Use the open cells of CC's accepted chapter-two map test.
                // The old church-door fixture hid the effect and, in its self
                // case, overlapped an unchanged friendly unit at (15,13).
                // These are isolated prerequisites, not campaign movement.
                Write(16,0,1,Self?24:22);Write(16,1,1,15);
                Write(16,0x40,2,Self?1:28);
                Write(11,0,1,24);Write(11,1,1,Self?14:15);Write(11,0x40,2,Sole?1:50);Write(11,0x42,2,Sole?28:500);
                if(!Sole)
                {
                    // The source viewport clamps before the far eastern cell;
                    // use CC's western recipient so its full number is visible.
                    Write(12,0,1,23);Write(12,1,1,15);Write(12,0x21,1,12);
                    Write(12,0x40,2,1);Write(12,0x42,2,28);
                    Write(15,0,1,24);Write(15,1,1,16);Write(15,0x40,2,50);Write(15,0x42,2,500);
                }
            }
            if(FamilyHeal)
            {
                const auto Write=[&](uint32 Id,uint32 Offset,uint32 Width,uint32 Value)
                {Ok&=Context->WriteMemory(fd2::SourceRuntimeContext::UnitBuffer+Id*80+Offset,Width,Value)==fd2::VmMemoryResult::Handled;};
                const bool Sole=HealProbe==TEXT("family-sole");
                Write(16,0,1,Sole?20:22);Write(16,1,1,Sole?15:16);Write(16,0x40,2,Sole?28:1);Write(16,0x42,2,28);
                Write(11,0,1,23);Write(11,1,1,15);Write(11,0x40,2,Sole?1:50);Write(11,0x42,2,Sole?28:500);
                if(!Sole)
                {
                    // Seven unchanged enemy identities exceed both accepted
                    // films' demonstration rosters. The original AI still
                    // picks centre, targets and every healing result.
                    const int32 IDs[]={12,15,17,18,19};const int32 XY[][2]={{22,15},{23,16},{23,14},{24,15},{22,14}};
                    for(int32 I=0;I<5;++I)
                    {Write(IDs[I],0,1,XY[I][0]);Write(IDs[I],1,1,XY[I][1]);Write(IDs[I],0x40,2,I==0?1:50);Write(IDs[I],0x42,2,I==0?28:500);}
                    Write(12,0x21,1,12);
                }
            }
            if(HealRecipientForm!=96)
            {
                // Explicit large recipient presentation fixture; its source
                // identity/camp/stats are retained and the original AI casts.
                const int32 Primary=(AreaHeal&&HealProbe!=TEXT("area-sole"))||(FamilyHeal&&HealProbe!=TEXT("family-sole"))?12:11;
                Ok&=Context->WriteMemory(fd2::SourceRuntimeContext::UnitBuffer+Primary*80+7,1,HealRecipientForm)==fd2::VmMemoryResult::Handled;
            }
            Result={Ok,Ok?"Explicit enemy-right caster, spell/MP and optional healing recipient prerequisites supplied; original camps, phase, AI, result and RNG untouched":"Enemy spell prerequisite write failed"};
            R.bDirty=true;
        }
    }
    else if((Action==TEXT("audit_earth_cast")||Action==TEXT("audit_water_cast")||Action==TEXT("audit_wind_cast")||Action==TEXT("audit_fire_cast")) && bExternalPresentation && FParse::Param(FCommandLine::Get(),TEXT("DragonComponentAudit")))
    {
        // Historical fixtures replaced a friendly mage with an enemy form.
        // Reject them before any write: enemy cast coverage must use an
        // actual enemy caster on the right with its source phase/caller.
        Result={false,"Retired friendly-slot boss cast fixture; use an enemy-right spell checkpoint"};
    }
    else if(Action==TEXT("audit_hano") && bExternalPresentation && FParse::Param(FCommandLine::Get(),TEXT("DragonComponentAudit")))
    {
        // Use the actual Hano roster record. Only exchange his checkpoint
        // cell with Saul's adjacent cell; do not substitute Saul's statistics,
        // identity or attack rule. Optional cases declare HP/evasion inputs.
        FString Why;auto* Context=R.Story.SourceRuntime();
        const auto* Hano=R.Game.FindUnit(fd2::RuntimeSlot(4));
        const auto* Saul=R.Game.FindUnit(fd2::RuntimeSlot(0));
        const auto* Target=R.Game.FindUnit(fd2::RuntimeSlot(16));
        if(R.Surface!=ESurface::Field||R.Game.State().chapter.value!=2||!Context||!Hano||Hano->form.value!=1||
           !Saul||Saul->form.value!=0||Hano->cell.x!=21||Hano->cell.y!=15||Saul->cell.x!=16||Saul->cell.y!=14||
           !Target||Target->form.value!=96||Target->cell.x!=15||Target->cell.y!=14||
           !R.Error.IsEmpty()||!R.SourceWork.IsEmpty()||R.Game.HasPendingAction()||!R.Story.RequireIdleCampaign(Why))
            Result={false,"Hano audit requires the unchanged idle chapter-two roster checkpoint"};
        else
        {
            // Coordinates are checked against this isolated fixture before
            // supplying them; repeated use without a reload must be rejected.
            const auto Base=fd2::SourceRuntimeContext::UnitBuffer;
            bool Ok=Context->WriteMemory(Base,1,21)==fd2::VmMemoryResult::Handled&&
                Context->WriteMemory(Base+1,1,15)==fd2::VmMemoryResult::Handled&&
                Context->WriteMemory(Base+4*80,1,16)==fd2::VmMemoryResult::Handled&&
                Context->WriteMemory(Base+4*80+1,1,14)==fd2::VmMemoryResult::Handled;
            const FString Probe=StringAt(O,TEXT("probe"));
            if(Ok&&(Probe==TEXT("durable")||Probe==TEXT("miss")||Probe==TEXT("evade")))
            {
                Ok=Context->WriteMemory(Base+16*80+0x40,2,200)==fd2::VmMemoryResult::Handled&&
                    Context->WriteMemory(Base+16*80+0x42,2,200)==fd2::VmMemoryResult::Handled;
                if(Ok&&Probe==TEXT("miss"))Ok=Context->WriteMemory(Base+16*80+0x4e,2,2000)==fd2::VmMemoryResult::Handled;
                if(Ok&&Probe==TEXT("evade"))Ok=Context->WriteMemory(Base+4*80+0x4e,2,2000)==fd2::VmMemoryResult::Handled;
            }
            Result={Ok,Ok?"Explicit Hano positions/HP/evasion supplied; original identity, damage and RNG untouched":"Hano prerequisite write failed"};
            R.bDirty=true;
        }
    }
    else if((Action==TEXT("audit_dragon_fire")||Action==TEXT("audit_lightning")||Action==TEXT("audit_thunder")||Action==TEXT("audit_storm")||Action==TEXT("audit_divine")||Action==TEXT("audit_holy")) && bExternalPresentation && FParse::Param(FCommandLine::Get(),TEXT("DragonComponentAudit")))
    {
        const int32 AuditSpell=Action==TEXT("audit_holy")?8:Action==TEXT("audit_divine")?7:Action==TEXT("audit_storm")?6:Action==TEXT("audit_thunder")?5:Action==TEXT("audit_lightning")?4:2;
        const int32 Form=IntAt(O,TEXT("form"),60),Count=IntAt(O,TEXT("count"),5),Slot=Form==9?1:0;
        const int32 Layout=IntAt(O,TEXT("layout"),0);
        const FString Probe=StringAt(O,TEXT("probe"));bool Repeat=false;O->TryGetBoolField(TEXT("repeat"),Repeat);
        FString Why;auto* Context=R.Story.SourceRuntime();const auto* Caster=R.Game.FindUnit(fd2::RuntimeSlot(Slot));
        bool Valid=Caster&&(Repeat?Caster->form.value==Form&&Caster->acted:Caster->form.value==(Slot==1?9:0));
        for(int32 Id:{11,12,15,16,17}){const auto* U=R.Game.FindUnit(fd2::RuntimeSlot(Id));Valid&=U&&U->Alive()&&U->camp==fd2::Camp::Enemy;}
        if(!Valid||(Form!=9&&Form!=42&&Form!=60&&Form!=43&&Form!=61)||Count<1||Count>5||Layout<0||Layout>2||(AuditSpell!=6&&AuditSpell!=7&&Layout!=0)||
           (Probe!=TEXT("durable")&&Probe!=TEXT("lethal")&&Probe!=TEXT("large")&&!((AuditSpell==6||AuditSpell==7||AuditSpell==8)&&Probe==TEXT("dragon")))||(Repeat&&Probe==TEXT("lethal"))||
           R.Surface!=ESurface::Field||R.Game.State().chapter.value!=2||R.Game.State().phase!=fd2::Camp::Friend||!Context||
           !R.Error.IsEmpty()||!R.SourceWork.IsEmpty()||R.Game.HasPendingAction()||!R.Story.RequireIdleCampaign(Why))
            Result={false,"Dragon fire audit requires the isolated idle chapter-two checkpoint or completed surviving cast"};
        else
        {
            Result={true,"Explicit GS02/GS04/GS05/GS06/GS07/GS08 form/MP/positions/HP/levels; original UI/caller and rule RNG remain authoritative"};
            const auto Write=[&](uint32 Id,uint32 Offset,uint32 Width,uint32 Value)
            {if(Result&&Context->WriteMemory(fd2::SourceRuntimeContext::UnitBuffer+Id*80+Offset,Width,Value)!=fd2::VmMemoryResult::Handled)Result={false,"Dragon fire prerequisites failed"};};
            Write(Slot,0,1,(AuditSpell==6||AuditSpell==7||AuditSpell==8)?21:22);Write(Slot,1,1,15);Write(Slot,7,1,Form);
            if(!Repeat)Write(Slot,0x3c,1,0);
            uint32 Flags=0;
            if(Context->ReadMemory(fd2::SourceRuntimeContext::UnitBuffer+Slot*80+5,1,Flags)!=fd2::VmMemoryResult::Handled)Result={false,"Dragon fire acted flags unavailable"};
            else Write(Slot,5,1,Flags&0x7f);
            Write(Slot,0x44,2,100);Write(Slot,0x46,2,100);
            for(uint32 Byte=0;Byte<5;++Byte)Write(Slot,0x1a+Byte,1,Byte==uint32(AuditSpell/8)?(1u<<(AuditSpell%8)):0);
            const int32 Ids[]={16,11,12,15,17};
            const int32 XS[][5]={{24,23,24,24,25},{24,22,26,23,25},{24,24,24,23,25}},YS[][5]={{15,15,16,14,15},{15,15,15,14,16},{15,13,17,16,14}};
            const int32* Xs=XS[Layout];const int32* Ys=YS[Layout];
            for(int32 I=0;I<5;++I)
            {
                const int32 Id=Ids[I];Write(Id,0,1,I<Count?Xs[I]:10+I);Write(Id,1,1,I<Count?Ys[I]:8);
                Write(Id,7,1,I==0?(Probe==TEXT("large")?122:Probe==TEXT("dragon")?104:96):96);
                Write(Id,0x21,1,I==((AuditSpell==6||AuditSpell==7)&&Probe==TEXT("lethal")?1:0)?12:2);Write(Id,0x40,2,Probe==TEXT("lethal")?5:1400);Write(Id,0x42,2,1400);
            }
            R.bDirty=true;
        }
    }
    else if(Action==TEXT("audit_area_spell") && bExternalPresentation && FParse::Param(FCommandLine::Get(),TEXT("DragonComponentAudit")))
    {
        FString Why;auto* Context=R.Story.SourceRuntime();
        const auto* Caster=R.Game.FindUnit(fd2::RuntimeSlot(1));
        if(R.Surface!=ESurface::Field||R.Game.State().chapter.value!=2||!Context||!Caster||Caster->form.value!=9||
           !R.Error.IsEmpty()||!R.SourceWork.IsEmpty()||R.Game.HasPendingAction()||!R.Story.RequireIdleCampaign(Why))
            Result={false,"Area spell fixture requires the isolated idle chapter-two Yuni record"};
        else
        {
            bool Valid=true;for(int32 Slot:{11,12,16})
            {const auto* U=R.Game.FindUnit(fd2::RuntimeSlot(Slot));Valid&=U&&U->form.value==96&&!U->dead;}
            if(!Valid)Result={false,"Area spell fixture requires the three original live thief records"};
            else
            {
                Result={true,"Explicit area spell positions, levels and MP supplied; no cast or RNG draw performed"};
                const auto Write=[&](uint32 Slot,uint32 Offset,uint32 Width,uint32 Value)
                {if(Result&&Context->WriteMemory(fd2::SourceRuntimeContext::UnitBuffer+Slot*80+Offset,Width,Value)!=fd2::VmMemoryResult::Handled)
                    Result={false,"Original area spell fixture write failed"};};
                Write(1,0x1a,1,uint32(Caster->spellMask&255)|8);Write(1,0x44,2,100);Write(1,0x46,2,100);
                bool Casualty=false,PrimaryCasualty=false,SingleTarget=false;
                O->TryGetBoolField(TEXT("casualty"),Casualty);O->TryGetBoolField(TEXT("primary_casualty"),PrimaryCasualty);O->TryGetBoolField(TEXT("single_target"),SingleTarget);
                Write(11,0,1,14);Write(11,1,1,14);Write(11,0x21,1,2);Write(11,0x40,2,Casualty?10:1200);Write(11,0x42,2,1200);
                Write(12,0,1,15);Write(12,1,1,15);Write(12,0x21,1,12);Write(12,0x40,2,PrimaryCasualty?10:1400);Write(12,0x42,2,1400);
                if(SingleTarget){Write(11,0,1,12);Write(11,1,1,14);Write(16,0,1,18);Write(16,1,1,14);}
                Write(16,0x21,1,2);R.bDirty=true;
            }
        }
    }
    else if(Action==TEXT("audit_town_promotion") && bExternalPresentation && FParse::Param(FCommandLine::Get(),TEXT("DragonComponentAudit")))
    {
        FString Why;auto* Context=R.Story.SourceRuntime();bool Special=false;O->TryGetBoolField(TEXT("special"),Special);const int32 Member=Special?1:0;
        if(R.Surface!=ESurface::Town||!R.Town.Active()||R.Town.PresentationActive()||R.Town.StateJson()->GetIntegerField(TEXT("page"))!=0||
           !Context||R.Game.State().party.size()<2||R.Game.State().party[Member].form.value!=(Special?9:0)||!R.Story.RequireIdleCampaign(Why))
            Result={false,"Promotion fixture requires the isolated original Saul or Yuni town record"};
        else
        {
            Result={true,"Explicit promotion level/item prerequisites supplied"};const uint32 At=fd2::SourceRuntimeContext::PartyBuffer+Member*80;
            const auto Write=[&](uint32 Offset,uint32 Width,uint32 Value)
            {if(Result&&Context->WriteMemory(At+Offset,Width,Value)!=fd2::VmMemoryResult::Handled)Result={false,"Original promotion fixture write failed"};};
            Write(5,1,0);Write(0x21,1,20);Write(0x3c,1,37);Write(0x40,2,11);Write(0x44,2,Special?2:0);
            for(uint32 Slot=0;Slot<8;++Slot)Write(0x0a+Slot*2,2,0x0080);
            if(Special)Write(0x0a,2,0x5a00);R.bDirty=true;
        }
    }
    else if(Action==TEXT("audit_town_revival") && bExternalPresentation && FParse::Param(FCommandLine::Get(),TEXT("DragonComponentAudit")))
    {
        FString Why;auto* Context=R.Story.SourceRuntime();
        if(R.Surface!=ESurface::Town||!R.Town.Active()||R.Town.PresentationActive()||R.Town.StateJson()->GetIntegerField(TEXT("page"))!=0||
           !Context||R.Game.State().party.size()<2||!R.Story.RequireIdleCampaign(Why))
            Result={false,"Revival fixture requires an isolated idle town with a second party member"};
        else
        {
            bool Funded=true;O->TryGetBoolField(TEXT("funded"),Funded);
            Result=Context->BindGlobal(0x3bf3,4,Funded?50000:0);
            const uint32 At=fd2::SourceRuntimeContext::PartyBuffer+80;
            for(const auto& Write:std::array<std::array<uint32,3>,3>{{{5,1,0x81},{0x40,2,0},{0x44,2,3}}})
                if(Result&&Context->WriteMemory(At+Write[0],Write[1],Write[2])!=fd2::VmMemoryResult::Handled)
                    Result={false,"Original fixture record write failed"};
            R.bDirty=true;
        }
    }
    else if(Action==TEXT("audit_party") && (GIsEditor || (bExternalPresentation && FParse::Param(FCommandLine::Get(),TEXT("DragonComponentAudit")))))
    {
        // Declared component-test prerequisites only. This does not certify
        // recruitment. E9ED creates the same identity record as the source.
        FString Why;const TArray<TSharedPtr<FJsonValue>>* Identities=nullptr;
        if(!O->TryGetArrayField(TEXT("identities"),Identities) || !R.Story.RequireIdleCampaign(Why))
            Result={false,"Party fixture requires an idle original campaign"};
        else
        {
            Result={true,"Explicit source party prerequisites supplied"};
            for(const auto& Value:*Identities)
            {
                const int32 Identity=Value->AsNumber();
                if(Identity<0 || Identity>31){Result={false,"Invalid source party identity"};break;}
                bool Found=false;for(const auto& P:R.Game.State().party)Found|=P.sourceIdentityByte8==Identity;if(Found)continue;
                fd2::ScriptVm Arguments;Arguments.MapMemory(0x60000000,{0,0,0,0,static_cast<uint8>(Identity),0,0,0});
                Arguments.SetRegister(fd2::VmRegister::Esp,0x60000000);
                const auto Created=R.Story.SourceRuntime()->Call(Arguments,{0xe9ed,0,0});
                if(Created.disposition!=fd2::VmCallDisposition::Completed){Result={false,Created.message};break;}
            }
        }
    }
    else if(Action==TEXT("audit_intro") && (GIsEditor || (bExternalPresentation && FParse::Param(FCommandLine::Get(),TEXT("DragonComponentAudit")))))
    {
        // Explicit editor-only component entry for chapter audits. It runs
        // the real B program with the currently loaded isolated party/heap;
        // it is not a victory, recruitment, or campaign progression route.
        const int32 Chapter=IntAt(O,TEXT("chapter"),0);
        if(R.Surface!=ESurface::Field || !R.Error.IsEmpty() || !R.SourceWork.IsEmpty() ||
           R.Game.HasPendingAction() || R.Game.State().sourcePhaseStage!=fd2::SourcePhaseStage::None ||
           R.Story.SourcePlayerPhaseCallerActive() || Chapter<2 || Chapter>30)
            Result={false,"Chapter audit requires an idle isolated field and chapter2..30"};
        else
        {
            if(auto* Ctx=R.Story.SourceRuntime())
            {
                for(uint32 Addr:{0x3af5u,0x3b07u,0x3b0bu})
                {
                    uint32 Tmp=0;
                    if(!Ctx->ReadGlobal(Addr,4,Tmp).ok)Ctx->BindGlobal(Addr,4,0);
                }
            }
            FString Why;const bool Began=R.Story.BeginIntro(Chapter,Why);
            Result={Began,Began?"Original chapter intro component started":TCHAR_TO_UTF8(*Why)};
            if(Began){R.ResetInput();R.StoryControlApplied=false;R.bDirty=true;}
        }
    }
    else if(Action==TEXT("audit_late_outro_prereq") && (GIsEditor || (bExternalPresentation && FParse::Param(FCommandLine::Get(),TEXT("DragonComponentAudit")))))
    {
        // Declared post-intro gate prerequisites for late-chapter/ending verification.
        // Never jumps to A_outro directly: normal player Wait still runs the real C gate -> real A outro.
        FString Why;auto* Context=R.Story.SourceRuntime();
        if(R.Surface!=ESurface::Field || !Context || !R.Error.IsEmpty() || !R.SourceWork.IsEmpty() ||
           R.Game.HasPendingAction() || R.Game.State().sourcePhaseStage!=fd2::SourcePhaseStage::None ||
           R.Story.SourcePlayerPhaseCallerActive() || !R.Story.RequireIdleCampaign(Why))
            Result={false,"audit_late_outro_prereq requires an idle isolated field"};
        else
        {
            bool Ok=true;
            bool GiveRelics=false,GiveKey=false,DefeatEnemies=false;
            O->TryGetBoolField(TEXT("give_sky_relics"),GiveRelics);
            O->TryGetBoolField(TEXT("give_sky_key"),GiveKey);
            O->TryGetBoolField(TEXT("defeat_enemies"),DefeatEnemies);
            auto GrantPartyBagItem=[&](int32 ItemId)->bool
            {
                for(int32 S=0;S<16;++S)
                    if(const auto* U=R.Game.FindUnit(fd2::RuntimeSlot(S)))
                        for(const auto& Inv:U->inventory)
                            if(!Inv.Empty() && Inv.item.value==ItemId)return true;
                const uint32 Word=static_cast<uint32>(ItemId)<<8;
                for(int32 S=0;S<16;++S)
                {
                    const auto* U=R.Game.FindUnit(fd2::RuntimeSlot(S));
                    if(!U || U->camp!=fd2::Camp::Friend || U->dead)continue;
                    for(int32 InvIdx=0;InvIdx<8;++InvIdx)
                    {
                        if(!U->inventory[InvIdx].Empty())continue;
                        if(Context->WriteMemory(fd2::SourceRuntimeContext::UnitBuffer+S*80+0x0a+InvIdx*2,2,Word)!=fd2::VmMemoryResult::Handled)return false;
                        for(std::size_t PIdx=0;PIdx<R.Game.State().party.size();++PIdx)
                            if(R.Game.State().party[PIdx].sourceIdentityByte8==U->sourceIdentityByte8)
                                Context->WriteMemory(fd2::SourceRuntimeContext::PartyBuffer+static_cast<uint32>(PIdx)*80+0x0a+InvIdx*2,2,Word);
                        return true;
                    }
                }
                return false;
            };
            if(GiveRelics)
            {
                // Ensure deployed party slots 0..15 hold at least one (and total count == 6) of items 209..214
                // without duplicating cid=11's template item 209 or overwriting equipped weapons.
                for(int32 K=0;K<6;++K)Ok&=GrantPartyBagItem(209+K);
            }
            if(GiveKey)
            {
                Ok&=GrantPartyBagItem(100);
            }
            const TArray<TSharedPtr<FJsonValue>>* Promotions=nullptr;
            if(O->TryGetArrayField(TEXT("promote_party"),Promotions))
            {
                for(const auto& Entry:*Promotions)
                {
                    const auto Obj=Entry->AsObject();if(!Obj){Ok=false;break;}
                    const int32 Member=IntAt(Obj,TEXT("member"),-1),Form=IntAt(Obj,TEXT("form"),-1),Job=IntAt(Obj,TEXT("job"),-1);
                    if(Member<0 || Member>=static_cast<int32>(R.Game.State().party.size()) || Form<0 || Form>133){Ok=false;break;}
                    const int32 TargetIdentity=R.Game.State().party[Member].sourceIdentityByte8;
                    Ok&=Context->WriteMemory(fd2::SourceRuntimeContext::PartyBuffer+Member*80+7,1,static_cast<uint32>(Form))==fd2::VmMemoryResult::Handled;
                    if(Job>=0)Ok&=Context->WriteMemory(fd2::SourceRuntimeContext::PartyBuffer+Member*80+0x20,1,static_cast<uint32>(Job))==fd2::VmMemoryResult::Handled;
                    for(const auto& U:R.Game.State().units)if(U.camp==fd2::Camp::Friend && TargetIdentity>=0 && U.sourceIdentityByte8==TargetIdentity)
                    {
                        Ok&=Context->WriteMemory(fd2::SourceRuntimeContext::UnitBuffer+U.slot.value*80+7,1,static_cast<uint32>(Form))==fd2::VmMemoryResult::Handled;
                        if(Job>=0)Ok&=Context->WriteMemory(fd2::SourceRuntimeContext::UnitBuffer+U.slot.value*80+0x20,1,static_cast<uint32>(Job))==fd2::VmMemoryResult::Handled;
                    }
                }
            }
            const TArray<TSharedPtr<FJsonValue>>* FlagOffsets=nullptr;
            if(O->TryGetArrayField(TEXT("set_chapter_flags"),FlagOffsets))
            {
                uint32 FlagsBase=0;
                if(!Context->ReadGlobal(0x3ad5,4,FlagsBase).ok || !FlagsBase)Ok=false;
                else for(const auto& V:*FlagOffsets)
                {
                    const int32 Off=static_cast<int32>(V->AsNumber());
                    if(Off<0 || Off>=64){Ok=false;break;}
                    Ok&=Context->WriteMemory(FlagsBase+static_cast<uint32>(Off),1,1)==fd2::VmMemoryResult::Handled;
                }
            }
            if(DefeatEnemies)
            {
                for(const auto& U:R.Game.State().units)if(U.camp==fd2::Camp::Enemy)
                    Ok&=Context->WriteMemory(fd2::SourceRuntimeContext::UnitBuffer+U.slot.value*80+5,1,1)==fd2::VmMemoryResult::Handled;
            }
            if(Ok)R.Story.PullSourcePresentation();
            Result={Ok,Ok?"Declared late-outro gate prerequisites supplied; normal Wait executes real C/A":"audit_late_outro_prereq write failed"};
            R.bDirty=true;
        }
    }
    else if(Action==TEXT("audit_boss_duel_prereq") && (GIsEditor || (bExternalPresentation && FParse::Param(FCommandLine::Get(),TEXT("DragonComponentAudit")))))
    {
        // Isolated boss-duel / multi-strike component prerequisite. Places the
        // declared actor adjacent to the declared target with specified stats so
        // normal Attack / Cast runs the real Fd2Core combat + 0x18165 reward VM.
        FString Why;auto* Context=R.Story.SourceRuntime();
        const int32 TargetSlot=IntAt(O,TEXT("target"),16);
        const auto* AUnit=R.Game.FindUnit(Actor);
        const auto* TUnit=R.Game.FindUnit(fd2::RuntimeSlot(TargetSlot));
        if(R.Surface!=ESurface::Field || !Context || !AUnit || !TUnit || AUnit->dead || TUnit->dead ||
           !R.Error.IsEmpty() || !R.SourceWork.IsEmpty() || R.Game.HasPendingAction() ||
           R.Game.State().sourcePhaseStage!=fd2::SourcePhaseStage::None ||
           R.Story.SourcePlayerPhaseCallerActive() || !R.Story.RequireIdleCampaign(Why))
            Result={false,"audit_boss_duel_prereq requires an idle isolated field and living actor/target"};
        else
        {
            bool Ok=true;
            const uint32 ABase=fd2::SourceRuntimeContext::UnitBuffer+static_cast<uint32>(Actor.value)*80;
            const uint32 TBase=fd2::SourceRuntimeContext::UnitBuffer+static_cast<uint32>(TargetSlot)*80;
            bool PlaceAdj=false;O->TryGetBoolField(TEXT("place_adjacent"),PlaceAdj);
            if(PlaceAdj)
            {
                const fd2::Map* Map=nullptr;
                for(const auto& M:R.Game.Data().maps)if(M.id==R.Game.State().map){Map=&M;break;}
                const FIntPoint Offs[4]={{0,1},{-1,0},{1,0},{0,-1}};
                FIntPoint Chosen(TUnit->cell.x,TUnit->cell.y+1);
                for(const FIntPoint& D:Offs)
                {
                    const int32 NX=TUnit->cell.x+D.X,NY=TUnit->cell.y+D.Y;
                    if(!Map || NX<0 || NY<0 || NX>=Map->width || NY>=Map->height)continue;
                    const auto* Occ=R.Game.UnitAt({NX,NY});
                    if(!Occ || Occ->slot==Actor){Chosen={NX,NY};break;}
                }
                for(const auto& Other:R.Game.State().units)
                    if(!Other.dead && Other.slot!=Actor && Other.slot.value!=TargetSlot && Other.cell.x==Chosen.X && Other.cell.y==Chosen.Y)
                        Ok&=Context->WriteMemory(fd2::SourceRuntimeContext::UnitBuffer+static_cast<uint32>(Other.slot.value)*80+5,1,1)==fd2::VmMemoryResult::Handled;
                Ok&=Context->WriteMemory(ABase+0,1,static_cast<uint32>(Chosen.X))==fd2::VmMemoryResult::Handled;
                Ok&=Context->WriteMemory(ABase+1,1,static_cast<uint32>(Chosen.Y))==fd2::VmMemoryResult::Handled;
                uint32 AFlags=0;
                if(Context->ReadMemory(ABase+5,1,AFlags)==fd2::VmMemoryResult::Handled)
                    Ok&=Context->WriteMemory(ABase+5,1,AFlags&0x7eu)==fd2::VmMemoryResult::Handled;
                if(Map)
                {
                    const int32 CamX=FMath::Clamp(TUnit->cell.x-6,0,FMath::Max(0,Map->width-13));
                    const int32 CamY=FMath::Clamp(TUnit->cell.y-4,0,FMath::Max(0,Map->height-9));
                    Context->BindGlobal(0x3ab9,4,static_cast<uint32>(CamX));
                    Context->BindGlobal(0x3abd,4,static_cast<uint32>(CamY));
                    R.CameraX=CamX*24;
                    R.CameraY=CamY*24;
                    R.Cursor={Chosen.X,Chosen.Y};
                }
            }
            auto WriteOpt1=[&](uint32 Base,const TCHAR* Key,uint32 Off){int32 V=0;if(O->TryGetNumberField(Key,V))Ok&=Context->WriteMemory(Base+Off,1,static_cast<uint32>(V))==fd2::VmMemoryResult::Handled;};
            auto WriteOpt2=[&](uint32 Base,const TCHAR* Key,uint32 Off){int32 V=0;if(O->TryGetNumberField(Key,V))Ok&=Context->WriteMemory(Base+Off,2,static_cast<uint32>(V))==fd2::VmMemoryResult::Handled;};
            WriteOpt1(ABase,TEXT("actor_form"),0x07);
            WriteOpt1(ABase,TEXT("actor_job"),0x20);
            WriteOpt2(ABase,TEXT("actor_dexterity"),0x3e);
            WriteOpt2(ABase,TEXT("actor_hp"),0x40);
            WriteOpt2(ABase,TEXT("actor_max_hp"),0x42);
            WriteOpt2(ABase,TEXT("actor_mp"),0x44);
            WriteOpt2(ABase,TEXT("actor_max_mp"),0x46);
            WriteOpt2(ABase,TEXT("actor_attack"),0x48);
            WriteOpt2(ABase,TEXT("actor_defense"),0x4a);
            WriteOpt2(ABase,TEXT("actor_hit"),0x4c);
            WriteOpt2(ABase,TEXT("actor_evade"),0x4e);
            WriteOpt2(TBase,TEXT("target_dexterity"),0x3e);
            WriteOpt2(TBase,TEXT("target_hp"),0x40);
            WriteOpt2(TBase,TEXT("target_max_hp"),0x42);
            WriteOpt2(TBase,TEXT("target_attack"),0x48);
            WriteOpt2(TBase,TEXT("target_defense"),0x4a);
            WriteOpt2(TBase,TEXT("target_hit"),0x4c);
            WriteOpt2(TBase,TEXT("target_evade"),0x4e);
            uint32 SpellMaskLo=0;
            if(O->TryGetNumberField(TEXT("actor_spell_mask_lo"),SpellMaskLo))
                Ok&=Context->WriteMemory(ABase+0x1a,4,SpellMaskLo)==fd2::VmMemoryResult::Handled;
            uint32 SpellMaskHi=0;
            if(O->TryGetNumberField(TEXT("actor_spell_mask_hi"),SpellMaskHi))
                Ok&=Context->WriteMemory(ABase+0x1e,1,SpellMaskHi&0xffu)==fd2::VmMemoryResult::Handled;
            bool ClearSlot7=false;
            if(O->TryGetBoolField(TEXT("clear_bag_slot_7"),ClearSlot7)&&ClearSlot7)
                Ok&=Context->WriteMemory(ABase+0x0a+7*2,2,0xff00u)==fd2::VmMemoryResult::Handled;
            if(Ok)R.Story.PullSourcePresentation();
            Result={Ok,Ok?"Explicit boss-duel prerequisites supplied; rules and RNG untouched":"audit_boss_duel_prereq write failed"};
            R.bDirty=true;
        }
    }
#endif
    else if(R.Story.Presentation().Active && Action!=TEXT("settings")) Result={false,"Story sequence owns input; confirm through the key or pointer route"};
    else if(!R.SourceWork.IsEmpty() || R.Game.State().sourcePhaseStage!=fd2::SourcePhaseStage::None) Result={false,"The original caller is still completing its event boundary"};
    else if(R.Story.SourcePlayerPhaseCallerActive() && Action!=TEXT("settings") && Action!=TEXT("movement"))
        Result={false,"The complete original player EndPhase caller still owns input"};
    else if(Action==TEXT("select")) Result=R.Select(Actor);
    else if(Action==TEXT("move")) Result=R.BeginPlayerMove(Actor,Cell);
    else if(Action==TEXT("cancel")) Result=R.Target!=ETarget::None && R.Target!=ETarget::Move ? R.CancelPlayerTarget() : R.CancelPlayerMove();
    else if(Action==TEXT("attack")) Result=R.Game.Attack(Actor,fd2::RuntimeSlot(IntAt(O,TEXT("target"),-1)));
    else if(Action==TEXT("cast")) Result=R.CastPlayerSpell(Actor,IntAt(O,TEXT("spell"),-1),Cell,{IntAt(O,TEXT("destination_x"),-1),IntAt(O,TEXT("destination_y"),-1)});
    else if(Action==TEXT("item")) Result=R.UsePlayerItem(Actor,IntAt(O,TEXT("index"),-1),Cell,{IntAt(O,TEXT("destination_x"),-1),IntAt(O,TEXT("destination_y"),-1)});
    else if(Action==TEXT("wait")) Result=R.Game.Wait(Actor);
    else if(Action==TEXT("end_phase")) Result=R.BeginPlayerEndPhase(false);
    else if(Action==TEXT("equip")) Result=R.Game.Equip(Actor,IntAt(O,TEXT("index"),-1));
    else if(Action==TEXT("give")) Result=R.GivePlayerItem(Actor,IntAt(O,TEXT("index"),-1),fd2::RuntimeSlot(IntAt(O,TEXT("target"),-1)),IntAt(O,TEXT("exchange"),-1));
    else if(Action==TEXT("discard")) Result=R.Game.DiscardItem(Actor,IntAt(O,TEXT("index"),-1));
    else if(Action==TEXT("save")) Result=R.Save(false,IntAt(O,TEXT("slot"),-1),StringAt(O,TEXT("pool"))==TEXT("field"));
    else if(Action==TEXT("load")) Result=R.Load(IntAt(O,TEXT("slot"),-1),false,StringAt(O,TEXT("pool"))==TEXT("field"));
    else if(Action==TEXT("settings"))
    {
        if(O->HasField(TEXT("animation"))) { R.bAnimation=O->GetBoolField(TEXT("animation"));if(auto* Context=R.Story.SourceRuntime())Context->BindGlobal(0x3af9,1,R.bAnimation?0:1); }
        if(O->HasField(TEXT("preserve_aspect"))) R.bAspect=O->GetBoolField(TEXT("preserve_aspect")); Result={true,"Settings updated"};
        if(Audio && O->HasField(TEXT("volume"))) Audio->SetVolume(O->GetNumberField(TEXT("volume")));
        if(O->HasField(TEXT("unit_info"))) { R.bUnitInfo=O->GetBoolField(TEXT("unit_info"));if(auto* Context=R.Story.SourceRuntime())Context->BindGlobal(0x1aab,1,R.bUnitInfo?1:0); }
        GConfig->SetBool(TEXT("Fd2Display"),TEXT("Animation"),R.bAnimation,GGameUserSettingsIni);
        GConfig->SetBool(TEXT("Fd2Display"),TEXT("UnitInfo"),R.bUnitInfo,GGameUserSettingsIni);
        GConfig->Flush(false,GGameUserSettingsIni);
    }
    else if(Action==TEXT("movement"))
    {
        auto Out=Reply(true); TArray<TSharedPtr<FJsonValue>> Cells;
        for(const auto& C:R.Game.Movement(Actor)) { auto V=CellJson(C.cell); V->SetNumberField(TEXT("remaining"),C.remaining); V->SetBoolField(TEXT("can_stop"),C.canStop); Cells.Add(MakeShared<FJsonValueObject>(V)); }
        Out->SetArrayField(TEXT("cells"),Cells); return JsonString(Out);
    }
    R.AcceptResult(Result);
    if(Result && Action.StartsWith(TEXT("audit_"))){R.ResetExternalReceipts();R.SyncExternalBaselines();}
    if(Result && R.Game.HasPendingAction()) R.ResetInput();
    return JsonString(Reply(Result.ok,UTF8_TO_TCHAR(Result.message.c_str())));
}

FString UFd2DosGameInstance::RequestCapture(const FString& Path)
{
    if(GUsingNullRHI || !GetGameViewportClient() || !GetGameViewportClient()->Viewport) return JsonString(Reply(false,TEXT("No rendered game viewport")));
    if(FPaths::IsRelative(Path) || FPaths::GetExtension(Path).ToLower()!=TEXT("png")) return JsonString(Reply(false,TEXT("Capture requires an absolute .png path")));
    if(IFileManager::Get().FileExists(*Path)) return JsonString(Reply(false,TEXT("Capture destination already exists")));
    if(FScreenshotRequest::IsScreenshotRequested()) return JsonString(Reply(false,TEXT("Another screenshot is pending")));
    if(!IFileManager::Get().MakeDirectory(*FPaths::GetPath(Path),true)) return JsonString(Reply(false,TEXT("Cannot create capture directory")));
    if(!Runtime || !View.IsValid()) return JsonString(Reply(false,TEXT("No live game widget")));
    if(!Runtime->PendingCapture.IsEmpty()) return JsonString(Reply(false,TEXT("Another native capture is pending")));
    if(Runtime) { Runtime->LastCapture=Runtime->PendingCapture=Path; Runtime->Captures.Add(Path,FCaptureState()); Runtime->bDirty=true; }
    auto O=Reply(true); O->SetStringField(TEXT("path"),Path); O->SetStringField(TEXT("state"),TEXT("requested")); O->SetBoolField(TEXT("captured"),false); return JsonString(O);
}

void UFd2DosGameInstance::CompleteCapture()
{
    if(!Runtime || Runtime->PendingCapture.IsEmpty()) return;
    const FString Path=Runtime->PendingCapture; Runtime->PendingCapture.Empty();
    auto& Status=Runtime->Captures.FindChecked(Path);
    auto* Client=GetGameViewportClient(); auto* Viewport=Client ? Client->Viewport : nullptr;
    Status.HasWindow=Client && Client->GetWindow().IsValid(); Status.HasWidget=Client && Client->GetGameViewportWidget().IsValid();
    if(Viewport) { Status.ViewportSize=Viewport->GetSizeXY(); Status.RenderTargetSize=Viewport->GetRenderTargetTextureSizeXY(); }
    Status.RequestBeforeDraw=FScreenshotRequest::IsScreenshotRequested();
    if(Client && View.IsValid())
    {
        Client->LayoutPlayers(); Status.DrawAttempted=true;
        FFd2DosCapture::Capture(*Client,View.ToSharedRef(),Path,Status.NativeCapture);
    }
    else Status.NativeCapture.Error=TEXT("The live game widget ended before capture");
    Status.RequestAfterDraw=FScreenshotRequest::IsScreenshotRequested(); Status.Pending=false;
    Status.Failed=!Status.NativeCapture.Succeeded; Status.Error=Status.NativeCapture.Error;
}

FString UFd2DosGameInstance::GetCaptureStateJson(const FString& Path) const
{
    const FCaptureState* S=Runtime ? Runtime->Captures.Find(Path) : nullptr;
    auto O=Reply(S!=nullptr); O->SetStringField(TEXT("path"),Path);
    if(!S) { O->SetStringField(TEXT("error"),TEXT("Unknown capture in this game instance")); return JsonString(O); }
    O->SetBoolField(TEXT("pending"),S->Pending); O->SetBoolField(TEXT("failed"),S->Failed);
    O->SetStringField(TEXT("backend"),S->NativeCapture.Backend);
    O->SetObjectField(TEXT("render_capture"),S->NativeCapture.ToJson());
    O->SetStringField(TEXT("error"),S->Error); O->SetBoolField(TEXT("draw_attempted"),S->DrawAttempted);
    O->SetBoolField(TEXT("request_before_draw"),S->RequestBeforeDraw); O->SetBoolField(TEXT("request_after_draw"),S->RequestAfterDraw);
    O->SetBoolField(TEXT("has_window"),S->HasWindow); O->SetBoolField(TEXT("has_widget"),S->HasWidget);
    O->SetObjectField(TEXT("viewport_size"),CellJson({S->ViewportSize.X,S->ViewportSize.Y}));
    O->SetObjectField(TEXT("render_target_size"),CellJson({S->RenderTargetSize.X,S->RenderTargetSize.Y})); return JsonString(O);
}

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFd2BattleHudDigitsTest,"Fd2.Dos.BattleHudDigits",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FFd2BattleHudDigitsTest::RunTest(const FString&)
{
    // Exercise the actual battle HUD number consumer, including wide Easy
    // values. Expected strings are explicit; every output pixel is checked.
    FFd2DosRuntime R;fd2::Database Database;FString Why;
    if(!R.Assets.Load(FPaths::ProjectContentDir()/TEXT("Dos"),Why) || !FFd2DosDatabase::Build(R.Assets.Data(),Database,Why) ||
       !R.Game.LoadDatabase(Database) || !R.Game.NewGame(0,fd2::ChapterId(1),fd2::Difficulty::Easy))
    {AddError(Why);return false;}
    struct FCase{fd2::Number Value;int32 Digits,Bank;const TCHAR* Expected;};
    for(const auto& Case:std::initializer_list<FCase>{{28,3,31,TEXT("028")},{8,3,42,TEXT("008")},
        {0,3,42,TEXT("000")},{2,2,31,TEXT("02")},{70000,3,31,TEXT("70000")},
        {8589934592LL,3,42,TEXT("8589934592")}})
    {
        FFd2IndexedCanvas Actual,Expected;Actual.Clear(74);Expected.Clear(74);
        R.SourceNumberOn(Actual,Case.Value,126,21,Case.Bank,Case.Digits);
        const FString Digits(Case.Expected);int32 X=126+Case.Digits*6-Digits.Len()*6;
        for(TCHAR Digit:Digits)
        {
            const auto* Im=R.Assets.Image(FString::Printf(TEXT("ui/005/%03d"),Case.Bank+Digit-TEXT('0')));
            if(!TestNotNull(TEXT("Original digit shape"),Im))return false;
            Expected.Blit(*Im,X,21);X+=6;
        }
        TestTrue(FString(TEXT("Exact battle HUD pixels for "))+Case.Expected,Actual.Pixels()==Expected.Pixels());
    }
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFd2SavePoolsAndMigrationTest,"Fd2.Dos.SavePoolsAndMigration",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FFd2SavePoolsAndMigrationTest::RunTest(const FString&)
{
    FFd2DosRuntime R;fd2::Database Database;FString Why;
    R.ExternalSaveSlots=true;
    R.SavesDirOverride=FPaths::Combine(FPaths::ProjectIntermediateDir(),FString::Printf(TEXT("SavePoolTest_%s"),*FGuid::NewGuid().ToString()));
    if(!R.Assets.Load(FPaths::ProjectContentDir()/TEXT("Dos"),Why) || !FFd2DosDatabase::Build(R.Assets.Data(),Database,Why) ||
       !R.Game.LoadDatabase(Database) || !R.Story.Initialize(R.Assets.Data(),R.Game,Why))
    {AddError(Why);return false;}

    // Build a valid Town checkpoint and a valid Field checkpoint in isolated test dir,
    // simulating legacy shared checkpoint-1.fd2 (field) + checkpoint-1.fd2.previous (town) + checkpoint-7 (tavern slot 8).
    if(!R.Game.NewGame(0,fd2::ChapterId(2),fd2::Difficulty::Easy)){AddError(TEXT("NewGame Ch2 failed"));return false;}
    R.Surface=ESurface::Town;R.Cursor={0,0};R.CameraX=0;R.CameraY=0;
    TestTrue(TEXT("Save tavern slot 1"),R.Save(false,0,false).ok);
    TestTrue(TEXT("Save tavern slot 8"),R.Save(false,7,false).ok);
    TestFalse(TEXT("Reject tavern slot 9"),R.Save(false,8,false).ok);

    if(!R.Game.NewGame(0,fd2::ChapterId(3),fd2::Difficulty::Normal)){AddError(TEXT("NewGame Ch3 failed"));return false;}
    R.Surface=ESurface::Field;R.Cursor={1,1};R.CameraX=0;R.CameraY=0;
    // Simulate legacy pre-split overwrite onto checkpoint-1.fd2 (creating checkpoint-1.fd2.previous with town Ch2).
    TestTrue(TEXT("Legacy shared overwrite onto slot 1"),R.Save(false,0,false).ok);
    R.MigrateLegacySharedSaves();

    int32 Ch=-1,Turn=0;fd2::Difficulty Mode=fd2::Difficulty::Normal;FString Surf;
    TestTrue(TEXT("Migrated field slot 1 exists"),R.ReadSaveInfo(R.FieldSavePath(0),Ch,Mode,Turn,Surf));
    TestEqual(TEXT("Migrated field slot 1 chapter"),Ch,3);
    TestEqual(TEXT("Migrated field slot 1 surface"),Surf,FString(TEXT("field")));

    TestTrue(TEXT("Restored tavern slot 1 from .previous"),R.ReadSaveInfo(R.SavePath(0),Ch,Mode,Turn,Surf));
    TestEqual(TEXT("Restored tavern slot 1 chapter"),Ch,2);
    TestEqual(TEXT("Restored tavern slot 1 surface"),Surf,FString(TEXT("town")));

    // Verify independent writes to field slots 0..3 never touch tavern slots 0..7.
    if(!R.Game.NewGame(0,fd2::ChapterId(5),fd2::Difficulty::Easy)){AddError(TEXT("NewGame Ch5 failed"));return false;}
    R.Surface=ESurface::Field;
    TestTrue(TEXT("Save field slot 4"),R.Save(false,3,true).ok);
    TestFalse(TEXT("Reject field slot 5"),R.Save(false,4,true).ok);
    TestTrue(TEXT("Field slot 4 has Ch5"),R.ReadSaveInfo(R.FieldSavePath(3),Ch,Mode,Turn,Surf) && Ch==5 && Surf==TEXT("field"));
    TestTrue(TEXT("Tavern slot 1 still has Ch2 town"),R.ReadSaveInfo(R.SavePath(0),Ch,Mode,Turn,Surf) && Ch==2 && Surf==TEXT("town"));
    TestTrue(TEXT("Tavern slot 8 still has Ch2 town"),R.ReadSaveInfo(R.SavePath(7),Ch,Mode,Turn,Surf) && Ch==2 && Surf==TEXT("town"));

    // Resume an old, falsely completed migration with an existing new slot.
    const FString Marker=FPaths::Combine(R.SavesRoot(),TEXT("field-pool-migrated.marker"));
    FFileHelper::SaveStringToFile(TEXT("1\n"),*Marker);
    TestTrue(TEXT("Legacy field slot 2"),R.Save(false,1,false).ok);
    TestTrue(TEXT("Legacy field slot 3"),R.Save(false,2,false).ok);
    IFileManager::Get().MakeDirectory(*R.FieldSavePath(2));
    R.MigrateLegacySharedSaves();
    TestTrue(TEXT("Existing new field slot is preserved"),R.ReadSaveInfo(R.FieldSavePath(0),Ch,Mode,Turn,Surf) && Ch==3);
    TestTrue(TEXT("Other legacy slots are migrated"),R.ReadSaveInfo(R.FieldSavePath(1),Ch,Mode,Turn,Surf) && Ch==5);
    FString MarkerVersion;FFileHelper::LoadFileToString(MarkerVersion,*Marker);
    TestTrue(TEXT("A failed destination leaves migration retryable"),MarkerVersion.TrimStartAndEnd()!=TEXT("2"));
    TestTrue(TEXT("Failed legacy slot remains recoverable"),R.ReadSaveInfo(R.SavePath(2),Ch,Mode,Turn,Surf) && Ch==5);
    IFileManager::Get().DeleteDirectory(*R.FieldSavePath(2));
    R.MigrateLegacySharedSaves();
    TestTrue(TEXT("Retry migrates the remaining slot"),R.ReadSaveInfo(R.FieldSavePath(2),Ch,Mode,Turn,Surf) && Ch==5);
    FFileHelper::LoadFileToString(MarkerVersion,*Marker);
    TestEqual(TEXT("Version 2 marker requires complete migration"),MarkerVersion.TrimStartAndEnd(),FString(TEXT("2")));
    R.MigrateLegacySharedSaves();
    TestTrue(TEXT("Repeated migration preserves the independent field slot"),R.ReadSaveInfo(R.FieldSavePath(3),Ch,Mode,Turn,Surf) && Ch==5);
    IFileManager::Get().DeleteDirectory(*R.SavesRoot(),false,true);
    return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFd2IdleEscCycleFriendsTest,"Fd2.Dos.IdleEscCyclesUnactedFriends",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FFd2IdleEscCycleFriendsTest::RunTest(const FString&)
{
    auto* GI=NewObject<UFd2DosGameInstance>();
    GI->Init();
    const auto ParseObj=[](const FString& Raw)->TSharedPtr<FJsonObject>
    {
        TSharedPtr<FJsonObject> O;
        FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Raw),O);
        return O;
    };
    const auto ReadCursor=[&](FIntPoint& Out)->TSharedPtr<FJsonObject>
    {
        auto D=ParseObj(GI->GetDiagnosticsJson());
        if(D && D->HasField(TEXT("cursor")))
        {
            const auto C=D->GetObjectField(TEXT("cursor"));
            Out=FIntPoint(C->GetIntegerField(TEXT("x")),C->GetIntegerField(TEXT("y")));
        }
        return D;
    };
    const auto CmdOk=[&](const FString& Json)->bool
    {
        auto Rep=ParseObj(GI->SubmitCommandJson(Json));
        return Rep && Rep->GetBoolField(TEXT("ok"));
    };
    const auto DrainPending=[&]()
    {
        for(int32 Step=0;Step<64;++Step)
        {
            auto D=ParseObj(GI->GetDiagnosticsJson());
            if(!D || !D->GetBoolField(TEXT("pending_action"))) break;
            FTSTicker::GetCoreTicker().Tick(0.1f);
        }
    };

    FIntPoint Cur(-1,-1);
    auto Boot=ReadCursor(Cur);
    if(!TestTrue(TEXT("GameInstance initialized"),Boot && Boot->GetBoolField(TEXT("ok")))){GI->Shutdown();return false;}

    // Part A: Chapter 5 (includes overlapping entry cells before B intro) — verify full cycle & wrap without trapping.
    if(!TestTrue(TEXT("Start Ch5 Easy"),CmdOk(TEXT("{\"action\":\"new_game\",\"chapter\":5,\"difficulty\":\"easy\",\"seed\":0}")))){GI->Shutdown();return false;}
    auto Ch5State=ReadCursor(Cur);
    const int32 Map5W=Ch5State->GetIntegerField(TEXT("map_width")),Map5H=Ch5State->GetIntegerField(TEXT("map_height"));
    TArray<FIntPoint> Ch5Cells;
    for(const auto& V:Ch5State->GetArrayField(TEXT("units")))
    {
        const auto U=V->AsObject();const auto C=U->GetObjectField(TEXT("cell"));
        const FIntPoint Pt(C->GetIntegerField(TEXT("x")),C->GetIntegerField(TEXT("y")));
        if(U->GetIntegerField(TEXT("camp"))==0 && U->GetBoolField(TEXT("alive")) && !U->GetBoolField(TEXT("acted")) &&
           Pt.X>=0 && Pt.X<Map5W && Pt.Y>=0 && Pt.Y<Map5H) Ch5Cells.Add(Pt);
    }
    if(!TestTrue(TEXT("Chapter 5 has >= 3 actionable friends"),Ch5Cells.Num()>=3)){GI->Shutdown();return false;}
    for(int32 Step=0;Step<64 && Cur!=FIntPoint(0,0);++Step){if(Cur.X>0)GI->HandleKey(EKeys::Left);if(Cur.Y>0)GI->HandleKey(EKeys::Up);ReadCursor(Cur);}
    for(int32 I=0;I<Ch5Cells.Num();++I)
    {
        TestTrue(TEXT("Ch5 Escape cycles friend"),GI->HandleKey(EKeys::Escape));
        ReadCursor(Cur);
        TestEqual(TEXT("Ch5 cycled friend cell matches"),Cur,Ch5Cells[I]);
    }
    TestTrue(TEXT("Ch5 Escape wraps to index 0"),GI->HandleKey(EKeys::Escape));
    ReadCursor(Cur);
    TestEqual(TEXT("Ch5 wrapped back to index 0"),Cur,Ch5Cells[0]);

    // Part B: Chapter 2 (5 distinct cells) — verify aliases, right-click non-jump, active UI cancel, and acted-unit skipping.
    if(!TestTrue(TEXT("Start Ch2 Easy"),CmdOk(TEXT("{\"action\":\"new_game\",\"chapter\":2,\"difficulty\":\"easy\",\"seed\":0}")))){GI->Shutdown();return false;}
    auto State0=ReadCursor(Cur);
    const int32 MapW=State0->GetIntegerField(TEXT("map_width")),MapH=State0->GetIntegerField(TEXT("map_height"));
    struct FFriendInfo{int32 Slot;FIntPoint Cell;};
    TArray<FFriendInfo> InitialFriends;
    TSet<FIntPoint> Occupied;
    for(const auto& V:State0->GetArrayField(TEXT("units")))
    {
        const auto U=V->AsObject();
        const auto C=U->GetObjectField(TEXT("cell"));
        const FIntPoint Pt(C->GetIntegerField(TEXT("x")),C->GetIntegerField(TEXT("y")));
        if(U->GetBoolField(TEXT("alive"))) Occupied.Add(Pt);
        if(U->GetIntegerField(TEXT("camp"))==0 && U->GetBoolField(TEXT("alive")) && !U->GetBoolField(TEXT("acted")) &&
           Pt.X>=0 && Pt.X<MapW && Pt.Y>=0 && Pt.Y<MapH)
            InitialFriends.Add({U->GetIntegerField(TEXT("slot")),Pt});
    }
    if(!TestTrue(TEXT("Chapter 2 has >= 3 actionable friends"),InitialFriends.Num()>=3)){GI->Shutdown();return false;}

    // Park cursor on empty cell (0,0) away from all units via free-cursor arrow keys, then press Escape on idle field.
    for(int32 Step=0;Step<64 && Cur!=FIntPoint(0,0);++Step)
    {
        if(Cur.X>0) GI->HandleKey(EKeys::Left);
        if(Cur.Y>0) GI->HandleKey(EKeys::Up);
        ReadCursor(Cur);
    }
    TestEqual(TEXT("Cursor moved to empty (0,0)"),Cur,FIntPoint(0,0));
    TestFalse(TEXT("(0,0) is unoccupied"),Occupied.Contains(FIntPoint(0,0)));

    TestTrue(TEXT("Escape on empty map handled"),GI->HandleKey(EKeys::Escape));
    auto D0=ReadCursor(Cur);
    TestEqual(TEXT("Escape jumps cursor to first unacted friend"),Cur,InitialFriends[0].Cell);
    TestEqual(TEXT("Escape keeps free cursor Target==None"),D0->GetIntegerField(TEXT("target_mode")),0);
    TestFalse(TEXT("Escape does not open movePreview"),D0->GetBoolField(TEXT("move_preview_active")));

    // Cycle across all remaining unacted friends and wrap around to index 0.
    for(int32 I=1;I<InitialFriends.Num();++I)
    {
        TestTrue(TEXT("Repeated Escape cycles next friend"),GI->HandleKey(EKeys::Escape));
        auto DI=ReadCursor(Cur);
        TestEqual(TEXT("Cycled friend cell matches"),Cur,InitialFriends[I].Cell);
        TestEqual(TEXT("Still free cursor mode"),DI->GetIntegerField(TEXT("target_mode")),0);
    }
    TestTrue(TEXT("Escape wraps around to index 0"),GI->HandleKey(EKeys::Escape));
    ReadCursor(Cur);
    TestEqual(TEXT("Wrapped back to first unacted friend"),Cur,InitialFriends[0].Cell);

    // Delete and NumPadFive aliases also cycle unacted friends on idle field.
    TestTrue(TEXT("Delete alias cycles to index 1"),GI->HandleKey(EKeys::Delete));
    ReadCursor(Cur);
    TestEqual(TEXT("Delete cell matches index 1"),Cur,InitialFriends[1].Cell);
    TestTrue(TEXT("NumPadFive alias cycles to index 2"),GI->HandleKey(EKeys::NumPadFive));
    ReadCursor(Cur);
    TestEqual(TEXT("NumPadFive cell matches index 2"),Cur,InitialFriends[2].Cell);

    // Move cursor to (0,0): right-click pointer cancel on idle field does NOT jump cursor,
    // whereas subsequent Escape remembers LastEscCycleSlot and advances past index 2.
    for(int32 Step=0;Step<64 && Cur!=FIntPoint(0,0);++Step)
    {
        if(Cur.X>0) GI->HandleKey(EKeys::Left);
        if(Cur.Y>0) GI->HandleKey(EKeys::Up);
        ReadCursor(Cur);
    }
    GI->HandlePointer(FVector2D(160,100),false,true);
    ReadCursor(Cur);
    TestEqual(TEXT("Right-click cancel on idle field preserves cursor"),Cur,FIntPoint(0,0));
    TestTrue(TEXT("Escape from empty ground advances past LastEscCycleSlot"),GI->HandleKey(EKeys::Escape));
    ReadCursor(Cur);
    TestEqual(TEXT("Advanced to next unacted friend after index 2"),Cur,InitialFriends[3%InitialFriends.Num()].Cell);

    // Put cursor back on unit 0, open confirmation dialog (F5), then Escape cancels confirmation without cycling.
    while(Cur!=InitialFriends[0].Cell) { GI->HandleKey(EKeys::Escape); ReadCursor(Cur); }
    TestTrue(TEXT("F5 opens save confirmation"),GI->HandleKey(EKeys::F5));
    auto DConf=ReadCursor(Cur);
    TestEqual(TEXT("Confirmation active"),DConf->GetIntegerField(TEXT("confirmation")),1);
    TestTrue(TEXT("Escape cancels confirmation"),GI->HandleKey(EKeys::Escape));
    auto DCancel=ReadCursor(Cur);
    TestEqual(TEXT("Confirmation cleared"),DCancel->GetIntegerField(TEXT("confirmation")),0);
    TestEqual(TEXT("Canceling confirmation stays on unit 0 cell"),Cur,InitialFriends[0].Cell);

    // Acted units are skipped; when all friends have acted, Escape leaves cursor unchanged.
    TestTrue(TEXT("Wait unit 1"),CmdOk(FString::Printf(TEXT("{\"action\":\"wait\",\"actor\":%d}"),InitialFriends[1].Slot)));
    DrainPending();
    TestTrue(TEXT("Escape from unit 0 skips acted unit 1"),GI->HandleKey(EKeys::Escape));
    ReadCursor(Cur);
    TestEqual(TEXT("Jumped directly from unit 0 to unit 2"),Cur,InitialFriends[2].Cell);
    GI->Shutdown();

    // Direct runtime check: when 0 friends can act, CycleNextUnactedFriend returns false and preserves Cursor.
    FFd2DosRuntime RAllActed;fd2::Database Db;FString Why;
    if(!RAllActed.Assets.Load(FPaths::ProjectContentDir()/TEXT("Dos"),Why) ||
       !FFd2DosDatabase::Build(RAllActed.Assets.Data(),Db,Why) ||
       !RAllActed.Game.LoadDatabase(Db) ||
       !RAllActed.Game.NewGame(0,fd2::ChapterId(2),fd2::Difficulty::Easy))
    {AddError(Why);return false;}
    for(const auto& U:RAllActed.Game.State().units)
    {
        if(U.camp==fd2::Camp::Friend && U.Alive() && RAllActed.Game.CanAct(U.slot))
        {
            TestTrue(TEXT("Mark friend acted"),static_cast<bool>(RAllActed.Game.Wait(U.slot)));
            while(RAllActed.Game.HasPendingAction()) RAllActed.Battle.Advance(RAllActed.Game,RAllActed.Assets,nullptr,0.5,false);
        }
    }
    RAllActed.Cursor={1,1};
    TestFalse(TEXT("CycleNextUnactedFriend returns false when 0 friends can act"),RAllActed.CycleNextUnactedFriend());
    TestEqual(TEXT("Cursor unchanged when all friends acted"),RAllActed.Cursor,fd2::Cell{1,1});

    return !HasAnyErrors();
}
#endif

// Read-only title metadata; the source save loader remains the sole state restorer.
uint64 UFd2DosGameInstance::GetSaveSlotsRevision() const
{
    return Runtime ? Runtime->SaveSlotsRevision : 0;
}
FString UFd2DosGameInstance::GetSaveSlotsJson() const
{
    auto O=MakeShared<FJsonObject>();TArray<TSharedPtr<FJsonValue>> Rows,FieldRows;
    if(Runtime)
    {
        auto BuildRow=[&](int32 Index,const FString& Path)
        {
            const auto& Meta=Runtime->GetOrReadSaveSlotMeta(Path);
            const bool Occupied=Meta.Occupied;
            const auto Time=Meta.ModificationTime;
            auto R=MakeShared<FJsonObject>();
            R->SetNumberField(TEXT("index"),Index);
            R->SetBoolField(TEXT("occupied"),Occupied);
            R->SetNumberField(TEXT("chapter"),Occupied?Meta.Chapter:-1);
            R->SetNumberField(TEXT("turn"),Occupied?Meta.Turn:0);
            R->SetStringField(TEXT("surface"),Occupied?Meta.Surface:FString());
            R->SetStringField(TEXT("difficulty"),UTF8_TO_TCHAR(fd2::DifficultyName(Meta.Mode)));
            R->SetStringField(TEXT("mode"),DifficultyLabel(Meta.Mode));
            R->SetNumberField(TEXT("timestamp"),Meta.bExists?Time.ToUnixTimestamp():0);
            R->SetStringField(TEXT("modified"),Occupied?Meta.Modified:FString());
            return MakeShared<FJsonValueObject>(R);
        };
        const int32 MaxTavern=Runtime->ExternalSaveSlots?8:4;
        for(int32 Slot=-1;Slot<MaxTavern;++Slot) Rows.Add(BuildRow(Slot,Runtime->SavePath(Slot)));
        for(int32 Slot=0;Slot<4;++Slot) FieldRows.Add(BuildRow(Slot,Runtime->FieldSavePath(Slot)));
    }
    O->SetArrayField(TEXT("rows"),Rows);
    O->SetArrayField(TEXT("field_rows"),FieldRows);
    return JsonString(O);
}
