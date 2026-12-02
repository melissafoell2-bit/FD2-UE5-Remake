#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "Misc/Paths.h"
#include "Misc/FileHelper.h"
#include "Misc/SecureHash.h"
#include "Serialization/JsonSerializer.h"
#include "Fd2DosFieldEffects.h"

namespace
{
constexpr double OriginalBiosTick=65536.0/1193182.0;
fd2::Database FieldPresentationFixture()
{
    // Synthetic rule state deliberately isolates presentation boundaries. All
    // sprite frames, palettes, sound bindings and timing tables are real DOS.
    fd2::Database D;D.sourceVariant="synthetic-field-presentation-with-pinned-DOS-assets";
    D.magicResistance.fill(10);
    for(int I=0;I<36;++I)
    {
        fd2::Spell S;S.id=fd2::SpellId(I);S.damage=40;S.hitRate=100;S.distance=8;S.mpCost=I==17?3:5;S.area=0;
        S.target=(I>=13&&I<=21)||I==23||I==25||I==33||I==34?fd2::TargetKind::Friendly:fd2::TargetKind::Hostile;
        D.spells.push_back(S);
    }
    // This actual source kind/amount combination is item38. Its field art
    // uses style1 but its caller always selects the ice consumer1A20F.
    fd2::Item Ice;Ice.id=fd2::ItemId(38);Ice.effectKind=21;Ice.effectAmount=1;
    Ice.target=fd2::TargetKind::Hostile;Ice.useDistance=8;Ice.useArea=0;D.items.push_back(Ice);
    fd2::Unit A;A.character=fd2::CharacterId(0);A.form=fd2::ResourceIndex(0);A.cell={1,1};A.hp=20;A.maxHp=100;A.mp=80;A.maxMp=100;
    A.baseAttack=22;A.baseDefense=15;A.baseDexterity=20;A.level=10;A.job=1;A.spellMask=(std::uint64_t{1}<<36)-1;
    A.inventory[0]={0,fd2::ItemId(38)};
    fd2::Unit Ally=A;Ally.character=fd2::CharacterId(1);Ally.form=fd2::ResourceIndex(1);Ally.cell={2,1};Ally.hp=98;Ally.mp=99;
    D.initialParty={A,Ally};
    fd2::Map M;M.id=fd2::MapId(0);M.width=8;M.height=8;M.terrain.assign(64,0);D.maps.push_back(M);
    fd2::Chapter C;C.id=fd2::ChapterId(1);C.map=M.id;C.playerStarts={{1,1},{2,1}};
    fd2::Unit E=Ally;E.character=fd2::CharacterId(-1);E.form=fd2::ResourceIndex(96);E.camp=fd2::Camp::Enemy;E.cell={4,1};E.hp=100;E.sourceRecord=fd2::RosterRecordIndex(0);E.inventory={};
    C.spawns.push_back({E,-1,1,-1,true});D.chapters.push_back(C);return D;
}
fd2::SourceRuntimeData FieldPresentationSourceFixture()
{
    fd2::SourceRuntimeData D;D.introEntries.fill(1);D.outroEntries.fill(1);D.gateEntries.fill(1);D.eventEntries.fill(1);
    fd2::SourceFieldData F;F.map=fd2::MapId(0);F.width=8;F.height=8;F.control.assign(0x83,0);F.control[1]=2;
    F.cells.assign(4+8*8*4,0);F.cells[0]=8;F.cells[2]=8;F.shapeControls.assign(4,0);D.fields.push_back(F);return D;
}
bool ReadQuakeFixture(const FFd2DosAssets& Assets,int32 MapId,fd2::Database& D,fd2::SourceRuntimeData& S)
{
    for(const auto& Value:Assets.Data()->GetArrayField(TEXT("maps")))
    {
        const auto M=Value->AsObject();if(M->GetIntegerField(TEXT("id"))!=MapId)continue;
        const auto Bytes=[](const FString& Hex)
        {
            std::vector<std::uint8_t> Result;Result.reserve(Hex.Len()/2);
            for(int32 I=0;I+1<Hex.Len();I+=2)Result.push_back(FCString::Strtoui64(*Hex.Mid(I,2),nullptr,16));
            return Result;
        };
        D=FieldPresentationFixture();S=FieldPresentationSourceFixture();
        auto& Rules=D.maps.front();Rules.id=fd2::MapId(MapId);Rules.width=M->GetIntegerField(TEXT("width"));Rules.height=M->GetIntegerField(TEXT("height"));
        Rules.terrain.assign(Rules.width*Rules.height,0);D.chapters.front().map=Rules.id;
        auto& F=S.fields.front();F.map=Rules.id;F.width=Rules.width;F.height=Rules.height;
        F.cells=Bytes(M->GetStringField(TEXT("field_raw_hex")));F.shapeControls=Bytes(M->GetStringField(TEXT("shape_controls_raw_hex")));
        return true;
    }
    return false;
}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFd2OriginalFieldEffectTest,"Fd2.Dos.OriginalFieldEffects",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FFd2OriginalFieldEffectTest::RunTest(const FString&)
{
    FFd2DosAssets Assets;FString Error;
    if(!Assets.Load(FPaths::ProjectContentDir()/TEXT("Dos"),Error)){AddError(Error);return false;}
    const auto Expect=[this](fd2::CommandResult R,const TCHAR* What)
    {if(!R.ok){AddError(FString(What)+TEXT(": ")+UTF8_TO_TCHAR(R.message.c_str()));return false;}return true;};
    for(int32 Scenario=0;Scenario<4;++Scenario)
    {
        std::string PreviousSave;TArray<int32> PreviousAudio;
        for(const double Delta:{.001,.25})
        {
            fd2::Game G;fd2::SourceRuntimeContext Context;
            if(!Expect(G.LoadDatabase(FieldPresentationFixture()),TEXT("fixture database"))||!Expect(G.NewGame(0),TEXT("fixture game"))||
               !Expect(Context.Configure(G,FieldPresentationSourceFixture()),TEXT("fixture source context"))||
               !Expect(Context.ReloadField(fd2::MapId(0),true),TEXT("source field owner")))return false;
            FFd2DosFieldEffects Fx;if(!Fx.Initialize(Assets.Data(),Error)){AddError(Error);return false;}
            int32 Full=0,Terrain=0,Units=0,Slow=2;TArray<double> FullTimes;
            FFd2FieldEffectHost Host;Host.CursorCell={2,1};Host.ReadSlowPhase=[&](){return Slow;};
            // Deliberately resolve one fixture slot to a resource different
            // from Unit.form. This tests the cache-owner bridge, not raw+2.
            Host.SourceIconResource=[&](int32 Slot){return Scenario==0&&Slot==1?2:G.FindUnit(fd2::RuntimeSlot(Slot))->form.value;};
            Host.DrawField=[&](FFd2IndexedCanvas& Canvas,EFd2FieldEffectDrawPart Part,double Time)
            {
                if(Part==EFd2FieldEffectDrawPart::Full){++Full;FullTimes.Add(Time);}
                if(Part==EFd2FieldEffectDrawPart::TerrainOnly)++Terrain;
                if(Part==EFd2FieldEffectDrawPart::UnitsAndForeground)++Units;
                if(Part!=EFd2FieldEffectDrawPart::UnitsAndForeground)Canvas.Clear(37);
                if(Part!=EFd2FieldEffectDrawPart::TerrainOnly)for(const auto& U:G.State().units)if(!U.dead)
                    if(const auto* Im=Assets.Image(FString::Printf(TEXT("icons/%04d"),U.form.value*12+Slow)))Canvas.Blit(*Im,4+U.cell.x*24,4+U.cell.y*24-6);
            };
            FFd2IndexedCanvas Canvas;if(const auto* Pal=Assets.Palette(TEXT("master")))Canvas.SetPalette(*Pal);
            Host.DrawField(Canvas,EFd2FieldEffectDrawPart::Full,0.);Full=0;FullTimes.Empty();
            fd2::FieldEffectCaller Caller=fd2::FieldEffectCaller::PlayerSpell;
            if(Scenario==2){Caller=fd2::FieldEffectCaller::Item;if(!Expect(G.UseItem(fd2::RuntimeSlot(0),0,{4,1}),TEXT("actual kind21/style1 item combination")))return false;}
            else
            {
                const int32 Spell=Scenario==0?13:Scenario==1?17:34;
                if(!Expect(G.Cast(fd2::RuntimeSlot(0),fd2::SpellId(Spell),{2,1}),TEXT("legal synthetic field cast")))return false;
                if(Scenario==3){Caller=fd2::FieldEffectCaller::SummonTail;if(!TestTrue(TEXT("outer summon source cost"),G.AdvanceAction()))return false;}
            }
            const int32 InitialMp=G.FindUnit(fd2::RuntimeSlot(0))->mp;
            if(!Fx.Begin(G,Assets,Context,Caller,Canvas,Host)){AddError(Fx.Error());return false;}
            TArray<int32> Sounds;const auto Drain=[&](){for(const auto& C:Fx.DrainAudio())Sounds.Add(C.Stop?-1:C.Sub);};Drain();
            if(Scenario==0)
            {
                // Actual1AE10(8 ticks),1F5F9(480ms),19C14(7 ticks),
                //19A22(10 ticks): neither cost nor target RNG can precede it.
                const double BeforeCost=25*OriginalBiosTick+.48;
                if(!Fx.Advance(BeforeCost-1e-6)){AddError(Fx.Error());return false;}Drain();
                TestEqual<fd2::Number>(TEXT("healing visuals preserve target HP"),G.FindUnit(fd2::RuntimeSlot(1))->hp,98);
                TestEqual<fd2::Number>(TEXT("healing visuals preserve caster MP"),G.FindUnit(fd2::RuntimeSlot(0))->mp,80);
                TestEqual(TEXT("healing visual consumes no random"),G.State().rng,static_cast<std::uint16_t>(0));
                TestEqual(TEXT("pure FEF1 beam redraws"),Units,16);
                TestEqual(TEXT("beam terrain snapshot drawn once"),Terrain,1);
                const auto StateBefore=G.Serialize();const auto InfoBefore=Fx.Diagnostics();
                Fx.Render(Canvas);const auto Pixels=Canvas.Pixels();const auto Palette=Canvas.PaletteColors();
                if(const auto* OriginalIcon=Assets.Image(TEXT("icons/0026")))
                {
                    const auto* TemplateIcon=Assets.Image(TEXT("icons/0014"));
                    if(!TemplateIcon){AddError(TEXT("Missing template icon counterexample"));return false;}
                    int32 Ink=INDEX_NONE;for(int32 P=0;P<OriginalIcon->Coverage.Num();++P)
                        if(OriginalIcon->Coverage[P]&&!TemplateIcon->Coverage[P]){Ink=P;break;}
                    if(!TestTrue(TEXT("cache-resolved icon has ink absent from the form template"),Ink>=0))return false;
                    TestEqual(TEXT("4B86F uses stride low byteC8, not requested style colorC0"),Canvas.Pixels()[(22+Ink/24)*320+52+Ink%24],static_cast<uint8>(200));
                }
                else {AddError(TEXT("Missing original actor flash fixture"));return false;}
                for(int32 I=0;I<5;++I)Fx.Render(Canvas);
                TestTrue(TEXT("repaint does not advance source state"),G.Serialize()==StateBefore);
                TestTrue(TEXT("repaint preserves every cached index and DAC entry"),Pixels==Canvas.Pixels()&&Palette==Canvas.PaletteColors());
                TestEqual(TEXT("repaint does not consume presentation time"),Fx.Diagnostics()->GetNumberField(TEXT("elapsed_seconds")),InfoBefore->GetNumberField(TEXT("elapsed_seconds")));
                if(!Fx.Advance(2e-6)){AddError(Fx.Error());return false;}Drain();
                TestEqual<fd2::Number>(TEXT("HP write occurs only after the original visual boundary"),G.FindUnit(fd2::RuntimeSlot(1))->hp,100);
                TestEqual<fd2::Number>(TEXT("one literal MP charge at1F2A9"),G.FindUnit(fd2::RuntimeSlot(0))->mp,75);
                TestEqual<fd2::Number>(TEXT("numbers display raw37 while HP clamps to100"),G.State().pending.field.receipts.front().amount,37);
                const auto ReceiptDiag=Fx.Diagnostics();const auto& Groups=ReceiptDiag->GetArrayField(TEXT("receipt_groups"));
                if(!TestEqual(TEXT("one original healing group copied"),Groups.Num(),1))return false;
                const auto Group=Groups[0]->AsObject();
                const auto Receipt=Group->GetArrayField(TEXT("target_receipts"))[0]->AsObject();
                TestEqual(TEXT("read-only healing receipt preserves source raw amount"),Receipt->GetIntegerField(TEXT("display_amount")),37);
                TestEqual(TEXT("read-only healing receipt preserves HP before"),Receipt->GetIntegerField(TEXT("hp_before")),98);
                TestEqual(TEXT("read-only healing receipt preserves clamped HP after"),Receipt->GetIntegerField(TEXT("hp_after")),100);
                TestTrue(TEXT("field receipt does not invent battle hit markers"),Receipt->GetArrayField(TEXT("hits")).IsEmpty());
                TestFalse(TEXT("floating numbers precede acted flag"),G.FindUnit(fd2::RuntimeSlot(0))->acted);
            }
            if(Scenario==1)
            {
                if(!Fx.Advance(8*OriginalBiosTick+1e-6)){AddError(Fx.Error());return false;}Drain();
                TestEqual<fd2::Number>(TEXT("buff17 source wrapper charges literal18 before its overlay"),G.FindUnit(fd2::RuntimeSlot(0))->mp,75);
                TestEqual<fd2::Number>(TEXT("buff target waits for overlay and flash"),G.FindUnit(fd2::RuntimeSlot(1))->attack,22);
            }
            int32 Iterations=0;
            while(Fx.Active() && Iterations++<12000){if(!Fx.Advance(Delta)){AddError(Fx.Error());return false;}Fx.Render(Canvas);Drain();}
            TestTrue(TEXT("field presentation completes under bounded catchup"),Iterations<12000);
            TestFalse(TEXT("caller action is completed"),G.HasPendingAction());
            const auto Diag=Fx.Diagnostics();
            TestEqual(TEXT("all original number frames are presented"),Diag->GetIntegerField(TEXT("floating_frames")),Scenario==3?66:22);
            if(Scenario==0)
            {
                TestEqual(TEXT("source healing overlay length"),Diag->GetIntegerField(TEXT("overlay_frames")),7);
                TestEqual(TEXT("source healing five flash pairs"),Diag->GetIntegerField(TEXT("flash_pairs")),5);
                TestTrue(TEXT("source healing cue order"),Sounds==TArray<int32>({0,11,12,1,-1}));
                const auto& Groups=Diag->GetArrayField(TEXT("receipt_groups"));
                TestEqual(TEXT("healing receipt survives original pending cleanup"),Groups.Num(),1);
                TestEqual(TEXT("source result remains raw37 after cleanup"),Groups[0]->AsObject()->GetArrayField(TEXT("target_receipts"))[0]->AsObject()->GetIntegerField(TEXT("display_amount")),37);
            }
            if(Scenario==2)
            {
                TestEqual(TEXT("kind21 chooses eight90ms ice scenes"),Diag->GetIntegerField(TEXT("ice_frames")),8);
                TestEqual(TEXT("kind21 style1 never borrows spell1 color consumer"),Diag->GetIntegerField(TEXT("color_cycle_frames")),0);
                TestEqual<fd2::Number>(TEXT("reusable area item does not spend MP"),G.FindUnit(fd2::RuntimeSlot(0))->mp,InitialMp);
                TestTrue(TEXT("source kind21 remains in inventory"),G.FindUnit(fd2::RuntimeSlot(0))->inventory[0].item==fd2::ItemId(38));
            }
            if(Scenario==3)
            {
                TestEqual(TEXT("summon34 original8+12+11 overlays"),Diag->GetIntegerField(TEXT("overlay_frames")),31);
                TestEqual(TEXT("summon34 has three separate flash groups"),Diag->GetIntegerField(TEXT("flash_pairs")),15);
                TestEqual<fd2::Number>(TEXT("summon tail never charges MP again"),G.FindUnit(fd2::RuntimeSlot(0))->mp,InitialMp);
                const auto& Groups=Diag->GetArrayField(TEXT("receipt_groups"));
                if(!TestEqual(TEXT("three original summon groups stay separate"),Groups.Num(),3))return false;
                for(int32 I=0;I<3;++I)TestEqual(TEXT("original whole-group effect order retained"),Groups[I]->AsObject()->GetIntegerField(TEXT("spell")),17+I);
            }
            if(PreviousSave.empty()){PreviousSave=G.Serialize();PreviousAudio=Sounds;}
            else {TestTrue(TEXT("fine/coarse clocks preserve complete rule and RNG state"),G.Serialize()==PreviousSave);TestTrue(TEXT("fine/coarse clocks preserve original audio order"),Sounds==PreviousAudio);}
        }
    }
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFd2OriginalEarthquakeTest,"Fd2.Dos.OriginalFieldEarthquake",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FFd2OriginalEarthquakeTest::RunTest(const FString&)
{
    FFd2DosAssets Assets;FString Error,Text;TSharedPtr<FJsonObject> Fixture;
    if(!Assets.Load(FPaths::ProjectContentDir()/TEXT("Dos"),Error) ||
       !FFileHelper::LoadFileToString(Text,*(FPaths::ProjectDir()/TEXT("Tests/Core/Fixtures/field-earthquake-source.json"))) ||
       !FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text),Fixture) || !Fixture)
    {AddError(Error.IsEmpty()?TEXT("Missing original i386 quake fixture"):Error);return false;}
    int32 Cases=0;
    for(const auto& Value:Fixture->GetArrayField(TEXT("cases")))
    {
        const auto Row=Value->AsObject();const int32 Map=Row->GetIntegerField(TEXT("map")),Scene=Row->GetIntegerField(TEXT("scene"));
        fd2::Database D;fd2::SourceRuntimeData S;fd2::Game G;fd2::SourceRuntimeContext Context;
        if(!ReadQuakeFixture(Assets,Map,D,S)||!G.LoadDatabase(D)||!G.NewGame(0)||!Context.Configure(G,S)||!Context.ReloadField(fd2::MapId(Map),true)||
           !G.Cast(fd2::RuntimeSlot(0),fd2::SpellId(10),{4,1}))
        {AddError(TEXT("Unable to prepare original quake fixture"));return false;}
        FFd2DosFieldEffects Fx;if(!Fx.Initialize(Assets.Data(),Error)){AddError(Error);return false;}
        FFd2IndexedCanvas Canvas;Canvas.Clear(37);int32 UnitsOnly=0;
        const auto& Camera=Row->GetArrayField(TEXT("camera"));FFd2FieldEffectHost Host;
        Host.CameraPixels=FIntPoint(Camera[0]->AsNumber(),Camera[1]->AsNumber())*24;Host.CursorCell={4,1};Host.ReadSlowPhase=[](){return 2;};
        // The original ISA fixture isolates1CCA0. Both observations omit the
        // subsequent FF28 unit pixels, while still checking its three calls.
        Host.DrawField=[&](FFd2IndexedCanvas& Out,EFd2FieldEffectDrawPart Part,double)
        {if(Part==EFd2FieldEffectDrawPart::UnitsOnly)++UnitsOnly;else if(Part==EFd2FieldEffectDrawPart::Full || Part==EFd2FieldEffectDrawPart::TerrainOnly)Out.Clear(37);};
        if(!Fx.Begin(G,Assets,Context,fd2::FieldEffectCaller::PlayerSpell,Canvas,Host)||!Fx.Advance(8*OriginalBiosTick+.001+Scene*.01))
        {AddError(Fx.Error());return false;}
        Fx.Render(Canvas);FSHAHash Hash;FSHA1::HashBuffer(Canvas.Pixels().GetData(),Canvas.Pixels().Num(),Hash.Hash);
        TestEqual(FString::Printf(TEXT("Original110E4/1CCA0 raster case%d"),Cases),Hash.ToString().ToLower(),Row->GetStringField(TEXT("pixels_sha1")));
        TestEqual(TEXT("Quake builds all three scenes with pure FF28 calls"),UnitsOnly,3);
        TestEqual<fd2::Number>(TEXT("Quake charges once before scene sampling"),G.FindUnit(fd2::RuntimeSlot(0))->mp,75);
        TestEqual<fd2::Number>(TEXT("Quake pixels precede damage"),G.FindUnit(fd2::RuntimeSlot(2))->hp,100);
        TestEqual(TEXT("Quake sampler consumes no gameplay RNG"),G.State().rng,static_cast<uint16>(0));
        ++Cases;
    }
    TestEqual(TEXT("All original quake raster observations exercised"),Cases,36);
    for(int32 Spell=10;Spell<=12;++Spell)
    {
        std::string Previous;TArray<int32> PreviousSounds;
        for(double Delta:{.001,.25})
        {
            fd2::Database D;fd2::SourceRuntimeData S;fd2::Game G;fd2::SourceRuntimeContext Context;
            if(!ReadQuakeFixture(Assets,0,D,S)||!G.LoadDatabase(D)||!G.NewGame(0)||!Context.Configure(G,S)||!Context.ReloadField(fd2::MapId(0),true)||
               !G.Cast(fd2::RuntimeSlot(0),fd2::SpellId(Spell),{4,1}))return false;
            FFd2DosFieldEffects Fx;if(!Fx.Initialize(Assets.Data(),Error)){AddError(Error);return false;}
            FFd2IndexedCanvas Canvas;Canvas.Clear(37);FFd2FieldEffectHost Host;Host.CursorCell={4,1};Host.ReadSlowPhase=[](){return 2;};
            int32 Prelude=0;bool PreludeBeforeCost=true;
            Host.DrawField=[&](FFd2IndexedCanvas& Out,EFd2FieldEffectDrawPart Part,double)
            {
                if(Part==EFd2FieldEffectDrawPart::UnitsAndForeground){++Prelude;PreludeBeforeCost&=G.FindUnit(fd2::RuntimeSlot(0))->mp==80;}
                if(Part==EFd2FieldEffectDrawPart::Full || Part==EFd2FieldEffectDrawPart::TerrainOnly)Out.Clear(37);
            };
            if(!Fx.Begin(G,Assets,Context,fd2::FieldEffectCaller::PlayerSpell,Canvas,Host)||!Fx.Advance(8*OriginalBiosTick+.6-1e-6))
            {AddError(Fx.Error());return false;}
            TestEqual<fd2::Number>(TEXT("Sixty original quake frames precede HP write"),G.FindUnit(fd2::RuntimeSlot(2))->hp,100);
            TestTrue(TEXT("11/12 ellipse prelude is before MP charge"),PreludeBeforeCost);
            TestEqual(TEXT("11/12 has ten no-wait ellipse copies"),Prelude,Spell==10?0:10);
            TArray<int32> Sounds;for(const auto& Cue:Fx.DrainAudio())Sounds.Add(Cue.Stop?-1:Cue.Sub);
            if(!Fx.Advance(2e-6)){AddError(Fx.Error());return false;}
            TestTrue(TEXT("Damage is committed after the quake sequence"),G.FindUnit(fd2::RuntimeSlot(2))->hp<100);
            TestFalse(TEXT("Damage floating numbers precede caller acted flag"),G.FindUnit(fd2::RuntimeSlot(0))->acted);
            int32 Iterations=0;
            while(Fx.Active() && Iterations++<3000)
            {if(!Fx.Advance(Delta)){AddError(Fx.Error());return false;}for(const auto& Cue:Fx.DrainAudio())Sounds.Add(Cue.Stop?-1:Cue.Sub);}
            TestFalse(TEXT("Quake finishes original caller action"),G.HasPendingAction());
            TestEqual(TEXT("All sixty ten-millisecond quake copies"),Fx.Diagnostics()->GetIntegerField(TEXT("earthquake_frames")),60);
            TestEqual(TEXT("All quake damage-number frames"),Fx.Diagnostics()->GetIntegerField(TEXT("floating_frames")),22);
            TArray<int32> Expected={0};if(Spell!=10)Expected.Add(2);for(int32 I=0;I<8;++I)Expected.Add(13);Expected.Add(-1);
            TestTrue(TEXT("Original quake sound order"),Sounds==Expected);
            if(Previous.empty()){Previous=G.Serialize();PreviousSounds=Sounds;}
            else {TestTrue(TEXT("Quake fine/coarse steps preserve rules and RNG"),Previous==G.Serialize());TestTrue(TEXT("Quake fine/coarse steps preserve sounds"),PreviousSounds==Sounds);}
        }
    }
    return true;
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFd2OriginalTeleportTest,"Fd2.Dos.OriginalFieldTeleport",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FFd2OriginalTeleportTest::RunTest(const FString&)
{
    FFd2DosAssets Assets;FString Error,Text;TSharedPtr<FJsonObject> Phases,Focus;
    const auto Load=[&](const TCHAR* Name,TSharedPtr<FJsonObject>& Out)
    {return FFileHelper::LoadFileToString(Text,*(FPaths::ProjectDir()/TEXT("Tests/Core/Fixtures")/Name))&&FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text),Out)&&Out;};
    if(!Assets.Load(FPaths::ProjectContentDir()/TEXT("Dos"),Error)||!Load(TEXT("field-teleport-source.json"),Phases)||!Load(TEXT("field-teleport-focus-source.json"),Focus))
    {AddError(Error.IsEmpty()?TEXT("Missing original teleport instruction fixtures"):Error);return false;}
    const auto Setup=[&](fd2::Game& G,fd2::SourceRuntimeContext& C,fd2::Cell Target,fd2::Cell Actor,bool Item)
    {
        auto D=FieldPresentationFixture();auto S=FieldPresentationSourceFixture();
        D.maps[0].width=D.maps[0].height=24;D.maps[0].terrain.assign(576,0);D.spells[23].distance=63;
        D.initialParty[0].cell=Target;D.initialParty[1].cell=Actor;D.initialParty[1].sourceIdentityByte8=24;
        D.chapters[0].playerStarts={Target,Actor};D.chapters[0].spawns.clear();
        if(Item){D.items[0].effectKind=23;D.items[0].effectAmount=0;D.items[0].target=fd2::TargetKind::Friendly;D.items[0].useDistance=63;}
        auto& F=S.fields[0];F.width=F.height=24;F.cells.assign(4+576*4,0);F.cells[0]=F.cells[2]=24;
        return G.LoadDatabase(D).ok&&G.NewGame(0).ok&&C.Configure(G,S).ok&&C.ReloadField(fd2::MapId(0),true).ok;
    };
    const auto Point=[](const TArray<TSharedPtr<FJsonValue>>& A){return FIntPoint(A[0]->AsNumber(),A[1]->AsNumber());};
    int32 RasterCount=0;
    for(const auto& Value:Phases->GetArrayField(TEXT("cases")))
    {
        const auto Row=Value->AsObject();const auto Camera=Point(Row->GetArrayField(TEXT("camera"))),Origin=Point(Row->GetArrayField(TEXT("origin")));
        const bool Incoming=Row->GetBoolField(TEXT("incoming"));
        const fd2::Cell Start=Incoming?fd2::Cell{Origin.X,(Origin.Y+12)%24}:fd2::Cell{Origin.X,Origin.Y};
        const fd2::Cell Destination=Incoming?fd2::Cell{Origin.X,Origin.Y}:fd2::Cell{Origin.X,(Origin.Y+12)%24};
        const fd2::Cell Neighbor{Origin.X+(Origin.X<23?1:-1),Origin.Y};
        fd2::Game G;fd2::SourceRuntimeContext C;
        if(!Setup(G,C,Start,Neighbor,false)||!G.Cast(fd2::RuntimeSlot(1),fd2::SpellId(23),Start,Destination)||
           !C.BeginFieldEffect(fd2::FieldEffectCaller::PlayerSpell)||!G.CommitFieldEffectCost()||!G.CommitFieldEffectTarget()||
           (Incoming&&!G.CommitFieldTeleportDeparture()))
        {AddError(TEXT("Cannot prepare source teleport phase state"));return false;}
        FFd2DosFieldEffects Fx;if(!Fx.Initialize(Assets.Data(),Error)){AddError(Error);return false;}
        Fx.Core=&G;Fx.Source=&C;Fx.Assets=&Assets;Fx.Frame.Clear(0);Fx.TeleportIncoming=Incoming;
        Fx.TeleportOrigin=Start;Fx.TeleportDestination=Destination;Fx.Host.CameraPixels=Camera*24;Fx.Host.CursorCell={Origin.X,Origin.Y};
        int32 UnitDraws=0;
        Fx.Host.DrawField=[&](FFd2IndexedCanvas& Out,EFd2FieldEffectDrawPart Part,double)
        {
            if(Part==EFd2FieldEffectDrawPart::TerrainOnly)
            {Out.Clear(0);for(int32 Y=0;Y<192;++Y)for(int32 X=0;X<312;++X)Out.Pixel(X+4,Y+4,static_cast<uint8>(X*13+Y*5));}
            if(Part==EFd2FieldEffectDrawPart::UnitsAndForeground)
            {
                ++UnitDraws;
                for(int32 Slot=0;Slot<2;++Slot)
                {
                    const auto* U=G.FindUnit(fd2::RuntimeSlot(Slot));if(U->cell.x==255||U->cell.y==255)continue;
                    const int32 Rx=(U->cell.x-Camera.X)*24,Ry=(U->cell.y-Camera.Y)*24-6;
                    for(int32 Y=0;Y<9;++Y)for(int32 X=0;X<7;++X)
                        if(Rx+X>=0&&Rx+X<312&&Ry+Y>=0&&Ry+Y<192)Out.Pixel(Rx+X+4,Ry+Y+4,120+(X*5+Y*3+Slot)%8);
                }
            }
        };
        if(!Fx.BeginTeleportPhase()){AddError(Fx.Error());return false;}
        const auto& Waits=Row->GetArrayField(TEXT("waits"));
        for(int32 I=0;I<Waits.Num();++I)
        {
            const auto Wait=Waits[I]->AsObject();FFd2IndexedCanvas Out;Fx.Render(Out);FSHAHash Hash;
            FSHA1::HashBuffer(Out.Pixels().GetData(),Out.Pixels().Num(),Hash.Hash);
            TestEqual(FString::Printf(TEXT("Original1F99B raster%d"),RasterCount++),Hash.ToString().ToLower(),Wait->GetStringField(TEXT("pixels_sha1")));
            const auto Cell=Point(Wait->GetArrayField(TEXT("cell")));const auto* U=G.FindUnit(fd2::RuntimeSlot(0));
            TestTrue(TEXT("Teleport source byte-write boundary"),U->cell==fd2::Cell{Cell.X,Cell.Y});
            TestEqual(TEXT("Exact pure FEF1 calls before this wait"),UnitDraws,Wait->GetIntegerField(TEXT("unit_draw_calls")));
            TestTrue(TEXT("Source wait timestamp"),FMath::Abs(Fx.Elapsed-Wait->GetNumberField(TEXT("at_seconds")))<1e-8);
            const auto State=G.Serialize();const auto Pixels=Out.Pixels();Fx.Render(Out);Fx.Render(Out);
            TestTrue(TEXT("Render does not commit a teleport or change retained pixels"),G.Serialize()==State&&Pixels==Out.Pixels());
            if(I+1<Waits.Num()&&!Fx.Advance(Wait->GetNumberField(TEXT("seconds")))){AddError(Fx.Error());return false;}
        }
        TestEqual(TEXT("One original coordinate write per1F99B call"),Fx.TeleportPositionCommits,1);
    }
    TestEqual(TEXT("Every original teleport phase raster was exercised"),RasterCount,306);

    int32 FocusDraws=0;
    for(const auto& Value:Focus->GetArrayField(TEXT("cases")))
    {
        const auto Row=Value->AsObject();const auto Camera=Point(Row->GetArrayField(TEXT("camera"))),Cursor=Point(Row->GetArrayField(TEXT("cursor"))),Target=Point(Row->GetArrayField(TEXT("target")));
        fd2::Game G;fd2::SourceRuntimeContext C;if(!Setup(G,C,{2,1},{3,1},false))return false;
        if(!C.BindGlobal(0x1a83,4,Row->GetIntegerField(TEXT("mode"))))return false;
        FFd2DosFieldEffects Fx;if(!Fx.Initialize(Assets.Data(),Error))return false;
        Fx.Core=&G;Fx.Source=&C;Fx.Assets=&Assets;Fx.Host.CameraPixels=Camera*24;Fx.Host.CursorCell={Cursor.X,Cursor.Y};
        Fx.Host.SetSourceView=[](FIntPoint,fd2::Cell){};Fx.TeleportIncoming=true;Fx.TeleportDestination={Target.X,Target.Y};
        int32 DrawIndex=0;const auto& Draws=Row->GetArrayField(TEXT("draws"));
        Fx.Host.DrawField=[&](FFd2IndexedCanvas& Out,EFd2FieldEffectDrawPart Part,double Time)
        {
            if(Part!=EFd2FieldEffectDrawPart::Full){if(Part==EFd2FieldEffectDrawPart::TerrainOnly)Out.Clear(0);return;}
            if(!TestTrue(TEXT("No extra source10432 redraw"),Draws.IsValidIndex(DrawIndex)))return;
            const auto Expected=Draws[DrawIndex++]->AsObject();const auto EC=Point(Expected->GetArrayField(TEXT("camera"))),EU=Point(Expected->GetArrayField(TEXT("cursor")));
            TestTrue(TEXT("10432 camera threshold and X-before-Y order"),Fx.Host.CameraPixels==EC*24&&Fx.Host.CursorCell==fd2::Cell{EU.X,EU.Y});
            TestTrue(TEXT("10432 mode0/1/6 exact redraw time"),FMath::Abs(Time-Expected->GetNumberField(TEXT("at_seconds")))<1e-8);++FocusDraws;
        };
        if(!Fx.BeginTeleportFocus({Target.X,Target.Y})){AddError(Fx.Error());return false;}
        int32 Count=0;while(Fx.Stage==FFd2DosFieldEffects::EStage::TeleportFocus && Count++<128)
            if(!Fx.Advance(OriginalBiosTick)){AddError(Fx.Error());return false;}
        TestEqual(TEXT("All and only original focus redraws"),DrawIndex,Draws.Num());
        TestTrue(TEXT("Original focus final cursor"),Fx.Host.CursorCell==fd2::Cell{Target.X,Target.Y});
        TestTrue(TEXT("Original focus duration"),FMath::Abs(Fx.Elapsed-Row->GetNumberField(TEXT("duration")))<1e-8);
    }
    TestEqual(TEXT("Original focus304 draw boundaries"),FocusDraws,304);

    for(bool Item:{false,true})
    {
        std::string Previous;TArray<int32> PreviousSounds;
        for(double Delta:{.001,10.})
        {
            fd2::Game G;fd2::SourceRuntimeContext C;if(!Setup(G,C,{2,1},{3,1},Item))return false;
            const auto R=Item?G.UseItem(fd2::RuntimeSlot(1),0,{2,1},{22,15}):G.Cast(fd2::RuntimeSlot(1),fd2::SpellId(23),{2,1},{22,15});
            if(!R){AddError(UTF8_TO_TCHAR(R.message.c_str()));return false;}
            FFd2DosFieldEffects Fx;if(!Fx.Initialize(Assets.Data(),Error))return false;
            FFd2IndexedCanvas Canvas;Canvas.Clear(0);FFd2FieldEffectHost Host;Host.CursorCell={0,0};Host.ReadSlowPhase=[](){return 0;};
            Host.SetSourceView=[](FIntPoint,fd2::Cell){};
            Host.DrawField=[](FFd2IndexedCanvas& Out,EFd2FieldEffectDrawPart Part,double){if(Part!=EFd2FieldEffectDrawPart::UnitsAndForeground)Out.Clear(37);};
            if(!Fx.Begin(G,Assets,C,Item?fd2::FieldEffectCaller::Item:fd2::FieldEffectCaller::PlayerSpell,Canvas,Host))
            {AddError(Fx.Error());return false;}
            const double CostTime=(Item?3:8)*OriginalBiosTick;
            if(!Fx.Advance(CostTime-1e-6)){AddError(Fx.Error());return false;}
            TestEqual<fd2::Number>(TEXT("Teleport focus/preflash precedes MP charge"),G.FindUnit(fd2::RuntimeSlot(1))->mp,99);
            if(!Fx.Advance(2e-6)){AddError(Fx.Error());return false;}
            TestEqual<fd2::Number>(TEXT("Literal spell23 MP cost before departure"),G.FindUnit(fd2::RuntimeSlot(1))->mp,94);
            TestTrue(TEXT("Preparing teleport ledger does not move the target"),G.FindUnit(fd2::RuntimeSlot(0))->cell==fd2::Cell{2,1});
            TArray<int32> Sounds;const auto Drain=[&](){for(const auto& Cue:Fx.DrainAudio())Sounds.Add(Cue.Stop?-1:Cue.Chunk*100+Cue.Sub);};Drain();
            int32 Count=0;while(Fx.Active()&&Count++<10000){if(!Fx.Advance(Delta)){AddError(Fx.Error());return false;}Drain();}
            //There are intentionally no Render calls in this loop. Both
            //row buffers must exist even if one Advance crosses every phase.
            TestFalse(TEXT("Teleport completes without render-driven state"),G.HasPendingAction());
            TestTrue(TEXT("Source teleport final destination"),G.FindUnit(fd2::RuntimeSlot(0))->cell==fd2::Cell{22,15});
            TestEqual(TEXT("Two coordinate commit points"),Fx.TeleportPositionCommits,2);
            TestEqual(TEXT("Twenty-two source circle waits"),Fx.TotalTeleportCircles,22);
            TestEqual(TEXT("Twelve source ten-ms opening waits"),Fx.TotalTeleportOpenFrames,12);
            TestEqual(TEXT("Forty-eight source ten-ms row copies"),Fx.TotalTeleportRows,48);
            TestEqual(TEXT("Twenty source closing waits"),Fx.TotalTeleportCloseFrames,20);
            TestEqual(TEXT("Teleport has no damage-number animation"),Fx.TotalNumberFrames,0);
            const TArray<int32> Expected=Item?TArray<int32>{8100,8101,-1}:TArray<int32>{8000,8100,8101,-1};
            TestTrue(TEXT("Source teleport audio order"),Sounds==Expected);
            if(Previous.empty()){Previous=G.Serialize();PreviousSounds=Sounds;}
            else {TestTrue(TEXT("Fine and catch-up teleport rule state"),G.Serialize()==Previous);TestTrue(TEXT("Fine and catch-up teleport sound order"),Sounds==PreviousSounds);}
        }
        fd2::Game G;fd2::SourceRuntimeContext C;if(!Setup(G,C,{2,1},{3,1},Item))return false;
        const auto Begin=Item?G.UseItem(fd2::RuntimeSlot(1),0,{2,1},{22,15}):G.Cast(fd2::RuntimeSlot(1),fd2::SpellId(23),{2,1},{22,15});
        if(!Begin)return false;
        FFd2DosFieldEffects Fx;if(!Fx.Initialize(Assets.Data(),Error))return false;
        FFd2IndexedCanvas Canvas;Canvas.Clear(0);FFd2FieldEffectHost Host;Host.CursorCell={0,0};Host.ReadSlowPhase=[](){return 0;};
        Host.SetSourceView=[](FIntPoint,fd2::Cell){};
        Host.DrawField=[](FFd2IndexedCanvas& Out,EFd2FieldEffectDrawPart Part,double){if(Part!=EFd2FieldEffectDrawPart::UnitsAndForeground)Out.Clear(37);};
        if(!Fx.Begin(G,Assets,C,Item?fd2::FieldEffectCaller::Item:fd2::FieldEffectCaller::PlayerSpell,Canvas,Host)||!Fx.EnableExternalTeleport())return false;
        TArray<int32> Sounds;
        const auto Drain=[&](){for(const auto& Cue:Fx.DrainAudio())Sounds.Add(Cue.Stop?-1:Cue.Chunk*100+Cue.Sub);};
        for(int32 Boundary=0;Boundary<3;++Boundary)
        {
            if(!Fx.Advance(100.)){AddError(Fx.Error());return false;}Drain();
            TestTrue(TEXT("External presentation holds an actual source boundary"),Fx.TeleportBlocked()&&Fx.Remaining==0.);
            TestEqual(TEXT("Only prior original position writes have run"),Fx.TeleportPositionCommits,Boundary);
            TestEqual(TEXT("Original MP charged once while held"),Fx.CostCommits,1);
            TestEqual(TEXT("Original target XP receipt committed once"),Fx.TargetCommits,1);
            const fd2::Cell Expected=Boundary==0?fd2::Cell{2,1}:Boundary==1?fd2::Cell{255,255}:fd2::Cell{22,15};
            TestTrue(TEXT("Original departure sentinel/arrival order"),G.FindUnit(fd2::RuntimeSlot(0))->cell==Expected);
            const auto State=G.Serialize();const double Elapsed=Fx.Elapsed,SourceTime=Fx.SourceTime;const int32 Frame=Fx.FrameIndex;
            for(double Delta:{0.,.016,100.})
            {
                if(!Fx.Advance(Delta))return false;Drain();
                TestTrue(TEXT("Held retries preserve rules/RNG and exact source clock/frame"),G.Serialize()==State&&Fx.Elapsed==Elapsed&&Fx.SourceTime==SourceTime&&Fx.FrameIndex==Frame);
            }
            TestFalse(TEXT("Out of order gate release rejected"),Fx.ReleaseExternalTeleport(false,true,false));
            if(!Fx.ReleaseExternalTeleport(true,Boundary>=1,Boundary>=2))return false;
        }
        if(!Fx.Advance(100.))return false;Drain();
        TestFalse(TEXT("External teleport completes through source consumer"),Fx.Active());
        TestTrue(TEXT("External gated final rule state equals ungated original"),G.Serialize()==Previous);
        TestTrue(TEXT("External gated sound order equals ungated original"),Sounds==PreviousSounds);
        Fx.Reset();TestFalse(TEXT("Next original action has no inherited external gate"),Fx.ExternalTeleport);
    }
    return true;
}
#endif
