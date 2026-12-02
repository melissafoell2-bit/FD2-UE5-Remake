#include "Fd2DosMenus.h"
#include "Fd2DosEasyItems.h"
#include "Fd2DosNumbers.h"
#include "Dom/JsonValue.h"

namespace Fd2MenuSource
{
TSharedPtr<FJsonObject> Object(const TSharedPtr<FJsonObject>& O,const TCHAR* K)
{const TSharedPtr<FJsonObject>* V=nullptr;return O&&O->TryGetObjectField(K,V)?*V:nullptr;}
const TArray<TSharedPtr<FJsonValue>>& Array(const TSharedPtr<FJsonObject>& O,const TCHAR* K)
{static const TArray<TSharedPtr<FJsonValue>> Empty;const TArray<TSharedPtr<FJsonValue>>* V=nullptr;return O&&O->TryGetArrayField(K,V)?*V:Empty;}
int32 Number(const TSharedPtr<FJsonObject>& O,const TCHAR* K,int32 D=0)
{double V;return O&&O->TryGetNumberField(K,V)?static_cast<int32>(V):D;}
FString String(const TSharedPtr<FJsonObject>& O,const TCHAR* K)
{FString V;if(O)O->TryGetStringField(K,V);return V;}
FIntPoint Point(const TSharedPtr<FJsonObject>& O,const TCHAR* K)
{const auto& A=Array(O,K);return A.Num()>=2?FIntPoint(A[0]->AsNumber(),A[1]->AsNumber()):FIntPoint::ZeroValue;}
const TCHAR* GroupName(EFd2CommandGroup G)
{switch(G){case EFd2CommandGroup::Field:return TEXT("field");case EFd2CommandGroup::Action:return TEXT("action");case EFd2CommandGroup::Item:return TEXT("item");case EFd2CommandGroup::System:return TEXT("system");default:return TEXT("config");}}
bool Inside(FIntPoint P,FIntPoint O,FIntPoint S)
{return P.X>=O.X&&P.Y>=O.Y&&P.X<O.X+S.X&&P.Y<O.Y+S.Y;}
constexpr double BiosHz=1193182.0/65536.0;
}

bool FFd2DosMenus::Initialize(FFd2DosAssets& A,fd2::Game& G,FFd2MenuCallbacks C,FString& Error)
{
    Assets=&A;Game=&G;Callbacks=MoveTemp(C);Ui=Fd2MenuSource::Object(A.Data(),TEXT("ui"));
    if(!Ui||!Fd2MenuSource::Object(Ui,TEXT("command_groups"))||!Callbacks.DrawTokens)
    {Error=TEXT("Menus require original command metadata and the native glyph renderer.");return false;}
    const int32 RingHosts=int32(bool(Callbacks.BeginSourceCommandRing))+int32(bool(Callbacks.ObserveSourceCommandRing))+
        int32(bool(Callbacks.ReconfigureSourceCommandRing))+int32(bool(Callbacks.CloseSourceCommandRing))+int32(bool(Callbacks.DrawSourceCommandRing));
    if(RingHosts!=0&&RingHosts!=5){Error=TEXT("Original command ring requires all five source callbacks");return false;}
    return true;
}
bool FFd2DosMenus::Active() const{return Page!=EPage::None;}
void FFd2DosMenus::Close()
{
    if(SourceCommandActive){
        if(Faulted()||!Callbacks.CloseSourceCommandRing(Callbacks.SourceSeconds(),ClockError)){Requests.Empty();return;}
        SourceCommandActive=false;
    }
    if(!FinishMenuClock()){Requests.Empty();return;}Page=EPage::None;Choices.Empty();
}
void FFd2DosMenus::Begin(EPage P)
{
    SourceCommandActive=false;Page=P;Selected=DisplaySelected=ImagePhase=0;Time=0.;Choices.Empty();Requests.Empty();Disabled=0;OwnerSlot=-1;ClockError.Reset();HaveSourceBackground=false;
    if(Page==EPage::Command||Page==EPage::Confirm)ReadMenuClock();
}
bool FFd2DosMenus::ReadMenuClock()
{
    if(!Callbacks.SourceSeconds||!Callbacks.ReadSourceMenuClock||!Callbacks.WriteSourceMenuClock||
       !Callbacks.NoKeyLoop||!Callbacks.FieldRedraw||!Callbacks.ReadSourceFieldPointer)
    {ClockError=TEXT("Original menus require the shared clock, BIOS time, palette loop and field redraw owners.");return false;}
    if(!Callbacks.ReadSourceMenuClock(SourcePhase,SourceLastTick,ClockError))
    {if(ClockError.IsEmpty())ClockError=TEXT("The source menu clock is not bound.");return false;}
    return true;
}
bool FFd2DosMenus::WriteMenuClock(uint32 Phase,uint32 LastTick)
{
    if(!Callbacks.WriteSourceMenuClock(Phase,LastTick,ClockError))
    {if(ClockError.IsEmpty())ClockError=TEXT("The source menu clock could not be written.");return false;}
    SourcePhase=Phase;SourceLastTick=LastTick;return true;
}
bool FFd2DosMenus::FinishMenuClock()
{
    if(Page!=EPage::Confirm)return true;
    //174E1/174FF clear only phase on either return, retaining the shared tick.
    return !Faulted()&&ReadMenuClock()&&WriteMenuClock(0,SourceLastTick);
}
bool FFd2DosMenus::RedrawSourceField(bool Command)
{
    if(Faulted())return false;
    if(!Command)
    {
        uint32 Pointer=0;
        if(!Callbacks.ReadSourceFieldPointer(Pointer,ClockError))
        {if(ClockError.IsEmpty())ClockError=TEXT("Original confirmation DS3A51 is not bound.");return false;}
        if(Pointer<=1)return true; //17151/1729E skip all field calls in town/title.
    }
    if(!Callbacks.FieldRedraw(Command,SourceBackground,ClockError))
    {if(ClockError.IsEmpty())ClockError=TEXT("Original menu field redraw failed.");return false;}
    HaveSourceBackground=true;
    if(!Command)
    {
        //173A0 copies the saved text/portrait box over the freshly drawn
        //field. Its320-stride source is x5,y112,width310,height86.
        for(int32 Y=112;Y<198;++Y)for(int32 X=5;X<315;++X)
            SourceBackground.Pixel(X,Y,Previous.Pixels()[Y*320+X]);
    }
    return true;
}
void FFd2DosMenus::AdvanceMenuClock()
{
    if(Page!=EPage::Command&&Page!=EPage::Confirm)return;
    if(SourceCommandActive){ObserveCommandScan(-1);return;}
    //15002/1725C run even when the confirmation's2-tick gate is closed.
    if(!Callbacks.NoKeyLoop(ClockError))
    {if(ClockError.IsEmpty())ClockError=TEXT("Original menu palette loop failed.");return;}
    if(!ReadMenuClock())return;
    const int32 Now=static_cast<int16>(static_cast<uint16>(static_cast<uint64>(Callbacks.SourceSeconds()*Fd2MenuSource::BiosHz)));
    const int32 Delta=static_cast<int32>(static_cast<uint32>(Now)-SourceLastTick);
    const bool Command=Page==EPage::Command;
    const bool Elapsed=Delta<0||Delta>=(Command?4:2);
    if(Elapsed)
    {
        //1501F/17278 advance once per observed loop, without elapsed-time
        //catchup. Use the original equality reset, not a local modulo clock.
        uint32 Phase=SourcePhase+1;if(Phase==(Command?2u:4u))Phase=0;
        if(!WriteMenuClock(Phase,static_cast<uint32>(Now)))return;
    }
    if(Command||Elapsed)
    {
        if(!RedrawSourceField(Command))return;
        ImagePhase=static_cast<int32>(Command?SourcePhase:SourcePhase/2);DisplaySelected=Selected;
    }
}
void FFd2DosMenus::Advance(double Seconds)
{
    if(!Active()||Faulted())return;
    Time+=FMath::Max(0.,Seconds);AdvanceMenuClock();
    if(Page==EPage::Message&&MessageDelay>0.&&Time>=MessageDelay){Queue(EFd2MenuRequest::MessageComplete,RequestValue);Close();}
}
void FFd2DosMenus::Sound(int32 Sub){if(Callbacks.PlaySourceSound)Callbacks.PlaySourceSound(31,Sub);}
void FFd2DosMenus::Queue(EFd2MenuRequest K,int32 V,int32 D){Requests.Add({K,V,D,OwnerSlot,Group});}
bool FFd2DosMenus::DrainRequest(FFd2MenuRequest& R)
{if(Requests.IsEmpty())return false;R=Requests[0];Requests.RemoveAt(0);return true;}

