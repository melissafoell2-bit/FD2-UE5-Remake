#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "Misc/Paths.h"
#include "Misc/FileHelper.h"
#include "Misc/SecureHash.h"
#include "Serialization/JsonSerializer.h"
#include "Fd2DosField.h"
#include "Fd2DosDatabase.h"
#include "Fd2DosAssets.h"
#include "Fd2SourceRuntime.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFd2OriginalFieldConsumerTest,"Fd2.Dos.OriginalFieldRastersAndClocks",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FFd2OriginalFieldConsumerTest::RunTest(const FString&)
{
    FFd2DosAssets Assets;FString Error,FixtureText;TSharedPtr<FJsonObject> Fixture;
    if(!Assets.Load(FPaths::ProjectContentDir()/TEXT("Dos"),Error) ||
       !FFileHelper::LoadFileToString(FixtureText,*(FPaths::ProjectDir()/TEXT("Tests/Core/Fixtures/field-background-source.json"))) ||
       !FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(FixtureText),Fixture) || !Fixture)
    {AddError(Error.IsEmpty()?TEXT("Missing original field consumer fixture"):Error);return false;}
    fd2::Database Data;fd2::SourceRuntimeData SourceData;fd2::Game Game;fd2::SourceRuntimeContext Context;
    if(!FFd2DosDatabase::Build(Assets.Data(),Data,Error) || !FFd2DosDatabase::BuildSourceRuntimeData(Assets.Data(),Data,SourceData,Error) ||
       !Game.LoadDatabase(Data) || !Context.Configure(Game,SourceData))
    {AddError(Error.IsEmpty()?TEXT("Unable to bind source clocks"):Error);return false;}
    auto Initial=Fixture->GetObjectField(TEXT("initial_clocks"));
    for(const auto& Pair:Initial->Values)
    {
        const uint32 Address=FCString::Strtoui64(*Pair.Key,nullptr,16);const int32 Width=Address==0x3a40||Address==0x3a04?1:4;
        Context.BindGlobal(Address,Width,static_cast<uint32>(Pair.Value->AsNumber()));
    }
    // The ISA fixture executes the actual F636 background branch with zero
    // terrain rows. Keep that same boundary; independent tile audits own tiles.
    auto RasterData=MakeShared<FJsonObject>();RasterData->Values=Assets.Data()->Values;TArray<TSharedPtr<FJsonValue>> Maps;
    for(const auto& Row:Assets.Data()->GetArrayField(TEXT("maps")))
    {
        auto Map=MakeShared<FJsonObject>();Map->Values=Row->AsObject()->Values;Map->SetNumberField(TEXT("width"),0);Map->SetNumberField(TEXT("height"),0);
        Maps.Add(MakeShared<FJsonValueObject>(Map));
    }
    RasterData->SetArrayField(TEXT("maps"),Maps);FFd2DosField Field;Field.Initialize(RasterData);Field.SetSourceContext(&Context);
    int32 CaseIndex=0;
    for(const auto& Value:Fixture->GetArrayField(TEXT("cases")))
    {
        const auto Row=Value->AsObject();const FString Op=Row->GetStringField(TEXT("op"));const double Seconds=(Row->GetNumberField(TEXT("tick"))+.125)*(65536./1193182.);
        const auto& Camera=Row->GetArrayField(TEXT("camera"));const auto& Scroll=Row->GetArrayField(TEXT("scroll"));
        const FIntPoint ScrollPixels(Scroll[0]->AsNumber(),Scroll[1]->AsNumber()),CameraPixels=FIntPoint(Camera[0]->AsNumber(),Camera[1]->AsNumber())*24+ScrollPixels;
        const int32 Resource=Row->GetIntegerField(TEXT("resource"));Field.SetBackgroundResource(Resource,Row->GetNumberField(TEXT("revision")));
        Field.SetBackgroundAlgorithmMap(Row->GetIntegerField(TEXT("algorithm")));Field.SetBackgroundScrollSpeed(Row->GetIntegerField(TEXT("speed")));
        FFd2IndexedCanvas Canvas;Canvas.Clear(37);
        if(Op==TEXT("full"))Field.AdvanceFieldAnimationClock(Seconds);
        if(Op==TEXT("full") || Op==TEXT("terrain"))Field.DrawBase(Resource,CameraPixels,Seconds,Assets,Canvas,ScrollPixels);
        if(Op==TEXT("full") || Op==TEXT("sprite"))Field.AdvanceSpriteClock(Seconds);
        TArray<uint8> Viewport;Viewport.Reserve(312*192);for(int32 Y=0;Y<192;++Y)Viewport.Append(Canvas.Pixels().GetData()+(Y+4)*320+4,312);
        FSHAHash Hash;FSHA1::HashBuffer(Viewport.GetData(),Viewport.Num(),Hash.Hash);
        TestEqual(FString::Printf(TEXT("Source raster case%d %s"),CaseIndex,*Op),Hash.ToString().ToLower(),Row->GetStringField(TEXT("viewport_sha1")));
        for(const auto& Pair:Row->GetObjectField(TEXT("clocks"))->Values)
        {
            const uint32 Address=FCString::Strtoui64(*Pair.Key,nullptr,16);const int32 Width=Address==0x3a40||Address==0x3a04?1:4;uint32 Actual=0;
            if(!Context.ReadGlobal(Address,Width,Actual).ok){AddError(FString::Printf(TEXT("Missing source clock %s"),*Pair.Key));return false;}
            TestEqual(FString::Printf(TEXT("Source clock case%d DS%s"),CaseIndex,*Pair.Key),Actual,static_cast<uint32>(Pair.Value->AsNumber()));
        }
        ++CaseIndex;
    }
    TestEqual(TEXT("All original instruction observations exercised"),CaseIndex,56);
    return true;
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFd2OriginalFieldHudTest,"Fd2.Dos.OriginalFieldHud",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FFd2OriginalFieldHudTest::RunTest(const FString&)
{
    FFd2DosAssets Assets;FString Error,Text;TSharedPtr<FJsonObject> Fixture;
    if(!Assets.Load(FPaths::ProjectContentDir()/TEXT("Dos"),Error) ||
       !FFileHelper::LoadFileToString(Text,*(FPaths::ProjectDir()/TEXT("Tests/Core/Fixtures/field-hud-source.json"))) ||
       !FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text),Fixture) || !Fixture)
    {AddError(Error.IsEmpty()?TEXT("Missing original1843B fixture"):Error);return false;}
    fd2::Database Data;fd2::SourceRuntimeData SourceData;
    if(!FFd2DosDatabase::Build(Assets.Data(),Data,Error) || !FFd2DosDatabase::BuildSourceRuntimeData(Assets.Data(),Data,SourceData,Error))
    {AddError(Error);return false;}
    int32 CaseIndex=0;
    for(const auto& Value:Fixture->GetArrayField(TEXT("cases")))
    {
        const auto Row=Value->AsObject();const int32 MapId=Row->GetIntegerField(TEXT("map"));
        fd2::Game Game;fd2::SourceRuntimeContext Context;
        const auto Expect=[this](fd2::CommandResult R)
        {if(!R.ok)AddError(UTF8_TO_TCHAR(R.message.c_str()));return R.ok;};
        if(!Expect(Game.LoadDatabase(Data)) || !Expect(Game.NewGame(0)) || !Expect(Context.Configure(Game,SourceData)) ||
           !Expect(Context.ReloadField(fd2::MapId(MapId),true)))return false;
        // Synthetic unit fields are the same explicit original ISA inputs;
        // source field cells, shape controls and compressed-image derivations
        // remain the real resource data. Other source slots are dead.
        for(const auto& Unit:Game.State().units)
            if(Context.WriteMemory(fd2::SourceRuntimeContext::UnitBuffer+Unit.slot.value*80+5,1,1)!=fd2::VmMemoryResult::Handled)
            {AddError(TEXT("Unable to bind original HUD unit vacancy"));return false;}
        const auto& Cursor=Row->GetArrayField(TEXT("cursor"));const auto& Camera=Row->GetArrayField(TEXT("camera"));
        const FIntPoint CursorCell(Cursor[0]->AsNumber(),Cursor[1]->AsNumber()),CameraPixels(Camera[0]->AsNumber()*24,Camera[1]->AsNumber()*24);
        const auto UnitWrite=[&](uint32 Offset,uint32 Val,int32 Width=1)
        {return Context.WriteMemory(fd2::SourceRuntimeContext::UnitBuffer+Offset,Width,Val)==fd2::VmMemoryResult::Handled;};
        if(!UnitWrite(0,CursorCell.X) || !UnitWrite(1,CursorCell.Y) ||
           !UnitWrite(5,Row->GetBoolField(TEXT("present"))?Row->GetIntegerField(TEXT("flags")):1) ||
           !UnitWrite(6,Row->GetIntegerField(TEXT("camp"))) || !UnitWrite(7,Row->GetIntegerField(TEXT("form"))) ||
           !UnitWrite(0x1f,Row->GetIntegerField(TEXT("race"))) || !UnitWrite(0x40,Row->GetIntegerField(TEXT("hp")),2) ||
           !UnitWrite(0x42,Row->GetIntegerField(TEXT("maximum")),2))
        {AddError(TEXT("Unable to bind original HUD unit input"));return false;}
        Context.BindGlobal(0x1aab,1,Row->GetBoolField(TEXT("enabled")));
        Context.BindGlobal(0x1aac,1,Row->GetBoolField(TEXT("source_gate")));
        Context.BindGlobal(0x1a0c,4,Row->GetIntegerField(TEXT("previous_left")));
        Context.BindGlobal(0x3c0b,4,Row->GetIntegerField(TEXT("phase")));
        FFd2DosField Field;Field.Initialize(Assets.Data());Field.SetSourceState(&Context.State());Field.SetSourceContext(&Context);
        Field.SetIconResourceResolver([&](int32){return Row->GetIntegerField(TEXT("icon_form"));});
        FFd2IndexedCanvas Canvas;Canvas.Clear(37);
        // Keeping Enabled=true separately checks the source1AAB byte itself.
        Field.DrawHud(MapId,CameraPixels,CursorCell,Game,Assets,Canvas,true);
        FSHAHash Hash;FSHA1::HashBuffer(Canvas.Pixels().GetData(),Canvas.Pixels().Num(),Hash.Hash);
        TestEqual(FString::Printf(TEXT("Original1843B raster case%d"),CaseIndex),Hash.ToString().ToLower(),Row->GetStringField(TEXT("pixels_sha1")));
        uint32 Left=0;Context.ReadGlobal(0x1a0c,4,Left);
        TestEqual(FString::Printf(TEXT("Original1843B sticky side case%d"),CaseIndex),Left,static_cast<uint32>(Row->GetIntegerField(TEXT("result_left"))));
        ++CaseIndex;
    }
    TestEqual(TEXT("Original HUD input cases"),CaseIndex,55);
    return true;
}
#endif
