#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "Misc/Paths.h"
#include "Fd2DosNumbers.h"
#include "Fd2DosMenus.h"
#include "Fd2DosTown.h"
#include "Fd2DosDatabase.h"
#include "Fd2DosStory.h"
#include <limits>

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFd2NativeProgressionUiTest,"Fd2.Dos.NativeProgressionUi",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FFd2NativeProgressionUiTest::RunTest(const FString&)
{
    FFd2DosAssets Assets;fd2::Database Data;FString Error;
    if(!Assets.Load(FPaths::ProjectContentDir()/TEXT("Dos"),Error)||!FFd2DosDatabase::Build(Assets.Data(),Data,Error)){AddError(Error);return false;}
    FFd2IndexedCanvas Blank;Blank.SetPalette(*Assets.Palette(TEXT("master")));
    for(auto Mode:{fd2::Difficulty::Normal,fd2::Difficulty::Easy}){
        fd2::Game Game;if(!Game.LoadDatabase(Data)||!Game.NewGame(0,fd2::ChapterId(1),Mode)){AddError(TEXT("Test database failed"));return false;}
        FFd2MenuCallbacks Callbacks;Callbacks.DrawTokens=[](FFd2IndexedCanvas&,const TArray<int32>&,int32,int32,int32,uint8,int32,bool){};
        FFd2DosMenus Menus;if(!Menus.Initialize(Assets,Game,Callbacks,Error)){AddError(Error);return false;}
        auto U=Game.State().party.front();U.slot=fd2::RuntimeSlot(0);
        for(int Job=0;Job<29;++Job){
            U.job=Job;U.inventory={};U.inventory[0]={0,fd2::ItemId(206)};
            int Wrong=-1,Good=-1;
            for(const auto& Item:Data.items)if(Item.type>=1&&Item.type<=31){if(Game.CanEquip(U,Item.id))Good=Item.id.value;else Wrong=Item.id.value;}
            U.inventory[1]={static_cast<uint8>(Wrong>=0?0:0x80),fd2::ItemId(Wrong)};U.inventory[2]={static_cast<uint8>(Good>=0?0:0x80),fd2::ItemId(Good)};
            Menus.OpenInventory(Blank,U,EFd2InventoryPurpose::Equip);
            const auto Before=Game.Serialize();
            for(int Attempt=0;Attempt<3;++Attempt)Menus.HandleKey(EKeys::Enter);
            TestTrue(TEXT("consumable denial leaves equipment list interactive"),Menus.Active()&&!Menus.Faulted()&&Menus.Selected==0&&Menus.Requests.IsEmpty());
            if(Wrong>=0){Menus.HandleKey(EKeys::Down);Menus.HandleKey(EKeys::Enter);TestTrue(TEXT("wrong class retains selection without transaction"),Menus.Selected==1&&Menus.Requests.IsEmpty());}
            TestTrue(TEXT("denials cannot mutate any saved core state"),Game.Serialize()==Before);
            if(Good>=0){Menus.Selected=Menus.Choices.Find(2);Menus.HandleKey(EKeys::Enter);FFd2MenuRequest Request;
                TestTrue(TEXT("valid item immediately after denial still reaches transaction"),Menus.DrainRequest(Request)&&Request.Kind==EFd2MenuRequest::Inventory&&Request.Value==2);}
            Menus.OpenInventory(Blank,U,EFd2InventoryPurpose::Equip);Menus.HandleKey(EKeys::Enter);Menus.HandleKey(EKeys::Escape);
            TestFalse(TEXT("Escape always leaves denied equipment list"),Menus.Active());
        }
        // Town's ordinary no-equipment path must never set the fatal ErrorText.
        FFd2DosStory Story;if(!Story.Initialize(Assets.Data(),Game,Error)){AddError(Error);return false;}
        FFd2DosTown Town;Town.Assets=&Assets;Town.Game=&Game;Town.Story=&Story;Town.Ui=Assets.Data()->GetObjectField(TEXT("ui"));Town.bActive=true;
        int Denials=0;
        for(int Member=0;Member<static_cast<int>(Game.State().party.size());++Member){const auto& P=Game.State().party[Member];
            for(int I=0;I<8;++I)if(!P.inventory[I].Empty()&&!Game.CanEquip(P,P.inventory[I].item)){
                Town.OpenInventory(FFd2DosTown::EAction::Equip,Member);Town.InventorySlot=I;Town.Index=Town.Choices.Find(I);
                const int Selection=Town.Index;const auto Before=Game.Serialize();
                Town.Execute(FFd2DosTown::EAction::Equip);++Denials;
                TestTrue(TEXT("Town ineligible item remains on its list without fatal error"),Town.LastError().IsEmpty()&&Town.Page==FFd2DosTown::EPage::Inventory&&Town.Index==Selection);
                TestTrue(TEXT("Town denial leaves gold and inventory unchanged"),Before==Game.Serialize());
                Town.HandleKey(EKeys::Escape);TestTrue(TEXT("Town denial Escape returns to party"),Town.Page==FFd2DosTown::EPage::Party);
            }}
        TestTrue(TEXT("actual original inventories include ineligible equipment"),Denials>0);
        U=Game.State().party.front();U.level=173;U.hp=U.maxHp=1424;U.baseDexterity=1000;
        Menus.OpenUnitInfo(Blank,U);FFd2IndexedCanvas C=Blank;Menus.Render(C);
        if(Mode==fd2::Difficulty::Easy){
            const auto State=Game.Serialize();Menus.HandleKey(EKeys::Tab);TestTrue(TEXT("Tab opens indexed exact stats"),Menus.Page==FFd2DosMenus::EPage::InfoStats);
            Menus.Render(C);Menus.HandleKey(EKeys::Enter);TestTrue(TEXT("detail returns to unchanged information page"),Menus.Page==FFd2DosMenus::EPage::InfoItems&&Game.Serialize()==State);
            U.level=std::numeric_limits<fd2::Number>::max();Menus.OpenUnitInfo(Blank,U);TestTrue(TEXT("unfittable stat opens exact native details automatically"),Menus.Page==FFd2DosMenus::EPage::InfoStats);
        }
        // Normal over999 is exactly ONE original overflow sprite, never bank+10
        // used as a digit-bank base (which sampled unrelated artwork).
        if(Mode==fd2::Difficulty::Normal){FFd2IndexedCanvas Actual=Blank,Expected=Blank;Menus.DrawNumber(Actual,1424,10,10,42,3);Expected.Blit(*Assets.Image(TEXT("ui/005/052")),10,10);TestTrue(TEXT("Normal original overflow graphic only"),Actual.Pixels()==Expected.Pixels());}
    }
    for(auto V:{fd2::Number(999),fd2::Number(1000),fd2::Number(65535),fd2::Number(65536),fd2::Number(5000000000LL),std::numeric_limits<fd2::Number>::max()}){
        FFd2IndexedCanvas Actual=Blank,Expected=Blank;Fd2DosNumbers::Draw(Actual,Assets,V,10,10,31,3,true);
        const FString S=FString::Printf(TEXT("%lld"),static_cast<long long>(V));int X=10;for(TCHAR Digit:S){Expected.Blit(*Assets.Image(FString::Printf(TEXT("ui/005/%03d"),31+Digit-TEXT('0'))),X,10);X+=6;}
        TestTrue(TEXT("Easy values draw every original decimal glyph, including past16/32-bit"),Actual.Pixels()==Expected.Pixels());
    }
    TestEqual(TEXT("signed64 maximum decimal"),Fd2DosNumbers::Decimal(std::numeric_limits<fd2::Number>::max()),FString(TEXT("9223372036854775807")));
    TestEqual(TEXT("four digits fit without question-mark substitute"),Fd2DosNumbers::Fit(1424,3,24),FString(TEXT("1424")));
    TestEqual(TEXT("large bounded summary uses visible exponent"),Fd2DosNumbers::Fit(123456789,3,24),FString(TEXT("12E7")));
    TestEqual(TEXT("over-max bar cannot overwrite interface"),Fd2DosNumbers::BarPixels(65536,1000),102);
    TestEqual(TEXT("int64 full bar does not overflow multiplication"),Fd2DosNumbers::BarPixels(std::numeric_limits<fd2::Number>::max(),std::numeric_limits<fd2::Number>::max()),102);
    TestEqual(TEXT("half bar stays proportional at int64 scale"),Fd2DosNumbers::BarPixels(4000000000000000000LL,8000000000000000000LL),51);
    return true;
}
#endif
