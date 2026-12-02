#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "Misc/Paths.h"
#include "Misc/FileHelper.h"
#include "Misc/SecureHash.h"
#include "Serialization/JsonSerializer.h"
#include "Fd2DosField.h"
#include "Fd2DosAssets.h"
#include "Fd2DosDatabase.h"
#include "Fd2DosStory.h"

namespace
{
FString CursorHash(const TArray<uint8>& Data)
{uint8 Hash[20];FSHA1::HashBuffer(Data.GetData(),Data.Num(),Hash);return BytesToHex(Hash,20).ToLower();}
FIntPoint CursorPoint(const TSharedPtr<FJsonObject>& Object,const TCHAR* Key)
{const auto& A=Object->GetArrayField(Key);return FIntPoint(A[0]->AsNumber(),A[1]->AsNumber());}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFd2OriginalFieldCursorTest,"Fd2.Dos.OriginalFieldCursor",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FFd2OriginalFieldCursorTest::RunTest(const FString&)
{
    FString Text,Error;TSharedPtr<FJsonObject> Fixture;
    if(!FFileHelper::LoadFileToString(Text,*(FPaths::ProjectDir()/TEXT("Tests/Core/Fixtures/field-cursor-source.json"))) ||
       !FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text),Fixture))
    {AddError(TEXT("Cannot load originalFA24 cursor fixture"));return false;}
    FFd2DosAssets Assets;fd2::Database Data;fd2::Game Game;FFd2DosStory Story;FFd2DosField Field;
    if(!Assets.Load(FPaths::ProjectContentDir()/TEXT("Dos"),Error) || !FFd2DosDatabase::Build(Assets.Data(),Data,Error) ||
       !Game.LoadDatabase(Data) || !Game.NewGame(0x1234,fd2::ChapterId(1)))
    {AddError(Error);return false;}
    // This oracle begins at the field/cursor leaf, with no original startup caller.
    // Keep its declared memory domain; full heap startup has separate flow tests.
    auto CursorData=MakeShared<FJsonObject>(*Assets.Data());CursorData->Values.Remove(TEXT("source_startup"));
    if(!Story.Initialize(CursorData,Game,Error)||!Story.BeginIntro(1,Error)){AddError(Error);return false;}
    double Time=0.;
    for(int32 I=0;I<30000 && Story.Presentation().Active;++I)
    {
        Time+=.0625;Story.Advance(.0625,Time);
        if(Story.Presentation().AwaitingConfirmation)Story.Confirm();
        if(Story.Presentation().Faulted){AddError(Story.Presentation().Error);return false;}
    }
    if(!TestTrue(TEXT("OriginalB0 returns before isolated cursor inputs"),Story.Presentation().Completed))return false;
    auto* Context=Story.SourceRuntime();if(!Context)return false;
    Field.Initialize(Assets.Data());Field.SetSourceContext(Context);Field.SetSourceState(&Context->State());
    int32 CaseIndex=0;
    for(const auto& Value:Fixture->GetArrayField(TEXT("cases")))
    {
        const auto Row=Value->AsObject();const int32 Mode=Row->GetIntegerField(TEXT("mode"));
        const FIntPoint Camera=CursorPoint(Row,TEXT("camera")),Cursor=CursorPoint(Row,TEXT("cursor")),Viewport=CursorPoint(Row,TEXT("viewport"));
        for(const auto& Pair:TArray<TPair<uint32,uint32>>{{0x1a83,static_cast<uint32>(Mode)},{0x1a87,static_cast<uint32>(Viewport.X)},{0x1a8b,static_cast<uint32>(Viewport.Y)},
            {0x3aa9,static_cast<uint32>(Camera.X)},{0x3aad,static_cast<uint32>(Camera.Y)},{0x3ab1,static_cast<uint32>(Cursor.X)},{0x3ab5,static_cast<uint32>(Cursor.Y)}})
            if(!Context->BindGlobal(Pair.Key,4,Pair.Value).ok){AddError(TEXT("Cannot bind declared cursor fixture globals"));return false;}
        for(size_t Offset=7;Offset<Context->State().cells.size();Offset+=4)
            if(Context->WriteMemory(fd2::SourceRuntimeContext::CellBuffer+Offset,1,255)!=fd2::VmMemoryResult::Handled)
            {AddError(TEXT("Cannot reset declared selection plane"));return false;}
        const auto BeforeCells=Context->State().cells;const auto BeforeGame=Game.Serialize();
        const uint32 ClockAddresses[]={0x3c07,0x3c0b,0x3c0f,0x3c13,0x3c17,0x3c1f,0x4132};
        TArray<uint32> BeforeClocks;TArray<bool> BoundClocks;
        for(const auto Address:ClockAddresses)
        {uint32 Clock=0;BoundClocks.Add(Context->ReadGlobal(Address,Address==0x4132?1:4,Clock).ok);BeforeClocks.Add(Clock);}
        FFd2IndexedCanvas Canvas;Canvas.Clear(0x53);
        for(int32 Y=0;Y<192;++Y)for(int32 X=0;X<312;++X)
            Canvas.Pixel(X+4,Y+4,static_cast<uint8>(((X+72)*7+(Y+72)*11+29)&255));
        Canvas.BeginSourceTracking();
        if(!Field.DrawCursor(Camera,Cursor,Mode,Assets,Canvas,Error)){AddError(Error);return false;}
        const FString Label=FString::Printf(TEXT("originalFA24 case%d mode%d"),CaseIndex++,Mode);
        TestEqual(Label+TEXT(" pixels"),CursorHash(Canvas.Pixels()),Row->GetStringField(TEXT("pixels_sha1")));
        TestEqual(Label+TEXT(" actual writes"),CursorHash(Canvas.SourceKnownMask()),Row->GetStringField(TEXT("known_sha1")));
        int32 Count=0;for(const auto Byte:Canvas.SourceKnownMask())Count+=Byte!=0;
        TestEqual(Label+TEXT(" independent coverage"),Count,Row->GetIntegerField(TEXT("written_viewport_pixels")));
        auto ExpectedCells=BeforeCells;
        for(const auto& Changed:Row->GetArrayField(TEXT("source_cell_writes")))
        {
            const auto& C=Changed->AsArray();const int32 Offset=C[0]->AsNumber();
            if(Offset<0 || Offset>=static_cast<int32>(ExpectedCells.size())){AddError(TEXT("Cursor source oracle cell offset exceeds real map0"));return false;}
            TestEqual(Label+TEXT(" original prior scratch"),static_cast<int32>(ExpectedCells[Offset]),static_cast<int32>(C[1]->AsNumber()));
            ExpectedCells[Offset]=static_cast<uint8>(C[2]->AsNumber());
        }
        TestTrue(Label+TEXT(" only original mode6 source byte changes"),ExpectedCells==Context->State().cells);
        TestTrue(Label+TEXT(" no unit or RNG mutations"),BeforeGame==Game.Serialize());
        for(int32 I=0;I<UE_ARRAY_COUNT(ClockAddresses);++I)
        {
            uint32 Clock=0;const bool Bound=Context->ReadGlobal(ClockAddresses[I],ClockAddresses[I]==0x4132?1:4,Clock).ok;
            TestEqual(Label+TEXT(" preserves clock ownership"),Bound,BoundClocks[I]);
            if(Bound)TestEqual(Label+TEXT(" no animation clock advance"),Clock,BeforeClocks[I]);
        }
    }
    TestEqual(TEXT("Complete original cursor fixture family"),CaseIndex,82);
    return !HasAnyErrors();
}
#endif
