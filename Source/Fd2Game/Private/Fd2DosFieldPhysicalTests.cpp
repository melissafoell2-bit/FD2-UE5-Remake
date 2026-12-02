#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "Misc/Paths.h"
#include "Misc/FileHelper.h"
#include "Misc/SecureHash.h"
#include "Serialization/JsonSerializer.h"
#include "Fd2DosFieldPhysical.h"
#include "Fd2SourceRuntime.h"

namespace
{
fd2::Database PhysicalPresentationFixture(int32 Scenario)
{
    fd2::Database D;D.sourceVariant="synthetic-physical-caller-with-original-weapon-art";
    fd2::Item W;W.id=fd2::ItemId(0);W.type=1;W.consumable=false;W.hit=Scenario==1?0:200; // Source1C470 reads unsigned16: negative values wrap into guaranteed hits.
    W.special=Scenario==0?3:Scenario==1?2:Scenario==2?4:0;W.specialChance=100;D.items.push_back(W);
    fd2::Item Counter=W;Counter.id=fd2::ItemId(1);Counter.hit=200;Counter.special=0;Counter.rangeMin=Counter.rangeMax=Scenario==3?1:2;D.items.push_back(Counter);
    fd2::Unit P;P.character=fd2::CharacterId(0);P.form=fd2::ResourceIndex(0);P.cell={2,2};P.hp=P.maxHp=1000;
    P.baseAttack=36;P.baseDefense=10;P.baseDexterity=1;P.inventory[0]={0x40,fd2::ItemId(1)};P.status[4]=0;
    D.initialParty={P};fd2::Map M;M.id=fd2::MapId(0);M.width=M.height=8;M.terrain.assign(64,0);D.maps.push_back(M);
    fd2::Chapter C;C.id=fd2::ChapterId(1);C.map=M.id;C.playerStarts={{2,2}};
    auto E=P;E.character=fd2::CharacterId(-1);E.form=fd2::ResourceIndex(96);E.camp=fd2::Camp::Enemy;E.cell={3,2};
    E.sourceRecord=fd2::RosterRecordIndex(0);E.inventory[0]={0x40,fd2::ItemId(0)};E.status={};
    C.spawns.push_back({E,-1,1,-1,true});D.chapters.push_back(C);return D;
}
fd2::SourceRuntimeData PhysicalSourceFixture()
{
    fd2::SourceRuntimeData S;S.introEntries.fill(1);S.outroEntries.fill(1);S.gateEntries.fill(1);S.eventEntries.fill(1);
    fd2::SourceFieldData F;F.map=fd2::MapId(0);F.width=F.height=8;F.control.assign(0x83,0);F.control[1]=1;
    F.cells.assign(4+64*4,0);F.cells[0]=F.cells[2]=8;F.shapeControls.assign(4,0);S.fields.push_back(F);return S;
}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFd2OriginalPhysicalBarTest,"Fd2.Dos.OriginalPhysicalBar",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FFd2OriginalPhysicalBarTest::RunTest(const FString&)
{
    FFd2DosAssets Assets;FString Error,Text;TSharedPtr<FJsonObject> Fixture;
    if(!Assets.Load(FPaths::ProjectContentDir()/TEXT("Dos"),Error)||
       !FFileHelper::LoadFileToString(Text,*(FPaths::ProjectDir()/TEXT("Tests/Core/Fixtures/field-physical-bars-source.json")))||
       !FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text),Fixture)||!Fixture)
    {AddError(Error.IsEmpty()?TEXT("Missing original1BE81 raster fixture"):Error);return false;}
    for(const auto& Value:Fixture->GetArrayField(TEXT("cases")))
    {
        const auto C=Value->AsObject();FFd2IndexedCanvas Canvas;Canvas.Clear(37);
        if(!FFd2DosFieldPhysical::DrawBar(Canvas,Assets,{C->GetIntegerField(TEXT("x")),C->GetIntegerField(TEXT("y"))},C->GetIntegerField(TEXT("length"))))
        {AddError(TEXT("Missing original1BE81 image"));return false;}
        FSHAHash Hash;FSHA1::HashBuffer(Canvas.Pixels().GetData(),Canvas.Pixels().Num(),Hash.Hash);
        TestEqual(TEXT("Exact original1BE81 full VGA raster"),Hash.ToString().ToLower(),C->GetStringField(TEXT("pixels_sha1")));
    }
    if(!FFileHelper::LoadFileToString(Text,*(FPaths::ProjectDir()/TEXT("Tests/Core/Fixtures/field-physical-layout-source.json")))||
       !FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text),Fixture)||!Fixture)
    {AddError(TEXT("Missing actual1C372 position matrix"));return false;}
    for(const auto& Value:Fixture->GetArrayField(TEXT("positions")))
    {
        const auto C=Value->AsObject();fd2::Unit U;
        const auto& Cell=C->GetArrayField(TEXT("unit"));const auto& Camera=C->GetArrayField(TEXT("camera"));const auto& Position=C->GetArrayField(TEXT("position"));
        U.cell={static_cast<int32>(Cell[0]->AsNumber()),static_cast<int32>(Cell[1]->AsNumber())};U.facing=C->GetIntegerField(TEXT("facing"));
        const auto P=FFd2DosFieldPhysical::PanelPosition(U,{static_cast<int32>(Camera[0]->AsNumber())*24,static_cast<int32>(Camera[1]->AsNumber())*24});
        TestEqual(TEXT("Original1C372 panel X"),P.X,static_cast<int32>(Position[0]->AsNumber()));
        TestEqual(TEXT("Original1C372 panel Y"),P.Y,static_cast<int32>(Position[1]->AsNumber()));
    }
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFd2OriginalFieldPhysicalTest,"Fd2.Dos.OriginalFieldPhysical",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FFd2OriginalFieldPhysicalTest::RunTest(const FString&)
{
    FFd2DosAssets Assets;FString Error;
    if(!Assets.Load(FPaths::ProjectContentDir()/TEXT("Dos"),Error)){AddError(Error);return false;}
    const auto Check=[this](fd2::CommandResult R){if(!R.ok)AddError(UTF8_TO_TCHAR(R.message.c_str()));return R.ok;};
    for(int32 Scenario=0;Scenario<4;++Scenario)
    {
        std::string Baseline;TArray<int32> BaselineAudio;
        for(double Delta:{.001,.25})
        {
            fd2::Game G;fd2::SourceRuntimeContext Context;
            if(!Check(G.LoadDatabase(PhysicalPresentationFixture(Scenario)))||!Check(G.NewGame(21))||
               !Check(Context.Configure(G,PhysicalSourceFixture()))||!Check(Context.ReloadField(fd2::MapId(0),true))||
               !Check(G.EndPhase())||!Check(G.EndPhase())||!Check(Context.BindGlobal(0x3af9,1,1))||
               !Check(Context.BindGlobal(0x3c07,4,0))||!Check(Context.BindGlobal(0x3c0b,4,0)))return false;
            // The synthetic host fixes both source icon phases to zero; real Story owns these globals.
            fd2::RuntimeSlot Actor;for(const auto& U:G.State().units)if(U.camp==fd2::Camp::Enemy)Actor=U.slot;
            if(!Check(G.Attack(Actor,fd2::RuntimeSlot(0))))return false;
            FFd2DosFieldPhysical Fx;if(!Fx.Initialize(Assets.Data(),Error)){AddError(Error);return false;}
            int32 Full=0;FFd2FieldEffectHost Host;Host.CursorCell={2,2};Host.ReadSlowPhase=[](){return 0;};
            Host.SourceIconResource=[&](int32 Slot){return G.FindUnit(fd2::RuntimeSlot(Slot))->form.value;};
            Host.DrawField=[&](FFd2IndexedCanvas& C,EFd2FieldEffectDrawPart Part,double Time)
            {
                if(Part==EFd2FieldEffectDrawPart::Full)++Full;
                if(Part!=EFd2FieldEffectDrawPart::UnitsAndForeground)C.Clear(37);
                if(Part!=EFd2FieldEffectDrawPart::TerrainOnly)for(const auto& U:G.State().units)
                    if(const auto* Im=Assets.Image(FString::Printf(TEXT("icons/%04d"),U.form.value*12+U.facing*3)))C.Blit(*Im,4+U.cell.x*24,4+U.cell.y*24-6);
            };
            FFd2IndexedCanvas C;if(const auto* Pal=Assets.Palette(TEXT("master")))C.SetPalette(*Pal);
            if(!Fx.Begin(G,Assets,Context,C,Host)){AddError(Fx.Error());return false;}
            const auto Rng=G.State().rng;
            if(!Fx.Advance(.270-1.e-6)){AddError(Fx.Error());return false;}Fx.Render(C);
            TestEqual(TEXT("Original panel250ms and facing reset20ms precede RNG"),G.State().rng,Rng);
            TestEqual<fd2::Number>(TEXT("Initial panels precede HP calculation"),G.FindUnit(fd2::RuntimeSlot(0))->hp,1000);
            const auto Before=G.Serialize(),BeforeSource=Context.Serialize();const auto Pixels=C.Pixels();
            for(int32 I=0;I<3;++I)Fx.Render(C);
            TestTrue(TEXT("Physical field repaint has no hidden rules/clock writes"),Before==G.Serialize()&&BeforeSource==Context.Serialize()&&Pixels==C.Pixels());
            bool SawImpact=false,SawPalette=false;int32 Iterations=0;TArray<int32> Sounds;
            for(;Iterations<12000&&Fx.Active();++Iterations)
            {
                if(!Fx.Advance(Delta)){AddError(Fx.Error());return false;}Fx.Render(C);
                const auto& F=G.State().pending.fieldPhysical;
                if(F.stage==fd2::FieldPhysicalStage::Impact)
                {SawImpact=true;TestEqual(TEXT("HP is committed completely before impact/bar frames"),G.FindUnit(F.target)->hp,F.finalHp);TestFalse(TEXT("Impact has not set the original death flag"),G.FindUnit(F.target)->dead);}
                if(F.stage==fd2::FieldPhysicalStage::PoisonFlash||F.stage==fd2::FieldPhysicalStage::CriticalFlash)
                {SawPalette=true;TestEqual(TEXT("Accuracy/damage waits for source palette flashes"),G.FindUnit(F.target)->hp,F.initialHp);}
                for(const auto& Cue:Fx.DrainAudio())Sounds.Add(Cue.Sub);
            }
            TestTrue(TEXT("Simplified caller completes bounded presentation"),Iterations<12000);
            TestEqual(TEXT("Ten original panel frames"),Fx.Diagnostics()->GetIntegerField(TEXT("panel_frames")),10);
            TestTrue(TEXT("Original weapon impact frames emitted"),Fx.Diagnostics()->GetIntegerField(TEXT("impact_frames"))>0);
            TestTrue(TEXT("Source field physical returns at cleanup boundary"),G.State().pending.steps[G.State().pending.cursor].kind==fd2::StepKind::PhysicalCleanup);
            if(Delta<.01){TestTrue(TEXT("A real committed impact was observed"),SawImpact);if(Scenario==1||Scenario==2)TestTrue(TEXT("Poison/critical palette boundary observed"),SawPalette);}
            if(Scenario==0)TestEqual(TEXT("Simplified OR repetition performs two strikes"),Fx.Diagnostics()->GetIntegerField(TEXT("strikes")),2);
            if(Scenario==1)for(int32 Sub:Sounds)TestEqual(TEXT("MISS replaces every non255 impact sound by4"),Sub,4);
            TestFalse(TEXT("Postbattle owner retains pending action"),G.FindUnit(Actor)->acted);
            if(Baseline.empty()){Baseline=G.Serialize();BaselineAudio=Sounds;}
            else {TestTrue(TEXT("Catchup preserves full physical state/RNG"),G.Serialize()==Baseline);TestTrue(TEXT("Catchup preserves original impact sound order"),Sounds==BaselineAudio);}
        }
    }
    return true;
}
#endif
