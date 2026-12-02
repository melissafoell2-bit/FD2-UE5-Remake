#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Misc/Compression.h"
#include "Serialization/JsonSerializer.h"
#include "Fd2DosStory.h"
#include "Fd2DosDatabase.h"
#include "Fd2DosFieldEffects.h"
#include "Fd2DosSourceRaster.h"
#include "Fd2SourceHeapVm.h"
#include "InputCoreTypes.h"
namespace {
TArray<uint8> MenuBlob(const FString& Root,const TSharedPtr<FJsonObject>& O)
{
    TArray<uint8> Z,B;if(!FFileHelper::LoadFileToArray(Z,*(Root/O->GetStringField(TEXT("path")))))return B;
    B.SetNumUninitialized(O->GetIntegerField(TEXT("bytes")));
    if(!FCompression::UncompressMemory(NAME_Zlib,B.GetData(),B.Num(),Z.GetData(),Z.Num()))B.Empty();return B;
}
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFd2OriginalRestMenuTest,"Fd2.Dos.OriginalRestMenu",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FFd2OriginalRestMenuTest::RunTest(const FString&)
{
    const FString Root=FPaths::ProjectDir()/TEXT("Tests/Core/Fixtures/source-menu43");FString Text,Error;TSharedPtr<FJsonObject> Fixture;
    if(!FFileHelper::LoadFileToString(Text,*(Root/TEXT("menu-source.json")))||!FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text),Fixture))return false;
    FFd2DosAssets Assets;fd2::Database Data;
    if(!Assets.Load(FPaths::ProjectContentDir()/TEXT("Dos"),Error)||!FFd2DosDatabase::Build(Assets.Data(),Data,Error)){AddError(Error);return false;}
    const auto Ok=[&](const fd2::CommandResult& R){if(!R.ok)AddError(UTF8_TO_TCHAR(R.message.c_str()));return R.ok;};
    const double Bios=65536./1193182.;
    for(const auto& CaseValue:Fixture->GetArrayField(TEXT("cases")))for(int32 Rate=0;Rate<2+(CaseValue->AsObject()->GetObjectField(TEXT("input"))->GetBoolField(TEXT("accept"))?0:1);++Rate)
    {
        const auto Case=CaseValue->AsObject(),Input=Case->GetObjectField(TEXT("input"));const bool Accept=Input->GetBoolField(TEXT("accept")),Cancel=Rate==2;
        auto LeafData=MakeShared<FJsonObject>(*Assets.Data());LeafData->Values.Remove(TEXT("source_startup"));
        fd2::Game Game;FFd2DosStory Story;FFd2IndexedCanvas Live;
        if(!Ok(Game.LoadDatabase(Data))||!Ok(Game.NewGame(0x1234,fd2::ChapterId(1)))||!Story.Initialize(LeafData,Game,Error)||
           !Ok(Story.Context.ReloadField(fd2::MapId(0),true))){AddError(Error);return false;}
        Story.CampaignBound=true;Game.SetSourceOutcomeManaged(true);Game.SetSourcePartyManaged(true);Game.SetSourcePhaseManaged(true);Game.SetSourceFieldView(&Story.Context);
        bool Hydrated=false;
        if(!Story.BindSourceFieldBacking(Story.Context,Story.Vm,Error)||!Story.BindSourcePalette(Story.Context,Story.Vm,Hydrated,Error)||
           !Story.BindSourceWalkClock(Story.Context,Hydrated,Error)||!Story.BindSourceUiClock(Story.Context,Hydrated,Error)||!Story.BindSourceIconClock(Story.Context,Hydrated,Error))
        {AddError(Error);return false;}
        Story.SetSourceAudioHost(true,true);
        for(const auto G:{TPair<uint32,uint32>(0x3a10,0),{0x3a14,0},{0x3a2c,0},{0x3c67,0},{0x3aa9,0},{0x3aad,0},{0x3c13,0},{0x3c17,static_cast<uint32>(FMath::FloorToInt64(100.013/Bios))},{0x1aac,1}})
            if(!Ok(Story.Context.BindGlobal(G.Key,4,G.Value)))return false;
        Story.SetGlobal(0x3eec,0x5100001fu);
        Story.RefreshActorsFromCore();Story.PullSourcePresentation();
        const auto Initial=MenuBlob(Root,Input->GetObjectField(TEXT("vga"))),FieldInput=MenuBlob(Root,Input->GetObjectField(TEXT("field")));
        if(Initial.Num()!=64000||FieldInput.Num()!=153216)return false;
        TArray<FColor> Palette;if(!Story.SourceBasePalette(Palette,Error)){AddError(Error);return false;}Live.SetPalette(Palette);
        for(int32 I=0;I<64000;++I)Live.SourcePixel(I%320,I/320,Initial[I],true);
        uint32 Field=0;if(!FFd2DosSourceRaster::FieldBackingAddress(Story.Vm,Field,Error)||
           !Ok(Story.Vm.WriteMemoryKnown(Field,std::span<const uint8>(FieldInput.GetData(),FieldInput.Num()))))return false;
        Story.SetExternalTextPaletteObserver([](double,TArray<FColor>&){}); // explicit stationary DAC device input
        Story.SetSourceFieldSurface(Assets,[&](FFd2IndexedCanvas& Out){Out=Live;},
            [&](FFd2IndexedCanvas& Out,EFd2FieldEffectDrawPart Part,double,int32 Rows,bool Cycle,FString& Why){
                if(!Out.SourceSurfaceActive()||Rows!=192||Cycle!=(Part==EFd2FieldEffectDrawPart::Full)){Why=TEXT("Unexpected Request4 field consumer");return false;}
                if(Part==EFd2FieldEffectDrawPart::Full||Part==EFd2FieldEffectDrawPart::TerrainOnly)
                    for(int32 Y=0;Y<192;++Y)for(int32 X=0;X<312;++X)Out.SourcePixel(X+4,Y+4,(X*11+Y*7+91)&255,true);
                return true; // controlled no-actor field leaf matches the independent ISA inputs
            },[&](const FFd2IndexedCanvas& Out,int32){Live=Out;});
        const auto Mile=[&](const TCHAR* Kind){for(const auto& V:Case->GetArrayField(TEXT("milestones")))if(V->AsObject()->GetStringField(TEXT("kind"))==Kind)return V->AsObject();return TSharedPtr<FJsonObject>{};};
        const auto Compare=[&](const TSharedPtr<FJsonObject>& E,bool Buffers=true){
            if(!E)return false;const auto ExpectedVga=MenuBlob(Root,E->GetObjectField(TEXT("vga"))),ExpectedField=MenuBlob(Root,E->GetObjectField(TEXT("field")));fd2::VmMemoryRegion Actual;
            bool Matches=FFd2DosSourceRaster::CaptureMemory(Story.Vm,0xa0000,64000,Actual,Error)&&std::equal(Actual.bytes.begin(),Actual.bytes.end(),ExpectedVga.GetData());
            Matches=Matches&&FFd2DosSourceRaster::CaptureMemory(Story.Vm,Field,153216,Actual,Error)&&std::equal(Actual.bytes.begin(),Actual.bytes.end(),ExpectedField.GetData());
            if(Buffers)for(const auto& P:E->GetObjectField(TEXT("buffers"))->Values){uint32 Pointer=0;if(!Story.ReadGlobal(FCString::Strtoui64(*P.Key,nullptr,0),Pointer))return false;
                const auto B=MenuBlob(Root,P.Value->AsObject());Matches=Matches&&FFd2DosSourceRaster::CaptureMemory(Story.Vm,Pointer,64000,Actual,Error)&&std::equal(Actual.bytes.begin(),Actual.bytes.end(),B.GetData());}
            return TestTrue(FString::Printf(TEXT("Request4 %s rate%d complete VGA/backing/window buffers"),*E->GetStringField(TEXT("kind")),Rate),Matches);
        };
        double Clock=100.013;
        if(!Story.BeginSourceEndPhaseMenu(Error,Clock)){AddError(Error);return false;}
        FString A,B;Error.Reset();if(!TestFalse(TEXT("menu rejects partial saving"),Story.SaveRuntimeState(A,B,Error)))return false;Error.Reset();
        const double PromptAt=Mile(TEXT("prompt-ret"))->GetNumberField(TEXT("seconds"));
        while(Clock<PromptAt-1.e-9){const double Delta=FMath::Min(Rate?.25:1./240.,PromptAt-Clock);Clock+=Delta;Story.Advance(Delta,Clock);if(Story.View.Faulted){AddError(Story.View.Error);return false;}}
        if(!TestTrue(TEXT("actual SID419 RET enters original1709B"),Story.RestMenuStage==FFd2DosStory::ERestMenuStage::Choice)||
           !TestTrue(TEXT("SID419 exact original RET time"),FMath::Abs(Story.RestMenuTextReturn-PromptAt)<1.e-8))return false;
        // Entry completed four immediate source copies. Then reproduce exactly
        // the independent original polling observations, including a blink cycle.
        const auto& Polls=Case->GetArrayField(TEXT("polls"));
        for(int32 I=1;I<Polls.Num();++I){const auto Poll=Polls[I]->AsObject();const double At=Poll->GetNumberField(TEXT("at"));const int32 Scan=Poll->GetIntegerField(TEXT("scan"));
            if(Scan<0)Story.Advance(At-Clock,At);
            else if(Scan==0x1c){
                // The No route uses actual target hit boxes, still feeding the
                // same source direction/Enter. Hover selection was already made.
                if(Cancel)Story.HandleSourceEndPhasePointer({272,172},false,true,At);
                else if(Accept)Story.HandleSourceEndPhaseKey(EKeys::Enter,At);
                else Story.HandleSourceEndPhasePointer({272,172},true,false,At);
            }else Story.HandleSourceEndPhaseKey(Scan==0x4b?EKeys::Left:EKeys::Right,At);
            Clock=At;if(Story.View.Faulted){AddError(Story.View.Error);return false;}
        }
        if(!TestEqual(TEXT("original1709B distinguishes cancel from confirmation"),Story.RestWindow.ChoiceResult(),Cancel?-1:1))return false;
        const double ReplyAt=Mile(TEXT("reply-ret"))->GetNumberField(TEXT("seconds"));
        while(Clock<ReplyAt-1.e-9){const double Delta=FMath::Min(Rate?.25:1./240.,ReplyAt-Clock);Clock+=Delta;Story.Advance(Delta,Clock);if(Story.View.Faulted){AddError(Story.View.Error);return false;}}
        if(!TestTrue(TEXT("actual reply RET enters200ms hold"),Story.RestMenuStage==FFd2DosStory::ERestMenuStage::Hold)||!Compare(Mile(TEXT("reply-ret"))))return false;
        if(!TestEqual(TEXT("same original shared blink RNG"),uint32(Game.State().rng),uint32(Mile(TEXT("reply-ret"))->GetObjectField(TEXT("state"))->GetIntegerField(TEXT("rng")))))return false;
        Story.HandleSourceEndPhaseKey(EKeys::Enter,Clock+.05);Story.HandleSourceEndPhaseKey(EKeys::Escape,Clock+.1);
        Story.Advance(.15,Clock+.15);if(!TestTrue(TEXT("35052 ignores Enter/Escape until deadline"),Story.SourceEndPhaseMenuActive()))return false;
        const double CloseAt=ReplyAt+.2;
        const double Carry=Accept&&Rate==1?((FMath::FloorToDouble(CloseAt/Bios)+1.)*Bios-CloseAt)*.5:0.;
        Clock=CloseAt+Carry;Story.Advance(.05+Carry,Clock);
        if(Story.View.Faulted){AddError(Story.View.Error);return false;}
        if(!Compare(Mile(TEXT("closed")),false)||!TestFalse(TEXT("all original window pointers are freed at RET"),Story.RestWindow.Active()))return false;
        for(const uint32 G:{0x3c5bu,0x3c5fu,0x3c63u}){uint32 Pointer=0;Story.ReadGlobal(G,Pointer);if(!TestFalse(TEXT("raw window allocation released"),FFd2DosSourceRaster::IsHeapAllocation(Story.Vm,Pointer)))return false;}
        if(!Accept){if(!TestFalse(TEXT("No does not call17A53"),Story.PlayerPhaseOuterActive)||!TestEqual(TEXT("No stays player phase"),Game.State().phase,fd2::Camp::Friend))return false;continue;}
        if(!TestTrue(TEXT("Yes enters shared17A53 outer boundary"),Story.PlayerPhaseOuterActive&&Story.SourceRestPresentationActive()))return false;
        if(!TestTrue(TEXT("menu close passes only the same Tick remainder into rest"),FMath::Abs(Story.RestRaster.SourceSeconds()-Clock)<1.e-8))return false;
        // The menu byte fixture deliberately did not run B0. Materialize the
        // original C1 group1 records for this separate phase-only continuation:
        // otherwise C0 correctly sees no live enemy, starts A0 Victory and
        // requires the unrelated chapter FDTXT3A79 owner absent from this input.
        if(!Ok(Story.Context.ActivateSourceGroup(1)))return false;
        if(!TestTrue(TEXT("phase-only continuation has real original live enemies"),std::any_of(Game.State().units.begin(),Game.State().units.end(),
            [](const fd2::Unit& U){return U.camp==fd2::Camp::Enemy&&!U.dead;})))return false;
        Story.RefreshActorsFromCore();
        // Every actor is already acted: this controls only rest eligibility,
        // keeping this finite caller test focused on handoff/final104C3.
        for(const auto& U:Game.State().units)Story.Context.WriteMemory(fd2::SourceRuntimeContext::UnitBuffer+U.slot.value*80+5,1,U.dead?0x81:0x80);
        Story.Advance(.25,Clock+.25);Clock+=.25;
        if(Story.View.Faulted){AddError(Story.View.Error);return false;}
        uint32 Allow=1;Story.ReadGlobal(0x1aac,Allow);if(!TestEqual(TEXT("rest leaf does not restore1AAC"),Allow,0u))return false;
        // This is a declared phase-only component continuation, not AI combat.
        for(uint32 I=3;I<0x33;++I)Story.Context.WriteMemory(fd2::SourceRuntimeContext::ControlBuffer+I,1,255);
        const auto* Sol=Game.FindUnit(fd2::RuntimeSlot(0));if(!Sol)return false;const auto SolCell=Sol->cell;
        Story.SyncFieldPresentation({0,0},{0,0});int32 FocusFrames=0;
        Story.SetSourceMovementObservers([](double){},[](double){},[&](double,bool TerrainOnly,bool Full){if(!TerrainOnly&&Full)++FocusFrames;});
        for(const fd2::Camp Side:{fd2::Camp::Npc,fd2::Camp::Enemy,fd2::Camp::Friend}){
            double Return=0.,Unused=0.;Story.TakeSourcePhaseContinuation(Return,Unused);
            if(!Story.BeginPhaseEvents(Side,Game.State().turn,Error)){AddError(Error);return false;}
            for(int32 I=0;I<2000&&Story.View.Active;++I){Clock+=.025;Story.Advance(.025,Clock);}
            if(Story.View.Faulted){AddError(Story.View.Error);return false;}
            Story.TakeSourcePhaseContinuation(Return,Unused);
            if(!Ok(Game.ApplySourcePhasePoison())||!Story.BeginGate(0,Error,true)||!Ok(Game.CompleteSourcePhaseStatus())||!Story.FinishPhaseCaller(Error)){AddError(Error);return false;}
            if(Side!=fd2::Camp::Friend){Story.ReadGlobal(0x1aac,Allow);if(!TestEqual(TEXT("NPC/Enemy local RET keeps1AAC0"),Allow,0u)||!Ok(Game.EndPhase()))return false;}
            else if(!TestTrue(TEXT("final focus remains active without publishing premature completion"),Story.View.Active&&!Story.View.Completed))return false;
        }
        for(int32 I=0;I<2000&&Story.View.Active;++I){Clock+=.025;Story.Advance(.025,Clock);}
        if(Story.View.Faulted){AddError(Story.View.Error);return false;}
        Story.ReadGlobal(0x1aac,Allow);
        if(!TestFalse(TEXT("whole17A53 returns after final focus"),Story.PlayerPhaseOuterActive)||!TestEqual(TEXT("149BF restores1AAC only after whole return"),Allow,1u)||
           !TestTrue(TEXT("17EF3 focuses actual runtime0"),Story.View.CursorCell==FIntPoint(SolCell.x,SolCell.y))||!TestTrue(TEXT("final104C3 produces real source redraws"),FocusFrames>0))return false;
    }
    return true;
}
#endif
