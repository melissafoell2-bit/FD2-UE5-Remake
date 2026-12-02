#if WITH_DEV_AUTOMATION_TESTS
#include "Fd2DosAssets.h"
#include "Fd2DosStory.h"
#include "Misc/AutomationTest.h"
#include "Misc/Paths.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFd2OriginalLongDialogueRowsTest,"Fd2.Dos.OriginalLongDialogueRows",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FFd2OriginalLongDialogueRowsTest::RunTest(const FString&)
{
    FFd2DosAssets Assets;FString Error;
    if(!Assets.Load(FPaths::ProjectContentDir()/TEXT("Dos"),Error)){AddError(Error);return false;}
    int32 Checked=0;
    for(const auto& Value:Assets.Data()->GetObjectField(TEXT("text"))->GetArrayField(TEXT("chunks")))
    {
        const auto Chunk=Value->AsObject();const int32 Id=Chunk->GetIntegerField(TEXT("id"));
        if(Id!=10 && Id!=23)continue;
        const auto& Tokens=Chunk->GetArrayField(TEXT("strings"))[Id==10?4:12]->AsArray();
        TArray<int32> Line;bool Box=false;
        const auto CheckLine=[&]()
        {
            if(!Box || Line.Num()<=13)return true;
            FFd2DosStory Story;
            Story.Text=Line;Story.Text.Add(0xff00); // explicit invalid sentinel after the complete source row
            Story.TextOwnsBox=true;Story.TextTimed=false;Story.TextWritePointer=0xa0000+15;
            FString Why;
            if(!TestFalse(TEXT("Unknown controls remain rejected"),Story.NextTextPage(Why)) ||
               !TestTrue(TEXT("Every original long-row glyph reached the writer"),Story.View.CurrentTextTokens==Line) ||
               !TestEqual(TEXT("Original writer adds16 for each glyph without implicit wrap"),Story.TextWritePointer,uint32(0xa0000+15+Line.Num()*16)) ||
               !TestTrue(TEXT("Failure belongs to the sentinel, not a valid glyph"),Why.Contains(TEXT("0xff00"))))return false;
            ++Checked;return true;
        };
        for(int32 I=0;I<Tokens.Num();++I)
        {
            const int32 Token=Tokens[I]->AsNumber();
            if(Token>=0xffec && Token<=0xffef){if(!CheckLine())return false;Box=true;Line.Reset();++I;}
            else if(Token>=0xfffd){if(!CheckLine())return false;Line.Reset();}
            else Line.Add(Token);
        }
    }
    return TestEqual(TEXT("Actual FDTXT10/4 and23/12 long rows"),Checked,4);
}
#endif
