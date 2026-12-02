#if WITH_DEV_AUTOMATION_TESTS
#include "Fd2DosAssets.h"
#include "Fd2DosDatabase.h"
#include "Fd2DosStory.h"
#include "Fd2DosTitle.h"
#include "Fd2DosTitleCaller.h"
#include "Fd2SourceHeapVm.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Serialization/JsonSerializer.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFd2OriginalStartupBranchesTest,"Fd2.Dos.OriginalStartupBranches",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FFd2OriginalStartupBranchesTest::RunTest(const FString&)
{
    FFd2DosAssets Assets;FString Error;fd2::Database Data;
    if(!Assets.Load(FPaths::ProjectContentDir()/TEXT("Dos"),Error)||!FFd2DosDatabase::Build(Assets.Data(),Data,Error))
    {AddError(Error);return false;}
    TArray<TSharedPtr<FJsonValue>> Results;
    // Original scroll allocations change only around these embedded movies
    // and stills. Exercise each interval, with both skippable ANI decisions.
    constexpr int32 Rows[]={535,451,331,211,111,26,0,-1};
    for(int32 Row:Rows)for(int32 Mask=0;Mask<4;++Mask)
    {
        fd2::Game Game;FFd2DosStory Story;FFd2DosTitle Title;FFd2DosTitleCaller Caller;FFd2IndexedCanvas Canvas;
        const auto Result=MakeShared<FJsonObject>();Result->SetNumberField(TEXT("scroll_skip_row"),Row);Result->SetNumberField(TEXT("ani_mask"),Mask);
        Error.Reset();bool Ani3=false,Scroll=false,Ani1=false,Started=false;
        const auto Run=[&]()
        {
            Story.SetSourceAudioHost(true,true);
            if(!Game.LoadDatabase(Data)||!Game.NewGame(0x1234,fd2::ChapterId(1),fd2::Difficulty::Easy))return false;
            if(!Story.Initialize(Assets.Data(),Game,Error)||!Story.RequestSourceMusic(18,0,Error,0.))return false;
            if(!Title.Begin(Story,Assets,Canvas,0.,[](){return 1;},Error))return false;
            for(int32 I=0;I<12000&&Title.Active();++I)
            {
                if(!Title.Advance(.01,Error))return false;
                bool Key=false;
                if((Mask&1)&&!Ani3&&Title.AniChunk()==3&&Title.AniFrame()>=0){Ani3=true;Key=true;}
                if(Row>=0&&!Scroll&&Title.ScrollRow()>=0&&Title.ScrollRow()<=Row){Scroll=true;Key=true;}
                if((Mask&2)&&!Ani1&&Title.AniChunk()==1&&Title.AniFrame()>=0){Ani1=true;Key=true;}
                if(Title.AwaitingKey()&&!Started){Started=true;Key=true;}
                if(Key&&!Title.HandleSourceKey(13,28,Title.SourceSeconds(),Error))return false;
                Title.DrainSounds();
            }
            if(!Title.Finished()||Title.Choice()!=0){Error=TEXT("Title branch did not finish START");return false;}
            Title.Render(Canvas);
            if(!Caller.Begin(Story,Assets,Canvas,0,Title.SourceSeconds(),{},Error))return false;
            for(int32 I=0;I<10&&!Caller.WaitingForNewGame();++I)if(!Caller.Advance(.25,Error))return false;
            if(!Caller.WaitingForNewGame()||!Story.FlushSourceMemory(Error))return false;
            Title.HandoffSourceAllocation();
            if(!Game.NewGame(0x1234,fd2::ChapterId(1),fd2::Difficulty::Easy))return false;Story.Reset();
            if(!Story.BeginIntro(1,Error,Caller.SourceSeconds()))return false;
            double Seconds=Caller.SourceSeconds();
            for(int32 I=0;I<1000&&Story.Presentation().CurrentMap!=32;++I)
            {
                Seconds+=.05;Story.Advance(.05,Seconds);
                if(Story.Presentation().Faulted){Error=Story.Presentation().Error;return false;}
                if(Story.Presentation().AwaitingConfirmation)Story.Confirm();
            }
            if(Story.Presentation().CurrentMap!=32){Error=TEXT("B0 did not reach actual first scene");return false;}
            return fd2::SourceHeapVm::Validate(Story.Vm).ok;
        };
        const bool Ok=Run();Result->SetBoolField(TEXT("ok"),Ok);Result->SetStringField(TEXT("error"),Error);
        Result->SetNumberField(TEXT("title_seconds"),Title.SourceSeconds());Result->SetNumberField(TEXT("map"),Story.Presentation().CurrentMap);
        TArray<TSharedPtr<FJsonValue>> Arenas;
        for(const auto& Region:Story.Vm.State().memory)if(fd2::SourceHeapVm::OwnsAddress(Story.Vm,Region.address,static_cast<uint32>(Region.bytes.size())))
        {const auto A=MakeShared<FJsonObject>();A->SetNumberField(TEXT("address"),Region.address);A->SetNumberField(TEXT("length"),Region.bytes.size());Arenas.Add(MakeShared<FJsonValueObject>(A));}
        Result->SetArrayField(TEXT("arenas"),Arenas);Results.Add(MakeShared<FJsonValueObject>(Result));
        TestTrue(FString::Printf(TEXT("START scroll%d ANI mask%d: %s"),Row,Mask,*Error),Ok);
    }
    const auto Report=MakeShared<FJsonObject>();Report->SetArrayField(TEXT("cases"),Results);FString Text;
    FJsonSerializer::Serialize(Report,TJsonWriterFactory<>::Create(&Text));
    FFileHelper::SaveStringToFile(Text,*(FPaths::ProjectDir()/TEXT("work/startup55/branch-matrix.json")));
    return !HasAnyErrors();
}
#endif
