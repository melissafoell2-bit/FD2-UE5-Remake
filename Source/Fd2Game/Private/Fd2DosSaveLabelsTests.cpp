#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Misc/SecureHash.h"
#include "Serialization/JsonSerializer.h"
#include "Fd2DosMenus.h"
#include "Fd2DosTown.h"

namespace
{
FString SaveLabelWindowHash(const FFd2IndexedCanvas& Canvas)
{
    TArray<uint8> Bytes;Bytes.Reserve(310*86);
    for(int32 Y=112;Y<198;++Y)Bytes.Append(Canvas.Pixels().GetData()+Y*320+5,310);
    FSHAHash Hash;FSHA1::HashBuffer(Bytes.GetData(),Bytes.Num(),Hash.Hash);
    return Hash.ToString().ToLower();
}
TArray<int32> SaveLabelTokens(const TArray<TSharedPtr<FJsonValue>>& Strings,int32 Sid,int32 Number)
{
    TArray<int32> Out;
    for(const auto& Value:Strings[Sid]->AsArray())
    {
        const int32 Glyph=Value->AsNumber();if(Glyph==65535)break;
        if(Glyph==65530){for(TCHAR Digit:FString::FromInt(Number))Out.Add(Digit-TEXT('0'));}
        else Out.Add(Glyph);
    }
    return Out;
}
// The native menu host's fixed16px transparent shadow callback.
// Original271FA supplies shadow76/bg0 and pitch0. The reference hashes execute original136CC/4C4C2 from
// the EXE; they do not derive from this callback or native menu code.
void SaveLabelGlyphs(FFd2IndexedCanvas& Canvas,const FFd2IndexedImage& Atlas,const TArray<int32>& Values,
                     int32 X,int32 Y,int32 Width,uint8 Color,int32 Pitch)
{
    const int32 Left=X,Columns=Atlas.Width/16;
    for(int32 Glyph:Values)
    {
        if(Glyph==65535)break;
        if(Glyph==65534){X=Left;Y+=Pitch;continue;}
        if(Glyph>=65530)continue;
        if(X+16>Left+Width){X=Left;Y+=Pitch;}
        const int32 SX=(Glyph%Columns)*16,SY=(Glyph/Columns)*16;
        for(int32 DY=0;DY<16;++DY)for(int32 DX=0;DX<16;++DX)
            if(Atlas.Indices[(SY+DY)*Atlas.Width+SX+DX])
            {Canvas.Pixel(X+DX,Y+DY,Color);Canvas.Pixel(X+DX-1,Y+DY+1,76);Canvas.Pixel(X+DX,Y+DY+1,76);}
        X+=16;
    }
}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFd2NativeEarlySaveLabelsTest,"Fd2.Dos.NativeEarlySaveLabels",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FFd2NativeEarlySaveLabelsTest::RunTest(const FString&)
{
    FFd2DosAssets Assets;fd2::Game Game;FString Error,Text;TSharedPtr<FJsonObject> Fixture;
    if(!Assets.Load(FPaths::ProjectContentDir()/TEXT("Dos"),Error)||
       !FFileHelper::LoadFileToString(Text,*(FPaths::ProjectDir()/TEXT("Tests/Core/Fixtures/native-early-save-labels.json")))||
       !FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text),Fixture))
    {AddError(Error.IsEmpty()?TEXT("Original271FA save-label fixture is absent"):Error);return false;}
    const auto* Atlas=Assets.Image(TEXT("glyphs/atlas"));
    if(!Atlas){AddError(TEXT("Original glyph atlas is absent"));return false;}
    const auto Ui=Assets.Data()->GetObjectField(TEXT("ui"));
    const auto& Strings=Assets.Data()->GetObjectField(TEXT("text"))->GetArrayField(TEXT("strings"));
    const auto Before=Game.Serialize();
    int32 Windows=0;
    for(const auto& Value:Fixture->GetArrayField(TEXT("cases")))
    {
        const auto Case=Value->AsObject();const auto& ExpectedCalls=Case->GetArrayField(TEXT("calls"));
        TArray<FFd2MenuSaveSlot> MenuSlots;TArray<FFd2TownSaveSlot> TownSlots;
        for(const auto& IndexValue:Case->GetArrayField(TEXT("indices")))
        {
            const int32 Raw=IndexValue->AsNumber();const bool Occupied=Raw!=255;
            MenuSlots.Add({Occupied,Occupied?Raw+1:-1});TownSlots.Add({Occupied,Occupied?Raw+1:-1});
        }
        const int32 Selection=Case->GetIntegerField(TEXT("selected"));
        for(bool IsTown:{false,true})
        {
            const FString Label=Case->GetStringField(TEXT("name"))+(IsTown?TEXT(" town"):TEXT(" menus"));
            int32 CallIndex=0;
            const auto Draw=[&](FFd2IndexedCanvas& Destination,const TArray<int32>& Tokens,int32 X,int32 Y,uint8 Color)
            {
                if(!ExpectedCalls.IsValidIndex(CallIndex)){AddError(Label+TEXT(" unexpected text call"));return;}
                const auto Expected=ExpectedCalls[CallIndex++]->AsObject();
                TestTrue(Label+TEXT(" original SID tokens and slot number"),Tokens==SaveLabelTokens(Strings,Expected->GetIntegerField(TEXT("sid")),Expected->GetIntegerField(TEXT("slot_number"))));
                TestEqual(Label+TEXT(" original text x"),X,Expected->GetIntegerField(TEXT("x")));
                TestEqual(Label+TEXT(" original row y"),Y,Expected->GetIntegerField(TEXT("y")));
                TestEqual(Label+TEXT(" original selected color"),static_cast<int32>(Color),Expected->GetIntegerField(TEXT("fg")));
                SaveLabelGlyphs(Destination,*Atlas,Tokens,X,Y,320,Color,0);
            };
            FFd2IndexedCanvas Canvas;
            if(IsTown)
            {
                FFd2DosTown Town;Town.Assets=&Assets;Town.Game=&Game;Town.Ui=Ui;
                Town.Interior=Ui->GetObjectField(TEXT("interiors"))->GetObjectField(TEXT("tavern"));
                Town.Page=FFd2DosTown::EPage::SaveSlots;Town.Index=Selection;Town.bActive=true;
                Town.NumberValue=71;Town.Callbacks.DrawSaveSlotTokens=Draw;Town.Callbacks.SaveSlots=[&](){return TownSlots;};
                Town.Render(Canvas);
                TestEqual(Label+TEXT(" rendering restores temporary number substitution"),Town.NumberValue,71);
                TestTrue(Label+TEXT(" slot screen stays open"),Town.Active());
            }
            else
            {
                FFd2MenuCallbacks Callbacks;Callbacks.DrawSaveSlotTokens=Draw;
                Callbacks.DrawTokens=[&](FFd2IndexedCanvas&,const TArray<int32>&,int32,int32,int32,uint8,int32,bool){AddError(Label+TEXT(" save slots used the general text style"));};
                Callbacks.SaveSlots=[&](){return MenuSlots;};
                FFd2DosMenus Menus;if(!Menus.Initialize(Assets,Game,MoveTemp(Callbacks),Error)){AddError(Error);return false;}
                Menus.OpenSaveSlots(Canvas,false);Menus.Selected=Selection;Menus.Render(Canvas);
                if(Case->GetBoolField(TEXT("native_early_map0_adaptation")))
                {
                    Menus.Selected=3;Menus.HandleKey(EKeys::Enter);FFd2MenuRequest Request;
                    TestTrue(Label+TEXT(" early occupied slot is still loadable"),Menus.DrainRequest(Request)&&Request.Kind==EFd2MenuRequest::Load&&Request.Value==3);
                }
            }
            TestEqual(Label+TEXT(" exact original text call count with only declared map0 omission"),CallIndex,ExpectedCalls.Num());
            TestEqual(Label+TEXT(" all26660 original slot-window indices"),SaveLabelWindowHash(Canvas),Case->GetStringField(TEXT("window_sha1")));
            TestTrue(Label+TEXT(" labels never alter units, inventories, cash or RNG"),Game.Serialize()==Before);
            if(HasAnyErrors())return false;
            ++Windows;
        }
    }
    TestEqual(TEXT("both slot-entry rasters checked for native0/emptyFF and original1/2/28/29"),Windows,4);
    return !HasAnyErrors();
}
#endif
