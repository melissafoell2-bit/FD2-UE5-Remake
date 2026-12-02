#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "Misc/Crc.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Fd2DosAssets.h"
#include "Fd2DosDatabase.h"
#include "Fd2DosGameOver.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFd2OriginalGameOverTest,"Fd2.Dos.OriginalGameOver",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FFd2OriginalGameOverTest::RunTest(const FString&)
{
    FFd2DosAssets Assets;fd2::Database Data;fd2::SourceRuntimeData SourceData;FString Error,Text;
    TSharedPtr<FJsonObject> Fixture;
    if(!Assets.Load(FPaths::ProjectContentDir()/TEXT("Dos"),Error) || !FFd2DosDatabase::Build(Assets.Data(),Data,Error) ||
       !FFd2DosDatabase::BuildSourceRuntimeData(Assets.Data(),Data,SourceData,Error) ||
       !FFileHelper::LoadFileToString(Text,*(FPaths::ProjectDir()/TEXT("Tests/Core/Fixtures/gameover-source.json"))) ||
       !FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text),Fixture) || !Fixture)
    {AddError(Error.IsEmpty()?TEXT("Original205A4 source oracle is unavailable"):Error);return false;}
    auto DacCrc=[](const FFd2IndexedCanvas& Frame)
    {
        TArray<uint8> Dac;Dac.Reserve(768);
        for(const FColor& Color:Frame.PaletteColors()){Dac.Add(Color.R>>2);Dac.Add(Color.G>>2);Dac.Add(Color.B>>2);}
        return FCrc::MemCrc32(Dac.GetData(),Dac.Num());
    };
    auto WriteName=[](EFd2GameOverWrite Kind)->FString
    {
        switch(Kind){case EFd2GameOverWrite::Palette:return TEXT("palette");case EFd2GameOverWrite::Clear:return TEXT("clear");
        case EFd2GameOverWrite::Image0:return TEXT("image0");case EFd2GameOverWrite::Image1:return TEXT("image1");}
        return TEXT("invalid");
    };
    int32 Runs=0,ComparedFrames=0;bool RejectedMusicChecked=false;
    for(const auto& CaseValue:Fixture->GetArrayField(TEXT("cases")))for(const double Delta:{1./240.,.25})
    {
        const auto Case=CaseValue->AsObject();const auto& Captures=Case->GetArrayField(TEXT("captures"));
        const auto* Base=Assets.Palette(Case->GetStringField(TEXT("palette")));
        if(!Base || Base->Num()!=256){AddError(TEXT("Source205A4 test base palette is absent"));return false;}
        fd2::Game Game;fd2::SourceRuntimeContext Source;FFd2DosGameOver GameOver;FFd2IndexedCanvas Canvas;
        if(!Game.LoadDatabase(Data) || !Game.NewGame(0x1234,fd2::ChapterId(1)) || !Source.Configure(Game,SourceData).ok ||
           !Game.ResolveStoryOutcome(fd2::BattleOutcome::Defeat).ok)
        {AddError(TEXT("Cannot create explicit source2351D defeat leaf inputs"));return false;}
        // This is an explicit outer-caller fixture, not a natural battle. The
        // production C2->Defeat boundary is separately exercised by live QA.
        Source.BindGlobal(0x3ecc,4,1);Source.BindGlobal(0x1aac,1,1);Source.BindGlobal(0x1a11,1,19);Source.BindGlobal(0x3a2c,4,0);
        TArray<FColor> IncomingDac;IncomingDac.Reserve(256);
        for(int32 I=0;I<256;++I)IncomingDac.Emplace(((I*3*7+3)%64)<<2,(((I*3+1)*7+3)%64)<<2,(((I*3+2)*7+3)%64)<<2,255);
        Canvas.SetPalette(IncomingDac);Canvas.BeginSourceTracking();
        for(int32 Y=0;Y<200;++Y)for(int32 X=0;X<320;++X)Canvas.Pixel(X,Y,static_cast<uint8>((X*17+Y*29+(X^Y)*3)&255));
        const FString Label=FString::Printf(TEXT("GameOver case%d delta%.6f"),Runs,Delta);
        const auto BeforeWorld=Game.Serialize();const auto BeforeFlags=Source.State().flags;
        auto CheckFrame=[&](const FString& At,const FFd2IndexedCanvas& Frame,const TSharedPtr<FJsonObject>& Expected,double Seconds)
        {
            TestEqual(At+TEXT(" complete VGA pixels"),FCrc::MemCrc32(Frame.Pixels().GetData(),Frame.Pixels().Num()),static_cast<uint32>(Expected->GetNumberField(TEXT("pixel_crc32"))));
            TestEqual(At+TEXT(" actual DAC6"),DacCrc(Frame),static_cast<uint32>(Expected->GetNumberField(TEXT("dac_crc32"))));
            TestTrue(At+TEXT(" exact source timestamp"),FMath::Abs(Seconds-Expected->GetNumberField(TEXT("time")))<1.e-8);
            for(const auto& Field:std::initializer_list<std::pair<uint32,const TCHAR*>>{{0x3a2c,TEXT("bios_global")},{0x3ecc,TEXT("outcome")},{0x1aac,TEXT("field_input")}})
            {
                uint32 Actual=0;const unsigned Width=Field.first==0x1aac ? 1 : 4;
                if(!Source.ReadGlobal(Field.first,Width,Actual).ok){AddError(At+TEXT(" original shared global disappeared"));continue;}
                TestEqual(At+TEXT(" ")+Field.second,Actual,static_cast<uint32>(Expected->GetNumberField(Field.second)));
            }
        };
        CheckFrame(Label+TEXT(" incoming screen"),Canvas,Case->GetObjectField(TEXT("initial")),Case->GetNumberField(TEXT("start")));
        int32 Observed=0;
        GameOver.SetFrameObserver([&](EFd2GameOverWrite Kind,double Seconds,const FFd2IndexedCanvas& Frame)
        {
            if(!Captures.IsValidIndex(Observed)){AddError(Label+TEXT(" produced an extra source screen/DAC write"));++Observed;return;}
            const auto Expected=Captures[Observed]->AsObject();const FString At=Label+FString::Printf(TEXT(" write%d"),Observed);
            TestEqual(At+TEXT(" source write consumer"),WriteName(Kind),Expected->GetStringField(TEXT("kind")));
            TestEqual(At+TEXT(" sourceF488 level"),GameOver.PaletteLevel(),Expected->GetIntegerField(TEXT("palette_level")));
            CheckFrame(At,Frame,Expected,Seconds);++Observed;
        });
        struct FMusicRequest {int32 Span,RawMode;double SourceSeconds;uint32 Pc;};
        TArray<FMusicRequest> Music;FFd2GameOverHost Host;
        Host.RequestMusic=[&](int32 Track,int32 LoopCount,double Seconds,FString&)
        {
            uint32 BeforeTrack=0,BeforeInput=0,BeforeOutcome=0;
            TestTrue(Label+TEXT(" music owner sees the old1A11 byte"),Source.ReadGlobal(0x1a11,1,BeforeTrack).ok && BeforeTrack==19);
            TestTrue(Label+TEXT(" source caller globals readable before request"),Source.ReadGlobal(0x1aac,1,BeforeInput).ok && Source.ReadGlobal(0x3ecc,4,BeforeOutcome).ok);
            TestEqual(Label+TEXT(" source1AAC precedes request"),BeforeInput,uint32(Track==-1?0:1));
            TestEqual(Label+TEXT(" source3ECC precedes request"),BeforeOutcome,uint32(Track==-1?1:0));
            Music.Add({Track,LoopCount,Seconds,GameOver.SourcePc()});return true;
        };
        if(!RejectedMusicChecked)
        {
            FFd2DosGameOver Rejected;FFd2GameOverHost RejectHost;FString Why;int32 Requests=0,Writes=0;
            RejectHost.RequestMusic=[&](int32 Track,int32 LoopCount,double Seconds,FString& Failure)
            {++Requests;TestEqual(TEXT("rejected205B3 stop track"),Track,-1);TestEqual(TEXT("rejected205B3 loop"),LoopCount,1);
             TestTrue(TEXT("rejected205B3 source clock"),FMath::Abs(Seconds-Case->GetNumberField(TEXT("start")))<1.e-8);Failure=TEXT("declared source music failure");return false;};
            Rejected.SetFrameObserver([&](EFd2GameOverWrite,double,const FFd2IndexedCanvas&){++Writes;});
            TestFalse(TEXT("game-over music failure is returned to host"),Rejected.Begin(Game,Source,Assets,Canvas,*Base,Case->GetNumberField(TEXT("start")),MoveTemp(RejectHost),Why));
            uint32 FailedTrack=0,FailedBios=1;TestTrue(TEXT("failed music cannot prewrite1A11 or start151F1"),Source.ReadGlobal(0x1a11,1,FailedTrack).ok && FailedTrack==19 && Source.ReadGlobal(0x3a2c,4,FailedBios).ok && FailedBios==0);
            TestEqual(TEXT("game-over failure stays at205B3"),Rejected.SourcePc(),uint32(0x205b3));
            TestEqual(TEXT("game-over failure requests exactly once"),Requests,1);TestEqual(TEXT("no screen writes after rejected music"),Writes,0);
            TestFalse(TEXT("game-over failure does not start BIOS wait"),Rejected.Active());
            TestEqual(TEXT("game-over source failure text retained"),Why,FString(TEXT("declared source music failure")));RejectedMusicChecked=true;
        }
        if(!GameOver.Begin(Game,Source,Assets,Canvas,*Base,Case->GetNumberField(TEXT("start")),MoveTemp(Host),Error))
        {AddError(Error);return false;}
        TestFalse(Label+TEXT(" source79 allocation waits until fade-out RET"),GameOver.ArchiveAlive());
        for(int32 Frame=0;Frame<2000 && GameOver.Active();++Frame)
        {
            if(!GameOver.Advance(Delta,Error)){AddError(Error);return false;}
        }
        if(!TestTrue(Label+TEXT(" complete205A4 returns to1CFDC without input"),GameOver.Finished()))return false;
        TestEqual(Label+TEXT(" all exact writes"),Observed,Captures.Num());
        TestEqual(Label+TEXT(" true title entry handoff"),GameOver.SourcePc(),static_cast<uint32>(0x1cfdc));
        GameOver.Render(Canvas);CheckFrame(Label+TEXT(" title handoff frame"),Canvas,Case->GetObjectField(TEXT("final")),GameOver.SourceSeconds());
        TestFalse(Label+TEXT(" original shared-tail free releases local79"),GameOver.ArchiveAlive());
        TestTrue(Label+TEXT(" original E902 load time"),FMath::Abs(GameOver.ArchiveLoadedAt()-Case->GetArrayField(TEXT("resource_loads"))[0]->AsObject()->GetNumberField(TEXT("time")))<1.e-8);
        TestTrue(Label+TEXT(" original135DC free time"),FMath::Abs(GameOver.ArchiveFreedAt()-Case->GetArrayField(TEXT("resource_frees"))[0]->AsObject()->GetNumberField(TEXT("time")))<1.e-8);
        const auto& ExpectedMusic=Case->GetArrayField(TEXT("music"));TestEqual(Label+TEXT(" two source music calls"),Music.Num(),ExpectedMusic.Num());
        for(int32 I=0;I<FMath::Min(Music.Num(),ExpectedMusic.Num());++I)
        {
            const auto Expected=ExpectedMusic[I]->AsObject();
            TestEqual(Label+TEXT(" source music span"),static_cast<uint32>(Music[I].Span),static_cast<uint32>(Expected->GetNumberField(TEXT("span"))));
            TestEqual(Label+TEXT(" original raw music mode"),Music[I].RawMode,Expected->GetIntegerField(TEXT("raw_mode")));
            TestTrue(Label+TEXT(" original music source time"),FMath::Abs(Music[I].SourceSeconds-Expected->GetNumberField(TEXT("time")))<1.e-8);
            TestEqual(Label+TEXT(" synchronous source230BF caller PC"),Music[I].Pc,uint32(I==0?0x205b3:0x234fd));
        }
        // This leaf test records requests only; it deliberately does not
        // implement a second230BF. Story music-owner tests cover its actual
        //1A11/3EE0/E902 effects. The original raster/global comparisons above
        //therefore exclude the externally owned music_span field alone.
        uint32 CallerTrack=0;TestTrue(Label+TEXT(" no presenter1A11 writes"),Source.ReadGlobal(0x1a11,1,CallerTrack).ok && CallerTrack==19);
        TestTrue(Label+TEXT(" unchanged world/party/action/RNG"),Game.Serialize()==BeforeWorld && Source.State().flags==BeforeFlags);
        const auto Pixels=Canvas.Pixels();const auto Palette=Canvas.PaletteColors();const auto BeforeDraw=Source.Serialize();
        GameOver.Render(Canvas);GameOver.Render(Canvas);
        TestTrue(Label+TEXT(" repeated rendering only copies the current screen"),Pixels==Canvas.Pixels() && Palette==Canvas.PaletteColors() && BeforeDraw==Source.Serialize());
        for(const uint8 Known:Canvas.SourceKnownMask())if(Known!=1){AddError(Label+TEXT(" original VGA clear must establish complete written coverage"));return false;}
        ++Runs;ComparedFrames+=Observed;
    }
    AddInfo(FString::Printf(TEXT("Original2351D/205A4: %d native runs, %d complete source VGA/DAC writes; original oracle %.0f instructions. Both240Hz and250ms advance through every boundary. Stops at1CFDC title entry, without executing the opening/title program."),Runs,ComparedFrames,Fixture->GetNumberField(TEXT("instructions"))));
    return !HasAnyErrors();
}
#endif
