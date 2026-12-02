#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "Misc/Paths.h"
#include "Misc/Crc.h"
#include "Fd2DosAssets.h"
#include "Fd2DosDatabase.h"
#include "Fd2DosField.h"
#include "Fd2DosStory.h"
#include "Fd2DosBattle.h"
#include "Fd2DosEndingFieldFixture.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFd2OriginalEndingFlowTest,"Fd2.Dos.OriginalEndingFlow",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FFd2OriginalEndingFlowTest::RunTest(const FString&)
{
    FFd2DosAssets Assets;FString Error;fd2::Database Data;
    if(!Assets.Load(FPaths::ProjectContentDir()/TEXT("Dos"),Error) || !FFd2DosDatabase::Build(Assets.Data(),Data,Error))
    {AddError(Error);return false;}
    // This existing scenario starts directly at B0 and injects declared late
    // party/gate facts. It has no Title/A00 allocator history; keep that
    // legacy fixture domain explicit without changing the production catalog.
    const auto FixtureData=MakeShared<FJsonObject>(*Assets.Data());
    FixtureData->RemoveField(TEXT("source_startup"));
    for(const int32 SourceMap:{26,29})
    {
        fd2::Game Game;FFd2DosStory Story;FFd2DosField Field;FFd2DosBattle Battle;FFd2IndexedCanvas Canvas;
        if(!Game.LoadDatabase(Data) || !Game.NewGame(0x1234,fd2::ChapterId(1)) ||
           !Story.Initialize(FixtureData,Game,Error) || !Story.BeginIntro(1,Error))
        {AddError(Error.IsEmpty()?TEXT("Cannot prepare actual B0 source ending fixture"):Error);return false;}
        double Time=0.;
        for(int32 Step=0;Step<30000 && Story.Presentation().Active;++Step)
        {
            Time+=.0625;Story.Advance(.0625,Time);
            if(Story.Presentation().AwaitingConfirmation)Story.Confirm();
            if(Story.Presentation().Faulted){AddError(Story.Presentation().Error);return false;}
        }
        if(!Story.Presentation().Completed){AddError(TEXT("Original B0 did not return before ending fixture setup"));return false;}
        // Declared late-state fixture, not a replay of chapters2..30. B0's
        // four records alone omit mandatory late dialogue speakers. Source
        // A26 uses FDTXT27 entries8..16; A29 uses30/9..10 then31/0..1. Their
        // complete named-speaker set is0,3,4,5,8,9,11,21,24 (audit20c).
        // Add only the absent records using the production E9ED constructor
        // and the fixed EXE's real32-row named table. These are explicit test
        // input facts; this ABI setup does not claim their prior recruitment
        // episodes, levels or ordering were naturally played through.
        auto* Context=Story.SourceRuntime();
        if(!Context){AddError(TEXT("Source ending fixture lost its context"));return false;}
        for(const uint8 Identity:{3,5,8,11,21,24})
        {
            fd2::ScriptVm Arguments;
            constexpr uint32 ArgumentBase=0x60000000;
            const auto Mapped=Arguments.MapMemory(ArgumentBase,{0,0,0,0,Identity,0,0,0});
            if(!Mapped.ok){AddError(UTF8_TO_TCHAR(Mapped.message.c_str()));return false;}
            Arguments.SetRegister(fd2::VmRegister::Esp,ArgumentBase);
            const auto Constructed=Context->Call(Arguments,{0xe9ed,0,0});
            if(Constructed.disposition!=fd2::VmCallDisposition::Completed)
            {AddError(UTF8_TO_TCHAR(Constructed.message.c_str()));return false;}
        }
        for(const int32 Identity:{0,3,4,5,8,9,11,21,24})
        {
            bool Found=false;
            for(const auto& Member:Game.State().party)Found|=Member.sourceIdentityByte8==Identity;
            if(!TestTrue(FString::Printf(TEXT("Late fixture includes source103A8 identity%d"),Identity),Found))return false;
        }
        // The original C gate must produce A; neither outcome nor terminal PC
        // is injected. Enemies-dead and the above party are declared inputs.
        Story.SetGlobal(0x3c03,SourceMap);
        if(!Story.ReloadField(Error)){AddError(Error);return false;}
        Story.Actions.Reset();Story.ActionStarted=false; // fixture is after the loader's displayed fade
        if(SourceMap==26)
        {
            // Declared B26 post-beam resource state: original21E92 calls
            // 1AC13 again, leaving live FDOTHER80 in3B13. This alternate
            // A26 path skips22A36's own beam. No intervening field spell,
            // item or summon release is part of this fixture. Invoke the
            // existing producer directly as fixture setup, without running
            // or forging a VM return. A29 loads its own bank at22F90.
            const auto Prepared=Story.Call(Story.Vm,{0x1ac13,0,0});
            uint32 SoundHandle=0;
            if(Prepared.disposition!=fd2::VmCallDisposition::Completed ||
               !Story.ReadGlobal(0x3b13,SoundHandle) || Story.ResourceChunk(SoundHandle)!=80)
            {AddError(TEXT("Declared B26 post-beam fixture has no live original FDOTHER80 allocation"));return false;}
        }
        for(const auto& Unit:Game.State().units)
            if(Unit.camp!=fd2::Camp::Friend && Context->WriteMemory(fd2::SourceRuntimeContext::UnitBuffer+Unit.slot.value*80+5,1,1)!=fd2::VmMemoryResult::Handled)
            {AddError(TEXT("Cannot bind declared ending gate death fact"));return false;}
        const auto* Hero=Game.FindUnit(fd2::RuntimeSlot(0));const auto* Companion=Game.FindUnit(fd2::RuntimeSlot(1));
        if(!TestTrue(TEXT("Ending gate fixture preserves both required living source party slots"),Hero && Companion && !Hero->dead && !Companion->dead))return false;
        if(SourceMap==29 && !TestTrue(TEXT("C30 fixture includes its actual runtime20 record"),Game.FindUnit(fd2::RuntimeSlot(20))!=nullptr))return false;
        Field.Initialize(Assets.Data());Field.SetSourceContext(Context);Field.SetSourceState(&Context->State());
        Field.SetIconResourceResolver([&Story](int32 Slot){return Story.SourceFieldIconResource(Slot);});
        Field.SetSourceMemoryReader([&Story](uint32 Address,unsigned Width,uint32& Value,FString& Why)
        {return Story.ReadSourceMemory(Address,Width,Value,Why);});
        Battle.Initialize(Assets.Data());Battle.SetSourceState(&Context->State());
        if(const auto* Palette=Assets.Palette(TEXT("master")))Canvas.SetPalette(*Palette);
        // The constructor's zero display bytes are not a source clear. Start
        // unknown once, before actual independent tile/background writes.
        // Pixel/Blit record their writes; skip/dither retain the prior mask.
        // Do not reset tracking each redraw: original retained bytes survive.
        Canvas.BeginSourceTracking();
        BindEndingFieldFixture(Story,Field,Assets,Game,Canvas);
        auto Draw=[&]() -> bool
        {
            const auto& View=Story.Presentation();
            if(View.Faulted){Error=View.Error;return false;}
            // Raw ending raster owns its own VGA. Match the production domain
            // boundary instead of performing an extra field redraw over it.
            if(Story.SourceFieldBackingActive())
            {
                const FIntPoint Offset(FMath::RoundToInt(View.CameraPixelOffset.X),FMath::RoundToInt(View.CameraPixelOffset.Y));
                const FIntPoint Camera=View.CameraCell*24+Offset;
                Field.SetBackgroundResource(View.BackgroundResourceMap,View.BackgroundRevision);
                uint32 Algorithm=0;if(Context->ReadGlobal(0x3c03,4,Algorithm).ok)Field.SetBackgroundAlgorithmMap(static_cast<int32>(Algorithm));
                Field.SetBackgroundScrollSpeed(View.BackgroundScrollSpeed);
                if(!Field.DrawBase(View.CurrentMap,Camera,Time,Assets,Canvas,Offset,Story.SourceFieldRasterHeight(),&Error))return false;
                Story.DrawSourceUnderlay(Assets,Canvas);
                Field.AdvanceSpriteClock(Time);
                for(const auto& Actor:View.Actors)
                {
                    if(Actor.Dead)continue;
                    const int32 Frame=Actor.IconResource*12+Actor.Facing*3+Actor.IconFrame;
                    if(const auto* Image=Assets.Image(FString::Printf(TEXT("icons/%04d"),Frame)))
                        Canvas.Blit(*Image,4+Actor.Cell.X*24+FMath::RoundToInt(Actor.PixelOffset.X)-Camera.X,
                            4+Actor.Cell.Y*24+FMath::RoundToInt(Actor.PixelOffset.Y)-Camera.Y-6,(Actor.RawFlags&0x80)!=0);
                }
                if(!Field.DrawForeground(View.CurrentMap,Camera,Time,Assets,Canvas,Story.SourceFieldRasterHeight(),&Error))return false;
                Story.DrawSourceOverlay(Assets,Canvas);
            }
            Story.DrawSourceScreenOverlay(Assets,Canvas);FFd2DosField::ClipViewport(Canvas);
            Story.DrawSourceDialogue(Assets,Canvas);Story.DrawSourcePalette(Assets,Canvas);
            if(View.Faulted){Error=View.Error;return false;}
            return true;
        };
        if(!Draw()){AddError(Error);return false;}
        if(!Story.BeginGate(0,Error,false)){AddError(Error);return false;}
        int32 Cinematics=0,Frames=0;bool SawRawText=false;uint32 LastBattleCrc=0;
        for(;Frames<180000 && Story.Presentation().Active;++Frames)
        {
            constexpr double Delta=1./60.;Time+=Delta;
            if(Story.Presentation().AwaitingCinematicBattle)
            {
                Battle.Advance(Game,Assets,Context,Delta,true);
                if(!Battle.Error().IsEmpty()){AddError(Battle.Error());return false;}
                Battle.Render(Game,Assets,Canvas,[](const fd2::Unit&,FIntPoint){});
                if(Battle.CinematicFinished())
                {
                    LastBattleCrc=FCrc::MemCrc32(Canvas.Pixels().GetData(),Canvas.Pixels().Num());
                    if(!Story.ResumeCinematicBattle(Canvas,Error)){AddError(Error);return false;}
                    Battle.Reset();++Cinematics;
                    // Immediate next source F488/wait20 changes the palette;
                    // held indexed pixels must still be that actual final battle.
                    Story.DrawSourceDialogue(Assets,Canvas);Story.DrawSourcePalette(Assets,Canvas);
                    if(!TestEqual(TEXT("Actual cinematic final indices survive return into source palette/wait"),
                        FCrc::MemCrc32(Canvas.Pixels().GetData(),Canvas.Pixels().Num()),LastBattleCrc))return false;
                }
                Story.Advance(0.,Time); // maintain the shared host clock while this call is suspended
            }
            else
            {
                Story.Advance(Delta,Time);
                if(!Draw())
                {AddError(FString::Printf(TEXT("Ending A%d PC0x%x raster: %s"),SourceMap,Story.Presentation().SourcePc,*Error));return false;}
                if(Story.Presentation().AwaitingConfirmation)Story.Confirm();
            }
            SawRawText|=Story.EndingRasterActive;
            if(Story.Presentation().Faulted)
            {
                AddError(FString::Printf(TEXT("Ending A%d PC0x%x primitive0x%x: %s"),SourceMap,
                    Story.Presentation().SourcePc,Story.Presentation().Primitive,*Story.Presentation().Error));return false;
            }
        }
        if(!TestTrue(TEXT("Original late gate reaches its exact source self-loop terminal"),
            Story.Presentation().CampaignEnded && Story.Presentation().Completed && Context->State().campaignEnded &&
            Story.Vm.State().pc==static_cast<uint32>(SourceMap==26?0x22baa:0x230bd) && !Story.Vm.State().halted))return false;
        TestTrue(TEXT("Source ending executes raw text/raster rather than replacing the credits"),SawRawText);
        TestTrue(TEXT("The original ending calls and returns from its cinematic battle"),Cinematics>0);
        TestTrue(TEXT("Ending keeps its separate source field30 identity"),Context->State().field==fd2::MapId(30) && Game.State().map==fd2::MapId(SourceMap));
        TestTrue(TEXT("Source credits alter the held battle framebuffer"),LastBattleCrc!=FCrc::MemCrc32(Canvas.Pixels().GetData(),Canvas.Pixels().Num()));
        AddInfo(FString::Printf(TEXT("Declared legacy A%d fixture: %d frames, %d cinematic handoffs, source PC0x%x; source-written pixel mask; no Title/heap/natural campaign claim"),
            SourceMap,Frames,Cinematics,Story.Vm.State().pc));
    }
    return true;
}
#endif
