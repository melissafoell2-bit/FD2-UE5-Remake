#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "Misc/Paths.h"
#include "Misc/FileHelper.h"
#include "Misc/SecureHash.h"
#include "Misc/Base64.h"
#include "Fd2DosDatabase.h"
#include "Serialization/JsonSerializer.h"
#include "Fd2DosSpecial.h"
#include "Fd2SourceRuntime.h"

namespace
{
fd2::Database SpecialFacts(int32 Spell,int32 Form,bool TwoTargets=false)
{
    // Explicit synthetic unit facts. Expectations come from pinned original
    // i386 execution; production FIGANI/BG/TAI/FDOTHER are never replaced.
    fd2::Database D;D.sourceVariant="special-cast-source-ISA-synthetic-facts";
    // Spell30 uses the original cardinal ray; keep target(4,4) and both background shapes.
    const fd2::Cell CasterCell=Spell==30?fd2::Cell{0,4}:fd2::Cell{0,0};
    fd2::Unit A;A.character=fd2::CharacterId(0);A.sourceIdentityByte8=0;A.form=fd2::ResourceIndex(Form);A.cell=CasterCell;A.job=12;A.level=7;
    A.hp=A.maxHp=500;A.mp=A.maxMp=250;A.baseAttack=130;A.baseDefense=30;A.spellMask=std::uint64_t{1}<<Spell;D.initialParty={A};
    fd2::Item W;W.id=fd2::ItemId(0);W.type=1;W.rangeMin=W.rangeMax=1;D.items.push_back(W);D.equipTypes[12]={1,-1,-1,-1,-1,-1};
    fd2::Map M;M.id=fd2::MapId(0);M.width=M.height=8;M.terrain.assign(64,0);M.tileEvents.assign(64,-1);D.maps.push_back(M);
    fd2::Chapter C;C.id=fd2::ChapterId(1);C.map=M.id;C.playerStarts={CasterCell};
    fd2::Unit T;T.sourceRecord=fd2::RosterRecordIndex(0);T.sourceIdentityByte8=68;T.form=fd2::ResourceIndex(68);
    T.camp=Spell==33||Spell==34?fd2::Camp::Friend:fd2::Camp::Enemy;T.cell={4,4};T.level=4;T.job=2;T.hp=T.maxHp=500;
    T.mp=T.maxMp=100;T.baseAttack=100;T.baseDefense=40;T.baseDexterity=40;T.expPerLevel=30;
    if(TwoTargets){T.form=fd2::ResourceIndex(4);T.job=4;T.level=6;T.hp=200;T.baseDefense=60;}
    C.spawns.push_back({T,-1,1,-1,true});
    if(TwoTargets){T.sourceRecord=fd2::RosterRecordIndex(1);T.form=fd2::ResourceIndex(68);T.cell={5,4};T.job=2;T.level=4;T.hp=700;T.maxHp=900;T.baseDefense=80;C.spawns.push_back({T,-1,1,-1,true});}
    D.chapters.push_back(C);
    for(int32 I=0;I<36;++I){fd2::Spell S;S.id=fd2::SpellId(I);S.distance=I==30?4:15;S.line=I==30;S.area=I==30?0:TwoTargets?1:0;S.target=T.camp==fd2::Camp::Friend?fd2::TargetKind::Friendly:fd2::TargetKind::Hostile;
        S.mpCost=I==24||I==28?22:I==29?26:I==30?24:I==32?76:I==33?52:I==34?28:I==35?36:0;S.hitRate=I==32?90:100;S.damage=I==32?800:10;D.spells.push_back(S);}
    return D;
}
fd2::SourceRuntimeData SpecialSources(int32 Targets)
{
    fd2::SourceRuntimeData D;D.introEntries.fill(1);D.outroEntries.fill(2);D.gateEntries.fill(3);D.eventEntries.fill(4);
    fd2::SourceFieldData F;F.map=fd2::MapId(0);F.width=F.height=8;F.control.assign(0x83+26*Targets,255);F.control[1]=1;F.control[2]=Targets;
    F.cells.assign(4+64*4,0);F.cells[0]=F.cells[2]=8;F.cells[4+(4*8+4)*4]=1;F.cells[4+(4*8+5)*4]=1;
    F.shapeControls={0,0,1,0,0,0,2,0};D.fields.push_back(F);return D;
}
FFd2SpecialHost SpecialHost(const FFd2DosAssets& Assets)
{
    FFd2SpecialHost H;H.SourcePaletteBase=*Assets.Palette(TEXT("master"));H.Field.SourceSeconds=.031;H.Field.ReadSlowPhase=[](){return 0;};H.Field.CursorCell={4,4};
    // Same explicit HUD rectangles as the independent original raster host.
    // Full original font/HUD/field drawing has separate source consumer suites.
    H.DrawHud=[](FFd2IndexedCanvas& C,const fd2::Unit& U,FIntPoint P){C.Rect(P.X,P.Y,148,40,48+U.slot.value,true);C.Rect(P.X,P.Y,1,1,U.hp&255,true);C.Rect(P.X+1,P.Y,1,1,U.mp&255,true);};
    H.Field.DrawField=[](FFd2IndexedCanvas& C,EFd2FieldEffectDrawPart,double){C.Clear(37);};return H;
}
FString Sha1(const TArray<uint8>& Bytes){FSHAHash H;FSHA1::HashBuffer(Bytes.GetData(),Bytes.Num(),H.Hash);return H.ToString().ToLower();}
FString PaletteSha1(const FFd2IndexedCanvas& Canvas)
{TArray<uint8> Bytes;for(const auto& C:Canvas.PaletteColors()){Bytes.Add(C.R>>2);Bytes.Add(C.G>>2);Bytes.Add(C.B>>2);}return Sha1(Bytes);}
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFd2OriginalSpecialRasterTest,"Fd2.Dos.OriginalSpecialRasters",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FFd2OriginalSpecialRasterTest::RunTest(const FString&)
{
    FFd2DosAssets Assets;FString Error;if(!Assets.Load(FPaths::ProjectContentDir()/TEXT("Dos"),Error)){AddError(Error);return false;}
    const auto Ok=[this](fd2::CommandResult R){if(!R.ok)AddError(UTF8_TO_TCHAR(R.message.c_str()));return R.ok;};int32 Total=0;
    for(int32 Spell:{24,28,29,30,32,33,34,35})
    {
        FString Text;TSharedPtr<FJsonObject> Fixture;
        if(!FFileHelper::LoadFileToString(Text,*(FPaths::ProjectDir()/FString::Printf(TEXT("Tests/Core/Fixtures/special-raster-%d.json"),Spell)))||
           !FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text),Fixture)||!Fixture){AddError(TEXT("Missing pinned original special raster fixture"));return false;}
        fd2::Game G;fd2::SourceRuntimeContext S;
        if(!Ok(G.LoadDatabase(SpecialFacts(Spell,Fixture->GetIntegerField(TEXT("form")))))||!Ok(G.NewGame(1))||!Ok(S.Configure(G,SpecialSources(1)))||!Ok(S.ReloadField(fd2::MapId(0),true)))return false;
        S.BindGlobal(0x3ef1,1,1);S.BindGlobal(0x1e62,1,1); // explicit device and SFX setting
        G.SetSourceOutcomeManaged(true);S.BindGlobal(0x3af9,1,0);S.BindGlobal(0x3c03,4,0);G.DrainEvents();
        FFd2DosSpecial Fx;FFd2IndexedCanvas Canvas;Canvas.Clear(37);Canvas.SetPalette(*Assets.Palette(TEXT("master")));
        if(!Fx.Initialize(Assets.Data(),Error)||!Ok(G.Cast(fd2::RuntimeSlot(0),fd2::SpellId(Spell),{4,4}))||!Fx.Begin(G,Assets,S,Canvas,SpecialHost(Assets)))
        {AddError(Error.IsEmpty()?Fx.Error():Error);return false;}
        double Previous=.031;int32 Index=0;
        for(const auto& Value:Fixture->GetArrayField(TEXT("samples")))
        {
            const auto Row=Value->AsObject();const double At=Row->GetNumberField(TEXT("at"))+Row->GetNumberField(TEXT("duration"))*.5;
            if(!Fx.Advance(At-Previous)){AddError(Fx.Error());return false;}Previous=At;Fx.Render(Canvas);
            const FString Name=FString::Printf(TEXT("spell%d original wait%d"),Spell,Index);
            if(!TestEqual(Name+TEXT(" pixels"),Sha1(Canvas.Pixels()),Row->GetStringField(TEXT("pixels_sha1"))) ||
               !TestEqual(Name+TEXT(" DAC"),PaletteSha1(Canvas),Row->GetStringField(TEXT("palette_sha1"))))return false;
            TestEqual(Name+TEXT(" MP"),G.FindUnit(fd2::RuntimeSlot(0))->mp,Row->GetIntegerField(TEXT("actor_mp")));
            TestEqual(Name+TEXT(" HP"),G.FindUnit(fd2::RuntimeSlot(1))->hp,Row->GetIntegerField(TEXT("target_hp")));
            ++Index;++Total;
        }
    }
    AddInfo(FString::Printf(TEXT("Compared%d actual i386 wait-boundary rasters and DACs across8 original special callers"),Total));return true;
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFd2OriginalSpecialConsumerTest,"Fd2.Dos.OriginalSpecialCallers",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FFd2OriginalSpecialConsumerTest::RunTest(const FString&)
{
    FFd2DosAssets Assets;FString Error;if(!Assets.Load(FPaths::ProjectContentDir()/TEXT("Dos"),Error)){AddError(Error);return false;}
    const auto Ok=[this](fd2::CommandResult R){if(!R.ok)AddError(UTF8_TO_TCHAR(R.message.c_str()));return R.ok;};
    const int32 Forms[]={32,19,34,18,52,52,52,52},Spells[]={24,28,29,30,32,33,34,35};
    const int32 Hp1[]={355,294,392,319,0,500,200,173},Hp2[]={0,0,0,0,0,900,700,673},Xp[]={34,49,25,43,120,179,60,243},Rng[]={32940,32940,32940,32940,1442,34304,60993,21825};
    for(int32 Case=0;Case<8;++Case)
    {
        std::string FineSave;double FineElapsed=0.;TArray<int32> FineAudio;
        for(double Delta:{1./240.,.25,1.})
        {
            fd2::Game G;fd2::SourceRuntimeContext S;const int32 Spell=Spells[Case];
            if(!Ok(G.LoadDatabase(SpecialFacts(Spell,Forms[Case],Case>=4)))||!Ok(G.NewGame(1))||!Ok(S.Configure(G,SpecialSources(Case>=4?2:1)))||!Ok(S.ReloadField(fd2::MapId(0),true)))return false;
            S.BindGlobal(0x3ef1,1,1);S.BindGlobal(0x1e62,1,1); // explicit device and SFX setting
        G.SetSourceOutcomeManaged(true);S.BindGlobal(0x3af9,1,0);S.BindGlobal(0x3c03,4,0);G.DrainEvents();
            FFd2DosSpecial Fx;FFd2IndexedCanvas Canvas;Canvas.Clear(37);Canvas.SetPalette(*Assets.Palette(TEXT("master")));
            if(!Fx.Initialize(Assets.Data(),Error)||!Ok(G.Cast(fd2::RuntimeSlot(0),fd2::SpellId(Spell),{4,4}))||!Fx.Begin(G,Assets,S,Canvas,SpecialHost(Assets)))
            {AddError(Error.IsEmpty()?Fx.Error():Error);return false;}
            const auto Before=G.Serialize();Fx.Render(Canvas);const auto Pixels=Canvas.Pixels();const auto Colors=Canvas.PaletteColors();for(int32 I=0;I<5;++I)Fx.Render(Canvas);
            TestTrue(TEXT("Repeated Render has no rule or pixel mutation"),G.Serialize()==Before&&Pixels==Canvas.Pixels()&&Colors==Canvas.PaletteColors());
            TArray<int32> Audio;const auto Drain=[&](){for(const auto& C:Fx.DrainAudio())Audio.Add(C.Chunk*1000+(C.Stop?999:C.Sub*10+C.Channel));};Drain();
            int32 Count=0;while(Fx.Active()&&Count++<10000){if(!Fx.Advance(Delta)){AddError(Fx.Error());return false;}Drain();}
            TestTrue(TEXT("Complete under bounded coarse/fine catchup without any Render call"),Count<10000&&!Fx.Active());
            TestEqual<fd2::Number>(TEXT("One prefix MP payment"),G.FindUnit(fd2::RuntimeSlot(0))->mp,250-G.Data().spells[Spell].mpCost);
            TestEqual<fd2::Number>(TEXT("Original caller target1 final HP"),G.FindUnit(fd2::RuntimeSlot(1))->hp,Hp1[Case]);
            if(Case>=4)TestEqual<fd2::Number>(TEXT("Original caller target2 final HP"),G.FindUnit(fd2::RuntimeSlot(2))->hp,Hp2[Case]);
            TestEqual(TEXT("Original caller RNG after full special"),static_cast<int32>(G.State().rng),Rng[Case]);
            TestEqual<fd2::Number>(TEXT("Raw XP ledger waits for source rewards"),G.State().pending.experienceLedger,Xp[Case]);
            TestTrue(TEXT("Source cleanup requested after full return"),G.State().pending.cleanup.stage==fd2::PhysicalCleanupStage::Requested);
            TestFalse(TEXT("No early acted flag"),G.FindUnit(fd2::RuntimeSlot(0))->acted);
            TestFalse(TEXT("No early death flag"),G.FindUnit(fd2::RuntimeSlot(1))->dead);
            const double Elapsed=Fx.Diagnostics()->GetNumberField(TEXT("elapsed_seconds"));
            if(FineSave.empty()){FineSave=G.Serialize();FineElapsed=Elapsed;FineAudio=Audio;}
            else{TestTrue(TEXT("Coarse frames preserve complete source state"),FineSave==G.Serialize());TestTrue(TEXT("Coarse frames preserve audio order"),FineAudio==Audio);TestTrue(TEXT("Coarse frames preserve source duration"),FMath::Abs(FineElapsed-Elapsed)<1.e-7);}
        }
    }
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFd2BladeReceiptTest,"Fd2.Dos.BladePresentationReceipts",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FFd2BladeReceiptTest::RunTest(const FString&)
{
    FFd2DosAssets Assets;FString Error;
    if(!Assets.Load(FPaths::ProjectContentDir()/TEXT("Dos"),Error)){AddError(Error);return false;}
    const auto Ok=[this](fd2::CommandResult R){if(!R.ok)AddError(UTF8_TO_TCHAR(R.message.c_str()));return R.ok;};
    const int32 Spells[]={24,28,29,30},Forms[]={32,19,34,18};
    for(int32 Case=0;Case<4;++Case)
    {
        std::string Baseline;TSharedPtr<FJsonObject> BaselineReceipts;
        for(bool Yield:{false,true})
        {
            fd2::Game G;fd2::SourceRuntimeContext S;const int32 Spell=Spells[Case];
            if(!Ok(G.LoadDatabase(SpecialFacts(Spell,Forms[Case],true)))||!Ok(G.NewGame(1))||
               !Ok(S.Configure(G,SpecialSources(2)))||!Ok(S.ReloadField(fd2::MapId(0),true)))return false;
            G.SetSourceOutcomeManaged(true);S.BindGlobal(0x3af9,1,0);S.BindGlobal(0x3c03,4,0);G.DrainEvents();
            FFd2DosSpecial Fx;FFd2IndexedCanvas Canvas;Canvas.Clear(37);Canvas.SetPalette(*Assets.Palette(TEXT("master")));
            auto Host=SpecialHost(Assets);Host.bYieldAtBladeResults=Yield;
            if(!Fx.Initialize(Assets.Data(),Error)||!Ok(G.Cast(fd2::RuntimeSlot(0),fd2::SpellId(Spell),{4,4}))||
               !Fx.Begin(G,Assets,S,Canvas,MoveTemp(Host))){AddError(Error.IsEmpty()?Fx.Error():Error);return false;}
            int32 Count=0;
            while(Fx.Active()&&!(Yield&&Fx.BladeResultsReady())&&Count++<1000)
                if(!Fx.Advance(1.)){AddError(Fx.Error());return false;}
            if(Yield)
            {
                TestTrue(TEXT("Source yields after all blade targets and before original return"),Fx.Active()&&Fx.BladeResultsReady());
                const auto Presentation=Fx.BattlePresentation();
                TestEqual(TEXT("3D director sees results at the ordinary spell return gate"),Presentation->GetIntegerField(TEXT("transition_stage")),4);
                TestEqual(TEXT("3D director retains the original caster"),Presentation->GetIntegerField(TEXT("actor_slot")),0);
                TestEqual(TEXT("3D director receives every special result"),Presentation->GetObjectField(TEXT("spell_presentation"))->GetArrayField(TEXT("target_receipts")).Num(),Fx.Diagnostics()->GetArrayField(TEXT("target_receipts")).Num());
                const auto Before=G.Serialize();const auto BeforeContext=S.Serialize();
                const auto Receipt=Fx.Diagnostics();
                for(int32 I=0;I<12;++I){Fx.Diagnostics();Fx.Render(Canvas);if(!Fx.Advance(0.))return false;}
                TestTrue(TEXT("Repeated read/render/zero-delta cannot pay MP or hit again"),Before==G.Serialize()&&BeforeContext==S.Serialize());
                TestTrue(TEXT("Paused receipts are stable"),FJsonValue::CompareEqual(FJsonValueObject(Receipt),FJsonValueObject(Fx.Diagnostics())));
                while(Fx.Active()&&Count++<1000)if(!Fx.Advance(.25)){AddError(Fx.Error());return false;}
            }
            if(!TestTrue(TEXT("Original special return completes"),Count<1000&&!Fx.Active()))return false;
            const auto D=Fx.Diagnostics();const auto& Rows=D->GetArrayField(TEXT("target_receipts"));
            const auto& Costs=D->GetArrayField(TEXT("cost_receipts"));
            TestEqual(TEXT("Only the original prefix pays MP"),Costs.Num(),1);
            TestEqual<fd2::Number>(TEXT("Original MP after one payment"),G.FindUnit(fd2::RuntimeSlot(0))->mp,250-G.Data().spells[Spell].mpCost);
            TestTrue(TEXT("At least one actual source target was captured"),!Rows.IsEmpty());
            if(Spell==24)TestEqual(TEXT("破龍擊 observes both original area targets"),Rows.Num(),2);
            int32 Hits=0;
            for(int32 I=0;I<Rows.Num();++I)
            {
                const auto R=Rows[I]->AsObject();const auto* T=G.FindUnit(fd2::RuntimeSlot(R->GetIntegerField(TEXT("target"))));
                TestEqual(TEXT("Original target order is retained"),R->GetIntegerField(TEXT("target_ordinal")),I);
                TestTrue(TEXT("All target results are complete"),R->GetBoolField(TEXT("complete")));
                TestFalse(TEXT("Blade source has no synthetic hit roll"),R->GetBoolField(TEXT("miss")));
                TestEqual(TEXT("Receipt copies actual source HP"),R->GetNumberField(TEXT("hp_after")),double(T->hp));
                Hits+=R->GetArrayField(TEXT("hits")).Num();
            }
            TestEqual(TEXT("Every original marker is observed once"),Hits,D->GetIntegerField(TEXT("hit_markers")));
            if(!Yield){Baseline=G.Serialize();BaselineReceipts=D;}
            else
            {
                TestTrue(TEXT("Presentation yield leaves HP/MP/RNG/XP/cleanup identical to original caller"),Baseline==G.Serialize());
                TestTrue(TEXT("Presentation yield leaves complete source receipts identical"),
                    FJsonValue::CompareEqual(FJsonValueArray(BaselineReceipts->GetArrayField(TEXT("target_receipts"))),FJsonValueArray(Rows)));
            }
        }
    }
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFd2SummonPresentationReceipts,"Fd2.Dos.SummonPresentationReceipts",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FFd2SummonPresentationReceipts::RunTest(const FString&)
{
    FFd2DosAssets Assets;FString Error;
    if(!Assets.Load(FPaths::ProjectContentDir()/TEXT("Dos"),Error)){AddError(Error);return false;}
    const auto Ok=[this](fd2::CommandResult R){if(!R.ok)AddError(UTF8_TO_TCHAR(R.message.c_str()));return R.ok;};
    const int32 Spells[]={32,33,34,35};
    const int32 ExpectedGroups[]={1,1,3,3};
    for(int32 Case=0;Case<4;++Case)
    {
        const int32 Spell=Spells[Case];
        const fd2::Cell TargetCell{4,4};
        std::string Baseline;TSharedPtr<FJsonObject> BaselineTail;
        for(const bool Yield:{false,true})
        {
            fd2::Game G;fd2::SourceRuntimeContext S;
            if(!Ok(G.LoadDatabase(SpecialFacts(Spell,52,true)))||!Ok(G.NewGame(1))||
               !Ok(S.Configure(G,SpecialSources(2)))||!Ok(S.ReloadField(fd2::MapId(0),true)))return false;
            G.SetSourceOutcomeManaged(true);S.BindGlobal(0x3af9,1,0);S.BindGlobal(0x3c03,4,0);G.DrainEvents();
            FFd2DosSpecial Fx;FFd2IndexedCanvas Canvas;Canvas.Clear(37);Canvas.SetPalette(*Assets.Palette(TEXT("master")));
            auto Host=SpecialHost(Assets);Host.bYieldAtSummonResults=Yield;
            if(!Fx.Initialize(Assets.Data(),Error)||!Ok(G.Cast(fd2::RuntimeSlot(0),fd2::SpellId(Spell),TargetCell))||
               !Fx.Begin(G,Assets,S,Canvas,MoveTemp(Host))){AddError(Error.IsEmpty()?Fx.Error():Error);return false;}
            int32 Count=0;
            while(Fx.Active()&&!(Yield&&Fx.SummonResultsReady())&&Count++<2000)
                if(!Fx.Advance(.5)){AddError(Fx.Error());return false;}
            if(Yield)
            {
                TestTrue(TEXT("Source yields after summon tail and before CompleteSpecialCast"),Fx.Active()&&Fx.SummonResultsReady());
                const auto Presentation=Fx.BattlePresentation();
                TestTrue(TEXT("Summon battle presentation stays visible while yielding"),Presentation->GetBoolField(TEXT("visible")));
                TestEqual(TEXT("Summon consumer identifier is exposed"),Presentation->GetStringField(TEXT("source_consumer")),FString(TEXT("original_summon")));
                TestEqual(TEXT("3D director sees summon results at stage 4"),Presentation->GetIntegerField(TEXT("transition_stage")),4);
                const auto& Groups=Presentation->GetObjectField(TEXT("spell_presentation"))->GetObjectField(TEXT("summon_tail"))->GetArrayField(TEXT("receipt_groups"));
                TestEqual(TEXT("Summon receipt group count matches original passes"),Groups.Num(),ExpectedGroups[Case]);
                const auto Before=G.Serialize();const auto BeforeContext=S.Serialize();
                for(int32 I=0;I<8;++I){Fx.BattlePresentation();Fx.Render(Canvas);if(!Fx.Advance(0.))return false;}
                TestTrue(TEXT("Zero-delta summon hold cannot pay MP or apply passes again"),Before==G.Serialize()&&BeforeContext==S.Serialize());
                while(Fx.Active()&&Count++<2000)if(!Fx.Advance(.05)){AddError(Fx.Error());return false;}
            }
            if(!TestTrue(TEXT("Summon return completes cleanly"),Count<2000&&!Fx.Active()))return false;
            const auto Tail=Fx.Diagnostics()->GetObjectField(TEXT("summon_tail"));
            if(!Yield){Baseline=G.Serialize();BaselineTail=Tail;}
            else
            {
                TestTrue(TEXT("Summon yield leaves HP/MP/statuses/RNG/cleanup identical to original caller"),Baseline==G.Serialize());
                TestTrue(TEXT("Summon yield preserves identical receipt_groups"),
                    FJsonValue::CompareEqual(FJsonValueArray(BaselineTail->GetArrayField(TEXT("receipt_groups"))),FJsonValueArray(Tail->GetArrayField(TEXT("receipt_groups")))));
            }
        }
    }
    return true;
}

// Produce clearly marked development review checkpoints through the same
// source unit writer and save validator, without adding a debug game command.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFd2SpecialReviewFixtures,"Fd2.Dos.SpecialReviewFixtures",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FFd2SpecialReviewFixtures::RunTest(const FString&)
{
    FFd2DosAssets Assets;FString Error,Text;TSharedPtr<FJsonObject> Base;fd2::Database Data;fd2::SourceRuntimeData Source;
    if(!Assets.Load(FPaths::ProjectContentDir()/TEXT("Dos"),Error)||!FFd2DosDatabase::Build(Assets.Data(),Data,Error)||!FFd2DosDatabase::BuildSourceRuntimeData(Assets.Data(),Data,Source,Error)||
       !FFileHelper::LoadFileToString(Text,*(FPaths::ProjectDir()/TEXT("Tests/Core/Fixtures/chapter2-spell0-precast.fd2")))||!FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text),Base))
    {AddError(Error.IsEmpty()?TEXT("Missing original review checkpoint inputs"):Error);return false;}
    TArray<uint8> GameBytes,ContextBytes;if(!FBase64::Decode(Base->GetStringField(TEXT("core")),GameBytes)||!FBase64::Decode(Base->GetStringField(TEXT("source_context")),ContextBytes))return false;
    const int32 Spells[]={24,28,29,30,32,33,34,35},Forms[]={32,19,34,18,52,52,52,52};
    for(int32 I=0;I<8;++I)
    {
        fd2::Game G;fd2::SourceRuntimeContext C;
        const auto Ok=[this](fd2::CommandResult R){if(!R.ok)AddError(UTF8_TO_TCHAR(R.message.c_str()));return R.ok;};
        if(!Ok(G.LoadDatabase(Data))||!Ok(G.Deserialize(std::string_view(reinterpret_cast<const char*>(GameBytes.GetData()),GameBytes.Num())))||
           !Ok(C.Configure(G,Source))||!Ok(C.Deserialize(std::string_view(reinterpret_cast<const char*>(ContextBytes.GetData()),ContextBytes.Num()))))return false;
        const auto Write=[&](uint32 Offset,int32 Width,uint32 Value){return C.WriteMemory(fd2::SourceRuntimeContext::UnitBuffer+Offset,Width,Value)==fd2::VmMemoryResult::Handled;};
        if(!TestTrue(TEXT("Explicit synthetic caster form/MP/40bit-mask source writes"),Write(7,1,Forms[I])&&Write(0x44,2,500)&&Write(0x46,2,500)))return false;
        for(int32 Byte=0;Byte<5;++Byte)if(!Write(0x1a+Byte,1,((std::uint64_t{1}<<Spells[I])>>(Byte*8))&255))return false;
        const auto Bytes=G.Serialize(),State=C.Serialize();fd2::Game Validate=G;
        if(!Ok(Validate.Deserialize(Bytes)))return false;
        auto Row=MakeShared<FJsonObject>();Row->Values=Base->Values;
        Row->SetStringField(TEXT("core"),FBase64::Encode(reinterpret_cast<const uint8*>(Bytes.data()),Bytes.size()));
        Row->SetStringField(TEXT("source_context"),FBase64::Encode(reinterpret_cast<const uint8*>(State.data()),State.size()));
        Row->SetStringField(TEXT("qa_provenance"),TEXT("SYNTHETIC REVIEW ONLY: unchanged legal B1T4 checkpoint except slot0 form, MP/maxMP500 and one spell mask through SourceRuntimeContext. Not natural learning or campaign acceptance."));
        Row->SetNumberField(TEXT("qa_spell"),Spells[I]);FString Json;FJsonSerializer::Serialize(Row,TJsonWriterFactory<>::Create(&Json));
        if(!FFileHelper::SaveStringToFile(Json,*(FPaths::ProjectSavedDir()/FString::Printf(TEXT("Checks/special18-review-%d.fd2"),Spells[I])),FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM))return false;
    }
    return true;
}
#endif
