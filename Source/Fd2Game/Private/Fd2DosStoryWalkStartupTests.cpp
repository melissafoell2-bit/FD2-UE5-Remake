#if WITH_DEV_AUTOMATION_TESTS
#include "Fd2DosSourceStartup.h"
#include "Fd2DosAssets.h"
#include "Fd2DosDatabase.h"
#include "Fd2DosStory.h"
#include "Fd2DosTitle.h"
#include "Fd2DosTitleCaller.h"
#include "Fd2DosField.h"
#include "Fd2DosFieldEffects.h"
#include "Fd2DosSourceRaster.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Misc/SecureHash.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
namespace {
bool StoryWalkStartupJson(const FString& Path,TSharedPtr<FJsonObject>& Out)
{FString Text;return FFileHelper::LoadFileToString(Text,*Path)&&FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text),Out)&&Out;}
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFd2OriginalStoryWalkStartupTest,"Fd2.Dos.OriginalStoryWalkStartup",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FFd2OriginalStoryWalkStartupTest::RunTest(const FString&)
{
    FFd2DosAssets Assets;fd2::Database Data;FString Error;TSharedPtr<FJsonObject> TitleFixture;
    if(!Assets.Load(FPaths::ProjectContentDir()/TEXT("Dos"),Error)||!FFd2DosDatabase::Build(Assets.Data(),Data,Error)||
       !StoryWalkStartupJson(FPaths::ProjectDir()/TEXT("Tests/Core/Fixtures/title-source.json"),TitleFixture))
    {AddError(Error.IsEmpty()?TEXT("Original walking startup inputs absent"):Error);return false;}
    fd2::Game Game;FFd2DosStory Story;FFd2DosTitle Title;FFd2DosTitleCaller Caller;FFd2IndexedCanvas Canvas;
    const auto Failure=[&](const TCHAR* CallerName)
    {const auto& V=Story.Presentation();AddError(FString::Printf(TEXT("%s: %s [map%d PC0x%x primitive0x%x]"),
        CallerName,Error.IsEmpty()?TEXT("caller returned false without a diagnostic"):*Error,V.CurrentMap,V.SourcePc,V.Primitive));return false;};
    Story.SetSourceAudioHost(true,true);
    const auto LoadedGame=Game.LoadDatabase(std::move(Data));if(!LoadedGame){Error=UTF8_TO_TCHAR(LoadedGame.message.c_str());return Failure(TEXT("Game.LoadDatabase"));}
    const auto NewGame=Game.NewGame(0x1234,fd2::ChapterId(1));if(!NewGame){Error=UTF8_TO_TCHAR(NewGame.message.c_str());return Failure(TEXT("Game.NewGame before Title"));}
    if(!Story.Initialize(Assets.Data(),Game,Error))return Failure(TEXT("Story.Initialize233AB"));
    uint32 PreviousPortrait=0xffffffffu;
    if(!TestTrue(TEXT("233AB binds the original DATO previous pointer"),Story.ReadGlobal(0x3a85,PreviousPortrait)) ||
       !TestEqual(TEXT("3A85 agrees with both captured233AB and initialized LE bytes"),PreviousPortrait,0u))return false;
    if(!Story.RequestSourceMusic(18,0,Error,0.))return Failure(TEXT("230BF initial music18"));
    // Exact original permitted skip times from the existing i386 title oracle.
    // START is one private-style source key; the available-count input is1.
    const auto Case=TitleFixture->GetArrayField(TEXT("cases"))[1]->AsObject();const auto& Times=Case->GetArrayField(TEXT("input_skip_seconds"));
    if(!Title.Begin(Story,Assets,Canvas,Case->GetNumberField(TEXT("start")),[](){return 1;},Error))return Failure(TEXT("Title.Begin1CFDC"));
    int32 Skip=0;bool Start=false;
    for(int32 I=0;I<1000&&Title.Active();++I)
    {
        double End=Title.SourceSeconds()+.25;
        if(Times.IsValidIndex(Skip))End=FMath::Min(End,Times[Skip]->AsNumber()-1.e-8);
        if(!Start)End=FMath::Min(End,Case->GetNumberField(TEXT("menu_seconds")));
        if(!Title.Advance(FMath::Max(0.,End-Title.SourceSeconds()),Error))return Failure(TEXT("Title.Advance"));
        if(Times.IsValidIndex(Skip)&&FMath::Abs(Title.SourceSeconds()-(Times[Skip]->AsNumber()-1.e-8))<1.e-9)
        {if(!Title.HandleSourceKey(32,57,Title.SourceSeconds(),Error))return Failure(TEXT("Title Space poll"));++Skip;}
        if(!Start&&Title.AwaitingKey())
        {if(!Title.HandleSourceKey(13,28,Title.SourceSeconds(),Error))return Failure(TEXT("Title START key"));Start=true;}
        Title.DrainSounds();
    }
    if(!TestTrue(TEXT("Original three skips and START return"),Skip==3&&Title.Finished()&&Title.Choice()==0))return false;
    Title.Render(Canvas);
    const auto CheckTitleVga=[&](const TCHAR* Boundary)
    {
        for(const auto& Region:Story.Vm.State().memory)if(Region.address==0xa0000)
        {
            return TestTrue(FString(Boundary)+TEXT(" retains source1D68A full zero VGA"),Region.bytes.size()==64000 &&
                std::all_of(Region.bytes.begin(),Region.bytes.end(),[](uint8 V){return V==0;})) &&
                TestTrue(FString(Boundary)+TEXT(" retains original35058 complete byte provenance"),Region.initialized.size()==64000 &&
                std::all_of(Region.initialized.begin(),Region.initialized.end(),[](uint8 V){return V==1;}));
        }
        AddError(FString(Boundary)+TEXT(" lost the source Title VGA allocation"));return false;
    };
    if(!CheckTitleVga(TEXT("Title RET")))return false;
    if(!Caller.Begin(Story,Assets,Canvas,0,Title.SourceSeconds(),{},Error))return Failure(TEXT("TitleCaller.Begin23658"));
    for(int32 I=0;I<10&&!Caller.WaitingForNewGame();++I)if(!Caller.Advance(.25,Error))return Failure(TEXT("TitleCaller.Advance23658"));
    if(!TestTrue(TEXT("Original23658 reaches B0 handoff"),Caller.WaitingForNewGame()))return false;
    if(!CheckTitleVga(TEXT("23658 beforeB0")))return false;
    if(!Story.FlushSourceMemory(Error))return Failure(TEXT("Pre-NewGame physical handoff"));Title.HandoffSourceAllocation();
    if(!Game.NewGame(0x1234,fd2::ChapterId(1))){AddError(TEXT("Host new game reset failed"));return false;}Story.Reset();
    if(!CheckTitleVga(TEXT("Host new-game reset")))return false;
    if(!Story.BeginIntro(1,Error,Caller.SourceSeconds()))return Failure(TEXT("Story.BeginIntro B0"));
    if(!CheckTitleVga(TEXT("BeginIntro first yield")))return false;

    uint32 Offset=1;
    if(!TestTrue(TEXT("Fresh BeginIntro binds the LE-initialized complete3AF5 DWORD"),Story.ReadSourceMemory(0x3af5,4,Offset,Error)) ||
       !TestEqual(TEXT("First original108CD inherits the actual initial offset"),Offset,0u))return false;
    FFd2DosField Field;Field.Initialize(Assets.Data());
    Field.SetSourceContext(&Story.Context);Field.SetSourceState(&Story.Context.State());
    Field.SetIconResourceResolver([&](int32 Slot){return Story.SourceFieldIconResource(Slot);});
    Field.SetIconFrameResolver([&](int32 Slot,int32 Facing,int32 Frame){return Story.SourceFieldIconFrame(Slot,Facing,Frame);});
    Story.SetExternalTextPaletteObserver([&](double At,TArray<FColor>& P){FFd2IndexedCanvas F;F.SetPalette(P);Field.ApplyPaletteCycle(At,F,true);P=F.PaletteColors();});
    Field.SetSourceMemoryReader([&](uint32 A,unsigned Width,uint32& V,FString& Why){return Story.ReadSourceMemory(A,Width,V,Why);});
    FFd2SourceBackgroundHost Background;
    Background.ReadMasked=[&](uint32 G,int64 O,int32 L,TArray<uint8>& B,TArray<uint8>& K,FString& Why){return Story.ReadSourceBackground(G,O,L,B,K,Why);};
    Background.CopyWords=[&](uint32 SG,int64 SO,uint32 DG,int64 DO,int32 N,FString& Why){return Story.CopySourceBackgroundWords(SG,SO,DG,DO,N,Why);};
    Background.Rotate=[&](FString& Why){return Story.RotateSourceBackground(Why);};Field.SetSourceBackgroundHost(MoveTemp(Background));
    int32 Entries=0,Copies=0,FirstCopies=0,Frames=0;
    uint32 FirstY=0,FirstCamera=0,FirstCursor=0,FirstRelative=0,FirstSound=0,FirstRandom=0;
    bool CallbackOk=true,SawSuspendedParent=false,Returned=false;
    const auto Configure=[&]()
    {
        const auto& V=Story.Presentation();uint32 Map=0;if(!Story.ReadGlobal(0x3c03,Map)){Error=TEXT("Source chapter missing in startup raster");return false;}
        Field.SetSourceState(&Story.Context.State());Field.SetBackgroundResource(V.BackgroundResourceMap,V.BackgroundRevision);
        Field.SetBackgroundAlgorithmMap(Map);Field.SetBackgroundScrollSpeed(V.BackgroundScrollSpeed);
        Field.SetHighlightCells({},false);Field.SetHighlightPhaseOverride(-1);return true;
    };
    const auto CoordinatesFor=[&](int32 Rows,FFd2SourceFieldCoordinates& C,FString& Why)
    {
        uint32 X=0,Y=0,Algorithm=0;
        if(!Story.ReadSourceMemory(0x3aa9,4,X,Why)||!Story.ReadSourceMemory(0x3aad,4,Y,Why)||
           !Story.ReadSourceMemory(0x3c03,4,Algorithm,Why))return false;
        C.TileCamera={static_cast<int32>(X),static_cast<int32>(Y)};C.TileCount={13,Rows==193?9:8};
        if(Algorithm==17||Algorithm==21||Algorithm==22||Algorithm==27)
        {if(!Story.ReadSourceMemory(0x3b07,4,X,Why)||!Story.ReadSourceMemory(0x3b0b,4,Y,Why))return false;
         C.BackgroundStep={static_cast<int32>(X),static_cast<int32>(Y)};}
        return true;
    };
    const auto Actors=[&](FFd2IndexedCanvas& Out,FIntPoint Camera,double Seconds,FString& Why)
    {
        const auto& V=Story.Presentation();uint32 Units=0,Cx=0,Cy=0,Cols=0,Rows=0;
        if(!Story.ReadSourceMemory(0x3a45,4,Units,Why)||!Story.ReadSourceMemory(0x3aa9,4,Cx,Why)||
           !Story.ReadSourceMemory(0x3aad,4,Cy,Why)||!Story.ReadSourceMemory(0x1a87,4,Cols,Why)||
           !Story.ReadSourceMemory(0x1a8b,4,Rows,Why))return false;
        bool Any=false;for(const auto& A:V.Actors)Any|=!A.Dead;if(Any)Field.AdvanceSpriteClock(Seconds);
        for(const auto& A:V.Actors)if(!A.Dead)
        {
            const uint32 Base=Units+A.RuntimeSlot*80;uint32 Cell=0,Flags=0,Status=0;
            if(!Story.ReadSourceMemory(Base,2,Cell,Why))return false;
            const int64 Xcell=Cell&255,Ycell=(Cell>>8)&255;
            if(Xcell<static_cast<int32>(Cx)-1 || Xcell>static_cast<int32>(Cx)+Cols ||
               Ycell<static_cast<int32>(Cy)-1 || Ycell>static_cast<int32>(Cy)+Rows+1)continue;
            if(!Story.ReadSourceMemory(Base+5,1,Flags,Why)||!Story.ReadSourceMemory(Base+0x26,1,Status,Why))return false;
            const int32 X=4+A.Cell.X*24+FMath::RoundToInt(A.PixelOffset.X)-Camera.X;
            const int32 Y=4+A.Cell.Y*24+FMath::RoundToInt(A.PixelOffset.Y)-Camera.Y;
            if(A.EntryEffectFrame<0 || A.EntryEffectFrame>=6)
            {
                const auto* Picture=Assets.Image(FString::Printf(TEXT("icons/%04d"),Story.SourceFieldIconFrame(A.RuntimeSlot,A.Facing,Status?0:A.IconFrame)));
                if(!Picture){Why=TEXT("Actual startup icon cache frame missing");return false;}
                Out.Blit(*Picture,X+(Status?Field.ParalyzeOffset():0),Y-6,(Flags&0x80)!=0);
            }
            if(A.EntryEffectFrame>=0)if(const auto* Picture=Assets.Image(FString::Printf(TEXT("ui/009/%03d"),A.EntryEffectFrame)))Out.Blit(*Picture,X+(24-Picture->Width)/2,Y);
        }
        return true;
    };
    const auto Part=[&](FFd2IndexedCanvas& Out,EFd2FieldEffectDrawPart P,double Seconds,int32 Rows,bool Cycle,FString& Why)
    {
        if(!Configure()){Why=Error;return false;}const auto& V=Story.Presentation();
        FFd2SourceFieldCoordinates Coordinates;if(!CoordinatesFor(Rows,Coordinates,Why))return false;
        if(P==EFd2FieldEffectDrawPart::TerrainOnly && Story.SourceStoryWalkActive())
        {Coordinates.TileCamera=Story.SourceStoryWalkTerrainCamera();Coordinates.TileCount={13,9};}
        const FIntPoint Camera=V.CameraCell*24;
        if(P==EFd2FieldEffectDrawPart::Full && Cycle)Field.ApplyPaletteCycle(Seconds,Out,true);
        if(P==EFd2FieldEffectDrawPart::TerrainOnly || P==EFd2FieldEffectDrawPart::Full)
            if(!Field.DrawBase(V.CurrentMap,Camera,Seconds,Assets,Out,FIntPoint::ZeroValue,Rows,&Why,&Coordinates))return false;
        if(P==EFd2FieldEffectDrawPart::Full){uint32 Mode=0;if(!Story.ReadGlobal(0x1a83,Mode)){Why=TEXT("F3F4 cursor mode1A83 is unbound");return false;}
            if(!Field.DrawCursor(V.CameraCell,V.CursorCell,Mode,Assets,Out,Why))return false;}
        if(P!=EFd2FieldEffectDrawPart::TerrainOnly)
        {
            if(!Actors(Out,Camera,Seconds,Why))return false;
            if(P!=EFd2FieldEffectDrawPart::UnitsOnly && !Field.DrawForeground(V.CurrentMap,Camera,Seconds,Assets,Out,Rows,&Why))return false;
        }
        if(P==EFd2FieldEffectDrawPart::Full)Field.DrawHud(V.CurrentMap,Camera,V.CursorCell,Game,Assets,Out,true);
        return true;
    };
    const auto ReadEntry=[&]()
    {
        ++Entries;uint32 Units=0,Y=0,Camera=0,Cursor=0,Relative=0,Sound=0,OffsetValue=0,BackgroundY=0,Phase=0;
        if(!Story.ReadSourceMemory(0x3a45,4,Units,Error)||!Story.ReadSourceMemory(Units+2*80+1,1,Y,Error)||
           !Story.ReadSourceMemory(0x3aad,4,Camera,Error)||!Story.ReadSourceMemory(0x3ab5,4,Cursor,Error)||
           !Story.ReadSourceMemory(0x3abd,4,Relative,Error)||!Story.ReadSourceMemory(0x4132,1,Sound,Error)||
           !Story.ReadSourceMemory(0x3af5,4,OffsetValue,Error))return false;
        if(OffsetValue!=0){Error=TEXT("A natural original108CD entry retained a nonzero completed-step offset");return false;}
        if(Entries==1)
        {FirstY=Y;FirstCamera=Camera;FirstCursor=Cursor;FirstRelative=Relative;FirstSound=Sound;FirstRandom=Game.State().rng;return true;}
        if(Entries!=2){Error=TEXT("Startup regression crossed more than one completed108CD");return false;}
        if(!Story.ReadSourceMemory(0x3b0b,4,BackgroundY,Error)||!Story.ReadSourceMemory(Units+2*80+4,1,Phase,Error))return false;
        const bool Follow=static_cast<int32>(FirstY)-static_cast<int32>(FirstCamera)<2 && FirstCamera!=0;
        if(FirstCopies!=6 || Y!=FirstY-1 || Camera!=FirstCamera-(Follow?1:0) || Cursor!=FirstCursor-1 ||
           Relative!=FirstRelative-(Follow?0:1) || BackgroundY!=0 || Phase!=0 || Sound!=((FirstSound+6)&255u) || Game.State().rng!=FirstRandom)
        {Error=FString::Printf(TEXT("Natural108CD RET mismatch: copies%d Y%u/%u camera%u/%u cursor%u/%u relative%u/%u phase%u bg%u sounds%u/%u RNG%u/%u"),
            FirstCopies,Y,FirstY,Camera,FirstCamera,Cursor,FirstCursor,Relative,FirstRelative,Phase,BackgroundY,Sound,FirstSound,Game.State().rng,FirstRandom);return false;}
        Returned=true;return true;
    };
    Story.SetSourceFieldSurface(Assets,[&](FFd2IndexedCanvas& Out){
            Out=Canvas;
            // BeginSourceStoryWalk captures its existing VGA before starting
            //the child. The next such capture proves the prior real RET and
            //the original B0 loop back-edge; no PC/state is injected here.
            if(Story.View.Primitive==0x108cd && !Story.SourceStoryWalker.Active() && CallbackOk)
                CallbackOk=ReadEntry();
        },Part,[&](const FFd2IndexedCanvas& Out,int32){
            Canvas=Out;++Copies;
            if(Story.SourceStoryWalkActive() && Entries==1 && CallbackOk)
            {
                ++FirstCopies;uint32 Units=0,Phase=0,ActualOffset=0;
                if(!Story.ReadSourceMemory(0x3a45,4,Units,Error)||!Story.ReadSourceMemory(Units+2*80+4,1,Phase,Error)||
                   !Story.ReadSourceMemory(0x3af5,4,ActualOffset,Error)){CallbackOk=false;return;}
                const bool Follow=static_cast<int32>(FirstY)-static_cast<int32>(FirstCamera)<2 && FirstCamera!=0;
                const uint32 ExpectedOffset=static_cast<uint32>(Follow?-1824*FirstCopies:0);
                if(Story.SourceStoryWalkSlot()!=2 || Phase!=static_cast<uint32>(FirstCopies) || ActualOffset!=ExpectedOffset)
                {Error=TEXT("Natural108CD F5F8 did not consume its original raw phase and DWORD offset");CallbackOk=false;}
            }
        });
    const auto DrawField=[&](double Seconds)
    {
        if(!Configure())return false;const auto& V=Story.Presentation();
        const int32 Height=Story.SourceFieldRasterHeight();FFd2SourceFieldCoordinates Coordinates;
        if(!CoordinatesFor(Height,Coordinates,Error)||!Story.ImportSourceFieldSurface(Canvas,0,Error))return false;
        const FIntPoint Offset(FMath::RoundToInt(V.CameraPixelOffset.X),FMath::RoundToInt(V.CameraPixelOffset.Y));
        const FIntPoint Camera=V.CameraCell*24+Offset;
        bool Ok=Field.DrawBase(V.CurrentMap,Camera,Seconds,Assets,Canvas,Offset,Height,&Error,&Coordinates);
        if(Ok){Story.DrawSourceUnderlay(Assets,Canvas);Ok=!Story.Presentation().Faulted;}
        if(Ok)Ok=Actors(Canvas,Camera,Seconds,Error)&&Field.DrawForeground(V.CurrentMap,Camera,Seconds,Assets,Canvas,Height,&Error);
        if(Ok){Story.DrawSourceOverlay(Assets,Canvas);Ok=!Story.Presentation().Faulted;}
        if(Ok)Ok=Story.ExportSourceFieldSurface(Canvas,Error);
        Canvas.EndSourceSurface();if(!Ok || !Story.ReadSourceFieldViewport(Canvas,0,Height,Error))return false;
        Story.DrawSourceScreenOverlay(Assets,Canvas);
        // The real native F5F8 handoff retains source VGA outside312x192,
        // including the original window capture's rows196/197.
        for(int32 Y=4;Y<196;++Y){const int32 At=Y*320+4;const auto Written=Story.Vm.WriteMemoryKnown(0xa0000+At,
            std::span<const uint8>(Canvas.Pixels().GetData()+At,312),std::span<const uint8>(Canvas.SourceKnownMask().GetData()+At,312));
            if(!Written.ok){Error=FString::Printf(TEXT("F5F8 row%d: %s"),Y,UTF8_TO_TCHAR(Written.message.c_str()));return false;}}
        return true;
    };
    Story.SetSourceMovementObservers([&](double T){Field.AdvanceSpriteClock(T);},
        [&](double T){Field.ApplyPaletteCycle(T,Canvas,true);},
        [&](double T,bool Terrain,bool){if(!Terrain && !DrawField(T))CallbackOk=false;});
    double Time=Caller.SourceSeconds();
    for(int32 I=0;I<4000 && Story.Presentation().Active && !Returned;++I)
    {
        Time+=.0625;Story.Advance(.0625,Time);++Frames;
        const auto& V=Story.Presentation();
        if(V.Faulted || !CallbackOk){if(V.Faulted)Error=V.Error;return Failure(TEXT("Title -> first natural B0 walking"));}
        if(Story.SourceStoryWalkActive())
        {
            const auto& Parent=Story.Vm.State();
            if(!Parent.yielded || Parent.pendingCall.address!=0x108cd || Parent.pendingCall.callSite!=0x2fa99)
            {Error=TEXT("First B0 walking lost its original suspended parent");return Failure(TEXT("108CD parent continuation"));}
            SawSuspendedParent=true;
        }
        if(Returned)break;
        if(Story.SourceStoryDramaActive() || Story.SourceStoryWalkActive() || Story.SourceStoryWaitActive() || Story.SourceStoryFocusActive())
        {Story.DrawSourcePalette(Assets,Canvas);continue;}
        if(!DrawField(Time))return Failure(TEXT("B0 outer DrawField before108CD"));
        Story.DrawSourcePalette(Assets,Canvas);
        if(V.AwaitingConfirmation){Error=TEXT("Unexpected dialogue before the first B0 walking return");return Failure(TEXT("B0 source order"));}
        if(V.Faulted){Error=V.Error;return Failure(TEXT("B0 raster before108CD"));}
    }
    TestTrue(TEXT("Real START -> B0 -> record99 -> first108CD returns through original loop back-edge"),Returned&&Entries==2);
    TestTrue(TEXT("Source108CD remains owned during its actual waits"),SawSuspendedParent);
    TestEqual(TEXT("First natural108CD emitted its complete six source copies"),FirstCopies,6);
    AddInfo(FString::Printf(TEXT("Fresh233AB/Title/23658/B0: %d samples, %d field copies, first actor2Y%u ->%u. No13ADC input globals or actor/state patches; stops at next source108CD entry."),Frames,Copies,FirstY,FirstY-1));
    return !HasAnyErrors();
}
#endif
