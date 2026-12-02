#if WITH_DEV_AUTOMATION_TESTS
#include "Fd2DosAssets.h"
#include "Fd2DosDatabase.h"
#include "Fd2DosStory.h"
#include "Misc/AutomationTest.h"
#include "Misc/Base64.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Serialization/JsonSerializer.h"

namespace
{
// Generated only from actor-source.json original i386 writes; unknown bytes omitted.
static constexpr std::pair<uint32,uint8> OriginalActor18Level4[] = {
    {0x5,0x00},
    {0x6,0x02},
    {0x7,0x12},
    {0x8,0x12},
    {0x9,0x00},
    {0xa,0x40},
    {0xb,0x07},
    {0xc,0x40},
    {0xd,0x8a},
    {0xe,0x80},
    {0xf,0xff},
    {0x10,0x80},
    {0x11,0xff},
    {0x12,0x80},
    {0x13,0xff},
    {0x14,0x80},
    {0x15,0xff},
    {0x16,0x80},
    {0x18,0x80},
    {0x1a,0x00},
    {0x1b,0x00},
    {0x1c,0x00},
    {0x1d,0x40},
    {0x1e,0x00},
    {0x1f,0x01},
    {0x20,0x09},
    {0x21,0x04},
    {0x22,0x00},
    {0x23,0x00},
    {0x24,0x00},
    {0x25,0x00},
    {0x26,0x00},
    {0x27,0x00},
    {0x31,0xff},
    {0x37,0xd5},
    {0x38,0x00},
    {0x39,0xa2},
    {0x3a,0x00},
    {0x3b,0x05},
    {0x3c,0x00},
    {0x3e,0x35},
    {0x3f,0x00},
    {0x40,0x41},
    {0x41,0x01},
    {0x42,0x41},
    {0x43,0x01},
    {0x44,0x1b},
    {0x45,0x00},
    {0x46,0x1b},
    {0x47,0x00},
    {0x48,0x6b},
    {0x49,0x01},
    {0x4a,0x02},
    {0x4b,0x01},
    {0x4c,0xad},
    {0x4d,0x00},
    {0x4e,0x3a},
    {0x4f,0x00},
};

// Fixture-only FD2S10 record projection. Every input record must match the
// real Game.Serialize output before replacing two declared review records.
// This preserves the complete named metadata, including source growth.
struct FReviewUnitWriter
{
    std::string Bytes;
    void Byte(uint8 V){Bytes.push_back(static_cast<char>(V));}
    void U32(uint32 V){for(int32 I=0;I<4;++I)Byte(static_cast<uint8>(V>>(I*8)));}
    void U64(uint64 V){for(int32 I=0;I<8;++I)Byte(static_cast<uint8>(V>>(I*8)));}
    void Text(const std::string& V){U32(static_cast<uint32>(V.size()));Bytes.append(V);}
    void Range(fd2::GrowthRange V){U32(V.minimum);U32(V.maximumExclusive);}
};
std::string ReviewUnitBytes(const fd2::Unit& U)
{
    FReviewUnitWriter W;W.U32(U.character.value);W.U32(U.slot.value);W.U32(U.sourceRecord.value);W.Text(U.name);
    W.Byte(static_cast<uint8>(U.camp));W.U32(U.cell.x);W.U32(U.cell.y);W.U32(U.form.value);W.U32(U.sourceIdentityByte8);
    for(int V:std::initializer_list<fd2::Number>{U.job,U.race,U.facing,U.level,U.experience,U.hp,U.maxHp,U.mp,U.maxMp,
        U.baseAttack,U.baseDefense,U.baseDexterity,U.attack,U.defense,U.hit,U.evade,U.move,U.expPerLevel})W.U32(V);
    for(const auto& I:U.inventory){W.Byte(I.flags);W.U32(I.item.value);}W.U64(U.spellMask);
    for(uint8 V:U.status)W.Byte(V);W.Byte(U.dead);W.Byte(U.acted);W.Byte(U.retired);
    for(int V:{U.aiMode,U.deathEvent,U.dropItem.value,U.dropGold})W.U32(V);
    for(const auto R:{U.growth.attack,U.growth.defense,U.growth.dexterity,U.growth.hp,U.growth.mp})W.Range(R);
    W.U32(static_cast<uint32>(U.growth.learning.size()));for(const auto& P:U.growth.learning){W.U32(P.first);W.U32(P.second.value);}
    return W.Bytes;
}
bool ImportReviewActor(fd2::Game& Game,const fd2::Unit& Actor,const fd2::Unit& Member,FString& Error)
{
    const std::string Before=Game.Serialize();const auto& State=Game.State();
    auto Word=[&](size_t At)->uint32{uint32 V=0;for(int32 I=0;I<4;++I)V|=static_cast<uint32>(static_cast<uint8>(Before[At+I]))<<(I*8);return V;};
    if(Before.size()<40 || Before.substr(0,4)!="FD2S" || Word(4)!=10 || State.units.empty() || State.party.empty())
    {Error=TEXT("Review import requires the current strict FD2S10 record layout");return false;}
    // Source string, then chapter/map/turn, three byte enums, rng16, gold32.
    size_t At=12+Word(8)+21;
    if(At+4>Before.size() || Word(At)!=State.units.size())
    {Error=TEXT("Review unit count disagrees with the public serialized state");return false;}
    std::string After=Before.substr(0,At+4);At+=4;
    for(size_t I=0;I<State.units.size();++I)
    {
        const auto Original=ReviewUnitBytes(State.units[I]);
        if(Before.compare(At,Original.size(),Original)!=0){Error=TEXT("Review active record does not match the production serializer");return false;}
        After.append(I==0?ReviewUnitBytes(Actor):Original);At+=Original.size();
    }
    if(At+4>Before.size() || Word(At)!=State.party.size())
    {Error=TEXT("Review persistent count does not match the source checkpoint");return false;}
    After.append(Before,At,4);At+=4;
    for(size_t I=0;I<State.party.size();++I)
    {
        const auto Original=ReviewUnitBytes(State.party[I]);
        if(Before.compare(At,Original.size(),Original)!=0){Error=TEXT("Review persistent record does not match the production serializer");return false;}
        After.append(I==0?ReviewUnitBytes(Member):Original);At+=Original.size();
    }
    if(At>Before.size()-8){Error=TEXT("Review import exceeded the original record section");return false;}
    After.append(Before,At,Before.size()-8-At);
    uint64 Hash=14695981039346656037ull;for(unsigned char B:After){Hash^=B;Hash*=1099511628211ull;}
    for(int32 I=0;I<8;++I)After.push_back(static_cast<char>((Hash>>(I*8))&255));
    const auto Imported=Game.Deserialize(After);
    if(!Imported.ok){Error=UTF8_TO_TCHAR(Imported.message.c_str());return false;}
    return Game.Serialize()==After;
}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFd2RayReviewFixtures,"Fd2.Dos.PlayerRayReviewFixture",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FFd2RayReviewFixtures::RunTest(const FString&)
{
    FFd2DosAssets Assets;fd2::Database Data;fd2::SourceRuntimeData SourceData;FString Error,Text;TSharedPtr<FJsonObject> Base;
    const FString BaselinePath=FPaths::ProjectDir()/TEXT("Tests/Core/Fixtures/chapter2-spell0-precast.fd2");
    if(!Assets.Load(FPaths::ProjectContentDir()/TEXT("Dos"),Error) || !FFd2DosDatabase::Build(Assets.Data(),Data,Error) ||
       !FFd2DosDatabase::BuildSourceRuntimeData(Assets.Data(),Data,SourceData,Error) ||
       !FFileHelper::LoadFileToString(Text,*BaselinePath) || !FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text),Base) || !Base)
    {AddError(Error.IsEmpty()?TEXT("Missing unchanged legal B1T4 checkpoint"):Error);return false;}
    const FString OriginalBaselineText=Text;
    const auto Ok=[this](fd2::CommandResult R){if(!R.ok)AddError(UTF8_TO_TCHAR(R.message.c_str()));return R.ok;};
    fd2::Unit Caster,Member;
    // E9ED constructor and DFD5 deployment own the complete typed record.
    // Level4 known bytes below come from original i3861B9DA/227D1, with
    // declared seed1 and three XP100 grants; they are not natural campaign XP.
    for(int32 Identity:{0,18})
    {
        fd2::Game Constructor;fd2::SourceRuntimeContext Context;fd2::ScriptVm Machine;
        if(!Ok(Constructor.LoadDatabase(Data)) || !Ok(Context.Configure(Constructor,SourceData)) || !Ok(Context.ResetNewGame()))return false;
        fd2::ScriptProgram Program;Program.id="declared-E9ED-constructor";Program.entry=0x1000;
        Program.instructions={{0x1000,5,"push",std::to_string(Identity)},{0x1005,5,"call","0xe9ed"},
            {0x100a,3,"add","esp, 4"},{0x100d,1,"ret",""}};
        if(!Ok(Machine.LoadPrograms({Program},Data.sourceVariant)) || !Ok(Machine.Start(Program.entry,{})) ||
           Machine.Run(Context,100).state!=fd2::VmRunState::Halted || !Ok(Context.ReloadField(fd2::MapId(1),true)))return false;
        const auto* Built=Constructor.FindUnit(fd2::RuntimeSlot(0));if(!Built)return false;
        const int32 Bases[2][3]={{6,4,2},{179,137,47}},Finals[2][4]={{16,12,97,2},{329,233,167,52}};const int32 Index=Identity==18;
        if(!TestEqual<fd2::Number>(TEXT("Source named AP base includes raw template word18"),Built->baseAttack,Bases[Index][0]) ||
           !TestEqual<fd2::Number>(TEXT("Source named DP base includes raw template word20"),Built->baseDefense,Bases[Index][1]) ||
           !TestEqual<fd2::Number>(TEXT("Source named dexterity includes raw template word22"),Built->baseDexterity,Bases[Index][2]) ||
           !TestEqual<fd2::Number>(TEXT("Original EBA2 final AP"),Built->attack,Finals[Index][0]) ||
           !TestEqual<fd2::Number>(TEXT("Original EBA2 final DP"),Built->defense,Finals[Index][1]) ||
           !TestEqual<fd2::Number>(TEXT("Original EBA2 final HIT"),Built->hit,Finals[Index][2]) ||
           !TestEqual<fd2::Number>(TEXT("Original EBA2 final EV"),Built->evade,Finals[Index][3]))return false;
        if(Identity!=18)continue;
        for(const auto& P:OriginalActor18Level4)for(uint32 Address:{fd2::SourceRuntimeContext::UnitBuffer,fd2::SourceRuntimeContext::PartyBuffer})
            if(Context.WriteMemory(Address+P.first,1,P.second)!=fd2::VmMemoryResult::Handled)return false;
        Caster=*Constructor.FindUnit(fd2::RuntimeSlot(0));Member=Constructor.State().party[0];
        if(!TestTrue(TEXT("Named18 inherits actual learning row5, not Sol growth"),
            Caster.growth.learning==std::vector<std::pair<int,fd2::SpellId>>{{2,fd2::SpellId(30)}}) ||
           !TestEqual<fd2::Number>(TEXT("Original level4 restore has enough MP without override"),Caster.mp,27) ||
           !TestEqual(TEXT("Original learning writes only spell30"),Caster.spellMask,uint64{1}<<30))return false;
    }
    TArray<uint8> Bytes;if(!FBase64::Decode(Base->GetStringField(TEXT("core")),Bytes))return false;
    fd2::Game Game;FFd2DosStory Story;
    if(!Ok(Game.LoadDatabase(Data)) || !Ok(Game.Deserialize(std::string_view(reinterpret_cast<const char*>(Bytes.GetData()),Bytes.Num()))) ||
       !Story.Initialize(Assets.Data(),Game,Error) || !Story.RestoreRuntimeState(Base->GetStringField(TEXT("source_context")),Base->GetStringField(TEXT("source_vm")),Error))
    {AddError(Error);return false;}
    auto* Context=Story.SourceRuntime();if(!Context)return false;
    const auto Rng=Game.State().rng;const auto Before=Game.State();
    TArray<int32> OriginalIcons;for(const auto& U:Before.units)OriginalIcons.Add(Story.SourceFieldIconResource(U.slot.value));
    Caster.slot=Before.units[0].slot;Caster.cell=Before.units[0].cell;Caster.facing=Before.units[0].facing;
    Caster.acted=Before.units[0].acted;Member.slot=Before.party[0].slot;Member.cell=Before.party[0].cell;
    if(!ImportReviewActor(Game,Caster,Member,Error)){AddError(Error);return false;}
    // Reconcile explicit raw overlays with the new complete source record;
    // uninitialized E9ED heap offsets are never imported as poison/default0.
    for(const auto& P:OriginalActor18Level4)for(uint32 Address:{fd2::SourceRuntimeContext::UnitBuffer,fd2::SourceRuntimeContext::PartyBuffer})
        if(Context->WriteMemory(Address+P.first,1,P.second)!=fd2::VmMemoryResult::Handled)return false;
    // E761 reuses a matching appearance or appends18, then DFD5 stores EAX
    // into active unit+2. Preserve every other original cache entry and slot.
    uint32 Count=0;if(!Ok(Context->ReadGlobal(0x3bdf,4,Count)) || Count>40)return false;
    uint32 IconSlot=Count;
    for(uint32 I=0;I<Count;++I){uint32 Form=0;if(!Ok(Context->ReadGlobal(0x3b17+I*4,4,Form)))return false;if(Form==18){IconSlot=I;break;}}
    if(IconSlot==Count){if(Count==40 || !Ok(Context->BindGlobal(0x3b17+Count*4,4,18)) || !Ok(Context->BindGlobal(0x3bdf,4,Count+1)))return false;}
    if(!Ok(Context->BindFieldIconCacheSlot(fd2::RuntimeSlot(0),static_cast<uint8>(IconSlot))) ||
       !TestEqual(TEXT("Named18 uses its actual registered FDICON resource"),Story.SourceFieldIconResource(0),18))return false;
    for(const auto& Pair:std::initializer_list<std::pair<int,int>>{{11,14},{12,13}})
    {
        const auto* Unit=Game.FindUnit(fd2::RuntimeSlot(Pair.first));if(!Unit || !Unit->Alive() || Unit->camp!=fd2::Camp::Enemy)return false;
        const uint32 Address=fd2::SourceRuntimeContext::UnitBuffer+Pair.first*80;
        if(Context->WriteMemory(Address,1,Pair.second)!=fd2::VmMemoryResult::Handled ||
           Context->WriteMemory(Address+1,1,14)!=fd2::VmMemoryResult::Handled)return false;
    }
    for(size_t I=1;I<Before.units.size();++I)
    {
        auto Expected=Before.units[I];if(Expected.slot.value==11)Expected.cell={14,14};if(Expected.slot.value==12)Expected.cell={13,14};
        if(!TestTrue(TEXT("Other unit records retain all original facts except two declared positions"),
            ReviewUnitBytes(Game.State().units[I])==ReviewUnitBytes(Expected)) ||
           !TestEqual(TEXT("Other units retain their original source icon slots"),Story.SourceFieldIconResource(Expected.slot.value),OriginalIcons[I]))return false;
    }
    for(size_t I=1;I<Before.party.size();++I)if(!TestTrue(TEXT("Other persistent units are unchanged"),ReviewUnitBytes(Game.State().party[I])==ReviewUnitBytes(Before.party[I])))return false;
    if(!TestEqual(TEXT("Fixture import consumes no live campaign RNG"),Game.State().rng,Rng) ||
       !TestTrue(TEXT("Original named18 level4 can cast30"),Game.CanCast(fd2::RuntimeSlot(0),fd2::SpellId(30))))return false;
    FString Source,Machine;
    if(!Story.SaveRuntimeState(Source,Machine,Error) || !Story.ValidateRuntimeState(Game,Source,Machine,Error))
    {AddError(Error);return false;}
    const auto Core=Game.Serialize();fd2::Game Restored;FFd2DosStory RestoredStory;
    if(!Ok(Restored.LoadDatabase(Data)) || !Ok(Restored.Deserialize(Core)) || !RestoredStory.Initialize(Assets.Data(),Restored,Error) ||
       !RestoredStory.RestoreRuntimeState(Source,Machine,Error) || !TestTrue(TEXT("Strict full checkpoint restores the same Core bytes"),Restored.Serialize()==Core) ||
       !TestEqual(TEXT("Strict restore retains named18 cache identity"),RestoredStory.SourceFieldIconResource(0),18))
    {AddError(Error);return false;}
    auto Row=MakeShared<FJsonObject>();Row->Values=Base->Values;
    Row->SetStringField(TEXT("core"),FBase64::Encode(reinterpret_cast<const uint8*>(Core.data()),Core.size()));
    Row->SetStringField(TEXT("source_context"),Source);Row->SetStringField(TEXT("source_vm"),Machine);
    Row->SetStringField(TEXT("qa_provenance"),TEXT("SYNTHETIC REVIEW ONLY: legal B1T4 checkpoint with complete active0/persistent0 replaced by source E9ED18 plus original i3861B9DA three XP100 grants(seed1) and227D1 restore. Level4 HP321 MP27, source growth/identity/equipment/cache18 retained. Existing enemy11 moves to14,14 and12 to13,14;16 stays15,14. Live campaign RNG and all other unit facts unchanged. This is ability/formation branch input, not natural recruitment, natural XP, or campaign completion. Failed form0 fixture and observations remain separate."));
    Row->SetNumberField(TEXT("qa_caster_identity"),18);Row->SetNumberField(TEXT("qa_caster_form"),18);Row->SetNumberField(TEXT("qa_spell"),30);
    Row->SetNumberField(TEXT("qa_mp_before"),27);Row->SetNumberField(TEXT("qa_mp_after_cast"),3);
    FString Json;FJsonSerializer::Serialize(Row,TJsonWriterFactory<>::Create(&Json));
    if(!FFileHelper::LoadFileToString(Text,*BaselinePath) || !TestEqual(TEXT("Original natural checkpoint file remains byte-for-byte unchanged"),Text,OriginalBaselineText))return false;
    return FFileHelper::SaveStringToFile(Json,*(FPaths::ProjectSavedDir()/TEXT("Checks/player27-ray3-review.fd2")),FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
}
#endif