void FFd2DosMenus::OpenCommand(EFd2CommandGroup G,FIntPoint P,uint8 Mask,uint8 RawFlags,int32 Slot)
{
    Begin(EPage::Command);Group=G;Anchor=P;Disabled=Mask;ConfigValues=RawFlags;OwnerSlot=Slot;Selected=-1;
    for(int32 I=0;I<4;++I)if(!(Mask&(1<<I))){Selected=I;break;}
    if(Callbacks.BeginSourceCommandRing){
        if(Faulted())return;
        if(G==EFd2CommandGroup::Config&&!Callbacks.CommitSourceConfigChange)
        {ClockError=TEXT("Original149D4 requires the synchronous setting owner");return;}
        std::array<uint32,4> Ids,Flags;CommandArguments(Ids,Flags);SourceCommandActive=true;
        if(!Callbacks.BeginSourceCommandRing(Ids,Flags,FMath::Max(Selected,0),Callbacks.SourceSeconds(),ClockError))return;
        ReadMenuClock();ImagePhase=static_cast<int32>(SourcePhase);DisplaySelected=Selected;return;
    }
    Sound(8);RedrawSourceField(true); //14BE5..14C27 once before the untimed four-copy entrance.
}
void FFd2DosMenus::CommandArguments(std::array<uint32,4>& Ids,std::array<uint32,4>& Flags) const
{for(int32 I=0;I<4;++I){Ids[I]=static_cast<uint32>(CommandId(I));Flags[I]=(Disabled>>I)&1;}}
bool FFd2DosMenus::ObserveCommandScan(int32 Scan)
{
    if(!SourceCommandActive||Faulted())return false;
    int32 Result=0;
    if(!Callbacks.ObserveSourceCommandRing(Callbacks.SourceSeconds(),Scan,Selected,Result,ClockError))return false;
    if(!ReadMenuClock())return false;ImagePhase=static_cast<int32>(SourcePhase);DisplaySelected=Selected;
    if(Result<0)Cancel();
    else if(Result>0){
        if(CanChoose(Selected))Choose();
        else{std::array<uint32,4> Ids,Flags;CommandArguments(Ids,Flags);Callbacks.ReconfigureSourceCommandRing(Ids,Flags,ClockError);}
    }
    return !Faulted();
}
void FFd2DosMenus::OpenInventory(const FFd2IndexedCanvas& C,const fd2::Unit& U,EFd2InventoryPurpose P,uint8 Mask)
{
    Begin(EPage::Inventory);Previous=C;Unit=U;OwnerSlot=U.slot.value;Purpose=P;Disabled=Mask;
    for(int32 I=0;I<8;++I)if(!U.inventory[I].Empty())Choices.Add(I);Sound(5);
}
void FFd2DosMenus::OpenSpells(const FFd2IndexedCanvas& C,const fd2::Unit& U)
{
    Begin(EPage::Spells);Previous=C;Unit=U;OwnerSlot=U.slot.value;
    for(int32 I=0;I<40;++I)if(((U.spellMask>>I)&1)&&Game->FindSpell(fd2::SpellId(I)))Choices.Add(I);Sound(5);
}
void FFd2DosMenus::OpenUnitInfo(const FFd2IndexedCanvas& C,const fd2::Unit& U)
{OpenInventory(C,U,EFd2InventoryPurpose::Use);Page=EPage::InfoItems;StatsReturn=Page;if(Game->IsEasy()&&Fd2DosNumbers::NeedsDetail(U))Page=EPage::InfoStats;}
void FFd2DosMenus::OpenSaveSlots(const FFd2IndexedCanvas& C,bool Save)
{Begin(EPage::SaveSlots);Previous=C;bSaving=Save;for(int32 I=0;I<4;++I)Choices.Add(I);Sound(5);}
void FFd2DosMenus::OpenConditions(const FFd2IndexedCanvas& C)
{Begin(EPage::Conditions);Previous=C;}
void FFd2DosMenus::OpenConfirmation(const FFd2IndexedCanvas& C,int32 Sid,int32 Form,int32 Value,int32 Follow)
{
    Begin(EPage::Confirm);Previous=C;PromptSid=Sid;PortraitForm=Form;RequestValue=Value;FollowupSid=Follow;
    RedrawSourceField(false); //17151..17187; four-copy entrance does not repeat100C5.
}
void FFd2DosMenus::OpenMessage(const FFd2IndexedCanvas& C,int32 Sid,int32 Form,double Delay,int32 Value,int32 Prior)
{Begin(EPage::Message);Previous=C;PromptSid=Sid;PortraitForm=Form;MessageDelay=FMath::Max(0.,Delay);RequestValue=Value;MessagePreviousSid=Prior;}

