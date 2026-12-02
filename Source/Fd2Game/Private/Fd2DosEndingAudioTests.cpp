#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "Misc/Paths.h"
#include "Misc/FileHelper.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"
#include "Fd2DosAssets.h"
#include "Fd2DosDatabase.h"
#include "Fd2DosStory.h"
#include "Fd2DosEndingFieldFixture.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFd2OriginalEndingAudioPrerequisiteTest,"Fd2.Dos.OriginalEndingAudioPrerequisite",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FFd2OriginalEndingAudioPrerequisiteTest::RunTest(const FString&)
{
    FFd2DosAssets Assets;fd2::Database Data;FString Error;
    if(!Assets.Load(FPaths::ProjectContentDir()/TEXT("Dos"),Error)||!FFd2DosDatabase::Build(Assets.Data(),Data,Error))
    {AddError(Error);return false;}
    // This existing fixture skips Title and supplies late party records.
    // Keep its legacy component input explicit, without adding startup history.
    const auto FixtureData=MakeShared<FJsonObject>(*Assets.Data());FixtureData->RemoveField(TEXT("source_startup"));
    fd2::Game Game;FFd2DosStory Story;FFd2DosField Field;FFd2IndexedCanvas Canvas;double Time=0.;
    Story.SetSourceAudioHost(true,true); // explicit original enabled-device branch
    if(!Game.LoadDatabase(Data)||!Game.NewGame(0x1234,fd2::ChapterId(1))||!Story.Initialize(FixtureData,Game,Error)||!Story.BeginIntro(1,Error))
    {AddError(Error);return false;}
    auto AdvanceToIdle=[&](int32 Limit)
    {
        for(int32 Step=0;Step<Limit && Story.Presentation().Active;++Step)
        {
            constexpr double Delta=1./60.;Time+=Delta;Story.Advance(Delta,Time);
            if(Story.Presentation().AwaitingConfirmation)Story.Confirm();
            if(Story.Presentation().Faulted){AddError(Story.Presentation().Error);return false;}
        }
        return Story.Presentation().Completed && !Story.Presentation().Active;
    };
    if(!TestTrue(TEXT("Actual B0 returns before declared late setup"),AdvanceToIdle(30000)))return false;
    auto* Context=Story.SourceRuntime();if(!Context)return false;
    Field.Initialize(Assets.Data());Canvas.BeginSourceTracking();
    BindEndingFieldFixture(Story,Field,Assets,Game,Canvas);
    // Declared late-party prerequisite, not chapters2..26 replay. B26 drama76
    // consumes all16 deployed slots; its text needs named0/4/9/24 and actual
    // source runtime36/37. The original E9ED constructor creates every added
    // persistent record. No sound allocation or numeric handle is injected.
    for(const uint8 Identity:{3,5,8,11,21,24,1,2,6,7,10,12})
    {
        fd2::ScriptVm Arguments;
        if(!Arguments.MapMemory(0x71000000u,{0,0,0,0,Identity,0,0,0}))return false;
        Arguments.SetRegister(fd2::VmRegister::Esp,0x71000000u);
        const auto Result=Context->Call(Arguments,{0xe9ed,0,0});
        if(Result.disposition!=fd2::VmCallDisposition::Completed){AddError(UTF8_TO_TCHAR(Result.message.c_str()));return false;}
    }
    if(!TestEqual(TEXT("B26 declared party fills its original16 slots"),static_cast<int32>(Game.State().party.size()),16))return false;
    for(const auto& Member:Game.State().party)for(const auto& Item:Member.inventory)
        if(!Item.Empty() && Item.item.value==100){AddError(TEXT("Declared alternate-ending party unexpectedly owns item100"));return false;}
    auto Live80=[&]()
    {
        int32 Count=0;
        for(const auto& Region:Story.Vm.State().memory)
            if(Story.ResourceChunk(Region.address+8)==80)++Count;
        return Count;
    };
    const int32 BeforeIntro=Live80();const uint64 SoundsBeforeIntro=Story.Presentation().SoundRevision;
    if(!Story.BeginIntro(27,Error)){AddError(Error);return false;}
    if(!TestTrue(TEXT("Actual B26 entry31239 and its full source presentation return"),AdvanceToIdle(90000)))return false;
    uint32 Inherited=0;
    if(!Context->ReadGlobal(0x3b13,4,Inherited))return false;
    TestEqual(TEXT("Three source beams perform all six real E90280 loads"),Live80()-BeforeIntro,6);
    TestEqual(TEXT("B26 retains its actual final21E92 allocation"),Story.ResourceChunk(Inherited),80);
    TestTrue(TEXT("Enabled B26 emitted source sample cues"),Story.Presentation().SoundRevision>SoundsBeforeIntro);
    TestEqual(TEXT("B26 kept its original field identity"),Context->State().field.value,26);
    TestTrue(TEXT("Source36/37 text actors exist after the real loader"),Game.FindUnit(fd2::RuntimeSlot(36))&&Game.FindUnit(fd2::RuntimeSlot(37)));

    // Exact resource history tested here: no intervening field spell, item or
    // summon resource lifecycle. Enemy-death flags are the declared C26 input;
    // C26 itself must produce victory and dispatch A26. This is not a natural
    // battle replay and is deliberately separate from the freed-bank cases.
    for(const auto& Unit:Game.State().units)if(Unit.camp==fd2::Camp::Enemy)
        if(Context->WriteMemory(fd2::SourceRuntimeContext::UnitBuffer+Unit.slot.value*80+5,1,1)!=fd2::VmMemoryResult::Handled)return false;
    const int32 BeforeA=Live80();uint64 PreviousSound=Story.Presentation().SoundRevision;
    if(!Story.BeginGate(0,Error,false)){AddError(Error);return false;}
    bool SawFlash=false,SawAllowedSound=false;
    for(int32 Step=0;Step<90000 && Story.Presentation().Active;++Step)
    {
        if(Story.Presentation().SoundRevision!=PreviousSound)
        {
            SawAllowedSound|=Story.Presentation().SoundEffect==80 && Story.Presentation().SoundSub==1 && !Story.Presentation().SoundStop;
            PreviousSound=Story.Presentation().SoundRevision;
        }
        if(Story.Presentation().Primitive==0x19a22 && Story.UnitFlash.Active)
        {SawFlash=true;break;}
        Time+=1./60.;Story.Advance(1./60.,Time);
        if(Story.Presentation().AwaitingConfirmation)Story.Confirm();
        if(Story.Presentation().Faulted){AddError(Story.Presentation().Error);return false;}
    }
    TestTrue(TEXT("Original C26 dispatches alternate A26 and reaches22B42"),SawFlash);
    TestTrue(TEXT("A26 enabled flash emits80/sub1 from the inherited source allocation"),SawAllowedSound);
    uint32 AtFlash=0;Context->ReadGlobal(0x3b13,4,AtFlash);
    TestEqual(TEXT("A26 uses the unchanged B26 pointer"),AtFlash,Inherited);
    TestEqual(TEXT("A26 has no invented interim80 reload"),Live80(),BeforeA);
    TestEqual(TEXT("Inherited pointer is still actually live"),Story.ResourceChunk(AtFlash),80);
    auto Report=MakeShared<FJsonObject>();
    Report->SetBoolField(TEXT("reached_original_22b42"),SawFlash);
    Report->SetBoolField(TEXT("enabled_original_flash_sound"),SawAllowedSound);
    Report->SetNumberField(TEXT("B26_new_live80_allocations"),Live80()-BeforeIntro);
    Report->SetNumberField(TEXT("inherited_pointer"),Inherited);Report->SetNumberField(TEXT("flash_pointer"),AtFlash);
    Report->SetStringField(TEXT("scope"),TEXT("Declared16-member late party plus enemies-dead C26 input; actual B26 intro and C26/A26 source dispatch; no injected audio load; no intervening field resource lifecycle; not natural campaign completion or freed-memory proof."));
    FString Json;FJsonSerializer::Serialize(Report,TJsonWriterFactory<>::Create(&Json));
    FFileHelper::SaveStringToFile(Json,*(FPaths::ProjectSavedDir()/TEXT("Checks/ending-audio-prerequisite.json")));
    return true;
}
#endif
