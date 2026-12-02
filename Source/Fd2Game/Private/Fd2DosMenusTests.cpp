#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "Misc/Paths.h"
#include "Misc/FileHelper.h"
#include "Misc/SecureHash.h"
#include "Serialization/JsonSerializer.h"
#include "Fd2DosMenus.h"

namespace
{
FString MenuHash(const TArray<uint8>& Bytes)
{FSHAHash Hash;FSHA1::HashBuffer(Bytes.GetData(),Bytes.Num(),Hash.Hash);return Hash.ToString().ToLower();}
void MenuBackground(FFd2IndexedCanvas& Canvas)
{for(int32 Y=0;Y<200;++Y)for(int32 X=0;X<320;++X)Canvas.Pixel(X,Y,(X*7+Y*11+23)&255);}
TArray<uint8> MenuButtons(const FFd2IndexedCanvas& Canvas)
{
    TArray<uint8> Bytes;
    for(int32 X:{232,264})for(int32 Y=168;Y<184;++Y)for(int32 I=0;I<24;++I)Bytes.Add(Canvas.Pixels()[Y*320+X+I]);
    return Bytes;
}
EFd2CommandGroup MenuGroup(const FString& Group)
{if(Group==TEXT("action"))return EFd2CommandGroup::Action;if(Group==TEXT("item"))return EFd2CommandGroup::Item;if(Group==TEXT("system"))return EFd2CommandGroup::System;return EFd2CommandGroup::Field;}
const FKey& MenuDirection(int32 Index)
{if(Index==0)return EKeys::Up;if(Index==1)return EKeys::Left;if(Index==2)return EKeys::Right;return EKeys::Down;}
const FKey& MenuScan(int32 Scan)
{
    if(Scan==0x4b)return EKeys::Left;if(Scan==0x4d)return EKeys::Right;if(Scan==0x1c)return EKeys::Enter;
    if(Scan==0x39)return EKeys::SpaceBar;if(Scan==0x52)return EKeys::Insert;if(Scan==0x53)return EKeys::Delete;return EKeys::Escape;
}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFd2OriginalMenuClockTest,"Fd2.Dos.OriginalMenuClock",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FFd2OriginalMenuClockTest::RunTest(const FString&)
{
    FFd2DosAssets Assets;fd2::Game Game;FString Error,Text;TSharedPtr<FJsonObject> Fixture;
    if(!Assets.Load(FPaths::ProjectContentDir()/TEXT("Dos"),Error)||
       !FFileHelper::LoadFileToString(Text,*(FPaths::ProjectDir()/TEXT("Tests/Core/Fixtures/menu-clock-source.json")))||
       !FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text),Fixture))
    {AddError(Error.IsEmpty()?TEXT("Missing original menu-clock fixture"):Error);return false;}
    constexpr double BiosTick=65536./1193182.;
    uint32 Phase=0,Last=0,FieldPointer=0;double SourceTime=0.;int32 Reads=0,Writes=0;
    int32 PaletteLoops=0,FieldDraws=0;TArray<FString> Calls;
    const auto Callbacks=[&]()
    {
        FFd2MenuCallbacks C;C.DrawTokens=[](FFd2IndexedCanvas&,const TArray<int32>&,int32,int32,int32,uint8,int32,bool){};
        C.ReadSourceMenuClock=[&](uint32& P,uint32& T,FString&){P=Phase;T=Last;++Reads;return true;};
        C.WriteSourceMenuClock=[&](uint32 P,uint32 T,FString&){Phase=P;Last=T;++Writes;return true;};
        C.NoKeyLoop=[&](FString&){++PaletteLoops;Calls.Add(TEXT("palette"));return true;};
        C.FieldRedraw=[&](bool Mini,FFd2IndexedCanvas& Canvas,FString&){++FieldDraws;Calls.Add(Mini?TEXT("field+mini"):TEXT("field"));MenuBackground(Canvas);return true;};
        C.ReadSourceFieldPointer=[&](uint32& P,FString&){P=FieldPointer;return true;};
        C.SourceSeconds=[&](){return SourceTime;};return C;
    };
    FFd2IndexedCanvas Previous;MenuBackground(Previous);
    for(const auto& Value:Fixture->GetArrayField(TEXT("clock_cases")))
    {
        const auto Case=Value->AsObject();const bool Command=Case->GetStringField(TEXT("kind"))==TEXT("command");
        Phase=Case->GetIntegerField(TEXT("phase"));Last=static_cast<uint32>(Case->GetIntegerField(TEXT("last_tick")));
        // Sample well inside the source BIOS tick; the clock fixture itself
        // contains the exact integer BIOS read, not floating point arithmetic.
        SourceTime=(Case->GetIntegerField(TEXT("bios_tick_u16"))+.25)*BiosTick;Reads=Writes=0;
        FFd2DosMenus Menus;if(!Menus.Initialize(Assets,Game,Callbacks(),Error)){AddError(Error);return false;}
        if(Command)Menus.OpenCommand(EFd2CommandGroup::Field,FIntPoint(124,76));else Menus.OpenConfirmation(Previous,-1,0,1);
        TestEqual(TEXT("opening does not write shared source phase or tick"),Writes,0);
        Menus.Advance(999.); // elapsed UI time must not replace SourceTime
        if(Menus.Faulted()){AddError(Menus.Error());return false;}
        if(!TestEqual(TEXT("actual i386 menu phase"),Phase,static_cast<uint32>(Case->GetIntegerField(TEXT("phase_after"))))||
           !TestEqual(TEXT("actual signed16 i386 last tick"),static_cast<int32>(Last),Case->GetIntegerField(TEXT("last_tick_after"))))return false;
        TestEqual(TEXT("one source observation never catches up missed periods"),Writes,Case->GetArrayField(TEXT("writes")).IsEmpty()?0:1);
        const int32 ExpectedImage=Command?Phase:(Case->GetBoolField(TEXT("redraw"))?Phase/2:0);
        TestEqual(TEXT("source displayed command or divided confirmation phase"),Menus.ImagePhase,ExpectedImage);
        const int32 SavedReads=Reads,SavedWrites=Writes;auto Screen=Previous;Menus.Render(Screen);const auto Pixels=Screen.Pixels();
        Screen=Previous;Menus.Render(Screen);
        TestTrue(TEXT("repeated rendering is pixel stable"),Screen.Pixels()==Pixels);
        TestEqual(TEXT("render never reads source time globals"),Reads,SavedReads);TestEqual(TEXT("render never advances source phase"),Writes,SavedWrites);
    }
    for(const auto& Value:Fixture->GetArrayField(TEXT("key_cases")))
    {
        const auto Case=Value->AsObject();Phase=3;Last=static_cast<uint32>(-7);SourceTime=0.;
        FFd2DosMenus Menus;if(!Menus.Initialize(Assets,Game,Callbacks(),Error))return false;
        Menus.OpenConfirmation(Previous,-1,0,321);Menus.HandleKey(MenuScan(Case->GetIntegerField(TEXT("scan_code"))));
        TestEqual(TEXT("source confirmation key phase"),Phase,static_cast<uint32>(Case->GetIntegerField(TEXT("phase_after"))));
        TestEqual(TEXT("source confirmation key retains last tick"),static_cast<int32>(Last),Case->GetIntegerField(TEXT("last_tick_after")));
        TestEqual(TEXT("source confirmation selected identity"),Menus.Selected,Case->GetIntegerField(TEXT("selected_after")));
        TestEqual(TEXT("actual source key return"),!Menus.Active(),Case->GetBoolField(TEXT("returned")));
    }
    for(const auto& Value:Fixture->GetArrayField(TEXT("rasters")))
    {
        const auto Case=Value->AsObject();const bool Command=Case->GetStringField(TEXT("kind"))==TEXT("command");
        const int32 DesiredPhase=Case->GetIntegerField(TEXT("phase")),Selection=Case->GetIntegerField(TEXT("selected"));
        Phase=Command?DesiredPhase:(DesiredPhase+3)%4;Last=0;SourceTime=(Command?.25:2.25)*BiosTick;
        FFd2DosMenus Menus;if(!Menus.Initialize(Assets,Game,Callbacks(),Error))return false;
        if(Command)
        {
            const auto& Anchor=Case->GetArrayField(TEXT("anchor"));
            Menus.OpenCommand(MenuGroup(Case->GetStringField(TEXT("group"))),FIntPoint(Anchor[0]->AsNumber(),Anchor[1]->AsNumber()),Case->GetIntegerField(TEXT("disabled_mask")));
            Menus.HandleKey(MenuDirection(Selection));
        }
        else {Menus.OpenConfirmation(Previous,-1,0,1);Menus.HandleKey(Selection?EKeys::Right:EKeys::Left);}
        Menus.Advance(0.);auto Screen=Previous;Menus.Render(Screen);
        if(Command)
        {if(!TestEqual(TEXT("original1511D full indexed command raster"),MenuHash(Screen.Pixels()),Case->GetStringField(TEXT("pixels_sha1"))))return false;}
        else if(!TestEqual(TEXT("original17426 indexed yes/no rasters"),MenuHash(MenuButtons(Screen)),Case->GetStringField(TEXT("buttons_sha1"))))return false;
    }
    // A command, another source consumer, and a confirmation all retain one
    // clock owner. Open/close must not rebase its saved epoch to local Time0.
    Phase=1;Last=100;SourceTime=101.25*BiosTick;FFd2DosMenus Menus;
    if(!Menus.Initialize(Assets,Game,Callbacks(),Error))return false;
    Menus.OpenCommand(EFd2CommandGroup::Field,FIntPoint(124,76));Menus.Advance(0.);Menus.Close();
    TestEqual(TEXT("command return preserves phase"),Phase,1u);TestEqual(TEXT("command return preserves last source tick"),Last,100u);
    Menus.OpenConfirmation(Previous,-1,0,1);SourceTime=102.25*BiosTick;Menus.Advance(0.);
    TestEqual(TEXT("confirmation continues command phase"),Phase,2u);
    auto Screen=Previous;Menus.Render(Screen);const auto BeforeKey=MenuButtons(Screen);
    Menus.HandleKey(EKeys::Right);SourceTime=103.25*BiosTick;Menus.Advance(0.);Menus.Render(Screen);
    TestTrue(TEXT("right key waits for source eligible redraw"),BeforeKey==MenuButtons(Screen));
    SourceTime=104.25*BiosTick;Menus.Advance(0.);Menus.Render(Screen);
    TestFalse(TEXT("eligible confirmation redraw transfers highlight"),BeforeKey==MenuButtons(Screen));
    Menus.HandleKey(EKeys::Enter);TestEqual(TEXT("confirmation return clears source phase"),Phase,0u);TestEqual(TEXT("confirmation return retains source epoch"),Last,104u);
    Menus.OpenCommand(EFd2CommandGroup::Field,FIntPoint(124,76));SourceTime=107.25*BiosTick;Menus.Advance(0.);
    TestEqual(TEXT("next command inherits three-tick gap without advancing"),Phase,0u);
    SourceTime=108.25*BiosTick;Menus.Advance(0.);TestEqual(TEXT("next command four-tick gap advances once"),Phase,1u);

    // Original entry and no-key call order, independent of blink eligibility.
    for(uint32 Pointer:{0u,1u,0x710000u})
    {
        Menus.Close();FieldPointer=Pointer;Phase=0;Last=100;SourceTime=100.25*BiosTick;
        Calls.Empty();PaletteLoops=FieldDraws=0;
        Menus.OpenConfirmation(Previous,-1,0,1);
        TestEqual(TEXT("17151 entry field pointer gate"),FieldDraws,Pointer>1?1:0);
        Calls.Empty();Menus.Advance(0.);
        TestTrue(TEXT("closed confirmation gate still cycles palette"),Calls==TArray<FString>({TEXT("palette")}));
        Calls.Empty();SourceTime=102.25*BiosTick;Menus.Advance(0.);
        TestTrue(TEXT("eligible confirmation uses palette then optional field without mini HUD"),
                 Calls==(Pointer>1?TArray<FString>({TEXT("palette"),TEXT("field")}):TArray<FString>({TEXT("palette")})));
        Calls.Empty();const int32 PriorDraws=FieldDraws;Menus.Render(Screen);Menus.Render(Screen);
        TestTrue(TEXT("render owns neither4BA64 nor100C5"),Calls.IsEmpty()&&FieldDraws==PriorDraws);
        auto Dac=Screen.PaletteColors();Dac[23]=FColor(88,24,200,255);Screen.SetPalette(Dac);Menus.Render(Screen);
        TestTrue(TEXT("confirmation index copies preserve independently cycled DAC"),Screen.PaletteColors()==Dac);
    }
    Menus.Close();Calls.Empty();Phase=0;Last=100;SourceTime=100.25*BiosTick;
    Menus.OpenCommand(EFd2CommandGroup::Field,FIntPoint(124,76));
    TestTrue(TEXT("14B64 entry redraw includes mini HUD once"),Calls==TArray<FString>({TEXT("field+mini")}));
    Calls.Empty();Menus.Advance(0.);Menus.Advance(0.);
    TestTrue(TEXT("14FE0 redraws on every no-key loop even within one BIOS tick"),
             Calls==TArray<FString>({TEXT("palette"),TEXT("field+mini"),TEXT("palette"),TEXT("field+mini")}));

    // Story1907A renders its inventory through this class while owning its own
    // wait primitive. Non-clock menus must neither demand nor mutate these globals.
    FFd2MenuCallbacks DisplayOnly;DisplayOnly.DrawTokens=[](FFd2IndexedCanvas&,const TArray<int32>&,int32,int32,int32,uint8,int32,bool){};
    FFd2DosMenus Inventory;if(!Inventory.Initialize(Assets,Game,DisplayOnly,Error))return false;
    fd2::Unit Unit;Inventory.OpenInventory(Previous,Unit,EFd2InventoryPurpose::Use);Inventory.Advance(5.);
    TestFalse(TEXT("display-only inventory does not steal Story clock"),Inventory.Faulted());
    Inventory.OpenCommand(EFd2CommandGroup::Field,FIntPoint(124,76));
    TestTrue(TEXT("missing source clock never silently starts a local clock"),Inventory.Faulted());
    return true;
}
#endif