int32 FFd2DosMenus::CommandId(int32 I) const
{
    using namespace Fd2MenuSource;
    const auto G=Object(Object(Ui,TEXT("command_groups")),GroupName(Group));const auto& Ids=Array(G,TEXT("command_ids"));
    if(!Ids.IsValidIndex(I))return -1;int32 Id=Ids[I]->AsNumber();
    if(Group==EFd2CommandGroup::Config)
    {const bool Set=(ConfigValues&(1<<I))!=0;const auto& AddWhenZero=Array(G,TEXT("add_one_when_zero"));const bool Zero=AddWhenZero.IsValidIndex(I)&&AddWhenZero[I]->AsBool();Id+=(Zero?!Set:Set)?1:0;}
    return Id;
}
bool FFd2DosMenus::CanChoose(int32 I) const
{
    if(Page==EPage::Command)return I>=0&&I<4&&!(Disabled&(1<<I));
    if(!Choices.IsValidIndex(I))return false;
    if(Page==EPage::Inventory)
    {
        const int32 Slot=Choices[I];if(Disabled&(1<<Slot))return false;
        const auto* Item=Game->FindItem(Unit.inventory[Slot].item);if(!Item)return false;
        if(Purpose==EFd2InventoryPurpose::Use && (Item->effectKind==0 || (fd2::IsEasyPill(Item->id.value) && (!Game->IsEasy() || Unit.camp!=fd2::Camp::Friend))))return false;
        if(Purpose==EFd2InventoryPurpose::Equip&&!Game->CanEquip(Unit,Item->id))return false;
    }
    if(Page==EPage::Spells)
    {const auto* S=Game->FindSpell(fd2::SpellId(Choices[I]));if(!S||Unit.mp<S->mpCost)return false;} // source0x1ADEC
    if(Page==EPage::SaveSlots&&!bSaving)
    {
        // 0x27070 reads the selected record's empty marker before any load IO.
        const auto Slots=Callbacks.SaveSlots?Callbacks.SaveSlots():TArray<FFd2MenuSaveSlot>();
        const int32 Slot=Choices[I];if(!Slots.IsValidIndex(Slot)||!Slots[Slot].Occupied)return false;
    }
    return true;
}
void FFd2DosMenus::Choose()
{
    if(Page==EPage::Command)
    {
        if(!CanChoose(Selected))return;
        if(Group==EFd2CommandGroup::Config)
        {
            if(SourceCommandActive){
                //149D4:14A92 closes using the old IDs, then changes the byte.
                //14A0C rebuilds IDs;14A6C reopens with the same selected slot.
                const double At=Callbacks.SourceSeconds();
                if(!Callbacks.CloseSourceCommandRing(At,ClockError))return;
                SourceCommandActive=false;ConfigValues^=1<<Selected;
                if(!Callbacks.CommitSourceConfigChange(Selected,(ConfigValues>>Selected)&1,At,ClockError))return;
                std::array<uint32,4> Ids,Flags;CommandArguments(Ids,Flags);SourceCommandActive=true;
                if(!Callbacks.BeginSourceCommandRing(Ids,Flags,Selected,At,ClockError))return;
                if(!ReadMenuClock())return;ImagePhase=static_cast<int32>(SourcePhase);DisplaySelected=Selected;
            }else{ConfigValues^=1<<Selected;Queue(EFd2MenuRequest::ConfigChanged,Selected,(ConfigValues>>Selected)&1);}
            return;
        }
        Queue(EFd2MenuRequest::Command,CommandId(Selected));Close();return;
    }
    if(Page==EPage::Confirm){Queue(EFd2MenuRequest::Confirm,RequestValue,Selected==0?1:0);Close();return;}
    if(Page==EPage::Message){if(MessageDelay<=0.){Queue(EFd2MenuRequest::MessageComplete,RequestValue);Close();}return;}
    if(Page==EPage::Conditions){Cancel();return;}
    if(Page==EPage::InfoStats){Page=StatsReturn;return;}
    if(Page==EPage::InfoItems)
    {
        Choices.Empty();for(int32 I=0;I<40;++I)if(((Unit.spellMask>>I)&1)&&Game->FindSpell(fd2::SpellId(I)))Choices.Add(I);
        if(!Choices.IsEmpty()){Page=EPage::InfoSpells;return;}Cancel();return;
    }
    if(Page==EPage::InfoSpells){Cancel();return;}
    if(!CanChoose(Selected))return;
    if(Page==EPage::Inventory)Queue(EFd2MenuRequest::Inventory,Choices[Selected],static_cast<int32>(Purpose));
    else if(Page==EPage::Spells)Queue(EFd2MenuRequest::Spell,Choices[Selected]);
    else if(Page==EPage::SaveSlots)Queue(bSaving?EFd2MenuRequest::Save:EFd2MenuRequest::Load,Choices[Selected]);
    Close();
}
void FFd2DosMenus::Cancel(){if(Page==EPage::InfoStats){Page=StatsReturn;return;}Queue(EFd2MenuRequest::Cancel);Close();}
void FFd2DosMenus::MoveList(const FKey& Key)
{
    const int32 Count=Choices.Num();if(!Count)return;const int32 Old=Selected;
    if(Page==EPage::SaveSlots)
    {if(Key==EKeys::Up)Selected=FMath::Max(0,Selected-1);if(Key==EKeys::Down)Selected=FMath::Min(Count-1,Selected+1);}
    else
    {
        // 0x19126: display is column-major, vertical movement wraps across all entries.
        if(Key==EKeys::Up)Selected=(Selected+Count-1)%Count;
        if(Key==EKeys::Down)Selected=(Selected+1)%Count;
        if(Key==EKeys::Left&&Selected>=4)Selected-=4;
        if(Key==EKeys::Right&&Selected+4<Count)Selected+=4;
    }
    if(Old!=Selected || (Page!=EPage::SaveSlots && (Key==EKeys::Up || Key==EKeys::Down)))Sound(Page==EPage::SaveSlots?7:0); //19126 vertical wrap still sounds with one entry
}
bool FFd2DosMenus::HandleKey(const FKey& Key)
{
    if(!Active())return false;
    if(Faulted())return true;
    if(Page==EPage::InfoStats){Page=StatsReturn;return true;}
    if(Key==EKeys::Tab&&Game->IsEasy()&&(Page==EPage::Inventory||Page==EPage::Spells||Page==EPage::InfoItems||Page==EPage::InfoSpells))
    {StatsReturn=Page;Page=EPage::InfoStats;return true;}
    if(Page==EPage::Message){Choose();return true;}
    if(Page==EPage::InfoItems||Page==EPage::InfoSpells||Page==EPage::Conditions){Choose();return true;}
    if(SourceCommandActive){
        int32 Scan=-1;
        if(Key==EKeys::Escape)Scan=0x01;else if(Key==EKeys::Delete)Scan=0x53;
        else if(Key==EKeys::Up)Scan=0x48;else if(Key==EKeys::Down)Scan=0x50;
        else if(Key==EKeys::Left)Scan=0x4b;else if(Key==EKeys::Right)Scan=0x4d;
        else if(Key==EKeys::Enter)Scan=0x1c;else if(Key==EKeys::SpaceBar)Scan=0x39;else if(Key==EKeys::Insert)Scan=0x52;
        if(Scan>=0)ObserveCommandScan(Scan);return true;
    }
    if(Key==EKeys::Escape||Key==EKeys::Delete){Cancel();return true;}
    if(Page==EPage::Command)
    {int32 Next=-1;if(Key==EKeys::Up)Next=0;if(Key==EKeys::Left)Next=1;if(Key==EKeys::Right)Next=2;if(Key==EKeys::Down)Next=3;if(CanChoose(Next))Selected=Next;}
    else if(Page==EPage::Confirm)
    {if(Key==EKeys::Left)Selected=0;if(Key==EKeys::Right)Selected=1;}
    else MoveList(Key);
    if(Key==EKeys::Enter||Key==EKeys::SpaceBar||Key==EKeys::Insert)Choose();return true;
}
bool FFd2DosMenus::HandlePointer(FIntPoint P,bool Click)
{
    using namespace Fd2MenuSource;if(!Active())return false;
    if(Faulted())return true;
    if(Page==EPage::InfoStats){if(Click)Page=StatsReturn;return true;}
    if(Page==EPage::Message){if(Click)Choose();return true;}
    if(Page==EPage::InfoStats||Page==EPage::InfoItems||Page==EPage::InfoSpells||Page==EPage::Conditions){if(Click)Choose();return true;}
    int32 Hit=-1;
    if(Page==EPage::Command)
    {const auto L=Object(Ui,TEXT("command_layout"));const auto& Offsets=Array(L,TEXT("center_offsets"));for(int32 I=0;I<4&&I<Offsets.Num();++I){auto A=Offsets[I]->AsArray();FIntPoint O=Anchor+FIntPoint(A[0]->AsNumber(),A[1]->AsNumber());if(Inside(P,O,Point(L,TEXT("size")))&&CanChoose(I))Hit=I;}}
    else if(Page==EPage::Confirm)
    {if(Inside(P,FIntPoint(232,168),FIntPoint(24,16)))Hit=0;if(Inside(P,FIntPoint(264,168),FIntPoint(24,16)))Hit=1;}
    else if(Page==EPage::SaveSlots)
    {if(P.X>=5&&P.X<315&&P.Y>=119&&P.Y<195)Hit=(P.Y-119)/19;}
    else
    {const int32 Width=Page==EPage::Inventory?150:100;const int32 Col=(P.X-5)/Width,Row=(P.Y-99)/22;
     if(P.X>=5&&P.Y>=99&&Row>=0&&Row<4&&Col>=0&&Col<(Page==EPage::Inventory?2:3))Hit=Col*4+Row;}
    if(SourceCommandActive){
        constexpr int32 Directions[4]={0x48,0x4b,0x4d,0x50};
        if(Hit>=0&&Hit<4&&CanChoose(Hit)){
            if(Hit!=Selected&&!ObserveCommandScan(Directions[Hit]))return true;
            if(Click)ObserveCommandScan(0x1c);
        }
        return true;
    }
    if(Hit>=0&&(Page==EPage::Command||Page==EPage::Confirm||Choices.IsValidIndex(Hit))){Selected=Hit;if(Click)Choose();}return true;
}

