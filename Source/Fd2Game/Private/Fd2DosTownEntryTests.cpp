#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "Misc/Paths.h"
#include "Misc/FileHelper.h"
#include "Misc/Base64.h"
#include "Serialization/JsonSerializer.h"
#include "Fd2DosTown.h"
#include "Fd2DosDatabase.h"
#include "Fd2DosStory.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFd2OriginalTownEntryTest,"Fd2.Dos.OriginalTownEntryPalette",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FFd2OriginalTownEntryTest::RunTest(const FString&)
{
    //Isolated presentation input: an existing component Town boundary, with
    //the chapter selector varied. No victory or natural party route is claimed.
    FString Text,Error;TSharedPtr<FJsonObject> Save;TArray<uint8> Core;
    FFd2DosAssets Assets;fd2::Database Data;
    const auto Input=FPaths::ProjectDir()/TEXT("Tests/Core/Fixtures/source-continuation52b/chapter27-town-source-component51c.fd2");
    if(!Assets.Load(FPaths::ProjectContentDir()/TEXT("Dos"),Error)||!FFd2DosDatabase::Build(Assets.Data(),Data,Error)||
       !FFileHelper::LoadFileToString(Text,*Input)||!FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text),Save)||
       !FBase64::Decode(Save->GetStringField(TEXT("core")),Core))
    {AddError(Error.IsEmpty()?TEXT("Town component input unavailable"):Error);return false;}
    const auto Ok=[&](const fd2::CommandResult& R){if(!R.ok)AddError(UTF8_TO_TCHAR(R.message.c_str()));return R.ok;};
    for(const int32 ChapterIndex:{8,9,22}) //camp, city, original skip-town
    {
        fd2::Game Game;FFd2DosStory Story;FFd2DosTown Town;
        if(!Ok(Game.LoadDatabase(Data))||!Ok(Game.Deserialize(std::string_view(reinterpret_cast<const char*>(Core.GetData()),Core.Num())))||
           !Story.Initialize(Assets.Data(),Game,Error)||!Story.RestoreRuntimeState(Save->GetStringField(TEXT("source_context")),Save->GetStringField(TEXT("source_vm")),Error))
        {AddError(Error);return false;}
        if(!Ok(Story.SourceRuntime()->BindGlobal(0x3c03,4,ChapterIndex)))return false;
        TArray<FColor> Base;if(!Story.SourceBasePalette(Base,Error)){AddError(Error);return false;}
        //A7:20CE1 calls F488(0,255,64);20CF5 clears VGA. A nonzero
        //border sentinel separately checks that palette repair never clears it.
        FFd2IndexedCanvas Screen;Screen.Clear(0);Screen.Rect(0,0,320,200,42);
        TArray<FColor> Black;Black.Init(FColor(0,0,0,255),256);Screen.SetPalette(Black);
        const auto Before=Game.Serialize();int32 Writes=0;TArray<int32> Music;
        FFd2TownCallbacks Callbacks;
        Callbacks.SourceSeconds=[](){return 100.;};
        Callbacks.DrawTokens=[](FFd2IndexedCanvas&,const TArray<int32>&,int32,int32,int32,uint8,int32,bool){};
        Callbacks.ReadSourcePaletteBase=[&](TArray<FColor>& Out,FString& Why){return Story.SourceBasePalette(Out,Why);};
        Callbacks.WriteSourcePalette=[&](const TArray<FColor>& Colors){Screen.SetPalette(Colors);++Writes;};
        Callbacks.RequestMusic=[&](int32 Track,int32,double,FString&){Music.Add(Track);return true;};
        if(!Town.Initialize(Assets,Game,Story,MoveTemp(Callbacks),Error)||!Town.Begin(Screen,Error)){AddError(Error);return false;}
        Town.Render(Screen);
        TestTrue(TEXT("entry restores every original base DAC color"),Screen.PaletteColors()==Base);
        TestEqual(TEXT("common entry publishes the restored DAC"),Writes,1);
        TestTrue(TEXT("entry never changes money, party, units or RNG"),Game.Serialize()==Before);
        if(ChapterIndex==22)
        {TestTrue(TEXT("skip239B5 keeps its save prompt without music"),Music.IsEmpty());continue;}
        TestTrue(TEXT("normal town requests music10"),Music==TArray<int32>({10}));
        TestEqual(TEXT("original outer border retained"),Screen.Pixels()[0],static_cast<uint8>(42));
        const auto* Backdrop=Assets.Image(ChapterIndex==8?TEXT("ui/011"):TEXT("ui/062"));
        if(!Backdrop){AddError(TEXT("Town source image absent"));return false;}
        //Interior of the source viewport away from both marker and label.
        for(int32 Y=70;Y<110;++Y)for(int32 X=90;X<200;++X)
        {
            const int32 Source=Y*Backdrop->Width+X;
            if(Backdrop->Coverage[Source]&&!TestEqual(TEXT("source town backdrop pixels"),Screen.Pixels()[(Y+4)*320+X+4],Backdrop->Indices[Source]))return false;
        }
        TArray<FColor> Visible;Screen.ToColors(Visible);
        TestTrue(TEXT("black incoming DAC cannot leave town invisible"),Visible.ContainsByPredicate([](const FColor& C){return C.R||C.G||C.B;}));
        Town.HandleKey(EKeys::Enter);Town.Render(Screen);
        TestEqual(TEXT("public Enter enters hotel"),Town.StateJson()->GetIntegerField(TEXT("page")),1);
        Town.HandleKey(EKeys::Escape);Town.Render(Screen);
        TestEqual(TEXT("Escape returns to outer town"),Town.StateJson()->GetIntegerField(TEXT("page")),0);
        TestTrue(TEXT("return to town never restores the old black DAC"),Screen.PaletteColors()==Base);
        const auto Pixels=Screen.Pixels();Town.Render(Screen);
        TestTrue(TEXT("repeated rendering retains pixels, DAC and game state"),Screen.Pixels()==Pixels&&Screen.PaletteColors()==Base&&Game.Serialize()==Before);
    }
    return !HasAnyErrors();
}
#endif
