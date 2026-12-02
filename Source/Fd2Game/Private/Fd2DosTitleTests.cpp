#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "Misc/Crc.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Fd2DosAssets.h"
#include "Fd2DosDatabase.h"
#include "Fd2DosStory.h"
#include "Fd2DosTitle.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFd2OriginalTitleTest,"Fd2.Dos.OriginalTitle",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FFd2OriginalTitleTest::RunTest(const FString&)
{
    FFd2DosAssets Assets;fd2::Database Data;FString Error,Text;TSharedPtr<FJsonObject> Fixture;
    if(!Assets.Load(FPaths::ProjectContentDir()/TEXT("Dos"),Error) || !FFd2DosDatabase::Build(Assets.Data(),Data,Error) ||
       !FFileHelper::LoadFileToString(Text,*(FPaths::ProjectDir()/TEXT("Tests/Core/Fixtures/title-source.json"))) ||
       !FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text),Fixture))
    {AddError(Error.IsEmpty()?TEXT("Original title oracle is absent"):Error);return false;}
    auto DacCrc=[](const FFd2IndexedCanvas& Frame)
    {
        TArray<uint8> Bytes;Bytes.Reserve(768);
        for(const FColor& C:Frame.PaletteColors()){Bytes.Add(C.R>>2);Bytes.Add(C.G>>2);Bytes.Add(C.B>>2);}
        return FCrc::MemCrc32(Bytes.GetData(),Bytes.Num());
    };
    int32 Runs=0,Compared=0;
    for(const auto& Value:Fixture->GetArrayField(TEXT("cases")))for(double Delta:{1./240.,.25})
    {
        const auto Case=Value->AsObject();fd2::Game Game;FFd2DosStory Story;FFd2DosTitle Title;FFd2IndexedCanvas Canvas;
        if(!Game.LoadDatabase(Data) || !Game.NewGame(0x1234,fd2::ChapterId(1)) || !Story.Initialize(Assets.Data(),Game,Error))
        {AddError(Error);return false;}
        const auto Before=Game.Serialize();TArray<FColor> Dac;
        for(int32 I=0;I<256;++I)Dac.Emplace(((I*3*7+3)%64)<<2,(((I*3+1)*7+3)%64)<<2,(((I*3+2)*7+3)%64)<<2,255);
        Canvas.SetPalette(Dac);
        for(int32 Y=0;Y<200;++Y)for(int32 X=0;X<320;++X)Canvas.Pixel(X,Y,static_cast<uint8>((X*17+Y*29+(X^Y)*3)&255));
        const auto& Captures=Case->GetArrayField(TEXT("captures"));int32 Observed=0;
        const FString Label=FString::Printf(TEXT("Title run%d delta%.6f"),Runs,Delta);
        Title.SetFrameObserver([&](const TCHAR* Kind,double Seconds,const FFd2IndexedCanvas& Frame)
        {
            if(HasAnyErrors())return;
            if(!Captures.IsValidIndex(Observed)){AddError(Label+TEXT(" extra source frame/DAC operation"));return;}
            const auto Expected=Captures[Observed]->AsObject();const FString At=Label+FString::Printf(TEXT(" write%d"),Observed);
            TestEqual(At+TEXT(" source consumer"),FString(Kind),Expected->GetStringField(TEXT("kind")));
            TestEqual(At+TEXT(" completeVGA"),FCrc::MemCrc32(Frame.Pixels().GetData(),Frame.Pixels().Num()),static_cast<uint32>(Expected->GetNumberField(TEXT("pixel_crc32"))));
            TestEqual(At+TEXT(" actualDAC"),DacCrc(Frame),static_cast<uint32>(Expected->GetNumberField(TEXT("dac_crc32"))));
            TestTrue(At+TEXT(" original source time"),FMath::Abs(Seconds-Expected->GetNumberField(TEXT("time")))<1.e-8);
            TestEqual(At+TEXT(" live3A65 bank"),Title.PaletteChunk(),Expected->GetIntegerField(TEXT("palette_chunk")));
            ++Observed;
        });
        if(!Title.Begin(Story,Assets,Canvas,Case->GetNumberField(TEXT("start")),[Case](){return Case->GetIntegerField(TEXT("available"));},Error))
        {AddError(Error);return false;}
        TArray<FFd2TitleSound> Sounds=Title.DrainSounds();
        const auto& SkipTimes=Case->GetArrayField(TEXT("input_skip_seconds"));int32 SkipIndex=0;
        const double MenuTime=Case->GetNumberField(TEXT("menu_seconds"));bool MenuSent=false;
        for(int32 Iteration=0;Iteration<20000 && Title.Active() && !HasAnyErrors();++Iteration)
        {
            double End=Title.SourceSeconds()+Delta;
            if(SkipTimes.IsValidIndex(SkipIndex))End=FMath::Min(End,SkipTimes[SkipIndex]->AsNumber()-1.e-8);
            if(!MenuSent)End=FMath::Min(End,MenuTime);
            if(!Title.Advance(FMath::Max(0.,End-Title.SourceSeconds()),Error)){AddError(Error);return false;}
            if(SkipTimes.IsValidIndex(SkipIndex) && FMath::Abs(Title.SourceSeconds()-(SkipTimes[SkipIndex]->AsNumber()-1.e-8))<1.e-9)
            {
                if(!Title.HandleSourceKey(13,28,Title.SourceSeconds(),Error)){AddError(Error);return false;}++SkipIndex;
            }
            if(!MenuSent && Title.AwaitingKey())
            {
                TestTrue(Label+TEXT(" source menu input begins at1D5A3"),FMath::Abs(Title.SourceSeconds()-MenuTime)<1.e-8);
                for(const auto& Key:Case->GetArrayField(TEXT("keys")))
                {
                    const auto Pair=Key->AsArray();
                    if(!Title.HandleSourceKey(static_cast<uint8>(Pair[0]->AsNumber()),static_cast<uint8>(Pair[1]->AsNumber()),Title.SourceSeconds(),Error))
                    {AddError(Error);return false;}
                }
                MenuSent=true;
            }
            Sounds.Append(Title.DrainSounds());
        }
        if(HasAnyErrors())return false;
        if(!TestTrue(Label+TEXT(" complete original1CFDC returns"),Title.Finished()))return false;
        TestEqual(Label+TEXT(" all source VGA/DAC observations"),Observed,Captures.Num());
        TestEqual(Label+TEXT(" selected source return value"),Title.Choice(),Case->GetIntegerField(TEXT("choice")));
        TestTrue(Label+TEXT(" exact return source time"),FMath::Abs(Title.SourceSeconds()-Case->GetObjectField(TEXT("final"))->GetNumberField(TEXT("time")))<1.e-8);
        TArray<TSharedPtr<FJsonObject>> ExpectedSounds;
        for(const auto& Event:Case->GetArrayField(TEXT("events")))if(Event->AsObject()->GetStringField(TEXT("kind"))==TEXT("sound"))ExpectedSounds.Add(Event->AsObject());
        TestEqual(Label+TEXT(" every source audio call"),Sounds.Num(),ExpectedSounds.Num());
        for(int32 I=0;I<FMath::Min(Sounds.Num(),ExpectedSounds.Num());++I)
        {
            const FString At=Label+FString::Printf(TEXT(" source sound%d"),I);
            TestEqual(At+TEXT(" bank"),Sounds[I].Bank,ExpectedSounds[I]->GetIntegerField(TEXT("chunk")));
            TestEqual(At+TEXT(" sub"),Sounds[I].Sub,ExpectedSounds[I]->GetIntegerField(TEXT("sub")));
            TestEqual(At+TEXT(" loops"),Sounds[I].Loops,ExpectedSounds[I]->GetIntegerField(TEXT("loops")));
            TestEqual(At+TEXT(" channel"),Sounds[I].Channel,ExpectedSounds[I]->GetIntegerField(TEXT("channel")));
            TestTrue(At+TEXT(" time"),FMath::Abs(Sounds[I].SourceSeconds-ExpectedSounds[I]->GetNumberField(TEXT("time")))<1.e-8);
        }
        TestTrue(Label+TEXT(" no world/party/RNG alteration"),Game.Serialize()==Before);
        Title.Render(Canvas);const auto Pixels=Canvas.Pixels();const auto Palette=Canvas.PaletteColors();const double Time=Title.SourceSeconds();
        Title.Render(Canvas);Title.Render(Canvas);
        TestTrue(Label+TEXT(" rendering is read-only"),Canvas.Pixels()==Pixels && Canvas.PaletteColors()==Palette && Title.SourceSeconds()==Time);
        //1CFDC owns a real shared3A65 allocation before any campaign exists.
        //SourceBasePalette is intentionally a campaign-UI-only public API.
        TestFalse(Label+TEXT(" title does not fabricate a bound campaign"),Story.IsCampaignBound());
        TArray<FColor> Base;uint32 PalettePointer=0;
        if(!Story.ReadSourcePalette(Story.Context,Story.Vm,Base,PalettePointer,Error)){AddError(Error);return false;}
        TestEqual(Label+TEXT(" retained3A65 resolves to original bank8"),Story.ResourceChunk(PalettePointer),8);
        TestTrue(Label+TEXT(" original3A65 title palette survives RET"),Assets.Palette(TEXT("title")) && Base==*Assets.Palette(TEXT("title")));
        Title.Reset();++Runs;Compared+=Observed;
    }
    AddInfo(FString::Printf(TEXT("Original1CFDC: %d native runs / %d completeVGA-DAC comparisons against %.0f source instructions. Full opening, original skip polls,1/2/3 choices, wrapped BIOS and240Hz/250ms. Save availability is an explicit host input; no legacyDOS CRC claim."),Runs,Compared,Fixture->GetNumberField(TEXT("instructions"))));
    return !HasAnyErrors();
}
#endif