bool FFd2DosMenus::HandlePresentationChoice(int32 Index,bool Confirm)
{
    using namespace Fd2MenuSource;
    if(!Active() || Index<0)return false;
    if(Page==EPage::Command)
    {
        const auto Layout=Object(Ui,TEXT("command_layout"));const auto& Offsets=Array(Layout,TEXT("center_offsets"));
        if(!Offsets.IsValidIndex(Index))return false;const auto& A=Offsets[Index]->AsArray();
        return HandlePointer(Anchor+FIntPoint(A[0]->AsNumber(),A[1]->AsNumber())+Point(Layout,TEXT("size"))/2,Confirm);
    }
    if(Page==EPage::Confirm && Index<2)return HandlePointer(FIntPoint(244+Index*32,176),Confirm);
    if(Page==EPage::SaveSlots && Index<4)return HandlePointer(FIntPoint(100,128+Index*19),Confirm);
    if(Page==EPage::Inventory || Page==EPage::Spells)
    {const int32 Width=Page==EPage::Inventory?150:100;return HandlePointer(FIntPoint(10+(Index/4)*Width,108+(Index%4)*22),Confirm);}
    return Confirm?HandleKey(EKeys::Enter):true;
}

void FFd2DosMenus::DrawImage(FFd2IndexedCanvas& C,const FString& Key,int32 X,int32 Y,bool Mirror,int32 Override,bool Clip)
{
    if(const auto* I=Assets->Image(Key))
    {
        if(!Clip){C.Blit(*I,X,Y,false,Mirror,Override);return;}
        for(int32 Row=0;Row<I->Height;++Row)for(int32 Col=0;Col<I->Width;++Col)
        {const int32 At=Row*I->Width+Col,DX=X+(Mirror?I->Width-1-Col:Col),DY=Y+Row;
         if(DX>=4&&DX<316&&DY>=4&&DY<196&&I->Coverage.IsValidIndex(At)&&I->Coverage[At])C.Pixel(DX,DY,Override<0?I->Indices[At]:Override);}
    }
}
TArray<int32> FFd2DosMenus::Tokens(int32 Sid) const
{
    if(Game->IsEasy() && fd2::IsEasyPill(Sid-181))return Fd2DosEasyItems::Name(Sid-181);
    using namespace Fd2MenuSource;TArray<int32> Out;const auto& S=Array(Object(Assets->Data(),TEXT("text")),TEXT("strings"));
    if(!S.IsValidIndex(Sid))return Out;
    for(const auto& V:S[Sid]->AsArray())
    {const int32 G=V->AsNumber();if(G==65535)break;
     if(G==65530){for(TCHAR C:FString::FromInt(NumberValue))if(C>=TEXT('0')&&C<=TEXT('9'))Out.Add(C-TEXT('0'));}
     else if(G==65532&&Unit.sourceIdentityByte8>=0&&S.IsValidIndex(Unit.sourceIdentityByte8+1))
     {for(const auto& N:S[Unit.sourceIdentityByte8+1]->AsArray()){int32 T=N->AsNumber();if(T==65535)break;Out.Add(T);}}
     else if(G<65531)Out.Add(G);else if(G==65533||G==65534)Out.Add(65534);}
    return Out;
}
void FFd2DosMenus::DrawString(FFd2IndexedCanvas& C,int32 Sid,int32 X,int32 Y,uint8 Color,int32 Width,bool Shadow)
{Callbacks.DrawTokens(C,Tokens(Sid),X,Y,Width,Color,19,Shadow);}
void FFd2DosMenus::DrawNumber(FFd2IndexedCanvas& C,fd2::Number V,int32 X,int32 Y,int32 Bank,int32 Digits)
{Fd2DosNumbers::Draw(C,*Assets,V,X,Y,Bank,Digits,Game->IsEasy());}
void FFd2DosMenus::DrawBar(FFd2IndexedCanvas& C,FIntPoint P,fd2::Number V,fd2::Number Max,int32 Bank)
{
    if(Max==0)return;const int32 Count=Fd2DosNumbers::BarPixels(V,Max);
    if(Count>0){DrawImage(C,FString::Printf(TEXT("ui/005/%03d"),Bank),P.X,P.Y);for(int32 I=1;I<Count;++I)DrawImage(C,FString::Printf(TEXT("ui/005/%03d"),Bank+1),P.X+I,P.Y);DrawImage(C,FString::Printf(TEXT("ui/005/%03d"),Bank+2),P.X+Count,P.Y);}
    else{for(int32 I=1;I<=101;++I)DrawImage(C,TEXT("ui/005/029"),P.X+I,P.Y);DrawImage(C,TEXT("ui/005/030"),P.X+102,P.Y);}
}
void FFd2DosMenus::DrawHeader(FFd2IndexedCanvas& C)
{
    using namespace Fd2MenuSource;const auto Info=Object(Ui,TEXT("party_information"));
    for(const auto& V:Array(Info,TEXT("panels"))){auto O=V->AsObject();auto P=Point(O,TEXT("position"));DrawImage(C,String(O,TEXT("image_key")),P.X,P.Y);}
    auto P=Point(Info,TEXT("portrait_position"));DrawImage(C,FString::Printf(TEXT("portraits/%03d/0"),Unit.form.value),P.X,P.Y);
    P=Point(Info,TEXT("name_position"));DrawString(C,Unit.sourceIdentityByte8+1,P.X,P.Y,205,112);
    P=Point(Info,TEXT("race_position"));DrawString(C,140+Unit.race,P.X,P.Y,205,40);
    P=Point(Info,TEXT("job_position"));DrawString(C,150+Unit.job,P.X,P.Y,205,64);
    auto B=Object(Info,TEXT("hp_bar"));DrawBar(C,Point(B,TEXT("position")),Unit.hp,Unit.maxHp,Number(B,TEXT("bank")));
    B=Object(Info,TEXT("mp_bar"));DrawBar(C,Point(B,TEXT("position")),Unit.mp,Unit.maxMp,Number(B,TEXT("bank")));
    if(!Game->IsEasy()){
    const auto N=Object(Info,TEXT("numbers"));const auto Num=[&](const TCHAR* K,fd2::Number V,int32 Digits,int32 Bank=42){auto A=Point(N,K);DrawNumber(C,V,A.X,A.Y,Bank,Digits);};
    Num(TEXT("level"),Unit.level,2);Num(TEXT("experience"),Unit.experience,2);Num(TEXT("move"),Unit.move,2);
    Num(TEXT("base_dexterity"),Unit.baseDexterity,3);Num(TEXT("attack"),Unit.attack,3,Unit.status[0]?119:42);
    Num(TEXT("defense"),Unit.defense,3,Unit.status[1]?119:42);Num(TEXT("hit"),Unit.hit,3,Unit.status[2]?119:42);Num(TEXT("evade"),Unit.evade,3,Unit.status[2]?119:42);
    P=Point(Info,TEXT("hp_current"));DrawNumber(C,Unit.hp,P.X,P.Y,Unit.hp==Unit.maxHp?31:42,3);
    P=Point(Info,TEXT("hp_maximum"));DrawNumber(C,Unit.maxHp,P.X,P.Y,31,3);
    P=Point(Info,TEXT("mp_current"));DrawNumber(C,Unit.mp,P.X,P.Y,Unit.mp==Unit.maxMp?31:42,3);
    P=Point(Info,TEXT("mp_maximum"));DrawNumber(C,Unit.maxMp,P.X,P.Y,31,3);
    }
    if(Game->IsEasy())Fd2DosNumbers::PartyHeader(C,*Assets,Unit);
    B=Object(Info,TEXT("camp_icon"));P=Point(B,TEXT("position"));DrawImage(C,String(B,Unit.camp==fd2::Camp::Enemy?TEXT("raw_camp0"):TEXT("raw_camp_nonzero")),P.X,P.Y);
    B=Object(Info,TEXT("status_icons"));P=Point(B,TEXT("origin"));const auto& Status=Array(B,TEXT("images"));
    for(int32 I=0;I<3&&I<Status.Num();++I)if(Unit.status[I+3])DrawImage(C,Status[I]->AsString(),P.X+I*Number(B,TEXT("advance")),P.Y);
}
void FFd2DosMenus::DrawInventory(FFd2IndexedCanvas& C,bool Interactive)
{
    using namespace Fd2MenuSource;const auto Grid=Object(Object(Ui,TEXT("party_information")),TEXT("inventory"));
    const auto Name=Point(Grid,TEXT("name_origin")),Icon=Point(Grid,TEXT("icon_origin")),Label=Point(Grid,TEXT("stat_label_origin")),Value=Point(Grid,TEXT("stat_number_origin"));
    for(int32 I=0;I<Choices.Num();++I)
    {
        const auto& Slot=Unit.inventory[Choices[I]];const auto* Item=Game->FindItem(Slot.item);if(!Item)continue;
        const int32 X=(I/4)*Number(Grid,TEXT("column_advance")),Y=(I%4)*Number(Grid,TEXT("row_advance"));
        const int32 Kind=Item->type<21?59:Item->type<32?60:61;
        DrawImage(C,FString::Printf(TEXT("ui/005/%03d"),Kind+((Slot.flags&0x40)?3:0)),Icon.X+X,Icon.Y+Y);
        DrawString(C,181+Item->id.value,Name.X+X,Name.Y+Y,Interactive&&I==Selected?201:205,128);
        int32 Stat=-1,Amount=0;if(Item->type<21){Stat=64;Amount=Item->attack;}else if(Item->type<32){Stat=65;Amount=Item->defense;}
        else if(Item->type==32&&Item->effectKind==5){Stat=66;Amount=Item->effectAmount;}else if(Item->type==32&&Item->effectKind==11){Stat=67;Amount=Item->effectAmount;}
        if(Item->id.value==fd2::EasyExperiencePillId)Fd2DosNumbers::ExperienceItem(C,*Assets,Label.X+X,Label.Y+Y);
        else if(Item->id.value==fd2::EasyRunningPillId)Fd2DosNumbers::RunningItem(C,*Assets,Label.X+X,Label.Y+Y);
        else if(Stat>=0){DrawImage(C,FString::Printf(TEXT("ui/005/%03d"),Stat),Label.X+X,Label.Y+Y);DrawNumber(C,Amount,Value.X+X,Value.Y+Y,42,3);}else DrawImage(C,TEXT("ui/005/041"),Label.X+X,Label.Y+Y);
    }
}
void FFd2DosMenus::DrawSpells(FFd2IndexedCanvas& C,bool Interactive)
{
    using namespace Fd2MenuSource;const auto Grid=Object(Object(Ui,TEXT("party_information")),TEXT("spells"));
    const auto Name=Point(Grid,TEXT("name_origin")),Label=Point(Grid,TEXT("cost_label_origin")),Value=Point(Grid,TEXT("cost_number_origin"));
    for(int32 I=0;I<Choices.Num();++I){const auto* Spell=Game->FindSpell(fd2::SpellId(Choices[I]));if(!Spell)continue;
        const int32 X=(I/4)*Number(Grid,TEXT("column_advance")),Y=(I%4)*Number(Grid,TEXT("row_advance"));
        DrawString(C,441+Spell->id.value,Name.X+X,Name.Y+Y,Interactive&&I==Selected?201:205,96);
        DrawImage(C,String(Grid,TEXT("cost_label_key")),Label.X+X,Label.Y+Y);DrawNumber(C,Spell->mpCost,Value.X+X,Value.Y+Y,42,2);}
}
void FFd2DosMenus::DrawSlots(FFd2IndexedCanvas& C)
{
    using namespace Fd2MenuSource;
    if(!Callbacks.DrawSaveSlotTokens){ClockError=TEXT("Save slots require the original shadow76/bg0 text renderer.");return;}
    DrawImage(C,TEXT("ui/013/016"),5,112);
    const auto S=Object(Object(Ui,TEXT("interior_common")),TEXT("save_slots"));const auto At=Point(S,TEXT("row_origin"));
    const auto Slots=Callbacks.SaveSlots?Callbacks.SaveSlots():TArray<FFd2MenuSaveSlot>();
    const auto Text=[&](int32 Sid,int32 X,int32 Y,uint8 Color){Callbacks.DrawSaveSlotTokens(C,Tokens(Sid),X,Y,Color);};
    for(int32 I=0;I<4;++I){const int32 Y=At.Y+I*Number(S,TEXT("row_advance"));const uint8 Color=I==Selected?201:205;NumberValue=I+1;
        Text(Number(S,TEXT("number_string_id")),At.X,Y,Color);
        if(!Slots.IsValidIndex(I)||!Slots[I].Occupied)Text(Number(S,TEXT("empty_string_id")),Number(S,TEXT("empty_position_x")),Y,Color);
        else{const int32 Chapter=Slots[I].Chapter-1;
            // Native early saves allow raw map0 before the original town slot writer.
            // SID514 is the empty-slot caption; retain only source SID550's location.
            if(Chapter>0)Text(Number(S,TEXT("map_name_string_base"))+Chapter,Number(S,TEXT("occupied_map_name_x")),Y,Color);
            Text(Number(S,TEXT("chapter_name_string_base"))+Chapter,Number(S,TEXT("occupied_stage_name_x")),Y,Color);}}
}
void FFd2DosMenus::DrawConditions(FFd2IndexedCanvas& C)
{
    // Original 0x18B65 positions are relative to the 320-stride screen base.
    DrawImage(C,TEXT("ui/005/133"),109,19);DrawImage(C,TEXT("ui/005/134"),75,37);
    DrawImage(C,TEXT("ui/005/135"),75,155);DrawImage(C,TEXT("ui/005/136"),129,172);
    DrawNumber(C,Game->State().chapter.value,143,24,42,2);DrawNumber(C,Game->State().turn,188,24,42,3);
    DrawNumber(C,Game->State().gold,140,176,31,8);int32 Enemy=0,Friend=0,Npc=0;
    for(const auto& U:Game->State().units)if(!U.dead&&!U.retired){if(U.camp==fd2::Camp::Enemy)++Enemy;else if(U.camp==fd2::Camp::Friend)++Friend;else ++Npc;}
    DrawNumber(C,Enemy,120,159,42,2);DrawNumber(C,Friend,182,159,42,2);DrawNumber(C,Npc,228,159,42,2);
    const int32 Chapter=Game->State().chapter.value-1;int32 Sid=597+Chapter*2;DrawString(C,Sid,80,61,205,240);
    if(Chapter==16){bool Joined=false;for(const auto& P:Game->State().party)Joined|=P.character.value==18;if(!Joined)Sid-=2;}
    DrawString(C,Sid+1,80,116,205,240);
}
void FFd2DosMenus::Render(FFd2IndexedCanvas& C)
{
    using namespace Fd2MenuSource;if(!Active()||Faulted())return;
    if(SourceCommandActive){Callbacks.DrawSourceCommandRing(C,ClockError);return;}
    const auto CurrentPalette=C.PaletteColors();
    if(Page==EPage::Command)
    {
        if(HaveSourceBackground){C=SourceBackground;C.SetPalette(CurrentPalette);}
        const auto L=Object(Ui,TEXT("command_layout"));const auto& Offsets=Array(L,TEXT("center_offsets"));
        const int32 Phase=ImagePhase;
        for(int32 I=0;I<4&&I<Offsets.Num();++I){const int32 Id=CommandId(I);if(Id<0)continue;const auto& A=Offsets[I]->AsArray();
            const int32 Frame=Id*3+((Disabled&(1<<I))?2:0)+(I==Selected?Phase:0);
            DrawImage(C,FString::Printf(TEXT("ui/002/%03d"),Frame),Anchor.X+A[0]->AsNumber(),Anchor.Y+A[1]->AsNumber(),false,-1,true);}
        if(Callbacks.DrawCommandCenterUnit)Callbacks.DrawCommandCenterUnit(C);return;
    }
    C=Page==EPage::Confirm&&HaveSourceBackground?SourceBackground:Previous;
    //4BA64 is independent of index copies; a non-eligible confirmation loop
    //still changes DAC. Never reset it to the master or saved canvas palette.
    if(Page==EPage::Confirm)C.SetPalette(CurrentPalette);
    else if(const auto* P=Assets->Palette(TEXT("master")))C.SetPalette(*P);
    if(Page==EPage::SaveSlots){DrawSlots(C);return;}
    if(Page==EPage::Conditions){DrawConditions(C);return;}
    if(Page==EPage::Message)
    {DrawImage(C,TEXT("dialog/box"),5,112);DrawImage(C,FString::Printf(TEXT("portraits/%03d/0"),PortraitForm),8,115,true);
     if(MessagePreviousSid>=0)DrawString(C,MessagePreviousSid,99,127,205,210,true);
     DrawString(C,PromptSid,99,MessagePreviousSid>=0?146:127,205,210,true);return;}
    if(Page==EPage::Confirm)
    {
        DrawImage(C,TEXT("dialog/box"),5,112);DrawImage(C,FString::Printf(TEXT("portraits/%03d/0"),PortraitForm),8,115,true);
        DrawString(C,PromptSid,99,127,205,210,true);if(FollowupSid>=0)DrawString(C,FollowupSid,99,146,205,210,true);
        DrawImage(C,FString::Printf(TEXT("ui/002/%03d"),48+(DisplaySelected==0?ImagePhase:0)),232,168);
        DrawImage(C,FString::Printf(TEXT("ui/002/%03d"),51+(DisplaySelected==1?ImagePhase:0)),264,168);return;
    }
    DrawHeader(C);if(Page==EPage::InfoStats){Fd2DosNumbers::Details(C,*Assets,Unit);return;}if(Page==EPage::Spells||Page==EPage::InfoSpells)DrawSpells(C,Page==EPage::Spells);else DrawInventory(C,Page==EPage::Inventory);
}
TSharedPtr<FJsonObject> FFd2DosMenus::TreasureInventoryJson(const fd2::Unit& Owner,int32 Index) const
{
    FFd2DosMenus View;
    View.Game=Game;View.Assets=Assets;View.Unit=Owner;
    View.Page=EPage::Inventory;View.Purpose=EFd2InventoryPurpose::Exchange;
    View.OwnerSlot=Owner.slot.value;View.Selected=Index;
    for(int32 I=0;I<8;++I)View.Choices.Add(I);
    return View.StateJson();
}

TSharedPtr<FJsonObject> FFd2DosMenus::StateJson() const
{
    static const TArray<TSharedPtr<FJsonValue>>& SmallNums=[]()->const TArray<TSharedPtr<FJsonValue>>&
    {
        static TArray<TSharedPtr<FJsonValue>> Pool;
        Pool.Reserve(1024);
        for(int32 V=0;V<1024;++V)Pool.Add(MakeShared<FJsonValueNumber>(V));
        return Pool;
    }();
    auto FastNum=[&](int32 V)->TSharedPtr<FJsonValue>
    {
        return (V>=0 && V<SmallNums.Num())?SmallNums[V]:MakeShared<FJsonValueNumber>(V);
    };

    auto O=MakeShared<FJsonObject>();O->SetBoolField(TEXT("active"),Active());O->SetNumberField(TEXT("page"),static_cast<int32>(Page));
    O->SetNumberField(TEXT("selected"),Selected);O->SetNumberField(TEXT("runtime_slot"),OwnerSlot);O->SetNumberField(TEXT("choice_count"),Choices.Num());
    O->SetStringField(TEXT("command_group"),Fd2MenuSource::GroupName(Group));O->SetNumberField(TEXT("disabled_mask"),Disabled);
    O->SetBoolField(TEXT("faulted"),Faulted());O->SetStringField(TEXT("error"),ClockError);
    O->SetNumberField(TEXT("source_phase"),SourcePhase);O->SetNumberField(TEXT("source_last_tick"),static_cast<int32>(SourceLastTick));
    O->SetBoolField(TEXT("source_command_ring"),SourceCommandActive);
    O->SetNumberField(TEXT("image_phase"),ImagePhase);O->SetNumberField(TEXT("display_selected"),Page==EPage::Command?Selected:DisplaySelected);
    O->SetNumberField(TEXT("prompt_sid"),PromptSid);O->SetNumberField(TEXT("followup_sid"),FollowupSid);
    O->SetNumberField(TEXT("portrait_form"),PortraitForm);O->SetBoolField(TEXT("saving"),bSaving);
    O->SetNumberField(TEXT("unit_name_sid"),Unit.sourceIdentityByte8+1);
    O->SetStringField(TEXT("unit_name"),UTF8_TO_TCHAR(Unit.name.c_str()));O->SetNumberField(TEXT("unit_form"),Unit.form.value);
    O->SetNumberField(TEXT("unit_hp"),Unit.hp);O->SetNumberField(TEXT("unit_max_hp"),Unit.maxHp);
    O->SetNumberField(TEXT("unit_mp"),Unit.mp);O->SetNumberField(TEXT("unit_max_mp"),Unit.maxMp);
    O->SetNumberField(TEXT("unit_level"),Unit.level);O->SetNumberField(TEXT("unit_attack"),Unit.attack);O->SetNumberField(TEXT("unit_defense"),Unit.defense);
    O->SetNumberField(TEXT("unit_race_sid"),140+Unit.race);O->SetNumberField(TEXT("unit_job_sid"),150+Unit.job);
    O->SetNumberField(TEXT("unit_camp"),static_cast<int32>(Unit.camp));O->SetNumberField(TEXT("unit_experience"),Unit.experience);
    O->SetNumberField(TEXT("unit_move"),Unit.move);O->SetNumberField(TEXT("unit_dexterity"),Unit.baseDexterity);
    O->SetNumberField(TEXT("unit_hit"),Unit.hit);O->SetNumberField(TEXT("unit_evade"),Unit.evade);
    if(Page==EPage::None)
    {
        static const TSharedRef<FJsonObject> IdleExact=[]()
        {
            auto E=MakeShared<FJsonObject>();
            for(const TCHAR* Key:{TEXT("unit_hp"),TEXT("unit_max_hp"),TEXT("unit_mp"),TEXT("unit_max_mp"),
                TEXT("unit_level"),TEXT("unit_experience"),TEXT("unit_attack"),TEXT("unit_defense"),
                TEXT("unit_move"),TEXT("unit_dexterity"),TEXT("unit_hit"),TEXT("unit_evade")})
                E->SetStringField(Key,TEXT("0"));
            return E;
        }();
        O->SetObjectField(TEXT("exact_numbers"),IdleExact);
    }
    else
    {
        auto Exact=MakeShared<FJsonObject>();
        for(const auto& Pair:std::initializer_list<std::pair<const TCHAR*,fd2::Number>>{
            {TEXT("unit_hp"),Unit.hp},{TEXT("unit_max_hp"),Unit.maxHp},{TEXT("unit_mp"),Unit.mp},{TEXT("unit_max_mp"),Unit.maxMp},
            {TEXT("unit_level"),Unit.level},{TEXT("unit_experience"),Unit.experience},{TEXT("unit_attack"),Unit.attack},{TEXT("unit_defense"),Unit.defense},
            {TEXT("unit_move"),Unit.move},{TEXT("unit_dexterity"),Unit.baseDexterity},{TEXT("unit_hit"),Unit.hit},{TEXT("unit_evade"),Unit.evade}})
            Exact->SetStringField(Pair.first,LexToString(static_cast<int64>(Pair.second)));
        O->SetObjectField(TEXT("exact_numbers"),Exact);
    }
    O->SetNumberField(TEXT("inventory_purpose"),static_cast<int32>(Purpose));
    TArray<TSharedPtr<FJsonValue>> Status;Status.Reserve(6);
    for(auto V:Unit.status)Status.Add(FastNum(V));
    O->SetArrayField(TEXT("unit_status"),Status);
    auto TokenJson=[&](int32 Sid)
    {
        TArray<TSharedPtr<FJsonValue>> A;
        if(Active() && Game && Assets && Sid>=0)
            for(int32 T:Tokens(Sid))A.Add(FastNum(T));
        return A;
    };
    O->SetArrayField(TEXT("prompt_tokens"),TokenJson(PromptSid));
    O->SetArrayField(TEXT("followup_tokens"),TokenJson(FollowupSid));
    const int32 Chapter=Game?Game->State().chapter.value-1:0;
    const int32 Victory=597+Chapter*2;int32 Defeat=Victory+1;
    if(Game && Chapter==16){bool Joined=false;for(const auto& P:Game->State().party)Joined|=P.character.value==18;if(!Joined)Defeat-=2;}
    O->SetNumberField(TEXT("victory_sid"),Victory);O->SetNumberField(TEXT("defeat_sid"),Defeat);
    const auto SaveSlots=Page==EPage::SaveSlots && Callbacks.SaveSlots?Callbacks.SaveSlots():TArray<FFd2MenuSaveSlot>();
    TArray<TSharedPtr<FJsonValue>> Counts;Counts.Reserve(3);int32 Camps[3]={0,0,0};
    if(Game)for(const auto& U:Game->State().units)if(!U.dead&&!U.retired)++Camps[static_cast<int32>(U.camp)];
    for(int32 Count:Camps)Counts.Add(FastNum(Count));O->SetArrayField(TEXT("camp_counts"),Counts);
    TArray<TSharedPtr<FJsonValue>> Rows;
    for(int32 I=0,N=Page==EPage::Command?4:Choices.Num();I<N;++I)
    {
        auto Row=MakeShared<FJsonObject>();Row->SetNumberField(TEXT("index"),I);
        Row->SetBoolField(TEXT("enabled"),Page==EPage::SaveSlots?(bSaving || (SaveSlots.IsValidIndex(I)&&SaveSlots[I].Occupied)):CanChoose(I));
        int32 Id=Page==EPage::Command?CommandId(I):Choices[I];
        if((Page==EPage::Inventory||Page==EPage::InfoItems) && Id>=0 && Id<8)
        {
            Row->SetNumberField(TEXT("flags"),Unit.inventory[Id].flags);Id=Unit.inventory[Id].item.value;
            if(const auto* Item=Game->FindItem(fd2::ItemId(Id)))
            {
                Row->SetStringField(TEXT("kind"),Item->type<21?TEXT("weapon"):Item->type<32?TEXT("armor"):TEXT("item"));
                FString Stat;int32 Amount=0;
                if(Item->type<21){Stat=TEXT("+AP");Amount=Item->attack;}
                else if(Item->type<32){Stat=TEXT("+DP");Amount=Item->defense;}
                else if(Item->type==32&&Item->effectKind==5){Stat=TEXT("+HP");Amount=Item->effectAmount;}
                else if(Item->type==32&&Item->effectKind==11){Stat=TEXT("+MP");Amount=Item->effectAmount;}
                Row->SetStringField(TEXT("stat"),Stat);Row->SetNumberField(TEXT("amount"),Amount);
            }
        }
        if(Page==EPage::Spells||Page==EPage::InfoSpells)if(const auto* Spell=Game->FindSpell(fd2::SpellId(Id)))
        {
            Row->SetNumberField(TEXT("mp_cost"),Spell->mpCost);Row->SetNumberField(TEXT("distance"),Spell->distance);
            Row->SetNumberField(TEXT("area"),Spell->area);Row->SetNumberField(TEXT("damage"),Spell->damage);
            Row->SetNumberField(TEXT("hit"),Spell->hitRate);Row->SetBoolField(TEXT("line"),Spell->line);
            Row->SetBoolField(TEXT("enemy"),Spell->target==fd2::TargetKind::Hostile);
            Row->SetBoolField(TEXT("skill"),Id==24 || (Id>=28&&Id<=35));
        }
        if(Page==EPage::SaveSlots)
        {
            const bool Occupied=SaveSlots.IsValidIndex(I)&&SaveSlots[I].Occupied;
            Row->SetBoolField(TEXT("occupied"),Occupied);Row->SetNumberField(TEXT("chapter"),Occupied?SaveSlots[I].Chapter:0);
            Row->SetStringField(TEXT("modified"),Occupied?SaveSlots[I].Modified:FString());
            Row->SetNumberField(TEXT("turn"),Occupied?SaveSlots[I].Turn:0);
            Row->SetStringField(TEXT("difficulty"),Occupied?SaveSlots[I].Difficulty:FString());
            Row->SetStringField(TEXT("mode"),Occupied?SaveSlots[I].Mode:FString());
        }
        Row->SetNumberField(TEXT("id"),Id);Rows.Add(MakeShared<FJsonValueObject>(Row));
    }
    O->SetArrayField(TEXT("rows"),Rows);
    return O;
}
